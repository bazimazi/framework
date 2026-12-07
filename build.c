// build.c: the bmf build program (SPEC §4, D-12). CRT-free (D-04); built by bootstrap.bat.
//
//   build win64 debug|release <game_dir> [--agent]
//                                          runtime exe (+ game.dll in debug) in out/<game>/win64-<config>/;
//                                          --agent: release with BMF_AGENT=1 in win64-release-agent/
//   build linux64 debug|release <game_dir> [--agent]
//                                          out/<game>/linux64-<config>/game (+ game.so in debug), a
//                                          dynamic ELF for x86_64 Linux (task 3-21), cross-built with
//                                          ld.lld against stubs generated from
//                                          src/platform/linux/linux_imports.txt and checked after the
//                                          link (linux_check); run it in WSL2 (AGENTS.md)
//   build linux-arm64 debug|release <game_dir> [--agent]
//                                          out/<game>/linux-arm64-<config>/game: the same for aarch64
//                                          glibc (task 3-36), run by the golden phase's .arm64_emu
//                                          gate under qemu-aarch64 user mode in WSL (A-18, O-7)
//   build android debug|release <game_dir> [--agent]
//                                          out/<game>/android-arm64-<config>/game.apk (libbmf.so, the
//                                          game's pak, signed with APK Signature Scheme v2 by
//                                          tools/apk with the debug key keys/android_debug.pem or
//                                          BMF_ANDROID_KEY) and `game`, the headless runner for adb
//                                          shell; no NDK, no SDK tools (task 3-31, A-17 route B);
//                                          stubs from src/platform/android/android_imports.txt;
//                                          checked after the link (android_check, android_apk_problems)
//   build android-control <game_dir> [--runner | --wsl] [--agent] [--serial S] [-- <game flags>]
//                                          the device control bridge (task 3-35): builds and starts
//                                          the APK with --control socket (adb install, am start,
//                                          adb forward localabstract:bmf.<game>) or the runner through
//                                          adb shell (--runner), then relays stdin and stdout to the
//                                          run's control protocol; `shot` files are copied to the PC
//   build shaders                          shaders/*.bsl (the bmf shader language, D-27) through
//                                          out/tools/win64-debug/shader.exe (built first when its sources
//                                          changed) into out/gen/shaders/hlsl/ and wgsl/, then the HLSL
//                                          through d3dcompiler_47 to out/gen/shaders_d3d11.h and the WGSL
//                                          to out/gen/shaders_web.h and the SPIR-V to out/gen/shaders_vulkan.h
//                                          (task 3-04; win64, wasm and test run the same
//                                          steps first; each is skipped when its inputs are unchanged)
//   build test [filter] [--update-golden NAME]
//                                          host checks (skipped when the filter starts with golden,
//                                          lint or perf; vtable slots vs SDK headers; the public header:
//                                          contract comments, games compile with bmf.h alone plus their
//                                          baked assets.h, a misspelled asset id does not, no
//                                          positional bmf_*_desc initializer in a game; shader.exe
//                                          builds and accepts every .bsl file), then
//                                          build and run the unit-test runner (out/test/win64-debug/),
//                                          then build every game that has a tests/ folder (win64 debug)
//                                          and run the golden tests and the lint (test.exe --golden,
//                                          tools/test/golden.c) unless a filter excludes them (a filter
//                                          runs them only when it starts with "golden" or "lint"),
//                                          then every replay again on Linux in WSL (golden.<g>.<r>.linux,
//                                          task 3-23) and on wasm in headless Edge (.wasm, 1B-46).
//                                          --update-golden NAME rewrites the selected goldens. Bench
//                                          scenes (tests/bench/*) are built and checked like games. Then
//                                          the perf budgets (test.exe --perf, tools/test/perf.c) of every
//                                          folder with a perf.budget, built with --agent (a filter runs
//                                          them only when it starts with "perf").
//                                          `build test unit[.<text>]`: the unit tests only (all, or
//                                          those whose name contains <text>): no host checks,
//                                          goldens or perf (task 2-06; rules in test_phases_for)
//                                          `build test host.<name>`: that one host check only (task
//                                          3-21; the names: HOST_CHECKS);
//                                          `build test host.linux_unit.<text>`: the Linux unit tests
//                                          whose name contains <text>; `--build-only` with
//                                          host.linux_unit[.<text>]: build and check the linux64
//                                          runner, print the WSL command, run nothing (task 3-91)
//   build bake <game_dir> [--force]        assets/ to out/gen/<game>/game.pak + assets.h with
//                                          out/tools/win64-debug/bake.exe (tools/bake; built first when
//                                          its sources changed); skipped when the inputs are unchanged.
//                                          `build win64` bakes first for a game with an assets/ folder
//                                          and copies game.pak next to game.exe
//   build api                              API.md and the module files (API-physics.md, API-texgen.md, API-audio.md, API-simd.md, API-input.md, API-ui.md) from src/bmf.h (contract-comment check, token targets)
//   build clean                            delete out/
//
// Every binary is one translation unit (D-08): build.c writes a tiny generated root to
// out/gen/<...>/<binary>.c that sets the build mode and #includes src/bmf.c (plus game.c or the
// test runner), then runs one clang command that compiles and links it. Exception: the debug
// runtime exe (BMF_GAME_LINK_DLL) is compiled to an object first; every external function whose
// name starts with bmf_ is read from the object's COFF symbol table into a .def file, and the link
// exports them and writes the import library game.lib. The game DLL (built after the exe) holds
// only the game and the engine headers and links against game.lib: one engine, in the exe.
// Every generated root defines BMF_BUILD_ID: a hash of the clang version, the config, the binary
// kind and every input file (contents and path relative to the framework or game folder); the
// debug game DLL also exports it as bmf_game_build_id() (replay headers, task 1A-33).
// A binary is skipped when the hash of its flags, clang version, generated root and every input
// file is unchanged since its last successful build (stamp file next to the output).
// Output: clang diagnostics pass through unchanged (`file:line:col: error: ...`); the last line
// is one JSON summary. Exit code 0 on success, 1 on failure.

#include "src/bmf.h"
#include "src/base/base_builtins.c"
#include "src/platform/win32/win32_api.h"

// ================================================================ memory: one linear arena
// The build program is short-lived, so it never frees. 8 GiB of address space is reserved and
// committed in 64 MiB steps as it fills (a `build test` that rebuilds every game and web build
// after a shader change needs more than 256 MiB).
static u8* arena_base;
static i64 arena_used;
static i64 arena_committed;
static const i64 ARENA_SIZE = 8ll << 30;
static const i64 ARENA_COMMIT_STEP = 64ll << 20;

static void* push(i64 size) {
    i64 aligned = (arena_used + 15) & ~15ll;
    if (aligned + size > ARENA_SIZE) bmf_panic("build: arena exhausted");
    if (aligned + size > arena_committed) {
        i64 target = (aligned + size + ARENA_COMMIT_STEP - 1) / ARENA_COMMIT_STEP * ARENA_COMMIT_STEP;
        if (target > ARENA_SIZE) target = ARENA_SIZE;
        if (!VirtualAlloc(arena_base + arena_committed, (size_t)(target - arena_committed), WIN32_MEM_COMMIT, WIN32_PAGE_READWRITE)) bmf_panic("build: out of memory");
        arena_committed = target;
    }
    arena_used = aligned + size;
    return arena_base + aligned;   // fresh VirtualAlloc memory is zero and never reused
}

// ================================================================ strings (NUL-terminated UTF-8)
static i32 cstr_len(const char* s) { i32 n = 0; while (s[n]) n++; return n; }

static b32 cstr_eq(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static b32 cstr_ends_with(const char* s, const char* suffix) {
    i32 n = cstr_len(s), m = cstr_len(suffix);
    return n >= m && cstr_eq(s + n - m, suffix);
}

static i32 cstr_cmp(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return (i32)(u8)*a - (i32)(u8)*b;
}

static char* cstr_copy(const char* s) {
    i32 n = cstr_len(s);
    char* out = (char*)push(n + 1);
    bmf_memcpy(out, s, n);
    return out;
}

// String builder over a fixed buffer taken from the arena.
typedef struct { char* buf; i32 len; i32 cap; } sbuf;

static sbuf sb_make(i32 cap) { sbuf b = { (char*)push(cap), 0, cap }; return b; }

static void sb_put(sbuf* b, const char* s) {
    i32 n = cstr_len(s);
    if (b->len + n + 1 > b->cap) bmf_panic("build: string buffer overflow");
    bmf_memcpy(b->buf + b->len, s, n);
    b->len += n;
    b->buf[b->len] = 0;
}

static void sb_put_char(sbuf* b, char c) { char s[2] = { c, 0 }; sb_put(b, s); }

static void sb_put_i64(sbuf* b, i64 v) {
    char tmp[24]; i32 i = 23; tmp[i] = 0;
    b32 negative = v < 0;
    u64 u = negative ? (u64)0 - (u64)v : (u64)v;
    do { tmp[--i] = "0123456789"[u % 10]; u /= 10; } while (u);
    if (negative) tmp[--i] = '-';
    sb_put(b, tmp + i);
}

static void sb_put_hex64(sbuf* b, u64 v) {
    char tmp[17];
    for (i32 i = 0; i < 16; i++) tmp[i] = "0123456789abcdef"[(v >> ((15 - i) * 4)) & 15];
    tmp[16] = 0;
    sb_put(b, tmp);
}

// Appends s as a JSON string literal (quotes included).
static void sb_put_json(sbuf* b, const char* s) {
    sb_put_char(b, '"');
    for (; *s; s++) {
        u8 c = (u8)*s;
        if (c == '"' || c == '\\') { sb_put_char(b, '\\'); sb_put_char(b, (char)c); }
        else if (c < 0x20) { sb_put(b, "\\u00"); sb_put_char(b, "0123456789abcdef"[c >> 4]); sb_put_char(b, "0123456789abcdef"[c & 15]); }
        else sb_put_char(b, (char)c);
    }
    sb_put_char(b, '"');
}

static char* cat2(const char* a, const char* b) { sbuf s = sb_make(cstr_len(a) + cstr_len(b) + 1); sb_put(&s, a); sb_put(&s, b); return s.buf; }
static char* cat3(const char* a, const char* b, const char* c) { return cat2(cat2(a, b), c); }

// Path with forward slashes (for #include lines and JSON output).
static char* slashes_forward(const char* path) {
    char* out = cstr_copy(path);
    for (char* p = out; *p; p++) if (*p == '\\') *p = '/';
    return out;
}

// ================================================================ UTF-8 <-> UTF-16 for Win32 W APIs
static WCHAR* wide(const char* s) {
    i32 n = MultiByteToWideChar(WIN32_CP_UTF8, 0, s, -1, 0, 0);
    WCHAR* out = (WCHAR*)push((i64)n * 2);
    MultiByteToWideChar(WIN32_CP_UTF8, 0, s, -1, out, n);
    return out;
}

static char* narrow(const WCHAR* s) {
    i32 n = WideCharToMultiByte(WIN32_CP_UTF8, 0, s, -1, 0, 0, 0, 0);
    char* out = (char*)push(n);
    WideCharToMultiByte(WIN32_CP_UTF8, 0, s, -1, out, n, 0, 0);
    return out;
}

// ================================================================ stdout / stderr
static void write_handle(i32 std_handle, const char* s) {
    u32 written = 0;
    WriteFile(GetStdHandle((u32)std_handle), s, (u32)cstr_len(s), &written, 0);
}
static void out_line(const char* s) { write_handle(WIN32_STD_OUTPUT_HANDLE, s); write_handle(WIN32_STD_OUTPUT_HANDLE, "\n"); }

void bmf_platform_fatal(const char* file, i32 line, const char* kind, const char* what) {
    sbuf b = { 0 };
    char storage[1024];
    b.buf = storage; b.cap = (i32)sizeof storage; storage[0] = 0;
    sb_put(&b, "{\"build\":\"fail\",\"error\":"); sb_put_json(&b, kind);
    sb_put(&b, ",\"detail\":"); sb_put_json(&b, what);
    sb_put(&b, ",\"file\":"); sb_put_json(&b, file);
    sb_put(&b, ",\"line\":"); sb_put_i64(&b, line); sb_put(&b, "}\n");
    write_handle(WIN32_STD_OUTPUT_HANDLE, b.buf);
    ExitProcess(1);
}

// ================================================================ hashing (FNV-1a 64; replaced by bmf_hash in 1A-07)
static u64 hash_bytes(u64 h, const void* data, i64 len) {
    const u8* p = (const u8*)data;
    for (i64 i = 0; i < len; i++) { h ^= p[i]; h *= 0x100000001B3ull; }
    return h;
}
static b32 starts_with(const char* s, const char* prefix) { while (*prefix) { if (*s++ != *prefix++) return 0; } return 1; }
static b32 contains(const char* s, const char* part) { for (; *s; s++) if (starts_with(s, part)) return 1; return 0; }
static b32 contains_before_newline(const char* s, const char* part) { for (; *s && *s != '\n'; s++) if (starts_with(s, part)) return 1; return 0; }
static u64 hash_cstr(u64 h, const char* s) { return hash_bytes(h, s, cstr_len(s) + 1); }   // includes NUL as separator
static const u64 HASH_SEED = 0xCBF29CE484222325ull;

// ================================================================ files and directories
static b32 file_exists(const char* path) {
    u32 a = GetFileAttributesW(wide(path));
    return a != (u32)WIN32_INVALID_FILE_ATTRIBUTES && !(a & WIN32_FILE_ATTRIBUTE_DIRECTORY);
}

static b32 dir_exists(const char* path) {
    u32 a = GetFileAttributesW(wide(path));
    return a != (u32)WIN32_INVALID_FILE_ATTRIBUTES && (a & WIN32_FILE_ATTRIBUTE_DIRECTORY);
}

// Reads a whole file into the arena, NUL-terminated. Returns 0 if it cannot be opened.
static u8* read_file(const char* path, i64* out_len) {
    HANDLE f = CreateFileW(wide(path), (u32)WIN32_GENERIC_READ, WIN32_FILE_SHARE_READ | WIN32_FILE_SHARE_WRITE | WIN32_FILE_SHARE_DELETE,
                           0, WIN32_OPEN_EXISTING, WIN32_FILE_ATTRIBUTE_NORMAL, 0);
    if (f == WIN32_INVALID_HANDLE_VALUE) return 0;
    i64 size = 0;
    GetFileSizeEx(f, &size);
    u8* data = (u8*)push(size + 1);
    i64 done = 0;
    while (done < size) {
        u32 chunk = (u32)((size - done) > (1 << 30) ? (1 << 30) : (size - done));
        u32 got = 0;
        if (!ReadFile(f, data + done, chunk, &got, 0) || got == 0) break;
        done += got;
    }
    CloseHandle(f);
    if (done != size) return 0;
    *out_len = size;
    return data;
}

// Writes a file atomically: write `path.tmp`, then rename over `path`.
static b32 write_file(const char* path, const void* data, i64 len) {
    char* tmp = cat2(path, ".tmp");
    HANDLE f = CreateFileW(wide(tmp), (u32)WIN32_GENERIC_WRITE, 0, 0, WIN32_CREATE_ALWAYS, WIN32_FILE_ATTRIBUTE_NORMAL, 0);
    if (f == WIN32_INVALID_HANDLE_VALUE) return 0;
    u32 written = 0;
    b32 ok = WriteFile(f, data, (u32)len, &written, 0) && (i64)written == len;
    CloseHandle(f);
    if (!ok) return 0;
    return MoveFileExW(wide(tmp), wide(path), WIN32_MOVEFILE_REPLACE_EXISTING | WIN32_MOVEFILE_WRITE_THROUGH) != 0;
}

// Creates `path` and every missing parent. Path uses backslashes.
static void make_dirs(const char* path) {
    char* p = cstr_copy(path);
    for (char* c = p + 3; *c; c++) {   // skip "C:\"
        if (*c == '\\') { *c = 0; CreateDirectoryW(wide(p), 0); *c = '\\'; }
    }
    CreateDirectoryW(wide(p), 0);
}

// Collects every file under `dir` (recursive) whose name ends with one of `exts`, sorted by
// path so the input hash does not depend on directory enumeration order.
typedef struct { char** items; i32 count; i32 cap; } path_list;

static void list_files(path_list* list, const char* dir, const char* const* exts) {   // exts is 0-terminated
    WIN32_FIND_DATAW fd;
    HANDLE find = FindFirstFileW(wide(cat2(dir, "\\*")), &fd);
    if (find == WIN32_INVALID_HANDLE_VALUE) return;
    do {
        char* name = narrow(fd.cFileName);
        if (cstr_eq(name, ".") || cstr_eq(name, "..")) continue;
        char* full = cat3(dir, "\\", name);
        if (fd.dwFileAttributes & WIN32_FILE_ATTRIBUTE_DIRECTORY) {
            list_files(list, full, exts);
            continue;
        }
        b32 match = 0;
        for (i32 i = 0; exts[i]; i++) if (cstr_ends_with(name, exts[i])) match = 1;
        if (!match) continue;
        if (list->count == list->cap) bmf_panic("build: too many input files");
        list->items[list->count++] = full;
    } while (FindNextFileW(find, &fd));
    FindClose(find);
}

static void sort_paths(path_list* list) {   // insertion sort; input lists are small
    for (i32 i = 1; i < list->count; i++) {
        char* key = list->items[i];
        i32 j = i - 1;
        while (j >= 0 && cstr_cmp(list->items[j], key) > 0) { list->items[j + 1] = list->items[j]; j--; }
        list->items[j + 1] = key;
    }
}

// Deletes a directory tree. Refuses any path that does not end in "\out" (safety).
static b32 delete_tree(const char* dir) {
    WIN32_FIND_DATAW fd;
    HANDLE find = FindFirstFileW(wide(cat2(dir, "\\*")), &fd);
    if (find != WIN32_INVALID_HANDLE_VALUE) {
        do {
            char* name = narrow(fd.cFileName);
            if (cstr_eq(name, ".") || cstr_eq(name, "..")) continue;
            char* full = cat3(dir, "\\", name);
            if (fd.dwFileAttributes & WIN32_FILE_ATTRIBUTE_DIRECTORY) delete_tree(full);
            else {
                SetFileAttributesW(wide(full), WIN32_FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(wide(full));
            }
        } while (FindNextFileW(find, &fd));
        FindClose(find);
    }
    return RemoveDirectoryW(wide(dir)) != 0;
}

static char* full_path(const char* path) {
    WCHAR buf[2048];
    u32 n = GetFullPathNameW(wide(path), 2048, buf, 0);
    if (n == 0 || n >= 2048) return 0;
    char* out = narrow(buf);
    i32 len = cstr_len(out);
    while (len > 3 && (out[len - 1] == '\\' || out[len - 1] == '/')) out[--len] = 0;
    for (char* p = out; *p; p++) if (*p == '/') *p = '\\';
    return out;
}

static char* path_dir(const char* path) {   // "a\b\c" -> "a\b"
    char* out = cstr_copy(path);
    i32 len = cstr_len(out);
    while (len > 0 && out[len - 1] != '\\') len--;
    if (len > 0) out[len - 1] = 0;
    return out;
}

static const char* path_name(const char* path) {   // "a\b\c" -> "c"
    const char* name = path;
    for (const char* p = path; *p; p++) if (*p == '\\' || *p == '/') name = p + 1;
    return name;
}

static char* env_var(const char* name) {
    WCHAR buf[4096];
    u32 n = GetEnvironmentVariableW(wide(name), buf, 4096);
    if (n == 0 || n >= 4096) return 0;
    return narrow(buf);
}

// ================================================================ processes
// Appends one argument with Windows command-line quoting (CommandLineToArgvW rules).
static void sb_put_arg(sbuf* b, const char* arg) {
    b32 needs_quotes = arg[0] == 0;
    for (const char* p = arg; *p; p++) if (*p == ' ' || *p == '\t' || *p == '"') needs_quotes = 1;
    if (b->len) sb_put_char(b, ' ');
    if (!needs_quotes) { sb_put(b, arg); return; }
    sb_put_char(b, '"');
    i32 backslashes = 0;
    for (const char* p = arg; *p; p++) {
        if (*p == '\\') { backslashes++; continue; }
        if (*p == '"') { for (i32 i = 0; i < backslashes * 2 + 1; i++) sb_put_char(b, '\\'); }
        else { for (i32 i = 0; i < backslashes; i++) sb_put_char(b, '\\'); }
        backslashes = 0;
        sb_put_char(b, *p);
    }
    for (i32 i = 0; i < backslashes * 2; i++) sb_put_char(b, '\\');
    sb_put_char(b, '"');
}

// Runs `args[0]` with the given arguments and waits. stdout/stderr are inherited (diagnostics
// pass through unchanged) unless `capture` is non-null, in which case stdout and stderr are
// captured into it (NUL-terminated, at most capture_cap-1 bytes; then the pipe is closed and the
// child's further output is lost). Returns the exit code, or -1 if it cannot start.
// Runs args[0] with the command line args[0..arg_count) and waits for it. Standard handles are
// this process's, except stdin from the file `stdin_path` when given and stdout plus stderr into
// capture[0..capture_cap) (NUL-terminated) when capture is given. Returns the exit code, -1 when
// it did not start.
static i32 run_process_input(const char* const* args, i32 arg_count, const char* stdin_path, char* capture, i32 capture_cap) {
    sbuf cmd = sb_make(64 * 1024);
    for (i32 i = 0; i < arg_count; i++) sb_put_arg(&cmd, args[i]);

    STARTUPINFOW si;
    bmf_memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = WIN32_STARTF_USESTDHANDLES;
    si.hStdInput = GetStdHandle((u32)WIN32_STD_INPUT_HANDLE);
    si.hStdOutput = GetStdHandle((u32)WIN32_STD_OUTPUT_HANDLE);
    si.hStdError = GetStdHandle((u32)WIN32_STD_ERROR_HANDLE);
    HANDLE pipe_read = 0, pipe_write = 0, input = 0;
    if (stdin_path) {
        SECURITY_ATTRIBUTES isa = { sizeof(SECURITY_ATTRIBUTES), 0, 1 };
        input = CreateFileW(wide(stdin_path), (u32)WIN32_GENERIC_READ, WIN32_FILE_SHARE_READ, &isa, WIN32_OPEN_EXISTING, 0, 0);
        if (input == WIN32_INVALID_HANDLE_VALUE) return -1;
        si.hStdInput = input;
    }
    if (capture) {
        SECURITY_ATTRIBUTES sa = { sizeof(SECURITY_ATTRIBUTES), 0, 1 };
        if (!CreatePipe(&pipe_read, &pipe_write, &sa, 0)) return -1;
        SetHandleInformation(pipe_read, WIN32_HANDLE_FLAG_INHERIT, 0);
        si.hStdOutput = pipe_write;
        si.hStdError = pipe_write;
    }
    PROCESS_INFORMATION pi;
    bmf_memset(&pi, 0, sizeof pi);
    b32 started = CreateProcessW(wide(args[0]), wide(cmd.buf), 0, 0, 1, 0, 0, 0, &si, &pi) != 0;
    if (capture) CloseHandle(pipe_write);
    if (input) CloseHandle(input);
    if (!started) { if (capture) CloseHandle(pipe_read); return -1; }
    if (capture) {
        i32 len = 0;
        for (;;) {
            u32 got = 0;
            if (len >= capture_cap - 1) break;
            if (!ReadFile(pipe_read, capture + len, (u32)(capture_cap - 1 - len), &got, 0) || got == 0) break;
            len += (i32)got;
        }
        capture[len] = 0;
        CloseHandle(pipe_read);
    }
    WaitForSingleObject(pi.hProcess, (u32)WIN32_INFINITE);
    u32 code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (i32)code;
}

static i32 run_process(const char* const* args, i32 arg_count, char* capture, i32 capture_cap) {
    return run_process_input(args, arg_count, 0, capture, capture_cap);
}

// ================================================================ command line
static i32 parse_args(char** argv, i32 cap) {   // CommandLineToArgvW rules for the common cases
    char* s = narrow(GetCommandLineW());
    i32 argc = 0;
    while (*s && argc < cap) {
        while (*s == ' ' || *s == '\t') s++;
        if (!*s) break;
        sbuf arg = sb_make(cstr_len(s) + 1);
        b32 quoted = 0;
        while (*s && (quoted || (*s != ' ' && *s != '\t'))) {
            if (*s == '"') { quoted = !quoted; s++; continue; }
            if (*s == '\\') {
                i32 n = 0; while (s[n] == '\\') n++;
                if (s[n] == '"') { for (i32 i = 0; i < n / 2; i++) sb_put_char(&arg, '\\'); s += n; if (n % 2) { sb_put_char(&arg, '"'); s++; } continue; }
                for (i32 i = 0; i < n; i++) sb_put_char(&arg, '\\');
                s += n; continue;
            }
            sb_put_char(&arg, *s++);
        }
        argv[argc++] = arg.buf;
    }
    return argc;
}

// ================================================================ toolchain and SDK discovery
typedef struct {
    char* root;          // framework root (folder of build.exe)
    char* clang;         // full path of clang.exe
    char* clang_version; // e.g. "23.1.6"
    char* sdk_lib;       // ...\Windows Kits\10\Lib\<ver>\um\x64
} toolchain;

static i64 build_start_ticks, ticks_per_second;

static i64 elapsed_ms(void) {
    i64 now = 0;
    QueryPerformanceCounter(&now);
    return (now - build_start_ticks) * 1000 / ticks_per_second;
}

static __attribute__((noreturn)) void fail_json(const char* error, const char* detail) {
    sbuf b = sb_make(8192);
    sb_put(&b, "{\"build\":\"fail\",\"error\":"); sb_put_json(&b, error);
    if (detail) { sb_put(&b, ",\"detail\":"); sb_put_json(&b, detail); }
    sb_put(&b, ",\"ms\":"); sb_put_i64(&b, elapsed_ms()); sb_put(&b, "}");
    out_line(b.buf);
    ExitProcess(1);
}

// ================================================================ build.exe staleness (task 3-91)
// An edit to build.c, or to a file it includes, did nothing until bootstrap.bat ran (3-13 and 3-30
// friction: a stale build.exe ignored a new input, and a planted bug looked uncaught). So
// bootstrap.bat also writes build.d (clang -MMD: build.c and every file it includes, as clang
// opened them), and every build.exe run first compares the write times of those files with
// build.exe's own. When one is newer (or gone), build.exe re-bootstraps itself (docs/decisions.md
// 2026-12-06): it runs bootstrap.bat with BMF_BOOTSTRAP_OUT=build.exe.new (its lines pass
// through); a running exe cannot be overwritten on Windows but can be renamed, so it then renames
// build.exe to build.exe.<pid>.old and build.exe.new to build.exe (build.exe is missing only
// between the two renames), and runs the new build.exe with the same arguments and standard
// handles, exiting with its exit code. A named mutex lets one run at a time bootstrap; a run that
// waited checks again and finds build.exe fresh. When bootstrap.bat fails, build.exe is untouched
// and the command fails naming bootstrap.bat (the next run tries again and shows the compile
// errors again). Old copies are deleted by the next re-bootstrap (a running one stays). Cost on an
// up-to-date run: one small file read and one attribute query per input (well under 1 ms).

// The last-write time of `path` (FILETIME units), or 0 when it does not exist.
static u64 file_write_time(const char* path) {
    WIN32_FILE_ATTRIBUTE_DATA info;
    if (!GetFileAttributesExW(wide(path), WIN32_GetFileExInfoStandard, &info)) return 0;
    return (u64)info.ftLastWriteTime.dwHighDateTime << 32 | info.ftLastWriteTime.dwLowDateTime;
}

// The inputs of a make-style dependency file (clang -MMD -MF): the words after the first ':'
// followed by a blank (the target's drive colon in "C:\x\build.exe:" has none), separated by blanks
// and backslash-newline continuations; "\ " is a blank inside a name, "\#" a '#', "$$" a '$'.
// Writes at most `cap` names (arena copies) and returns how many it wrote.
static i32 depfile_inputs(const char* text, char** out, i32 cap) {
    const char* p = text;
    while (*p && !(p[0] == ':' && (p[1] == ' ' || p[1] == '\t' || p[1] == '\r' || p[1] == '\n'))) p++;
    if (!*p) return 0;
    p++;
    i32 count = 0;
    for (;;) {
        for (;;) {   // blanks and continuations
            if (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') { p++; continue; }
            if (p[0] == '\\' && p[1] == '\n') { p += 2; continue; }
            if (p[0] == '\\' && p[1] == '\r' && p[2] == '\n') { p += 3; continue; }
            break;
        }
        if (!*p || count >= cap) break;
        sbuf name = sb_make(4096);
        while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n' && !(p[0] == '\\' && (p[1] == '\n' || p[1] == '\r'))) {
            if (p[0] == '\\' && (p[1] == ' ' || p[1] == '#')) { sb_put_char(&name, p[1]); p += 2; continue; }
            if (p[0] == '$' && p[1] == '$') { sb_put_char(&name, '$'); p += 2; continue; }
            sb_put_char(&name, *p++);
        }
        out[count++] = name.buf;
    }
    return count;
}

// The input of build.exe (`exe_path`) that is newer than it or missing, by the dependency file
// `depfile_path` (relative names against `root`), or 0 when build.exe is up to date. Without a
// dependency file (a build.exe bootstrapped before task 3-91) the one input is root\build.c.
// When several are newer, the newest is named.
static const char* build_exe_newer_input(const char* root, const char* exe_path, const char* depfile_path) {
    u64 exe_time = file_write_time(exe_path);
    i64 len = 0;
    char* text = (char*)read_file(depfile_path, &len);
    char* inputs[256];
    i32 count = text ? depfile_inputs(text, inputs, 256) : 0;
    if (count == 0) { inputs[0] = cat2(root, "\\build.c"); count = 1; }
    const char* newest = 0;
    u64 newest_time = exe_time;
    for (i32 i = 0; i < count; i++) {
        char* path = inputs[i];
        if (!(path[0] && path[1] == ':') && path[0] != '\\' && path[0] != '/') path = cat3(root, "\\", path);
        u64 time = file_write_time(path);
        if (time == 0) return path;
        if (time > newest_time) { newest = path; newest_time = time; }
    }
    return newest;
}

// The check above, run first by every build.exe command (build_entry). Returns when build.exe is
// up to date; otherwise re-bootstraps, runs the new build.exe and exits with its code.
static void build_exe_check_fresh(char** argv, i32 argc) {
    WCHAR module[2048];
    u32 module_len = GetModuleFileNameW(0, module, 2048);
    if (module_len == 0 || module_len >= 2048) return;
    char* module_path = narrow(module);
    const char* module_name = path_name(module_path);
    const char* expected_name = "build.exe";
    i32 at = 0;
    while (module_name[at] && expected_name[at] && (module_name[at] | 0x20) == expected_name[at]) at++;
    if (module_name[at] || expected_name[at]) return;   // only the bootstrapped build.exe (any case)
    char* root = path_dir(module_path);
    char* exe = cat2(root, "\\build.exe");
    char* depfile = cat2(root, "\\build.d");
    const char* newer = build_exe_newer_input(root, exe, depfile);
    if (!newer) return;
    if (env_var("BMF_BUILD_REBOOTSTRAPPED"))   // the new build.exe still looks stale: do not loop
        fail_json("build_exe_stale", cat3(slashes_forward(newer), " is still newer than build.exe right after bootstrap.bat ran (a file time in the future?)",
                                          "; run bootstrap.bat by hand (PowerShell: .\\bootstrap.bat; Git Bash: ./bootstrap.bat; from the framework folder)"));
    sbuf mutex_name = sb_make(128);
    sb_put(&mutex_name, "Local\\bmf_build_bootstrap_");
    sb_put_hex64(&mutex_name, hash_cstr(HASH_SEED, root));
    HANDLE mutex = CreateMutexW(0, 0, wide(mutex_name.buf));
    if (mutex) WaitForSingleObject(mutex, (u32)WIN32_INFINITE);
    newer = build_exe_newer_input(root, exe, depfile);   // another run may have bootstrapped meanwhile
    if (newer) {
        sbuf start = sb_make(4096);
        sb_put(&start, "{\"bootstrap\":\"start\",\"reason\":"); sb_put_json(&start, cat2(slashes_forward(newer), " is newer than build.exe"));
        sb_put(&start, ",\"script\":\"bootstrap.bat\"}");
        out_line(start.buf);
        // Leftovers of earlier re-bootstraps (a still-running one stays: its delete fails).
        WIN32_FIND_DATAW found;
        HANDLE find = FindFirstFileW(wide(cat2(root, "\\build.exe.*.old")), &found);
        if (find != WIN32_INVALID_HANDLE_VALUE) {
            do { DeleteFileW(wide(cat3(root, "\\", narrow(found.cFileName)))); } while (FindNextFileW(find, &found));
            FindClose(find);
        }
        // bootstrap.bat writes build.exe.new (BMF_BOOTSTRAP_OUT); build.exe stays in place meanwhile,
        // so a build started during the bootstrap finds one (it waits on the mutex, then runs the new).
        char* fresh = cat2(exe, ".new");
        DeleteFileW(wide(fresh));
        char* comspec = env_var("ComSpec");
        char* system_root = env_var("SystemRoot");
        const char* shell = comspec ? comspec : cat2(system_root ? system_root : "C:\\Windows", "\\System32\\cmd.exe");
        const char* bootstrap_args[4] = { shell, "/d", "/c", cat2(root, "\\bootstrap.bat") };
        SetEnvironmentVariableW(wide("BMF_BOOTSTRAP_OUT"), wide(fresh));
        i32 code = run_process(bootstrap_args, 4, 0, 0);
        SetEnvironmentVariableW(wide("BMF_BOOTSTRAP_OUT"), 0);
        if (code != 0 || !file_exists(fresh)) {
            if (mutex) ReleaseMutex(mutex);
            fail_json("bootstrap_failed", "build.c or a file it includes changed and bootstrap.bat failed (its lines above): fix it; build.exe is unchanged and the next build command re-bootstraps again");
        }
        // The swap: a running exe cannot be overwritten but can be renamed (this one, or another run's).
        sbuf old = sb_make(4096);
        sb_put(&old, exe); sb_put(&old, "."); sb_put_i64(&old, (i64)GetCurrentProcessId()); sb_put(&old, ".old");
        b32 moved = !file_exists(exe) || MoveFileExW(wide(exe), wide(old.buf), 0);
        if (!moved || !MoveFileExW(wide(fresh), wide(exe), 0)) {
            if (moved && !file_exists(exe)) MoveFileExW(wide(old.buf), wide(exe), 0);
            if (mutex) ReleaseMutex(mutex);
            fail_json("build_exe_stale", cat3(slashes_forward(newer), " is newer than build.exe, and build.exe.new (bootstrapped) cannot replace build.exe",
                                              "; run bootstrap.bat (PowerShell: .\\bootstrap.bat; Git Bash: ./bootstrap.bat; from the framework folder)"));
        }
    }
    if (mutex) { ReleaseMutex(mutex); CloseHandle(mutex); }
    SetEnvironmentVariableW(wide("BMF_BUILD_REBOOTSTRAPPED"), wide("1"));
    const char* args[64];
    args[0] = exe;
    for (i32 i = 1; i < argc && i < 64; i++) args[i] = argv[i];
    i32 code = run_process(args, argc < 64 ? argc : 64, 0, 0);
    ExitProcess(code < 0 ? 1u : (u32)code);
}

// Splits "10.0.26100.0" into a comparable u64 (16 bits per component).
static u64 version_key(const char* v) {
    u64 key = 0;
    for (i32 part = 0; part < 4; part++) {
        u64 n = 0;
        while (*v >= '0' && *v <= '9') { n = n * 10 + (u64)(*v - '0'); v++; }
        key = (key << 16) | (n & 0xFFFF);
        if (*v == '.') v++;
    }
    return key;
}

static toolchain find_toolchain(void) {
    toolchain tc = { 0 };
    WCHAR exe[2048];
    GetModuleFileNameW(0, exe, 2048);
    tc.root = path_dir(narrow(exe));

    // clang: CLANG env var, then PATH, then the default LLVM install folder.
    char* clang = env_var("CLANG");
    if (clang && !file_exists(clang)) fail_json("clang_not_found", cat2("CLANG env var points to a missing file: ", clang));
    if (!clang) {
        WCHAR found[2048];
        u32 n = SearchPathW(0, wide("clang.exe"), 0, 2048, found, 0);
        if (n > 0 && n < 2048) clang = narrow(found);
    }
    if (!clang) {
        char* program_files = env_var("ProgramFiles");
        char* candidate = cat2(program_files ? program_files : "C:\\Program Files", "\\LLVM\\bin\\clang.exe");
        if (file_exists(candidate)) clang = candidate;
    }
    if (!clang) fail_json("clang_not_found", "install LLVM (see docs/setup.md) or set the CLANG env var");
    tc.clang = clang;

    // Version check against toolchain.txt ("llvm X.Y.Z").
    char version_out[4096];
    const char* version_args[2] = { tc.clang, "--version" };
    if (run_process(version_args, 2, version_out, (i32)sizeof version_out) != 0) fail_json("clang_failed", "clang --version");
    const char* marker = "clang version ";
    char* found_version = 0;
    for (char* p = version_out; *p; p++) {
        const char* m = marker; char* q = p;
        while (*m && *q == *m) { m++; q++; }
        if (!*m) {
            sbuf v = sb_make(64);
            while (*q && *q != ' ' && *q != '\r' && *q != '\n' && v.len < 60) sb_put_char(&v, *q++);
            found_version = v.buf;
            break;
        }
    }
    if (!found_version) fail_json("clang_version_unknown", version_out);
    i64 pin_len = 0;
    char* pin = (char*)read_file(cat2(tc.root, "\\toolchain.txt"), &pin_len);
    if (!pin) fail_json("toolchain_txt_missing", cat2(tc.root, "\\toolchain.txt"));
    char* expected = pin;
    if (pin_len >= 5 && pin[0] == 'l' && pin[1] == 'l' && pin[2] == 'v' && pin[3] == 'm' && pin[4] == ' ') expected = pin + 5;
    for (char* p = expected; *p; p++) if (*p == '\r' || *p == '\n' || *p == ' ') { *p = 0; break; }
    if (!cstr_eq(expected, found_version)) {
        sbuf d = sb_make(1024);
        sb_put(&d, "toolchain.txt pins llvm "); sb_put(&d, expected); sb_put(&d, " but "); sb_put(&d, tc.clang);
        sb_put(&d, " is "); sb_put(&d, found_version);
        fail_json("toolchain_mismatch", d.buf);
    }
    tc.clang_version = found_version;

    // Windows SDK import libraries: BMF_WINSDK env var, else the newest Windows Kits\10\Lib\<ver>.
    char* sdk = env_var("BMF_WINSDK");
    if (!sdk) {
        char* program_files_x86 = env_var("ProgramFiles(x86)");
        char* lib_root = cat2(program_files_x86 ? program_files_x86 : "C:\\Program Files (x86)", "\\Windows Kits\\10\\Lib");
        WIN32_FIND_DATAW fd;
        HANDLE find = FindFirstFileW(wide(cat2(lib_root, "\\*")), &fd);
        u64 best_key = 0;
        if (find != WIN32_INVALID_HANDLE_VALUE) {
            do {
                char* name = narrow(fd.cFileName);
                if (!(fd.dwFileAttributes & WIN32_FILE_ATTRIBUTE_DIRECTORY) || name[0] < '0' || name[0] > '9') continue;
                char* candidate = cat3(lib_root, "\\", cat2(name, "\\um\\x64"));
                u64 key = version_key(name);
                if (key > best_key && file_exists(cat2(candidate, "\\kernel32.lib"))) { best_key = key; sdk = candidate; }
            } while (FindNextFileW(find, &fd));
            FindClose(find);
        }
    }
    if (!sdk || !file_exists(cat2(sdk, "\\kernel32.lib"))) fail_json("windows_sdk_not_found", "install the Windows SDK (see docs/setup.md) or set BMF_WINSDK to its um\\x64 folder");
    tc.sdk_lib = sdk;
    return tc;
}

// ================================================================ flag sets (D-09, as amended)
// One table per (target, config). Changing any flag changes every input hash.
static const char* const FLAGS_COMMON[] = {
    "-std=c11", "-Wall", "-Wextra", "-Werror", "-Wconversion", "-Wshadow", "-Wstrict-prototypes",
    "-Wno-unused-parameter", "-ffp-contract=off", "-fno-fast-math", "-fno-math-errno",
    "-ffreestanding", "-nostdlib", "-fno-builtin-printf",
    "-fvisibility=hidden", "-fno-exceptions", "-fno-asynchronous-unwind-tables",
    "-fno-color-diagnostics", "-fdiagnostics-absolute-paths", 0,
};
static const char* const FLAGS_WIN64[] = { "--target=x86_64-pc-windows-msvc", "-march=x86-64-v2", "-fuse-ld=lld", 0 };
static const char* const FLAGS_WIN64_DEBUG[] = { "-O0", "-g", "-DBMF_DEBUG=1", "-fsanitize=undefined", "-fsanitize-trap=undefined", 0 };
static const char* const FLAGS_WIN64_RELEASE[] = { "-O2", "-DBMF_DEBUG=0", "-flto", "-Wl,/include:_fltused", 0 };
// The baker (task 2-06) and the shader compiler (task 3-01): optimized, with the debug build's
// asserts and UBSan traps kept. Music encoding of a 3-minute stereo track: 4.08 s at -O0, 1.39 s
// here; the same pak bytes.
static const char* const FLAGS_WIN64_BAKE[] = { "-O2", "-g", "-DBMF_DEBUG=1", "-fsanitize=undefined", "-fsanitize-trap=undefined", "-Wl,/include:_fltused", 0 };
static const char* const LINK_WIN64_EXE[] = { "-Wl,/entry:bmf_win32_entry", "-Wl,/subsystem:console", "-Wl,/noimplib", 0 };
static const char* const LINK_WIN64_EXE_EXPORTS[] = { "-Wl,/entry:bmf_win32_entry", "-Wl,/subsystem:console", 0 };   // debug exe: /def + /implib
static const char* const LINK_WIN64_DLL[] = { "-shared", "-Wl,/entry:bmf_dll_entry", "-Wl,/noimplib", 0 };
static const char* const LIBS_WIN64[] = { "-lkernel32", "-lsynchronization", "-luser32", "-lole32", "-lavrt", 0 };
// wasm32 (task 1B-40, spike P0-04): no UBSan (D-09: native targets only). The module imports its
// memory (bmf_web.js creates it), puts the 1 MiB stack first so an overflow traps below address 0
// instead of overwriting data, exports only what web_main.c names (export_name), and may import
// only the JS functions in src/platform/web/imports.txt (checked after the link: wasm_check).
static const char* const FLAGS_WASM[] = { "--target=wasm32", "-msimd128", "-mbulk-memory", "-mnontrapping-fptoint", 0 };
static const char* const FLAGS_WASM_DEBUG[] = { "-O0", "-g", "-DBMF_DEBUG=1", 0 };
static const char* const FLAGS_WASM_RELEASE[] = { "-O2", "-DBMF_DEBUG=0", "-flto", 0 };
enum { WASM_MAX_PAGES = 32768 };   // 2 GiB (docs/decisions.md 2026-11-30)
static const char* const LINK_WASM[] = { "-Wl,--no-entry", "-Wl,--import-memory", "-Wl,--stack-first", "-Wl,-z,stack-size=1048576",
                                         "-Wl,--max-memory=2147483648", 0 };
// linux64 (task 3-21; spike 3-20, docs/spikes/linux-elf.md, docs/decisions.md 2026-12-05 "linux64
// link recipe"): a PIE started by /lib64/ld-linux-x86-64.so.2 at our own _start (the clang driver
// adds -dynamic-linker and --hash-style=gnu for -pie), linked against stub .so files generated
// from src/platform/linux/linux_imports.txt (linux_stubs) so the system C library is DT_NEEDED
// but no libc code is linked in. Clang emits no calls the runtime does not define (no compiler-rt
// exists for this target): -fstack-clash-protection probes inline, -fno-stack-protector avoids
// __stack_chk_fail. The debug exe is compiled with default visibility (hidden symbols cannot be
// exported from an ELF file) and exports bmf_* only; game.so (-fPIC) imports bmf_* only and
// keeps its own hidden mem functions. linux_check verifies every binary after its build.
static const char* const FLAGS_LINUX64[] = { "--target=x86_64-linux-gnu", "-march=x86-64-v2", "-fuse-ld=lld", "-fPIE", "-fno-stack-protector", "-fstack-clash-protection", 0 };
static const char* const FLAGS_LINUX64_DEBUG[] = { "-O0", "-g", "-DBMF_DEBUG=1", "-fsanitize=undefined", "-fsanitize-trap=undefined", 0 };
static const char* const FLAGS_LINUX64_RELEASE[] = { "-O2", "-DBMF_DEBUG=0", "-flto", 0 };
static const char* const LINK_LINUX64_COMMON[] = { "-Wl,-z,now", "-Wl,-z,relro", "-Wl,-z,noexecstack", "-Wl,--gc-sections", "-Wl,--build-id=none", 0 };
static const char* const LINK_LINUX64_EXE[] = { "-pie", "-Wl,-e,_start", 0 };
static const char* const LINK_LINUX64_EXE_EXPORTS[] = { "-fvisibility=default", "-Wl,--export-dynamic-symbol=bmf_*", 0 };   // debug exe
static const char* const LINK_LINUX64_SO[] = { "-fPIC", "-shared", "-Wl,-soname,game.so", 0 };
static const char LINUX64_INTERPRETER[] = "/lib64/ld-linux-x86-64.so.2";
// linux-arm64 (task 3-36, A-18): the linux64 recipe for aarch64 glibc systems, built only for the
// arm64 determinism pre-gate under qemu-aarch64 user mode in WSL (`.arm64_emu`, not the D-18
// gate). The debug and release tables, the link flags and the import list are linux64's; the
// stubs carry aarch64's glibc baseline version GLIBC_2.17 where the list says x86_64's GLIBC_2.2.5
// (linux_import_version). -mno-outline-atomics: clang's aarch64 Linux default calls __aarch64_*
// helpers from compiler-rt, which does not exist for this target (as android-arm64).
static const char* const FLAGS_LINUX_ARM64[] = { "--target=aarch64-linux-gnu", "-fuse-ld=lld", "-fPIE", "-fno-stack-protector", "-fstack-clash-protection", "-mno-outline-atomics", 0 };
static const char LINUX_ARM64_INTERPRETER[] = "/lib/ld-linux-aarch64.so.1";
// android-arm64 (task 3-31; spike 3-30, docs/spikes/android-apk.md; D-02 as amended by A-17: no
// NDK): API 26 (AAudio), linked against stubs generated from src/platform/android/android_imports.txt
// (android_stubs). -mno-outline-atomics: clang's aarch64 Android default calls __aarch64_* helpers
// from compiler-rt, which does not exist for this target. 16 KiB pages: every PT_LOAD aligned for
// Android 15's 16 KiB-page devices (the clang driver adds it for Android too; we pass it so the
// check never depends on a driver default). Both binaries link the game statically: the APK's
// libbmf.so (-z defs: the shared link fails on any symbol the stubs do not define; exports only
// ANativeActivity_onCreate through a version script) and the headless runner `game` for adb shell
// (PIE, PT_INTERP /system/bin/linker64, our own _start, exports nothing). android_check verifies both.
static const char* const FLAGS_ANDROID_ARM64[] = { "--target=aarch64-linux-android26", "-fuse-ld=lld", "-fPIE", "-fno-stack-protector", "-fstack-clash-protection", "-mno-outline-atomics", 0 };
static const char* const FLAGS_ANDROID_ARM64_DEBUG[] = { "-O0", "-g", "-DBMF_DEBUG=1", "-fsanitize=undefined", "-fsanitize-trap=undefined", 0 };
static const char* const FLAGS_ANDROID_ARM64_RELEASE[] = { "-O2", "-DBMF_DEBUG=0", "-flto", 0 };
static const char* const LINK_ANDROID_COMMON[] = { "-Wl,-z,now", "-Wl,-z,relro", "-Wl,-z,noexecstack", "-Wl,--gc-sections", "-Wl,--build-id=sha1", "-Wl,-z,max-page-size=16384", 0 };
static const char* const LINK_ANDROID_EXE[] = { "-pie", "-Wl,-e,_start", 0 };
static const char* const LINK_ANDROID_SO[] = { "-fPIC", "-shared", "-Wl,-soname,libbmf.so", "-Wl,-z,defs", 0 };   // + -Wl,--version-script (android_stubs writes it)
static const char ANDROID_INTERPRETER[] = "/system/bin/linker64";
enum { ANDROID_PAGE = 16384 };   // the largest Android page size: PT_LOAD alignment and the library's APK offset
// macOS and iOS (task 3-40; D-02 as amended by A-17: no Apple SDK on Windows): Mach-O executables
// linked by ld64.lld against .tbd stubs generated from src/platform/apple/apple_imports.txt
// (apple_stubs). The minimum OS (the triple; the driver passes it to ld64.lld as
// -platform_version <os> <min> <min>, no SDK) is macOS 11.0 and iOS 14.0: the first Apple
// silicon macOS, and the versions Metal Shading Language 2.3 (3-05's MSL) needs. x86_64 keeps
// win64's and Linux's -march=x86-64-v2. -fno-stack-protector: the Darwin driver enables it by
// default (libSystem's ___stack_chk_* are not ours to call). No -fstack-clash-protection: the
// Darwin targets ignore it (an unused-argument error under -Werror); upstream clang emits no
// ___chkstk_darwin probes either, so (task 3-42, docs/decisions.md "Apple stack frames") every
// Apple build compiles with -Wframe-larger-than=32768 as an error (APPLE_FRAME_LIMIT in
// apple_core.c, which maps that many bytes plus a page of PROT_NONE below every thread stack it
// starts; the largest frame measured on 2026-12-06 was 25 104 bytes, infinitebounce's ib_init at
// -O0 on arm64; the engine's largest 9 216, bmf_sort_u64_varying_digits) and links with
// -fatal_warnings: release frames are laid out by the LTO link, where the limit is a linker
// warning, so this makes it an error there too. No -g in debug: the
// Darwin driver would run dsymutil after a one-step link, and there is none here. Every
// configuration links the game statically (no hot reload yet). LC_MAIN enters at
// _bmf_apple_main (apple_core.c); -adhoc_codesign signs every slice (arm64 macOS refuses unsigned
// code; codesign on the owner's Mac replaces it, 3-45); -dead_strip drops unreferenced code.
#define APPLE_FRAME_LIMIT_FLAG "-Wframe-larger-than=32768"   // = APPLE_FRAME_LIMIT (src/platform/apple/apple_core.c); host check apple_build compares them
static const char* const FLAGS_MACOS_ARM64[] = { "--target=arm64-apple-macos11", "-fuse-ld=lld", "-fno-stack-protector", APPLE_FRAME_LIMIT_FLAG, 0 };
static const char* const FLAGS_MACOS_X64[] = { "--target=x86_64-apple-macos11", "-march=x86-64-v2", "-fuse-ld=lld", "-fno-stack-protector", APPLE_FRAME_LIMIT_FLAG, 0 };
static const char* const FLAGS_IOS_ARM64[] = { "--target=arm64-apple-ios14", "-fuse-ld=lld", "-fno-stack-protector", APPLE_FRAME_LIMIT_FLAG, 0 };
static const char* const FLAGS_APPLE_DEBUG[] = { "-O0", "-DBMF_DEBUG=1", "-fsanitize=undefined", "-fsanitize-trap=undefined", 0 };
static const char* const FLAGS_APPLE_RELEASE[] = { "-O2", "-DBMF_DEBUG=0", "-flto", 0 };
static const char* const LINK_APPLE_EXE[] = { "-Wl,-e,_bmf_apple_main", "-Wl,-adhoc_codesign", "-Wl,-dead_strip", "-Wl,-fatal_warnings", 0 };

// Flags that are never allowed (D-09): checked against every table at startup.
static const char* const FLAGS_BANNED[] = {
    "-mrelaxed-simd", "-ffast-math", "-ffinite-math-only", "-fno-honor-nans", "-fno-honor-infinities",
    "-fassociative-math", "-freciprocal-math", "-fno-signed-zeros", "-fapprox-func",
    "-funsafe-math-optimizations", "-ffp-contract=fast", "-ffp-contract=on", "-ffp-contract=fast-honor-pragmas", 0,
};


typedef struct { const char** items; i32 count; } arg_list;

static void args_add(arg_list* l, const char* a) { l->items[l->count++] = a; }
static void args_add_all(arg_list* l, const char* const* a) { for (i32 i = 0; a[i]; i++) args_add(l, a[i]); }   // a is 0-terminated

static void check_banned(const arg_list* l) {
    for (i32 i = 0; i < l->count; i++)
        for (i32 j = 0; FLAGS_BANNED[j]; j++)
            if (cstr_eq(l->items[i], FLAGS_BANNED[j])) fail_json("banned_flag", l->items[i]);
}

// ================================================================ building one binary
typedef enum { BIN_RUNTIME_EXE, BIN_GAME_DLL, BIN_TESTS, BIN_TOOL_BAKE, BIN_TOOL_SERVE, BIN_TOOL_SHADER, BIN_ANDROID_ACTIVITY } binary_kind;   // BIN_ANDROID_ACTIVITY: the APK's libbmf.so (3-31)
typedef enum { BUILD_FAILED, BUILD_BUILT, BUILD_UP_TO_DATE } build_status;
typedef enum { TARGET_WIN64 = 0, TARGET_WASM = 1, TARGET_LINUX64 = 2, TARGET_ANDROID_ARM64 = 3, TARGET_LINUX_ARM64 = 4, TARGET_MACOS_ARM64 = 5, TARGET_MACOS_X64 = 6, TARGET_IOS_ARM64 = 7 } binary_target;

typedef struct {
    binary_kind kind;
    const char* name;       // "runtime", "game_dll", "tests", "bake", "serve", "shader" (for JSON and generated file names)
    b32 release;
    const char* game_dir;   // full path, or 0
    const char* gen_dir;    // folder for the generated root
    const char* out_file;   // full path of the .exe/.dll
    b32 agent;              // release with BMF_AGENT=1 (agent tools kept: perf budgets, SPEC §15.5)
    binary_target target;   // TARGET_WIN64; TARGET_WASM (BIN_RUNTIME_EXE only; the game is always linked
                            // in); TARGET_LINUX64 (BIN_RUNTIME_EXE and BIN_GAME_DLL, task 3-21);
                            // TARGET_ANDROID_ARM64 (BIN_RUNTIME_EXE and BIN_ANDROID_ACTIVITY, the game
                            // always linked in; task 3-31); TARGET_LINUX_ARM64 (as TARGET_LINUX64 for
                            // aarch64, task 3-36); TARGET_MACOS_ARM64, TARGET_MACOS_X64 and
                            // TARGET_IOS_ARM64 (BIN_RUNTIME_EXE, the game always linked in; task 3-40)
} binary_desc;

static const char* const SOURCE_EXTS[] = { ".c", ".h", ".inc", 0 };

// ================================================================ exports of the debug runtime exe
static u32 read_u16_le(const u8* p) { return (u32)p[0] | (u32)p[1] << 8; }
static u32 read_u32_le(const u8* p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

// Writes a .def file exporting every external function defined in the COFF object `obj_path`
// (regular or /bigobj format) whose name starts with "bmf_". Returns the export count, or -1 if
// the object cannot be read or is malformed.
static i32 write_exports_def(const char* obj_path, const char* def_path) {
    i64 len = 0;
    const u8* d = read_file(obj_path, &len);
    if (!d || len < 20) return -1;
    b32 big = len >= 56 && read_u16_le(d) == 0 && read_u16_le(d + 2) == 0xFFFF;
    i64 table = big ? read_u32_le(d + 48) : read_u32_le(d + 8);
    i64 symbol_count = big ? read_u32_le(d + 52) : read_u32_le(d + 12);
    i64 record = big ? 20 : 18;
    i64 strings = table + symbol_count * record;
    if (table <= 0 || strings + 4 > len) return -1;
    sbuf def = sb_make(256 * 1024);
    sb_put(&def, "EXPORTS\r\n");
    i32 exports = 0;
    for (i64 i = 0; i < symbol_count; i++) {
        const u8* sym = d + table + i * record;
        i32 section = big ? (i32)read_u32_le(sym + 12) : (i32)(i16)read_u16_le(sym + 12);
        u32 type = read_u16_le(sym + (big ? 16 : 14));
        u32 storage = sym[big ? 18 : 16];
        u32 aux = sym[big ? 19 : 17];
        if (storage == 2 && section > 0 && type == 0x20) {   // IMAGE_SYM_CLASS_EXTERNAL, defined, function
            char name[256];
            i32 n = 0;
            if (read_u32_le(sym) == 0) {   // long name: offset into the string table
                i64 at = strings + read_u32_le(sym + 4);
                while (at + n < len && d[at + n] && n < 255) { name[n] = (char)d[at + n]; n++; }
            } else {
                while (n < 8 && sym[n]) { name[n] = (char)sym[n]; n++; }
            }
            name[n] = 0;
            if (name[0] == 'b' && name[1] == 'm' && name[2] == 'f' && name[3] == '_') {
                sb_put(&def, "  "); sb_put(&def, name); sb_put(&def, "\r\n");
                exports++;
            }
        }
        i += aux;
    }
    if (!write_file(def_path, def.buf, def.len)) return -1;
    return exports;
}

// The generated shader header a binary includes, or 0 (task 3-21, the 3-02 friction entry): only
// the runtime exe and the test runner compile the GPU backends. The debug game DLL holds only the
// game and the engine headers, and tools get an empty shader table (gpu_d3d11.c, BMF_BUILD_TOOL),
// so a shader change rebuilds neither. win64: shaders_d3d11.h (generate_shaders); wasm:
// shaders_web.h (generate_shaders_web); linux64: shaders_vulkan.h, the ids and the SPIR-V of the
// Vulkan backend (task 3-27; generate_shaders_vulkan through linux_shaders).
// android-arm64 (task 3-31): shaders_vulkan.h for both binaries (the Vulkan backend is compiled in,
// gpu.h; it is the null GPU by default there until task 3-33).
// macOS and iOS (task 3-43): shaders_metal.h, the ids and the Metal backend's MSL sources
// (apple_shaders writes it).
static const char* binary_shader_header(const binary_desc* d) {
    if (d->kind != BIN_RUNTIME_EXE && d->kind != BIN_TESTS && d->kind != BIN_ANDROID_ACTIVITY) return 0;
    if (d->target == TARGET_MACOS_ARM64 || d->target == TARGET_MACOS_X64 || d->target == TARGET_IOS_ARM64) return "\\out\\gen\\shaders_metal.h";
    return d->target == TARGET_WASM ? "\\out\\gen\\shaders_web.h"
         : d->target == TARGET_LINUX64 || d->target == TARGET_LINUX_ARM64 || d->target == TARGET_ANDROID_ARM64 ? "\\out\\gen\\shaders_vulkan.h" : "\\out\\gen\\shaders_d3d11.h";
}

// Every Android and Apple binary has the game linked in; elsewhere release exes, wasm and the game DLL.
static b32 binary_is_apple(const binary_desc* d) { return d->target == TARGET_MACOS_ARM64 || d->target == TARGET_MACOS_X64 || d->target == TARGET_IOS_ARM64; }
static b32 binary_includes_game(const binary_desc* d) {
    return d->kind == BIN_GAME_DLL || d->kind == BIN_ANDROID_ACTIVITY ||
           (d->kind == BIN_RUNTIME_EXE && (d->release || d->target == TARGET_WASM || d->target == TARGET_ANDROID_ARM64 || binary_is_apple(d)));
}

// Every input file of a binary (sources, generated headers, import lists), unsorted. A generated
// header that does not exist yet is left out (the step that writes it runs first).
static void binary_inputs(const toolchain* tc, const binary_desc* d, path_list* inputs) {
    b32 includes_game = binary_includes_game(d);
    list_files(inputs, cat2(tc->root, "\\src"), SOURCE_EXTS);
    const char* shader_header = binary_shader_header(d);
    char* generated_shaders = shader_header ? cat2(tc->root, shader_header) : 0;
    if (generated_shaders && file_exists(generated_shaders)) inputs->items[inputs->count++] = generated_shaders;
    char* generated_test_shaders = cat2(tc->root, "\\out\\gen\\test_shaders_d3d11.h");
    if (d->kind == BIN_TESTS && d->target == TARGET_WIN64 && file_exists(generated_test_shaders)) inputs->items[inputs->count++] = generated_test_shaders;
    // The Vulkan headers (task 3-04): tests/test_shader.c's shader.spirv_header reads them on win64;
    // the linux64 test runner's Vulkan tests (task 3-27) include both.
    static const char* const vulkan_headers[2] = { "\\out\\gen\\shaders_vulkan.h", "\\out\\gen\\test_shaders_vulkan.h" };
    for (i32 v = 0; v < 2; v++) {
        char* header = cat2(tc->root, vulkan_headers[v]);
        b32 listed = generated_shaders && cstr_eq(generated_shaders, header);
        if (d->kind == BIN_TESTS && (d->target == TARGET_WIN64 || d->target == TARGET_LINUX64 || d->target == TARGET_ANDROID_ARM64) && !listed && file_exists(header))
            inputs->items[inputs->count++] = header;
    }
    if (includes_game) list_files(inputs, d->game_dir, SOURCE_EXTS);
    char* generated_assets = d->game_dir ? cat3(tc->root, "\\out\\gen\\", cat2(path_name(d->game_dir), "\\assets.h")) : 0;
    if (includes_game && file_exists(generated_assets)) inputs->items[inputs->count++] = generated_assets;   // written by the bake step, which runs first
    if (d->kind == BIN_TOOL_BAKE) list_files(inputs, cat2(tc->root, "\\tools\\bake"), SOURCE_EXTS);
    if (d->kind == BIN_TOOL_SERVE) list_files(inputs, cat2(tc->root, "\\tools\\serve"), SOURCE_EXTS);
    if (d->kind == BIN_TOOL_SHADER) list_files(inputs, cat2(tc->root, "\\tools\\shader"), SOURCE_EXTS);
    if (d->target == TARGET_WASM) inputs->items[inputs->count++] = cat2(tc->root, "\\src\\platform\\web\\imports.txt");
    if (d->target == TARGET_LINUX64 || d->target == TARGET_LINUX_ARM64) inputs->items[inputs->count++] = cat2(tc->root, "\\src\\platform\\linux\\linux_imports.txt");   // the link stubs
    if (d->target == TARGET_ANDROID_ARM64) inputs->items[inputs->count++] = cat2(tc->root, "\\src\\platform\\android\\android_imports.txt");   // the link stubs (3-31)
    if (binary_is_apple(d)) inputs->items[inputs->count++] = cat2(tc->root, "\\src\\platform\\apple\\apple_imports.txt");   // the .tbd stubs (3-40)
    if (d->kind == BIN_TESTS) {
        list_files(inputs, cat2(tc->root, "\\tools\\test"), SOURCE_EXTS);
        list_files(inputs, cat2(tc->root, "\\tools\\bake"), SOURCE_EXTS);   // decoders the runner tests (1B-30)
        list_files(inputs, cat2(tc->root, "\\tools\\serve"), SOURCE_EXTS);  // the dev server's protocol pieces (1B-45)
        list_files(inputs, cat2(tc->root, "\\tools\\shader"), SOURCE_EXTS); // the shader language front end (3-01)
        list_files(inputs, cat2(tc->root, "\\tools\\apk"), SOURCE_EXTS);    // the APK writer and signer (3-30, 3-31)
        list_files(inputs, cat2(tc->root, "\\tests"), SOURCE_EXTS);
    }
}

static i32 linux_stubs(const toolchain* tc, b32 arm64, char** out, i32 cap);   // the linux64 section, below
static i32 android_stubs(const toolchain* tc, b32 library, char** out, i32 cap, char** version_script);   // the android-arm64 section, below
static i32 apple_link_stubs(const toolchain* tc, b32 ios, char** out, i32 cap);   // the macOS and iOS section, below

static build_status build_binary(const toolchain* tc, const binary_desc* d) {
    b32 includes_game = binary_includes_game(d);
    b32 wasm = d->target == TARGET_WASM, android = d->target == TARGET_ANDROID_ARM64, apple = binary_is_apple(d);
    b32 linux_arm64 = d->target == TARGET_LINUX_ARM64, linux64 = d->target == TARGET_LINUX64 || linux_arm64;   // linux64: either Linux target
    char* wasm_imports = cat2(tc->root, "\\src\\platform\\web\\imports.txt");
    b32 tool = d->kind == BIN_TOOL_BAKE || d->kind == BIN_TOOL_SERVE || d->kind == BIN_TOOL_SHADER;
    // 0. Input files: every source the binary is compiled from.
    char* list_items[8192];
    path_list inputs = { list_items, 0, 8192 };
    binary_inputs(tc, d, &inputs);
    sort_paths(&inputs);
    // Build id (replay headers, SPEC §11.4): clang version, config, binary kind and every input
    // file's contents and path relative to the framework or game folder, so it does not depend on
    // where the repository is checked out. The debug exe's id covers the runtime only (a game
    // edit must not rebuild the running exe); the game DLL exports the id of its own build and
    // the runtime combines both.
    u64 source_id = hash_cstr(HASH_SEED, tc->clang_version);
    source_id = hash_cstr(source_id, d->release ? "release" : "debug");
    if (d->agent) source_id = hash_cstr(source_id, "agent");
    if (wasm) source_id = hash_cstr(source_id, "wasm");
    if (linux64) source_id = hash_cstr(source_id, linux_arm64 ? "linux-arm64" : "linux64");
    if (android) source_id = hash_cstr(source_id, "android-arm64");
    if (apple) source_id = hash_cstr(source_id, d->target == TARGET_IOS_ARM64 ? "ios-arm64" : d->target == TARGET_MACOS_X64 ? "macos-x64" : "macos-arm64");
    source_id = hash_bytes(source_id, &d->kind, sizeof d->kind);
    i32 root_len = cstr_len(tc->root);
    i32 game_len = d->game_dir ? cstr_len(d->game_dir) : 0;
    for (i32 i = 0; i < inputs.count; i++) {
        i64 len = 0;
        u8* data = read_file(inputs.items[i], &len);
        if (!data) fail_json("read_failed", inputs.items[i]);
        const char* name = inputs.items[i];
        if (game_len && starts_with(name, d->game_dir)) name += game_len;
        else if (starts_with(name, tc->root)) name += root_len;
        source_id = hash_cstr(source_id, slashes_forward(name));
        source_id = hash_bytes(source_id, &len, sizeof len);
        source_id = hash_bytes(source_id, data, len);
    }

    // 1. Generated unity root (D-08).
    char* src = slashes_forward(cat2(tc->root, "\\src"));
    sbuf root = sb_make(8192);
    sb_put(&root, "// Generated by build.c. Do not edit.\n");
    sb_put(&root, "#define BMF_BUILD_ID 0x"); sb_put_hex64(&root, source_id); sb_put(&root, "ull\n");
    if (d->agent) sb_put(&root, "#define BMF_AGENT 1\n");
    if (d->kind == BIN_RUNTIME_EXE || d->kind == BIN_ANDROID_ACTIVITY) {
        sb_put(&root, "#define BMF_BUILD_RUNTIME_EXE 1\n");
        if (d->kind == BIN_ANDROID_ACTIVITY) sb_put(&root, "#define BMF_ANDROID_ACTIVITY 1\n");   // the APK's libbmf.so (bmf.c: android_main.c)
        sb_put(&root, d->release || wasm || android || apple ? "#define BMF_GAME_LINK_STATIC 1\n" : "#define BMF_GAME_LINK_DLL 1\n");
    }
    if (d->kind == BIN_GAME_DLL) sb_put(&root, "#define BMF_BUILD_GAME_DLL 1\n");
    if (d->kind == BIN_TESTS) sb_put(&root, "#define BMF_BUILD_TESTS 1\n");
    if (tool) sb_put(&root, "#define BMF_BUILD_TOOL 1\n");
    sb_put(&root, "#include \""); sb_put(&root, src); sb_put(&root, "/bmf.c\"\n");
    // Static builds put the game in the engine's translation unit; the game cannot see engine
    // globals in DLL builds, so a game local named like one (`core`, `input`) is no error here
    // either: -Wshadow is off for the game include only (1B-51 friction).
    if (includes_game) {
        sb_put(&root, "#pragma clang diagnostic push\n#pragma clang diagnostic ignored \"-Wshadow\"\n");
        sb_put(&root, "#include \""); sb_put(&root, slashes_forward(d->game_dir)); sb_put(&root, "/game.c\"\n");
        sb_put(&root, "#pragma clang diagnostic pop\n");
    }
    if (d->kind == BIN_TESTS) { sb_put(&root, "#include \""); sb_put(&root, slashes_forward(tc->root)); sb_put(&root, "/tools/test/test_main.c\"\n"); }
    if (d->kind == BIN_TOOL_BAKE) { sb_put(&root, "#include \""); sb_put(&root, slashes_forward(tc->root)); sb_put(&root, "/tools/bake/bake_main.c\"\n"); }
    if (d->kind == BIN_TOOL_SERVE) { sb_put(&root, "#include \""); sb_put(&root, slashes_forward(tc->root)); sb_put(&root, "/tools/serve/serve_main.c\"\n"); }
    if (d->kind == BIN_TOOL_SHADER) { sb_put(&root, "#include \""); sb_put(&root, slashes_forward(tc->root)); sb_put(&root, "/tools/shader/shader_main.c\"\n"); }
    if (d->kind == BIN_GAME_DLL) sb_put(&root, "BMF_EXPORT u64 bmf_game_build_id(void);\nBMF_EXPORT u64 bmf_game_build_id(void) { return BMF_BUILD_ID; }\n");
    char* root_path = cat3(d->gen_dir, "\\", cat2(d->name, ".c"));

    // 2. Command line.
    const char* items[256];
    arg_list args = { items, 0 };
    args_add(&args, tc->clang);
    args_add_all(&args, FLAGS_COMMON);
    if (wasm) {
        args_add_all(&args, FLAGS_WASM);
        args_add_all(&args, d->release ? FLAGS_WASM_RELEASE : FLAGS_WASM_DEBUG);
    } else if (linux64) {
        args_add_all(&args, linux_arm64 ? FLAGS_LINUX_ARM64 : FLAGS_LINUX64);   // the config tables are the same for both (task 3-36)
        args_add_all(&args, d->release ? FLAGS_LINUX64_RELEASE : FLAGS_LINUX64_DEBUG);
    } else if (android) {
        args_add_all(&args, FLAGS_ANDROID_ARM64);
        args_add_all(&args, d->release ? FLAGS_ANDROID_ARM64_RELEASE : FLAGS_ANDROID_ARM64_DEBUG);
    } else if (apple) {
        args_add_all(&args, d->target == TARGET_IOS_ARM64 ? FLAGS_IOS_ARM64 : d->target == TARGET_MACOS_X64 ? FLAGS_MACOS_X64 : FLAGS_MACOS_ARM64);
        args_add_all(&args, d->release ? FLAGS_APPLE_RELEASE : FLAGS_APPLE_DEBUG);
    } else {
        args_add_all(&args, FLAGS_WIN64);
        args_add_all(&args, d->release ? FLAGS_WIN64_RELEASE : d->kind == BIN_TOOL_BAKE || d->kind == BIN_TOOL_SHADER ? FLAGS_WIN64_BAKE : FLAGS_WIN64_DEBUG);
    }
    args_add(&args, cat2("-I", slashes_forward(tc->root)));
    args_add(&args, cat2("-I", slashes_forward(cat2(tc->root, "\\src"))));   // forward slashes: clean __FILE__ paths
    if (includes_game) args_add(&args, cat2("-I", slashes_forward(cat3(tc->root, "\\out\\gen\\", path_name(d->game_dir)))));   // assets.h
    args_add(&args, root_path);
    args_add(&args, "-o");
    args_add(&args, apple ? slashes_forward(d->out_file) : d->out_file);   // Apple: ld64.lld names the code signature after the text past the last '/' (the identifier "game", not a build path)
    b32 exports = d->kind == BIN_RUNTIME_EXE && !d->release && d->target == TARGET_WIN64;
    char* implib_path = cat2(path_dir(d->out_file), "\\game.lib");
    if (wasm) {
        args_add_all(&args, LINK_WASM);
        args_add(&args, cat2("-Wl,--allow-undefined-file=", slashes_forward(wasm_imports)));
    } else if (linux64) {
        args_add_all(&args, LINK_LINUX64_COMMON);
        if (d->kind == BIN_GAME_DLL) args_add_all(&args, LINK_LINUX64_SO);   // undefined bmf_* stay for dlopen time; linux_check matches them with the exe's exports
        else {
            args_add_all(&args, LINK_LINUX64_EXE);
            if (!d->release && d->kind == BIN_RUNTIME_EXE) args_add_all(&args, LINK_LINUX64_EXE_EXPORTS);   // the test runner exports nothing
            char* stubs[16];
            i32 stub_count = linux_stubs(tc, linux_arm64, stubs, 16);   // in DT_NEEDED order; up to date (made when the import list changed)
            if (stub_count < 0) return BUILD_FAILED;
            for (i32 i = 0; i < stub_count; i++) args_add(&args, stubs[i]);
        }
    } else if (android) {
        args_add_all(&args, LINK_ANDROID_COMMON);
        b32 library = d->kind == BIN_ANDROID_ACTIVITY;
        char* stubs[16];
        char* version_script = 0;
        i32 stub_count = android_stubs(tc, library, stubs, 16, &version_script);   // in DT_NEEDED order: the library's sonames, or the runner's
        if (stub_count < 0) return BUILD_FAILED;
        if (library) { args_add_all(&args, LINK_ANDROID_SO); args_add(&args, cat2("-Wl,--version-script,", slashes_forward(version_script))); }
        else args_add_all(&args, LINK_ANDROID_EXE);
        for (i32 i = 0; i < stub_count; i++) args_add(&args, stubs[i]);
    } else if (apple) {
        args_add_all(&args, LINK_APPLE_EXE);
        char* stubs[16];
        i32 stub_count = apple_link_stubs(tc, d->target == TARGET_IOS_ARM64, stubs, 16);   // the .tbd files in LC_LOAD_DYLIB order (libSystem first)
        if (stub_count < 0) return BUILD_FAILED;
        for (i32 i = 0; i < stub_count; i++) args_add(&args, stubs[i]);
    } else {
        if (!d->release) args_add(&args, cat3("-Wl,/pdb:", d->out_file, ".pdb"));   // game.exe.pdb / game.dll.pdb: no collision
        if (d->kind == BIN_GAME_DLL) { args_add_all(&args, LINK_WIN64_DLL); args_add(&args, implib_path); }
        else if (exports) args_add_all(&args, LINK_WIN64_EXE_EXPORTS);
        else args_add_all(&args, LINK_WIN64_EXE);
        args_add(&args, cat2("-L", tc->sdk_lib));
        args_add_all(&args, LIBS_WIN64);
        if (d->kind == BIN_TOOL_SERVE) args_add(&args, "-lws2_32");   // Winsock: the dev server only (D-02)
    }
    check_banned(&args);

    // 3. Input hash: clang version, command line (minus the clang path), generated root, inputs.
    u64 h = hash_cstr(HASH_SEED, tc->clang_version);
    for (i32 i = 1; i < args.count; i++) h = hash_cstr(h, args.items[i]);
    h = hash_cstr(h, root.buf);
    for (i32 i = 0; i < inputs.count; i++) {
        i64 len = 0;
        u8* data = read_file(inputs.items[i], &len);
        if (!data) fail_json("read_failed", inputs.items[i]);
        h = hash_cstr(h, inputs.items[i]);
        h = hash_bytes(h, &len, sizeof len);
        h = hash_bytes(h, data, len);
    }
    sbuf stamp = sb_make(32);
    sb_put_hex64(&stamp, h);
    char* stamp_path = cat2(d->out_file, ".stamp");
    i64 old_len = 0;
    char* old_stamp = (char*)read_file(stamp_path, &old_len);
    if (old_stamp && cstr_eq(old_stamp, stamp.buf) && file_exists(d->out_file) && (!exports || file_exists(implib_path))) return BUILD_UP_TO_DATE;

    // 4. Compile and link.
    make_dirs(d->gen_dir);
    make_dirs(path_dir(d->out_file));
    if (!write_file(root_path, root.buf, root.len)) fail_json("write_failed", root_path);
    DeleteFileW(wide(stamp_path));
    if (exports) {
        // Compile (the one-step flags without the link inputs, plus -c), list the exports, link.
        char* obj_path = cat3(d->gen_dir, "\\", cat2(d->name, ".obj"));
        char* def_path = cat3(d->gen_dir, "\\", cat2(d->name, ".def"));
        const char* compile_items[256];
        arg_list compile = { compile_items, 0 };
        args_add(&compile, tc->clang);
        args_add_all(&compile, FLAGS_COMMON);
        args_add_all(&compile, FLAGS_WIN64);
        args_add_all(&compile, FLAGS_WIN64_DEBUG);
        args_add(&compile, "-Wno-unused-command-line-argument");   // -fuse-ld with -c
        args_add(&compile, cat2("-I", slashes_forward(tc->root)));
        args_add(&compile, cat2("-I", slashes_forward(cat2(tc->root, "\\src"))));
        args_add(&compile, "-c");
        args_add(&compile, root_path);
        args_add(&compile, "-o");
        args_add(&compile, obj_path);
        check_banned(&compile);
        if (run_process(compile.items, compile.count, 0, 0) != 0) return BUILD_FAILED;
        if (write_exports_def(obj_path, def_path) <= 0) fail_json("exports_failed", obj_path);
        const char* link_items[64];
        arg_list link = { link_items, 0 };
        args_add(&link, tc->clang);
        args_add_all(&link, FLAGS_WIN64);
        args_add_all(&link, FLAGS_WIN64_DEBUG);
        args_add(&link, "-nostdlib");
        args_add(&link, "-Wno-unused-command-line-argument");   // -D and -O at link time
        args_add(&link, obj_path);
        args_add(&link, "-o");
        args_add(&link, d->out_file);
        args_add(&link, cat3("-Wl,/pdb:", d->out_file, ".pdb"));
        args_add_all(&link, LINK_WIN64_EXE_EXPORTS);
        args_add(&link, cat2("-Wl,/def:", def_path));
        args_add(&link, cat2("-Wl,/implib:", implib_path));
        args_add(&link, cat2("-L", tc->sdk_lib));
        args_add_all(&link, LIBS_WIN64);
        check_banned(&link);
        if (run_process(link.items, link.count, 0, 0) != 0) return BUILD_FAILED;
    } else {
        i32 code = run_process(args.items, args.count, 0, 0);
        if (code != 0) return BUILD_FAILED;
    }
    if (!write_file(stamp_path, stamp.buf, stamp.len)) fail_json("write_failed", stamp_path);
    return BUILD_BUILT;
}

static const char* status_name(build_status s) {
    return s == BUILD_BUILT ? "built" : s == BUILD_UP_TO_DATE ? "up_to_date" : "failed";
}

// ================================================================ host check: vtable slots (1A-14, amendment A-01)
// tests/test_vtable_slots.c compares the COM vtables, struct sizes and GUIDs of win32_api.h with
// the Windows SDK headers. Its SDK half needs the MSVC C headers (vcruntime.h, excpt.h, ...) of a
// Visual Studio install: the newest VC\Tools\MSVC\<ver>, or the BMF_MSVC env var. Headers only:
// nothing links the CRT. Without them the check is skipped (and says so); the runtime and the
// unit tests never need Visual Studio.

// Appends the names of the subfolders of `dir` to `out` (at most `cap`); returns the count.
static i32 list_subdirs(const char* dir, char** out, i32 cap) {
    WIN32_FIND_DATAW fd;
    HANDLE find = FindFirstFileW(wide(cat2(dir, "\\*")), &fd);
    if (find == WIN32_INVALID_HANDLE_VALUE) return 0;
    i32 count = 0;
    do {
        char* name = narrow(fd.cFileName);
        if (!(fd.dwFileAttributes & WIN32_FILE_ATTRIBUTE_DIRECTORY) || name[0] == '.') continue;
        if (count < cap) out[count++] = name;
    } while (FindNextFileW(find, &fd));
    FindClose(find);
    return count;
}

// <ProgramFiles or ProgramFiles(x86)>\Microsoft Visual Studio\<year>\<edition>\VC\Tools\MSVC\<ver>,
// the newest <ver> that has include\vcruntime.h. 0 when there is none.
static char* find_msvc_tools(void) {
    char* msvc = env_var("BMF_MSVC");
    if (msvc) return file_exists(cat2(msvc, "\\include\\vcruntime.h")) ? msvc : 0;
    const char* program_files_vars[2] = { "ProgramFiles", "ProgramFiles(x86)" };
    char* best = 0;
    u64 best_key = 0;
    for (i32 r = 0; r < 2; r++) {
        char* program_files = env_var(program_files_vars[r]);
        if (!program_files) continue;
        char* vs_root = cat2(program_files, "\\Microsoft Visual Studio");
        char* years[16];
        i32 year_count = list_subdirs(vs_root, years, 16);
        for (i32 y = 0; y < year_count; y++) {
            char* editions[16];
            char* year_dir = cat3(vs_root, "\\", years[y]);
            i32 edition_count = list_subdirs(year_dir, editions, 16);
            for (i32 e = 0; e < edition_count; e++) {
                char* tools_dir = cat3(year_dir, "\\", cat2(editions[e], "\\VC\\Tools\\MSVC"));
                char* versions[16];
                i32 version_count = list_subdirs(tools_dir, versions, 16);
                for (i32 v = 0; v < version_count; v++) {
                    char* candidate = cat3(tools_dir, "\\", versions[v]);
                    u64 key = version_key(versions[v]);
                    if (key > best_key && file_exists(cat2(candidate, "\\include\\vcruntime.h"))) { best_key = key; best = candidate; }
                }
            }
        }
    }
    return best;
}

static void host_check_line(const char* check, const char* status_json) {
    sbuf b = sb_make(2 * cstr_len(check) + cstr_len(status_json) + 256);
    sb_put(&b, "{\"host_check\":"); sb_put_json(&b, check); sb_put(&b, ","); sb_put(&b, status_json); sb_put(&b, "}");
    out_line(b.buf);
}

// ================================================================ host check: public API (1A-24, 1A-43)
// src/bmf.h is the whole public API (SPEC §16). Four checks:
// 1. Contract comments (also run by `build api`): every function declared or defined at file scope in bmf.h has a comment
//    line directly above it or above its group (declarations and comments with no blank line in
//    between). A function name is the first `bmf_<identifier>(` on a line that starts at column 0
//    at brace depth 0 (not a comment, preprocessor, typedef or BMF_STATIC_ASSERT line).
// 2. Self-contained: bmf.h is copied alone to out/gen/api/ and every games/<name>/game.c is
//    compiled (-fsyntax-only, debug flags) with only that folder on the include path, so each game
//    compiles including only bmf.h and no internal header is reachable.
// 3. API.md is current: equal to what `build api` generates from bmf.h now (line ends ignored).
// 4. The v1 struct rule (task 2-60): no game or bench scene initializes a `bmf_*_desc` struct
//    positionally (api_check_desc_initializers).

static b32 is_ident_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }

// Returns the number of public functions found (not the engine-side ones); writes one failure line per function without a
// contract comment (`line_prefix` starts the JSON object, e.g. {"host_check":"api",) and counts it
// in *failures.
static i32 api_check_contracts(const char* line_prefix, const char* path, const char* text, i64 len, i32* failures) {
    enum { MAX_LINES = 16384 };
    static i32 line_start[MAX_LINES];
    static i32 line_depth[MAX_LINES];   // brace depth at the start of the line
    static b32 line_comment[MAX_LINES]; // the line is a // comment (after indentation)
    static b32 line_blank[MAX_LINES];
    i32 line_count = 0;
    i32 depth = 0;
    for (i64 i = 0; i < len && line_count < MAX_LINES;) {
        i64 end = i;
        while (end < len && text[end] != '\n') end++;
        i64 first = i;
        while (first < end && (text[first] == ' ' || text[first] == '\t' || text[first] == '\r')) first++;
        line_start[line_count] = (i32)i;
        line_depth[line_count] = depth;
        line_blank[line_count] = first == end;
        line_comment[line_count] = first + 1 < end && text[first] == '/' && text[first + 1] == '/';
        // Braces in code, not in comments or literals.
        b32 in_string = 0, in_char = 0;
        for (i64 k = i; k < end; k++) {
            char c = text[k];
            if (in_string) { if (c == '\\') k++; else if (c == '"') in_string = 0; continue; }
            if (in_char) { if (c == '\\') k++; else if (c == '\'') in_char = 0; continue; }
            if (c == '/' && k + 1 < end && text[k + 1] == '/') break;
            if (c == '"') in_string = 1;
            else if (c == '\'') in_char = 1;
            else if (c == '{') depth++;
            else if (c == '}') depth--;
        }
        line_count++;
        i = end + 1;
    }
    i32 functions = 0;
    for (i32 l = 0; l < line_count; l++) {
        const char* line = text + line_start[l];
        if (line_depth[l] != 0 || line_blank[l] || line_comment[l]) continue;
        if (line[0] == ' ' || line[0] == '\t' || line[0] == '#' || line[0] == '}') continue;
        if (starts_with(line, "typedef") || starts_with(line, "BMF_STATIC_ASSERT")) continue;
        // The first bmf_ identifier directly followed by '(' before the end of the line or a comment.
        char name[128];
        name[0] = 0;
        for (const char* c = line; *c && *c != '\n' && !(c[0] == '/' && c[1] == '/'); c++) {
            if (!starts_with(c, "bmf_") || (c > line && is_ident_char(c[-1]))) continue;
            const char* e = c;
            while (is_ident_char(*e)) e++;
            if (*e != '(') { c = e - 1; continue; }
            i32 n = (i32)(e - c) < 127 ? (i32)(e - c) : 127;
            for (i32 k = 0; k < n; k++) name[k] = c[k];
            name[n] = 0;
            break;
        }
        if (!name[0]) continue;
        b32 documented = 0;
        i32 top = l;   // the first line of the declaration group
        for (i32 up = l - 1; up >= 0 && !line_blank[up]; up--) {
            if (starts_with(text + line_start[up], "// -----") || starts_with(text + line_start[up], "// =====")) break;   // a heading
            if (line_comment[up] && line_depth[up] == 0) documented = 1;
            top = up;
        }
        // An engine-side group ("// Engine side ...", left out of API.md) is not counted as API.
        if (!(documented && starts_with(text + line_start[top], "// Engine side"))) functions++;
        if (!documented) {
            sbuf b = sb_make(512);
            sb_put(&b, line_prefix);
            sb_put(&b, "\"ok\":0,\"error\":\"no_contract_comment\",\"file\":"); sb_put_json(&b, slashes_forward(path));
            sb_put(&b, ",\"line\":"); sb_put_i64(&b, l + 1);
            sb_put(&b, ",\"function\":"); sb_put_json(&b, name);
            sb_put(&b, "}");
            out_line(b.buf);
            (*failures)++;
        }
    }
    return functions;
}

// The v1 struct rule (task 2-60, SPEC §16): a public `bmf_*_desc` struct may gain fields at its
// end, so a game fills one with designated initializers (`{ .kind = ... }`, `{ 0 }`) or a
// `_default()` constructor, never positionally (games compile with -Wmissing-field-initializers:
// an appended field would break a positional initializer). Finds in `text` (a game source, comments
// and literals skipped) `bmf_<x>_desc name = {`, `bmf_<x>_desc name[N] = { {`, `(bmf_<x>_desc){`
// and `.memory = {` (bmf_game_desc.memory) and checks that each brace starts with `.`, `}` or `0 }`.
// Writes one failure line per positional initializer and counts it in *failures.
static i32 api_brace_designated(const char* t, i64 len, i64 brace) {   // 1 when t[brace] == '{' opens a designated or empty list
    i64 k = brace + 1;
    while (k < len && (t[k] == ' ' || t[k] == '\t' || t[k] == '\r' || t[k] == '\n')) k++;
    if (k < len && (t[k] == '.' || t[k] == '}')) return 1;
    if (k < len && t[k] == '0') {
        k++;
        while (k < len && (t[k] == ' ' || t[k] == '\t' || t[k] == '\r' || t[k] == '\n')) k++;
        return k < len && t[k] == '}';
    }
    return 0;
}

static void api_check_desc_initializers(const char* line_prefix, const char* path, const char* source, i64 len, i32* failures) {
    // A copy with // and /* */ comments, string and char literals blanked (newlines kept for line numbers).
    char* t = (char*)push(len + 1);
    for (i64 i = 0; i < len;) {
        char c = source[i];
        if (c == '/' && i + 1 < len && source[i + 1] == '/') { while (i < len && source[i] != '\n') t[i++] = ' '; continue; }
        if (c == '/' && i + 1 < len && source[i + 1] == '*') {
            t[i] = t[i + 1] = ' ';
            i += 2;
            while (i < len && !(source[i] == '*' && i + 1 < len && source[i + 1] == '/')) { t[i] = source[i] == '\n' ? '\n' : ' '; i++; }
            if (i < len) { t[i] = t[i + 1] = ' '; i += 2; }
            continue;
        }
        if (c == '"' || c == '\'') {
            t[i++] = ' ';
            while (i < len && source[i] != c && source[i] != '\n') { if (source[i] == '\\' && i + 1 < len) t[i++] = ' '; t[i++] = ' '; }
            if (i < len) t[i++] = ' ';
            continue;
        }
        t[i] = c;
        i++;
    }
    t[len] = 0;
    for (i64 i = 0; i < len; i++) {
        i64 brace = -1;   // the initializer's opening brace
        b32 array = 0;
        char type[96];
        type[0] = 0;
        if (t[i] == '.' && starts_with(t + i, ".memory") && !is_ident_char(t[i + 7])) {
            i64 k = i + 7;
            while (k < len && (t[k] == ' ' || t[k] == '\t' || t[k] == '\r' || t[k] == '\n')) k++;
            if (k < len && t[k] == '=') {
                k++;
                while (k < len && (t[k] == ' ' || t[k] == '\t' || t[k] == '\r' || t[k] == '\n')) k++;
                if (k < len && t[k] == '{') { brace = k; bmf_memcpy(type, "bmf_game_desc.memory", 21); }
            }
        } else if (t[i] == 'b' && starts_with(t + i, "bmf_") && (i == 0 || !is_ident_char(t[i - 1]))) {
            i64 e = i;
            while (e < len && is_ident_char(t[e])) e++;
            i64 n = e - i;
            if (n < 10 || n > 90 || !starts_with(t + e - 5, "_desc")) { i = e - 1; continue; }
            bmf_memcpy(type, t + i, n);
            type[n] = 0;
            i64 k = e;
            while (k < len && (t[k] == ' ' || t[k] == '\t')) k++;
            if (k < len && t[k] == ')') {   // (bmf_x_desc){ ... }: a compound literal
                k++;
                while (k < len && (t[k] == ' ' || t[k] == '\t')) k++;
                if (i > 0 && t[i - 1] == '(' && k < len && t[k] == '{') brace = k;
            } else if (k < len && is_ident_char(t[k])) {   // bmf_x_desc name ... = {
                while (k < len && is_ident_char(t[k])) k++;
                while (k < len && (t[k] == ' ' || t[k] == '\t')) k++;
                if (k < len && t[k] == '[') { array = 1; while (k < len && t[k] != ']') k++; if (k < len) k++; }
                while (k < len && (t[k] == ' ' || t[k] == '\t')) k++;
                if (k < len && t[k] == '=') {
                    k++;
                    while (k < len && (t[k] == ' ' || t[k] == '\t' || t[k] == '\r' || t[k] == '\n')) k++;
                    if (k < len && t[k] == '{') brace = k;
                }
            }
            i = e - 1;
        }
        if (brace < 0) continue;
        // The braces to check: the initializer's, or for an array each element's.
        i64 bad = -1;
        if (!array) {
            if (!api_brace_designated(t, len, brace)) bad = brace;
        } else {
            i32 depth = 0;
            for (i64 k = brace; k < len; k++) {
                if (t[k] == '{') { depth++; if (depth == 2 && bad < 0 && !api_brace_designated(t, len, k)) bad = k; }
                else if (t[k] == '}') { depth--; if (depth == 0) break; }
            }
        }
        if (bad < 0) continue;
        i32 line = 1;
        for (i64 k = 0; k < bad; k++) line += t[k] == '\n';
        sbuf b = sb_make(512);
        sb_put(&b, line_prefix);
        sb_put(&b, "\"ok\":0,\"error\":\"positional_desc_initializer\",\"file\":"); sb_put_json(&b, slashes_forward(path));
        sb_put(&b, ",\"line\":"); sb_put_i64(&b, line);
        sb_put(&b, ",\"type\":"); sb_put_json(&b, type);
        sb_put(&b, ",\"detail\":\"*_desc structs may gain fields: use designated initializers ({ .field = x }) or the _default() constructor\"}");
        out_line(b.buf);
        (*failures)++;
    }
}

// ================================================================ build api (1A-43)
// API.md, the API reference agents read instead of the sources (SPEC §17), is generated from
// src/bmf.h (the sections of optional modules into their own files, see api_modules) by a line parser that relies on the header's layout (SPEC §16 and bmf.h's top comment):
//   - the comment block before `#ifndef BMF_H` becomes the introduction;
//   - a section is a `// ====` banner, a `// Title` line and another banner: `## Title`;
//   - a subsection is a `// ------ name` line: `### name`;
//   - a comment block right after a heading that ends at a blank line, a heading or the end is
//     prose (the "// " stripped); everything else (contract comments, function declarations,
//     types, constants, macros) is kept in ```c blocks, with these exceptions: a static inline
//     function keeps only its signature (`... ;`, the body is dropped); preprocessor conditional
//     blocks (#if/#ifdef/#ifndef ... #endif) and BMF_STATIC_ASSERT lines are left out (the
//     comments in bmf.h say what they define); a declaration group whose comment starts with
//     "// Engine side" (functions behind static inline wrappers, games call the wrappers) is left
//     out up to the next blank line; the include guard, the #include and the final #endif are
//     left out; runs of spaces inside a line (column alignment) become one space; parenthesized
//     references to the spec, decisions and tasks ("(SPEC §5.4, D-37 rule 3)", "(1A-04b)") are
//     dropped (API.md readers do not have SPEC.md).
// The top line gives the API version, the function count and a token estimate: bytes / 2.07,
// rounded up. The ratio is calibrated on this file: 66 461 bytes in 1 402 lines read as 32 133
// tokens by a Claude file reader (line numbers included), 2026-11-22; C declarations and comments
// tokenize far denser than prose. SPEC §17 targets under 40 000 tokens; above that `build api`
// and the `api` host check fail.
enum { API_TOKEN_TARGET = 40000 };

// Module files: the sections of an optional module (one a game may not use) go to their own file,
// so an agent reads them only when the game needs them (docs/decisions.md, 2026-11-24). API.md's
// contents list names the file. Each module file targets under API_MODULE_TOKEN_TARGET tokens.
typedef struct api_module { const char* section; const char* file; } api_module;
static const api_module api_modules[] = {
    { "Physics 2D", "API-physics.md" },
    { "Generated textures", "API-texgen.md" },   // 1B-52: API.md near its target; textures made in code are optional
    { "Procedural sounds", "API-audio.md" },     // 2-12: API.md near its target; sounds made in code are optional
    { "SIMD", "API-simd.md" },                   // 2-60: no game uses the 4-lane vectors; optional like physics
    { "Mouse capture, focus and rebinding", "API-input.md" },   // B-21a: API.md at its target; mouse-look and rebinding are optional
    { "UI helpers", "API-ui.md" },               // B-21b: menu screens (canvas, widgets, focus, navigation, scrolling) are optional
};
enum { API_MODULE_COUNT = (i32)(sizeof api_modules / sizeof api_modules[0]), API_MODULE_TOKEN_TARGET = 20000 };

static void sb_put_n(sbuf* b, const char* s, i32 n) {
    if (b->len + n + 1 > b->cap) bmf_panic("build: string buffer overflow");
    bmf_memcpy(b->buf + b->len, s, n);
    b->len += n;
    b->buf[b->len] = 0;
}

// Brace depth change of one line of C (braces in // comments, strings and chars do not count).
static i32 api_brace_delta(const char* s, i32 n) {
    i32 delta = 0;
    b32 in_string = 0, in_char = 0;
    for (i32 k = 0; k < n; k++) {
        char c = s[k];
        if (in_string) { if (c == '\\') k++; else if (c == '"') in_string = 0; continue; }
        if (in_char) { if (c == '\\') k++; else if (c == '\'') in_char = 0; continue; }
        if (c == '/' && k + 1 < n && s[k + 1] == '/') break;
        if (c == '"') in_string = 1;
        else if (c == '\'') in_char = 1;
        else if (c == '{') delta++;
        else if (c == '}') delta--;
    }
    return delta;
}

static b32 api_is_comment(const char* s, i32 n) { return n >= 2 && s[0] == '/' && s[1] == '/'; }
static b32 api_is_banner(const char* s, i32 n) { return n >= 8 && starts_with(s, "// ====="); }
static b32 api_is_subheading(const char* s, i32 n) { return n >= 8 && starts_with(s, "// -----"); }

// Length of a parenthesized pure reference list starting at s[0] == '(' (" (SPEC §5.4, D-37
// rule 3)", "(1A-04b)", "(R7)", "(SPEC §11.3, §11.5)", "(task 2-05)"): the whole "(...)" when it
// holds only reference words, numbers and separators and at least one reference word, else 0.
static i32 api_reference_length(const char* s, i32 n) {
    static const char* const words[] = { "SPEC \xC2\xA7", "\xC2\xA7", "D-", "task ", "1A-", "1B-", "2-", "A-", "rules ", "rule ", "point ", "and ", "R", 0 };
    i32 k = 1;
    b32 any_word = 0;
    while (k < n && s[k] != ')') {
        b32 matched = 0;
        for (i32 w = 0; words[w] && !matched; w++) {
            if (!starts_with(s + k, words[w])) continue;
            if (words[w][0] == 'R' && !(k + 1 < n && s[k + 1] >= '0' && s[k + 1] <= '9')) continue;
            k += cstr_len(words[w]);
            matched = any_word = 1;
        }
        if (matched) continue;
        char c = s[k];
        if ((c >= '0' && c <= '9') || c == '.' || c == ',' || c == ';' || c == ' ') { k++; continue; }
        if (c >= 'a' && c <= 'c' && k > 1 && s[k - 1] >= '0' && s[k - 1] <= '9') { k++; continue; }   // 1A-04b
        return 0;
    }
    return k < n && any_word ? k + 1 : 0;
}

// Appends s[0..n) to out without parenthesized reference lists (and the space before them).
static void api_put_without_references(sbuf* out, const char* s, i32 n) {
    for (i32 k = 0; k < n; k++) {
        if (s[k] == ' ' && k + 1 < n && s[k + 1] == '(') {
            i32 skip = api_reference_length(s + k + 1, n - k - 1);
            if (skip) { k += skip; continue; }
        }
        if (s[k] == '(' && k == 0) {
            i32 skip = api_reference_length(s, n);
            if (skip) { k += skip - 1; continue; }
        }
        sb_put_char(out, s[k]);
    }
}

// Writes the text after "//" (and one space) of a comment line as a prose line.
static void api_put_prose(sbuf* out, const char* s, i32 n) {
    i32 at = 2;
    if (at < n && s[at] == ' ') at++;
    api_put_without_references(out, s + at, n - at);
    sb_put_char(out, '\n');
}

// Generates API.md from the text of bmf.h into *out and the module files into module_out[] (their
// estimates into module_tokens[]). `functions` is the count from api_check_contracts. Returns
// API.md's token estimate.
static i32 api_generate(const char* text, i64 len, i32 functions, sbuf* out, sbuf* module_out, i32* module_tokens) {
    enum { MAX_LINES = 16384 };
    static i32 starts[MAX_LINES], lengths[MAX_LINES];
    i32 line_count = 0;
    for (i64 i = 0; i < len && line_count < MAX_LINES;) {
        i64 end = i;
        while (end < len && text[end] != '\n') end++;
        i64 trimmed = end;
        while (trimmed > i && (text[trimmed - 1] == '\r' || text[trimmed - 1] == ' ' || text[trimmed - 1] == '\t')) trimmed--;
        starts[line_count] = (i32)i;
        lengths[line_count] = (i32)(trimmed - i);
        line_count++;
        i = end + 1;
    }
    sbuf intro = sb_make(16384);
    sbuf core_body = sb_make((i32)len + 65536);
    sbuf module_body[API_MODULE_COUNT];
    for (i32 m = 0; m < API_MODULE_COUNT; m++) module_body[m] = sb_make((i32)len + 65536);
    sbuf* body = &core_body;
    sbuf contents = sb_make(8192);
    char version[32] = "?";
    i32 l = 0;
    // The introduction: the file comment before the include guard.
    for (; l < line_count; l++) {
        const char* s = text + starts[l];
        i32 n = lengths[l];
        if (starts_with(s, "#ifndef BMF_H")) { l++; break; }
        if (api_is_comment(s, n)) api_put_prose(&intro, s, n);
        else if (n == 0) sb_put_char(&intro, '\n');
    }
    b32 in_code = 0, pending_blank = 0, after_heading = 0, skipping_body = 0, inline_pending = 0;
    i32 depth = 0, conditional_depth = 0;
    for (; l < line_count; l++) {
        const char* s = text + starts[l];
        i32 n = lengths[l];
        if (skipping_body) {
            depth += api_brace_delta(s, n);
            if (depth <= 0) { depth = 0; skipping_body = 0; }
            continue;
        }
        if (depth == 0 && (starts_with(s, "#define BMF_H") || starts_with(s, "#include") || starts_with(s, "#endif // BMF_H"))) continue;
        // Preprocessor conditional blocks and static asserts are left out (see above).
        if (depth == 0 && (starts_with(s, "#if") || conditional_depth > 0)) {
            if (starts_with(s, "#if")) conditional_depth++;
            else if (starts_with(s, "#endif")) conditional_depth--;
            continue;
        }
        if (depth == 0 && starts_with(s, "BMF_STATIC_ASSERT(")) continue;
        if (depth == 0 && starts_with(s, "// Engine side")) {
            while (l + 1 < line_count && lengths[l + 1] != 0) l++;   // the group, up to the blank line
            continue;
        }
        if (depth == 0 && starts_with(s, "#define BMF_API_VERSION ")) {
            i32 k = 0;
            for (const char* v = s + 24; *v >= '0' && *v <= '9' && k < 30; v++) version[k++] = *v;
            if (k) version[k] = 0;
        }
        // Headings.
        b32 section = depth == 0 && api_is_banner(s, n) && l + 2 < line_count && api_is_comment(text + starts[l + 1], lengths[l + 1]) &&
                      api_is_banner(text + starts[l + 2], lengths[l + 2]);
        b32 subsection = depth == 0 && api_is_subheading(s, n);
        if (section || subsection) {
            if (in_code) { sb_put(body, "```\n"); in_code = 0; }
            pending_blank = 0;
            while (body->len >= 2 && body->buf[body->len - 1] == '\n' && body->buf[body->len - 2] == '\n') body->buf[--body->len] = 0;   // one blank line before a heading
            if (section) {
                const char* title = text + starts[l + 1] + 2;
                i32 title_length = lengths[l + 1] - 2;
                while (title_length > 0 && *title == ' ') { title++; title_length--; }
                if (in_code) { sb_put(body, "```\n"); in_code = 0; }
                i32 module = -1;   // the section's file: a module file, or API.md
                for (i32 m = 0; m < API_MODULE_COUNT; m++) if (starts_with(title, api_modules[m].section)) module = m;
                body = module >= 0 ? &module_body[module] : &core_body;
                while (body->len >= 2 && body->buf[body->len - 1] == '\n' && body->buf[body->len - 2] == '\n') body->buf[--body->len] = 0;
                sb_put(body, "\n## "); api_put_without_references(body, title, title_length); sb_put(body, "\n\n");
                i32 short_length = 0;   // the contents list leaves out a trailing "(SPEC ...)" / "(D-..)"
                while (short_length < title_length && !(title[short_length] == ' ' && short_length + 1 < title_length && title[short_length + 1] == '(')) short_length++;
                sb_put(&contents, "- "); sb_put_n(&contents, title, short_length);
                if (module >= 0) { sb_put(&contents, ": in `"); sb_put(&contents, api_modules[module].file); sb_put(&contents, "` (read it when the game uses it)"); }
                sb_put_char(&contents, '\n');
                l += 2;
            } else {
                i32 at = 3;
                while (at < n && (s[at] == '-' || s[at] == ' ')) at++;
                sb_put(body, "\n### "); api_put_without_references(body, s + at, n - at); sb_put(body, "\n\n");
            }
            after_heading = 1;
            continue;
        }
        if (n == 0) {
            if (in_code) pending_blank = 1;
            continue;
        }
        // Prose: a comment block right after a heading that ends at a blank line, a heading or the end.
        if (after_heading && depth == 0 && api_is_comment(s, n)) {
            i32 end = l;
            while (end < line_count && api_is_comment(text + starts[end], lengths[end]) &&
                   !api_is_banner(text + starts[end], lengths[end]) && !api_is_subheading(text + starts[end], lengths[end])) end++;
            b32 prose = end >= line_count || lengths[end] == 0 || api_is_banner(text + starts[end], lengths[end]) ||
                        api_is_subheading(text + starts[end], lengths[end]);
            if (prose) {
                for (i32 k = l; k < end; k++) api_put_prose(body, text + starts[k], lengths[k]);
                sb_put_char(body, '\n');
                l = end - 1;
                after_heading = 0;
                continue;
            }
        }
        after_heading = 0;
        // Code.
        if (!in_code) { sb_put(body, "```c\n"); in_code = 1; pending_blank = 0; }
        if (pending_blank) { sb_put_char(body, '\n'); pending_blank = 0; }
        i32 delta = api_brace_delta(s, n);
        if (depth == 0 && (starts_with(s, "static inline") || inline_pending)) {
            // A static inline function: the signature only.
            i32 brace = -1;
            for (i32 k = 0; k < n && brace < 0; k++) if (s[k] == '{') brace = k;
            if (brace < 0) {
                if (s[n - 1] == ';') continue;   // a forward declaration: the definition's signature follows
                sb_put_n(body, s, n); sb_put_char(body, '\n');
                inline_pending = 1;
                continue;
            }
            inline_pending = 0;
            i32 cut = brace;
            while (cut > 0 && s[cut - 1] == ' ') cut--;
            sb_put_n(body, s, cut); sb_put(body, ";\n");
            if (delta > 0) { depth = delta; skipping_body = 1; }
            continue;
        }
        // The line, with runs of spaces after its indentation collapsed to one and references dropped.
        static char collapsed[4096];
        i32 k = 0, used = 0;
        while (k < n && s[k] == ' ' && used < 4095) collapsed[used++] = s[k++];
        for (; k < n && used < 4095; k++) {
            if (s[k] == ' ' && k + 1 < n && s[k + 1] == ' ') continue;
            collapsed[used++] = s[k];
        }
        api_put_without_references(body, collapsed, used);
        sb_put_char(body, '\n');
        depth += delta;
        if (depth < 0) depth = 0;
    }
    if (in_code) sb_put(body, "```\n");
    body = &core_body;

    // The head: title, the numbers, contents. The estimate covers the whole file.
    sbuf head = sb_make(16384);
    sb_put(&head, "# bmf API\n\nGenerated by `build api` from `src/bmf.h`; do not edit (regenerate after changing bmf.h).\n");
    sb_put(&head, "API version "); sb_put(&head, version);
    sb_put(&head, ", "); sb_put_i64(&head, functions); sb_put(&head, " functions, about ");
    i64 total = head.len + 64 + intro.len + contents.len + 32 + body->len;
    i32 tokens = (i32)((total * 100 + 206) / 207);   // bytes / 2.07, rounded up
    sb_put_i64(&head, tokens); sb_put(&head, " tokens (estimate: bytes / 2.07).\n\n");
    while (intro.len > 0 && intro.buf[intro.len - 1] == '\n') intro.buf[--intro.len] = 0;
    sb_put(&head, intro.buf);
    sb_put(&head, "\n\n## Contents\n\n"); sb_put(&head, contents.buf); sb_put_char(&head, '\n');
    *out = sb_make(head.len + body->len + 16);
    sb_put(out, head.buf);
    sb_put(out, body->buf);
    // The module files: a short head, then their sections.
    for (i32 m = 0; m < API_MODULE_COUNT; m++) {
        sbuf module_head = sb_make(1024);
        sb_put(&module_head, "# bmf API: "); sb_put(&module_head, api_modules[m].section);
        sb_put(&module_head, "\n\nGenerated by `build api` from `src/bmf.h`; do not edit (regenerate after changing bmf.h). ");
        sb_put(&module_head, "Part of the API reference: `API.md` holds the rest (types, math, memory, drawing, input, the game model) and the conventions; ");
        sb_put(&module_head, "read it first. About ");
        i64 module_total = module_head.len + 64 + module_body[m].len;
        module_tokens[m] = (i32)((module_total * 100 + 206) / 207);
        sb_put_i64(&module_head, module_tokens[m]); sb_put(&module_head, " tokens (estimate: bytes / 2.07).\n");
        module_out[m] = sb_make(module_head.len + module_body[m].len + 16);
        sb_put(&module_out[m], module_head.buf);
        sb_put(&module_out[m], module_body[m].buf);
    }
    return tokens;
}

// Generates API.md from bmf.h into *out after the contract check. Returns the number of failures
// (one JSON line each, starting with `line_prefix`): functions without a contract comment, and
// an estimate over API_TOKEN_TARGET.
static i32 api_build(const toolchain* tc, const char* line_prefix, sbuf* out, sbuf* module_out, i32* module_tokens, i32* out_functions, i32* out_tokens) {
    char* header = cat2(tc->root, "\\src\\bmf.h");
    i64 len = 0;
    char* text = (char*)read_file(header, &len);
    if (!text) fail_json("read_failed", header);
    i32 failures = 0;
    i32 functions = api_check_contracts(line_prefix, header, text, len, &failures);
    i32 tokens = api_generate(text, len, functions, out, module_out, module_tokens);
    for (i32 m = 0; m < API_MODULE_COUNT; m++) {
        if (module_tokens[m] <= API_MODULE_TOKEN_TARGET) continue;
        sbuf b = sb_make(512);
        sb_put(&b, line_prefix); sb_put(&b, "\"ok\":0,\"error\":\"api_over_token_target\",\"file\":"); sb_put_json(&b, api_modules[m].file);
        sb_put(&b, ",\"tokens\":"); sb_put_i64(&b, module_tokens[m]);
        sb_put(&b, ",\"target\":"); sb_put_i64(&b, API_MODULE_TOKEN_TARGET); sb_put(&b, "}");
        out_line(b.buf);
        failures++;
    }
    if (tokens > API_TOKEN_TARGET) {
        sbuf b = sb_make(512);
        sb_put(&b, line_prefix); sb_put(&b, "\"ok\":0,\"error\":\"api_over_token_target\",\"tokens\":"); sb_put_i64(&b, tokens);
        sb_put(&b, ",\"target\":"); sb_put_i64(&b, API_TOKEN_TARGET); sb_put(&b, "}");
        out_line(b.buf);
        failures++;
    }
    *out_functions = functions;
    *out_tokens = tokens;
    return failures;
}

// `build api`: writes API.md at the framework root unless a check fails.
static i32 command_api(const toolchain* tc) {
    sbuf md, module_md[API_MODULE_COUNT];
    i32 functions = 0, tokens = 0, module_tokens[API_MODULE_COUNT];
    const char* prefix = "{\"build\":\"fail\",\"target\":\"api\",";
    i32 failures = api_build(tc, prefix, &md, module_md, module_tokens, &functions, &tokens);
    char* path = cat2(tc->root, "\\API.md");
    if (!failures && !write_file(path, md.buf, md.len)) fail_json("write_failed", path);
    for (i32 m = 0; m < API_MODULE_COUNT && !failures; m++) {
        char* module_path = cat3(tc->root, "\\", api_modules[m].file);
        if (!write_file(module_path, module_md[m].buf, module_md[m].len)) fail_json("write_failed", module_path);
    }
    sbuf b = sb_make(1024);
    sb_put(&b, "{\"build\":"); sb_put(&b, failures ? "\"fail\"" : "\"ok\"");
    sb_put(&b, ",\"target\":\"api\",\"functions\":"); sb_put_i64(&b, functions);
    sb_put(&b, ",\"bytes\":"); sb_put_i64(&b, md.len);
    sb_put(&b, ",\"tokens\":"); sb_put_i64(&b, tokens);
    for (i32 m = 0; m < API_MODULE_COUNT; m++) {
        sb_put(&b, ",\""); sb_put(&b, api_modules[m].file); sb_put(&b, "\":{\"bytes\":"); sb_put_i64(&b, module_md[m].len);
        sb_put(&b, ",\"tokens\":"); sb_put_i64(&b, module_tokens[m]); sb_put(&b, "}");
    }
    if (failures) { sb_put(&b, ",\"failures\":"); sb_put_i64(&b, failures); }
    else { sb_put(&b, ",\"out\":"); sb_put_json(&b, slashes_forward(path)); }
    sb_put(&b, ",\"ms\":"); sb_put_i64(&b, elapsed_ms()); sb_put(&b, "}");
    out_line(b.buf);
    return failures ? 1 : 0;
}

// Returns 0 when all checks pass, 1 otherwise (each problem is one JSON line or clang diagnostic).
static i32 bake_step(const toolchain* tc, const char* game_dir, b32 force);   // the bake section, below

static i32 host_check_api(const toolchain* tc) {
    char* header = cat2(tc->root, "\\src\\bmf.h");
    i64 len = 0;
    char* text = (char*)read_file(header, &len);
    if (!text) fail_json("read_failed", header);
    sbuf md, module_md[API_MODULE_COUNT];
    i32 functions = 0, tokens = 0, module_tokens[API_MODULE_COUNT];
    i32 failures = api_build(tc, "{\"host_check\":\"api\",", &md, module_md, module_tokens, &functions, &tokens);
    // API.md and the module files must be what build api writes now (compared without '\r').
    for (i32 f = 0; f <= API_MODULE_COUNT; f++) {
        const char* name = f == 0 ? "API.md" : api_modules[f - 1].file;
        const sbuf* expected = f == 0 ? &md : &module_md[f - 1];
        i64 md_len = 0;
        char* current = (char*)read_file(cat3(tc->root, "\\", name), &md_len);
        b32 same = current != 0;
        i64 a = 0, b_at = 0;
        while (same && (a < md_len || b_at < expected->len)) {
            if (a < md_len && current[a] == '\r') { a++; continue; }
            if (a >= md_len || b_at >= expected->len || current[a] != expected->buf[b_at]) same = 0;
            a++;
            b_at++;
        }
        if (!same) {
            sbuf line = sb_make(512);
            sb_put(&line, current ? "\"ok\":0,\"error\":\"api_md_stale\",\"detail\":\"" : "\"ok\":0,\"error\":\"api_md_missing\",\"detail\":\"");
            sb_put(&line, name);
            sb_put(&line, current ? " differs from what src/bmf.h generates: run build api\"" : " is missing: run build api\"");
            host_check_line("api", line.buf);
            failures++;
        }
    }

    char* api_dir = cat2(tc->root, "\\out\\gen\\api");
    make_dirs(api_dir);
    if (!write_file(cat2(api_dir, "\\bmf.h"), text, len)) fail_json("write_failed", cat2(api_dir, "\\bmf.h"));
    char* games_dir = cat2(tc->root, "\\games");
    char* games[64];
    i32 game_count = list_subdirs(games_dir, games, 64);
    sbuf compiled = sb_make(1024);
    i32 compiled_count = 0;
    sbuf asset_games = sb_make(1024);   // games whose asset ids passed the typo probe
    i32 asset_game_count = 0;
    for (i32 g = 0; g < game_count; g++) {
        char* game_c = cat3(games_dir, "\\", cat2(games[g], "\\game.c"));
        if (!file_exists(game_c)) continue;
        const char* items[64];
        arg_list args = { items, 0 };
        args_add(&args, tc->clang);
        args_add_all(&args, FLAGS_COMMON);
        args_add_all(&args, FLAGS_WIN64);
        args_add_all(&args, FLAGS_WIN64_DEBUG);
        args_add(&args, "-fsyntax-only");
        args_add(&args, cat2("-I", slashes_forward(api_dir)));
        // A game with assets/ also sees its generated assets.h (baked first, 1B-31).
        char* game_dir = cat3(games_dir, "\\", games[g]);
        b32 has_assets = dir_exists(cat2(game_dir, "\\assets"));
        char* assets_dir = cat3(tc->root, "\\out\\gen\\", games[g]);
        if (has_assets) {
            if (bake_step(tc, game_dir, 0) != 0) {
                sbuf b = sb_make(512);
                sb_put(&b, "\"ok\":0,\"error\":\"bake_failed\",\"game\":"); sb_put_json(&b, games[g]);
                host_check_line("api", b.buf);
                failures++;
                continue;
            }
            args_add(&args, cat2("-I", slashes_forward(assets_dir)));
        }
        i32 file_arg = args.count;
        args_add(&args, slashes_forward(game_c));
        check_banned(&args);
        if (run_process(args.items, args.count, 0, 0) != 0) {
            sbuf b = sb_make(512);
            sb_put(&b, "\"ok\":0,\"error\":\"game_needs_more_than_bmf_h\",\"game\":"); sb_put_json(&b, games[g]);
            host_check_line("api", b.buf);
            failures++;
        }
        if (has_assets) {
            // A misspelled asset id must not compile, and a real one must (SPEC §14.3, 1B-31 acceptance).
            static const char* const probes[2] = {
                "#include \"assets.h\"\nint bmf_probe_count(void);\nint bmf_probe_count(void) { return (int)BMF_ASSET_COUNT + (int)BMF_ASSET_NONE; }\n",
                "#include \"assets.h\"\nint bmf_probe_typo(void);\nint bmf_probe_typo(void) { return (int)BMF_ASSET_TEX_NO_SUCH_ASSET_NAME; }\n",
            };
            b32 probe_ok = 1;
            for (i32 p = 0; p < 2; p++) {
                char* probe_path = cat3(api_dir, "\\", cat3("asset_probe_", games[g], p ? "_typo.c" : ".c"));
                if (!write_file(probe_path, probes[p], cstr_len(probes[p]))) fail_json("write_failed", probe_path);
                args.items[file_arg] = slashes_forward(probe_path);
                char capture[4096];   // the typo's diagnostic is expected: keep it off the output
                i32 code = run_process(args.items, args.count, capture, (i32)sizeof capture);
                if ((p == 0) != (code == 0)) probe_ok = 0;
            }
            if (!probe_ok) {
                sbuf b = sb_make(512);
                sb_put(&b, "\"ok\":0,\"error\":\"asset_typo_compiles\",\"detail\":\"a misspelled BMF_ASSET_ id must fail to compile and BMF_ASSET_COUNT must compile\",\"game\":");
                sb_put_json(&b, games[g]);
                host_check_line("api", b.buf);
                failures++;
            } else {
                sb_put(&asset_games, asset_game_count ? "," : ""); sb_put_json(&asset_games, games[g]);
                asset_game_count++;
            }
        }
        sb_put(&compiled, compiled_count ? "," : ""); sb_put_json(&compiled, games[g]);
        compiled_count++;
    }
    // The v1 struct rule over every game and bench scene source (api_check_desc_initializers).
    const char* const c_exts[] = { ".c", 0 };
    char* scan_parents[2] = { games_dir, cat2(tc->root, "\\tests\\bench") };
    i32 scanned_files = 0;
    for (i32 p = 0; p < 2; p++) {
        char* scan_dirs[64];
        i32 scan_count = list_subdirs(scan_parents[p], scan_dirs, 64);
        for (i32 g = 0; g < scan_count; g++) {
            char* items[256];
            path_list sources = { items, 0, 256 };
            list_files(&sources, cat3(scan_parents[p], "\\", scan_dirs[g]), c_exts);
            sort_paths(&sources);
            for (i32 f = 0; f < sources.count; f++) {
                i64 source_len = 0;
                char* source = (char*)read_file(sources.items[f], &source_len);
                if (!source) continue;
                api_check_desc_initializers("{\"host_check\":\"api\",", sources.items[f], source, source_len, &failures);
                scanned_files++;
            }
        }
    }
    sbuf b = sb_make(1024);
    sb_put(&b, "\"ok\":"); sb_put(&b, failures ? "0" : "1");
    sb_put(&b, ",\"functions\":"); sb_put_i64(&b, functions);
    sb_put(&b, ",\"api_md_tokens\":"); sb_put_i64(&b, tokens);
    for (i32 m = 0; m < API_MODULE_COUNT; m++) { sb_put(&b, ",\""); sb_put(&b, api_modules[m].file); sb_put(&b, "_tokens\":"); sb_put_i64(&b, module_tokens[m]); }
    sb_put(&b, ",\"games\":["); sb_put(&b, compiled.buf); sb_put(&b, "]");
    sb_put(&b, ",\"asset_typo_checked\":["); sb_put(&b, asset_games.buf); sb_put(&b, "]");
    sb_put(&b, ",\"desc_initializer_files\":"); sb_put_i64(&b, scanned_files);
    host_check_line("api", b.buf);
    return failures ? 1 : 0;
}


// Builds (when its inputs changed) and runs out/test/win64-debug/vtable_slots.exe. Returns 0 when
// it passed or was skipped, 1 on a mismatch (the exe prints each one), 2 when it does not compile.
static i32 host_check_vtable_slots(const toolchain* tc) {
    char* msvc = find_msvc_tools();
    char* sdk_version_dir = path_dir(path_dir(tc->sdk_lib));            // ...\Lib\<ver>
    const char* sdk_version = path_name(sdk_version_dir);
    char* sdk_root = path_dir(path_dir(sdk_version_dir));                // ...\Windows Kits\10
    if (!msvc || !file_exists(cat3(sdk_root, "\\Include\\", cat2(sdk_version, "\\um\\d3d11.h")))) {
        host_check_line("vtable_slots", "\"ok\":1,\"skipped\":\"no MSVC C headers or SDK headers (install Visual Studio C++ tools or set BMF_MSVC)\"");
        return 0;
    }
    char* source = cat2(tc->root, "\\tests\\test_vtable_slots.c");
    char* out_dir = cat2(tc->root, "\\out\\test\\win64-debug");
    char* object = cat2(out_dir, "\\vtable_slots_sdk.obj");
    char* exe = cat2(out_dir, "\\vtable_slots.exe");

    const char* sdk_items[32];
    arg_list sdk_args = { sdk_items, 0 };
    args_add(&sdk_args, tc->clang);
    args_add_all(&sdk_args, FLAGS_WIN64);
    args_add(&sdk_args, "-std=c11");
    args_add(&sdk_args, "-ffreestanding");
    args_add(&sdk_args, "-fno-color-diagnostics");
    args_add(&sdk_args, "-fdiagnostics-absolute-paths");
    args_add(&sdk_args, "-DVTABLE_SIDE_SDK=1");
    args_add(&sdk_args, "-Xmicrosoft-visualc-tools-root"); args_add(&sdk_args, msvc);
    args_add(&sdk_args, "-Xmicrosoft-windows-sdk-root"); args_add(&sdk_args, sdk_root);
    args_add(&sdk_args, "-Xmicrosoft-windows-sdk-version"); args_add(&sdk_args, sdk_version);
    args_add(&sdk_args, "-c");
    args_add(&sdk_args, source);
    args_add(&sdk_args, "-o");
    args_add(&sdk_args, object);

    const char* bmf_items[64];
    arg_list bmf_args = { bmf_items, 0 };
    args_add(&bmf_args, tc->clang);
    args_add_all(&bmf_args, FLAGS_COMMON);
    args_add_all(&bmf_args, FLAGS_WIN64);
    args_add(&bmf_args, "-O0");
    args_add(&bmf_args, "-DBMF_DEBUG=0");
    args_add(&bmf_args, source);
    args_add(&bmf_args, object);
    args_add(&bmf_args, "-o");
    args_add(&bmf_args, exe);
    args_add(&bmf_args, "-Wl,/entry:vtable_check_entry");
    args_add(&bmf_args, "-Wl,/subsystem:console");
    args_add(&bmf_args, "-Wl,/noimplib");
    args_add(&bmf_args, cat2("-L", tc->sdk_lib));
    args_add(&bmf_args, "-lkernel32");
    check_banned(&sdk_args);
    check_banned(&bmf_args);

    // Rebuild only when an input changed: clang version, both command lines, the source files.
    u64 h = hash_cstr(HASH_SEED, tc->clang_version);
    for (i32 i = 1; i < sdk_args.count; i++) h = hash_cstr(h, sdk_args.items[i]);
    for (i32 i = 1; i < bmf_args.count; i++) h = hash_cstr(h, bmf_args.items[i]);
    const char* inputs[4] = { "\\tests\\test_vtable_slots.c", "\\src\\platform\\win32\\win32_api.h", "\\src\\bmf.h",
                              "\\src\\base\\base_builtins.c" };
    for (i32 i = 0; i < 4; i++) {
        i64 len = 0;
        u8* data = read_file(cat2(tc->root, inputs[i]), &len);
        if (!data) fail_json("read_failed", cat2(tc->root, inputs[i]));
        h = hash_bytes(h, &len, sizeof len);
        h = hash_bytes(h, data, len);
    }
    sbuf stamp = sb_make(32);
    sb_put_hex64(&stamp, h);
    char* stamp_path = cat2(exe, ".stamp");
    i64 old_len = 0;
    char* old_stamp = (char*)read_file(stamp_path, &old_len);
    if (!old_stamp || !cstr_eq(old_stamp, stamp.buf) || !file_exists(exe)) {
        make_dirs(out_dir);
        DeleteFileW(wide(stamp_path));
        if (run_process(sdk_args.items, sdk_args.count, 0, 0) != 0) return 2;
        if (run_process(bmf_args.items, bmf_args.count, 0, 0) != 0) return 2;
        if (!write_file(stamp_path, stamp.buf, stamp.len)) fail_json("write_failed", stamp_path);
    }
    const char* run_args[1] = { exe };
    i32 code = run_process(run_args, 1, 0, 0);   // prints its own JSON lines
    return code == 0 ? 0 : 1;
}

// ================================================================ shaders (1A-15, D-14; 3-03: generated only)
// Every shader is written once in the bmf shader language (shaders/<name>.bsl, D-27) and turned
// into HLSL and WGSL by shader.exe (emit_shaders, below: out/gen/shaders/hlsl/<name>.hlsl and
// wgsl/<name>.wgsl). Each generated HLSL file has entry points vs_main and ps_main and is compiled
// twice with D3DCompile from System32's d3dcompiler_47.dll: debug (DEBUG | SKIP_OPTIMIZATION) and
// release (OPTIMIZATION_LEVEL3), both with ENABLE_STRICTNESS | WARNINGS_ARE_ERRORS, targets
// vs_5_0/ps_5_0. The output, out/gen/shaders_d3d11.h, holds the bmf_shader_id enum (ids in name
// order), both bytecode sets (the binary picks one with BMF_DEBUG) and the gpu_d3d11_shader_codes[]
// table with the b/t/s register slots of each shader. The slots come from the language (the
// `// bmf_resources` line shader.exe writes, task 3-02); the bytecode's RDEF chunk (VS and PS
// together, debug and release equal) is read as a cross-check and must declare exactly them. It is
// regenerated when the hash of the compiler file's size and time and of every generated .hlsl file
// changes (shader.exe's own bytes are in emit_shaders' stamp); `build win64` and `build test` run
// this first. Compiler messages are reprinted as `file:line:col: error: <code>: <text>` (lines of
// the generated file, which mirrors the .bsl one to one). The hand-written shaders/d3d11/*.hlsl and
// shaders/webgpu/*.wgsl were deleted in task 3-03 after byte-identical parity (3-02); a .hlsl or
// .wgsl file under shaders/ or tests/shaders/ is refused (emit_shaders).

static const char* const SHADER_GENERATOR_VERSION = "shaders_d3d11 v4";

// Limits from src/gpu/gpu.h (build.c does not include it): BMF_GPU_MAX_SHADERS and the
// BMF_GPU_MAX_BIND_* slot counts. The generated header re-checks them with static asserts.
enum { SHADER_MAX_COUNT = 64, SHADER_MAX_UNIFORMS = 4, SHADER_MAX_TEXTURES = 8, SHADER_MAX_SAMPLERS = 4 };

typedef struct {
    u32 uniform_mask;   // bit i: register b<i>
    u32 texture_mask;   // bit i: register t<i>
    u32 sampler_mask;   // bit i: register s<i>
} shader_slots;

// Prints one diagnostic line `<path>:<line>:<col>: error: <text>` to stdout.
static void shader_error(const char* path, i64 line, i64 column, const char* text) {
    sbuf b = sb_make(cstr_len(path) + cstr_len(text) + 64);
    sb_put(&b, path); sb_put_char(&b, ':'); sb_put_i64(&b, line); sb_put_char(&b, ':'); sb_put_i64(&b, column);
    sb_put(&b, ": error: "); sb_put(&b, text);
    out_line(b.buf);
}

// Reprints D3DCompile messages. Their lines look like `<source name>(<line>,<col>[-<col>]): error
// X3000: <text>` (or `warning X....`, which WARNINGS_ARE_ERRORS makes fatal); lines without a
// location are attached to `fallback_path` line 1. Returns the number of lines printed.
static i32 shader_print_messages(const char* messages, const char* fallback_path) {
    i32 printed = 0;
    const char* line_start = messages;
    while (*line_start) {
        const char* line_end = line_start;
        while (*line_end && *line_end != '\n') line_end++;
        i32 length = (i32)(line_end - line_start);
        while (length > 0 && (line_start[length - 1] == '\r' || line_start[length - 1] == ' ')) length--;
        char* line = (char*)push(length + 1);
        bmf_memcpy(line, line_start, length);
        line[length] = 0;
        line_start = *line_end ? line_end + 1 : line_end;
        if (length == 0) continue;

        // Find "(<digits>,<digits>[-<digits>]): " and split around it.
        i32 open = -1, after = -1;
        i64 line_number = 1, column = 1;
        for (i32 i = 0; i < length && open < 0; i++) {
            if (line[i] != '(') continue;
            i32 j = i + 1;
            i64 l = 0, c = 0;
            i32 digits = 0;
            while (line[j] >= '0' && line[j] <= '9') { l = l * 10 + (line[j] - '0'); j++; digits++; }
            if (!digits || line[j] != ',') continue;
            j++; digits = 0;
            while (line[j] >= '0' && line[j] <= '9') { c = c * 10 + (line[j] - '0'); j++; digits++; }
            if (!digits) continue;
            if (line[j] == '-') { j++; while (line[j] >= '0' && line[j] <= '9') j++; }
            if (line[j] != ')' || line[j + 1] != ':' || line[j + 2] != ' ') continue;
            open = i; after = j + 3; line_number = l; column = c;
        }
        const char* path = fallback_path;
        const char* text = line;
        if (open >= 0) {
            line[open] = 0;
            path = line;
            text = line + after;
            // An #include'd file is named as written; make it a full path next to the shader.
            b32 absolute = (path[0] && path[1] == ':') || path[0] == '\\' || path[0] == '/';
            if (!absolute) {
                char* candidate = cat3(path_dir(fallback_path), "\\", path);
                for (char* p = candidate; *p; p++) if (*p == '/') *p = '\\';
                if (file_exists(candidate)) path = candidate;
            }
        }
        // "error X3000: text" -> "X3000: text"; "warning X3206: text" -> "X3206: text (warning; warnings are errors)".
        b32 warning = 0;
        if (text[0] == 'e' && text[1] == 'r' && text[2] == 'r' && text[3] == 'o' && text[4] == 'r' && text[5] == ' ') text += 6;
        else if (text[0] == 'w' && text[1] == 'a' && text[2] == 'r' && text[3] == 'n' && text[4] == 'i' && text[5] == 'n' && text[6] == 'g' && text[7] == ' ') {
            text += 8;
            warning = 1;
        }
        shader_error(path, line_number, column, warning ? cat2(text, " (warning; warnings are errors)") : text);
        printed++;
    }
    return printed;
}

// Reads the register slots a DXBC shader declares from its RDEF chunk (D3D11 shader reflection
// format: a resource binding is 32 bytes {name offset, D3D_SHADER_INPUT_TYPE, return type,
// dimension, samples, bind point, bind count, flags}). Returns 0, or an error text.
static const char* shader_reflect_slots(const u8* code, i64 size, shader_slots* slots) {
    if (size < 32 || code[0] != 'D' || code[1] != 'X' || code[2] != 'B' || code[3] != 'C') return "bytecode is not a DXBC container";
    u32 chunk_count = read_u32_le(code + 28);
    if ((i64)32 + (i64)chunk_count * 4 > size) return "DXBC chunk table out of range";
    for (u32 c = 0; c < chunk_count; c++) {
        u32 chunk_offset = read_u32_le(code + 32 + c * 4);
        if ((i64)chunk_offset + 8 > size) return "DXBC chunk out of range";
        const u8* chunk = code + chunk_offset;
        if (chunk[0] != 'R' || chunk[1] != 'D' || chunk[2] != 'E' || chunk[3] != 'F') continue;
        u32 chunk_size = read_u32_le(chunk + 4);
        const u8* rdef = chunk + 8;
        if ((i64)chunk_offset + 8 + chunk_size > size || chunk_size < 28) return "RDEF chunk out of range";
        u32 binding_count = read_u32_le(rdef + 8);
        u32 binding_offset = read_u32_le(rdef + 12);
        if ((u64)binding_offset + (u64)binding_count * 32 > chunk_size) return "RDEF bindings out of range";
        for (u32 i = 0; i < binding_count; i++) {
            const u8* binding = rdef + binding_offset + i * 32;
            u32 type = read_u32_le(binding + 4);
            u32 first = read_u32_le(binding + 20);
            u32 count = read_u32_le(binding + 24);
            u32* mask;
            u32 limit;
            if (type == 0) { mask = &slots->uniform_mask; limit = SHADER_MAX_UNIFORMS; }        // D3D_SIT_CBUFFER
            else if (type == 2) { mask = &slots->texture_mask; limit = SHADER_MAX_TEXTURES; }   // D3D_SIT_TEXTURE
            else if (type == 3) { mask = &slots->sampler_mask; limit = SHADER_MAX_SAMPLERS; }   // D3D_SIT_SAMPLER
            else return "declares a resource kind the GPU API has no binding for (only cbuffers, textures and samplers)";
            if (count == 0 || first + count > limit)
                return type == 0 ? "uses a cbuffer register above b3 (BMF_GPU_MAX_BIND_UNIFORMS)"
                     : type == 2 ? "uses a texture register above t7 (BMF_GPU_MAX_BIND_TEXTURES)"
                                 : "uses a sampler register above s3 (BMF_GPU_MAX_BIND_SAMPLERS)";
            for (u32 s = first; s < first + count; s++) *mask |= 1u << s;
        }
        return 0;
    }
    return "bytecode has no RDEF (reflection) chunk";
}

static void sb_put_hex32(sbuf* b, u32 v) {
    sb_put(b, "0x");
    for (i32 i = 0; i < 8; i++) sb_put_char(b, "0123456789abcdef"[(v >> ((7 - i) * 4)) & 15]);
}

static void sb_put_bytes_array(sbuf* b, const char* name, const u8* data, i64 size) {
    sb_put(b, "static const u8 "); sb_put(b, name); sb_put(b, "["); sb_put_i64(b, size); sb_put(b, "] = {");
    for (i64 i = 0; i < size; i++) {
        if (i % 24 == 0) sb_put(b, "\n   ");
        sb_put(b, " 0x");
        sb_put_char(b, "0123456789abcdef"[data[i] >> 4]);
        sb_put_char(b, "0123456789abcdef"[data[i] & 15]);
        sb_put_char(b, ',');
    }
    sb_put(b, "\n};\n");
}

typedef enum { SHADERS_FAILED, SHADERS_BUILT, SHADERS_UP_TO_DATE } shaders_status;

// Two shader sets go through the same generator: the runtime's (ids from 0, enum bmf_shader_id,
// mutable table gpu_d3d11_shader_codes) and the unit tests' tests/shaders/d3d11 (ids from 56,
// GPU_TEST_SHADER_* values, a const table gpu_d3d11_test_shader_codes that tests/test_gpu_d3d11.c
// copies in), which only `build test` generates.
typedef struct {
    const char* generated_dir;   // shader.exe's HLSL (emit_shaders), under the root
    const char* out_name;        // under out\gen
    const char* enum_prefix;
    const char* symbol_prefix;   // of the bytecode arrays
    i32 first_id;
    i32 max_count;
} shader_set;
static const shader_set SHADERS_RUNTIME = { "\\out\\gen\\shaders\\hlsl", "shaders_d3d11.h", "BMF_SHADER_", "gpu_d3d11_", 0, SHADER_MAX_COUNT };
static const shader_set SHADERS_TESTS = { "\\out\\gen\\test_shaders\\hlsl", "test_shaders_d3d11.h", "GPU_TEST_SHADER_", "gpu_d3d11_test_", 56, 8 };

// Appends `prefix` and the upper-cased shader name.
static void sb_put_shader_enum(sbuf* b, const char* prefix, const char* name) {
    sb_put(b, prefix);
    for (i32 i = 0; name[i]; i++) sb_put_char(b, name[i] >= 'a' && name[i] <= 'z' ? (char)(name[i] - 32) : name[i]);
}

// The file name without its extension ("a\b\draw2d.hlsl" -> "draw2d"), plus `suffix`.
static char* shader_name_of(const char* path, const char* suffix) {
    char* name = cstr_copy(path_name(path));
    i32 n = cstr_len(name);
    while (n > 0 && name[n - 1] != '.') n--;
    if (n > 0) name[n - 1] = 0;
    return cat2(name, suffix);
}

// Reads the `// bmf_resources uniform_mask=0x... texture_mask=0x... sampler_mask=0x...` line
// shader.exe writes into generated HLSL (task 3-02). Returns 0 when the text has none.
static b32 shader_language_slots(const char* text, shader_slots* slots) {
    const char* keys[3] = { "uniform_mask=0x", "texture_mask=0x", "sampler_mask=0x" };
    u32* masks[3] = { &slots->uniform_mask, &slots->texture_mask, &slots->sampler_mask };
    const char* line = text;
    while (*line && !starts_with(line, "// bmf_resources ")) {
        while (*line && *line != '\n') line++;
        if (*line) line++;
    }
    if (!*line) return 0;
    for (i32 k = 0; k < 3; k++) {
        const char* p = line;
        while (*p && *p != '\n' && !starts_with(p, keys[k])) p++;
        if (!starts_with(p, keys[k])) return 0;
        p += cstr_len(keys[k]);
        u32 v = 0;
        i32 digits = 0;
        for (;; p++, digits++) {
            char c = *p;
            if (c >= '0' && c <= '9') v = v * 16 + (u32)(c - '0');
            else if (c >= 'a' && c <= 'f') v = v * 16 + (u32)(c - 'a' + 10);
            else break;
        }
        if (digits == 0) return 0;
        *masks[k] = v;
    }
    return 1;
}

// Brings out\gen\<set->out_name> up to date. `shader_count` receives the number of shaders.
static shaders_status generate_shaders(const toolchain* tc, const shader_set* set, i32* shader_count) {
    b32 tests = set->first_id != 0;
    char* generated_dir = cat2(tc->root, set->generated_dir);
    char* gen_dir = cat2(tc->root, "\\out\\gen");
    char* out_path = cat3(gen_dir, "\\", set->out_name);
    char* stamp_path = cat2(out_path, ".stamp");
    char* system_root = env_var("SystemRoot");
    char* compiler_path = cat2(system_root ? system_root : "C:\\Windows", "\\System32\\d3dcompiler_47.dll");

    // Inputs and compiled files: every generated .hlsl (one per .bsl file), in name order.
    char* all_items[1024];
    path_list all_files = { all_items, 0, 1024 };
    const char* const hlsl_ext[] = { ".hlsl", 0 };
    list_files(&all_files, generated_dir, hlsl_ext);
    sort_paths(&all_files);
    char* shader_items[SHADER_MAX_COUNT + 1];
    char* shader_names[SHADER_MAX_COUNT + 1];
    i32 count = 0;
    for (i32 i = 0; i < all_files.count; i++) {
        if (count == set->max_count) {
            shader_error(all_files.items[i], 1, 1, tests ? "more than 8 test shaders (ids 56..63)" : "more than 64 shaders (BMF_GPU_MAX_SHADERS)");
            return SHADERS_FAILED;
        }
        shader_items[count] = all_files.items[i];
        shader_names[count] = shader_name_of(all_files.items[i], "");
        count++;
    }
    *shader_count = count;

    WIN32_FILE_ATTRIBUTE_DATA compiler_info;
    bmf_memset(&compiler_info, 0, sizeof compiler_info);
    if (!GetFileAttributesExW(wide(compiler_path), WIN32_GetFileExInfoStandard, &compiler_info)) fail_json("d3dcompiler_not_found", compiler_path);
    u64 h = hash_cstr(HASH_SEED, SHADER_GENERATOR_VERSION);
    h = hash_cstr(h, set->out_name);
    h = hash_bytes(h, &compiler_info.ftLastWriteTime, sizeof compiler_info.ftLastWriteTime);
    h = hash_bytes(h, &compiler_info.nFileSizeLow, sizeof compiler_info.nFileSizeLow);
    i64 sizes[1024];
    u8* contents[1024];
    for (i32 i = 0; i < all_files.count; i++) {
        contents[i] = read_file(all_files.items[i], &sizes[i]);
        if (!contents[i]) fail_json("read_failed", all_files.items[i]);
        h = hash_cstr(h, all_files.items[i]);
        h = hash_bytes(h, &sizes[i], sizeof sizes[i]);
        h = hash_bytes(h, contents[i], sizes[i]);
    }
    sbuf stamp = sb_make(32);
    sb_put_hex64(&stamp, h);
    i64 old_len = 0;
    char* old_stamp = (char*)read_file(stamp_path, &old_len);
    if (old_stamp && cstr_eq(old_stamp, stamp.buf) && file_exists(out_path)) return SHADERS_UP_TO_DATE;

    // Names become enum values: [a-z][a-z0-9_]*.
    for (i32 s = 0; s < count; s++) {
        const char* name = shader_names[s];
        b32 valid = name[0] >= 'a' && name[0] <= 'z';
        for (i32 i = 0; name[i]; i++) {
            char c = name[i];
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) valid = 0;
        }
        if (!valid) {
            shader_error(shader_items[s], 1, 1, cat3("shader file names must be [a-z][a-z0-9_]*.hlsl (they become ", set->enum_prefix, "<NAME>)"));
            return SHADERS_FAILED;
        }
    }

    D3DCompile_fn compile = 0;
    if (count > 0) {
        HMODULE compiler = LoadLibraryExW(wide("d3dcompiler_47.dll"), 0, WIN32_LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (compiler) compile = (D3DCompile_fn)GetProcAddress(compiler, "D3DCompile");
        if (!compile) fail_json("d3dcompiler_not_found", "LoadLibraryExW(d3dcompiler_47.dll) or GetProcAddress(D3DCompile) failed");
    }

    sbuf out = sb_make(64 << 20);
    char* generated_dir_forward = slashes_forward(set->generated_dir + 1);
    sb_put(&out, "// Generated by build.c from "); sb_put(&out, generated_dir_forward);
    sb_put(&out, "/*.hlsl (shader.exe from the .bsl files, tasks 1A-15, 3-02, D-14). Do not edit.\n");
    if (tests) {
        sb_put(&out, "// Included by tests/test_gpu_d3d11.c.\n#ifndef BMF_TEST_SHADERS_D3D11_H\n#define BMF_TEST_SHADERS_D3D11_H\n\n");
        sb_put(&out, "// Test shader ids, in name order, above the runtime's (the first test shader header included defines them).\n"
                     "#ifndef BMF_TEST_SHADER_ID_ENUM\n#define BMF_TEST_SHADER_ID_ENUM\nenum {\n    GPU_TEST_SHADER_FIRST = ");
        sb_put_i64(&out, set->first_id); sb_put(&out, ",\n");
    } else {
        sb_put(&out, "// Included by src/gpu/d3d11/gpu_d3d11.c after its gpu_d3d11_shader_code type.\n#ifndef BMF_SHADERS_D3D11_H\n#define BMF_SHADERS_D3D11_H\n\n");
        sb_put(&out, "// Shader ids, in name order. Every backend's generated header defines the same enum (the first one\n"
                     "// included defines it: shaders_vulkan.h can be included next to this one).\n"
                     "#ifndef BMF_SHADER_ID_ENUM\n#define BMF_SHADER_ID_ENUM\ntypedef enum bmf_shader_id {\n");
    }
    for (i32 s = 0; s < count; s++) {
        sb_put(&out, "    "); sb_put_shader_enum(&out, set->enum_prefix, shader_names[s]);
        sb_put(&out, " = "); sb_put_i64(&out, set->first_id + s); sb_put(&out, ",   // ");
        sb_put(&out, generated_dir_forward);
        sb_put_char(&out, '/'); sb_put(&out, path_name(shader_items[s])); sb_put(&out, "\n");
    }
    if (tests) {
        sb_put(&out, "    GPU_TEST_SHADER_END = "); sb_put_i64(&out, set->first_id + count); sb_put(&out, ",\n};\n#endif\n\n");
        sb_put(&out, "BMF_STATIC_ASSERT(BMF_SHADER_COUNT <= GPU_TEST_SHADER_FIRST, \"runtime shader ids reach the test shader ids\");\n\n");
    } else {
        sb_put(&out, "    BMF_SHADER_COUNT = "); sb_put_i64(&out, count); sb_put(&out, ",\n} bmf_shader_id;\n#endif\n\n");
        sb_put(&out, "BMF_STATIC_ASSERT(BMF_SHADER_COUNT <= BMF_GPU_MAX_SHADERS, \"too many shaders\");\n");
        sb_put(&out, "BMF_STATIC_ASSERT(BMF_GPU_MAX_SHADERS == 64 && BMF_GPU_MAX_BIND_UNIFORMS == 4 && BMF_GPU_MAX_BIND_TEXTURES == 8 &&\n");
        sb_put(&out, "                  BMF_GPU_MAX_BIND_SAMPLERS == 4, \"build.c SHADER_MAX_* limits are out of date\");\n\n");
    }

    sbuf table = sb_make(64 * 1024);
    static const u32 config_flags[2] = {
        WIN32_D3DCOMPILE_DEBUG | WIN32_D3DCOMPILE_SKIP_OPTIMIZATION | WIN32_D3DCOMPILE_ENABLE_STRICTNESS | WIN32_D3DCOMPILE_WARNINGS_ARE_ERRORS,
        WIN32_D3DCOMPILE_OPTIMIZATION_LEVEL3 | WIN32_D3DCOMPILE_ENABLE_STRICTNESS | WIN32_D3DCOMPILE_WARNINGS_ARE_ERRORS,
    };
    static const char* const stage_entries[2] = { "vs_main", "ps_main" };
    static const char* const stage_targets[2] = { "vs_5_0", "ps_5_0" };
    static const char* const stage_suffixes[2] = { "_vs", "_ps" };
    b32 failed = 0;
    shader_slots slots[SHADER_MAX_COUNT];
    bmf_memset(slots, 0, sizeof slots);
    for (i32 config = 0; config < 2 && !failed; config++) {   // release only when every debug compile passed
        sb_put(&out, config == 0 ? "#if BMF_DEBUG\n" : "#else\n");
        for (i32 s = 0; s < count; s++) {
            const char* path = shader_items[s];
            i32 file_index = 0;
            while (all_files.items[file_index] != path) file_index++;
            const char* base_name = shader_names[s];
            shader_slots config_slots = { 0, 0, 0 };
            for (i32 stage = 0; stage < 2; stage++) {
                ID3DBlob* code = 0;
                ID3DBlob* errors = 0;
                // The full path as the source name: messages name it, and #include "x" resolves next to it.
                HRESULT hr = compile(contents[file_index], (size_t)sizes[file_index], path, 0, WIN32_D3D_COMPILE_STANDARD_FILE_INCLUDE,
                                     stage_entries[stage], stage_targets[stage], config_flags[config], 0, &code, &errors);
                if (hr < 0) {
                    i32 printed = errors ? shader_print_messages((const char*)errors->lpVtbl->GetBufferPointer(errors), path) : 0;
                    if (printed == 0) {
                        sbuf text = sb_make(256);
                        sb_put(&text, "D3DCompile failed for "); sb_put(&text, stage_entries[stage]); sb_put(&text, " with HRESULT ");
                        sb_put_hex32(&text, (u32)hr);
                        shader_error(path, 1, 1, text.buf);
                    }
                    if (errors) errors->lpVtbl->Release(errors);
                    failed = 1;
                    break;   // the other stage would mostly repeat the same messages
                }
                if (errors) errors->lpVtbl->Release(errors);
                const u8* bytes = (const u8*)code->lpVtbl->GetBufferPointer(code);
                i64 size = (i64)code->lpVtbl->GetBufferSize(code);
                const char* reflect_error = shader_reflect_slots(bytes, size, &config_slots);
                if (reflect_error) {
                    shader_error(path, 1, 1, cat3(stage_entries[stage], ": ", reflect_error));
                    failed = 1;
                }
                sb_put_bytes_array(&out, cat3(set->symbol_prefix, base_name, stage_suffixes[stage]), bytes, size);
                code->lpVtbl->Release(code);
            }
            if (failed) continue;
            if (config == 0) {
                slots[s] = config_slots;
            } else if (config_slots.uniform_mask != slots[s].uniform_mask || config_slots.texture_mask != slots[s].texture_mask ||
                       config_slots.sampler_mask != slots[s].sampler_mask) {
                shader_error(path, 1, 1, "the debug and release builds declare different b/t/s registers (an unused resource "
                                         "is kept only without optimization; remove it)");
                failed = 1;
            }
            // The slots come from the language; the bytecode must declare exactly them.
            if (config == 0) {
                shader_slots language = { 0, 0, 0 };
                if (!shader_language_slots((const char*)contents[file_index], &language)) {
                    shader_error(path, 1, 1, "no '// bmf_resources' line: the HLSL comes from shader.exe --emit");
                    failed = 1;
                } else if (language.uniform_mask != slots[s].uniform_mask || language.texture_mask != slots[s].texture_mask ||
                           language.sampler_mask != slots[s].sampler_mask) {
                    sbuf text = sb_make(512);
                    sb_put(&text, "the language's resources (uniform_mask "); sb_put_hex32(&text, language.uniform_mask);
                    sb_put(&text, ", texture_mask "); sb_put_hex32(&text, language.texture_mask);
                    sb_put(&text, ", sampler_mask "); sb_put_hex32(&text, language.sampler_mask);
                    sb_put(&text, ") differ from the bytecode's RDEF (b "); sb_put_hex32(&text, slots[s].uniform_mask);
                    sb_put(&text, ", t "); sb_put_hex32(&text, slots[s].texture_mask);
                    sb_put(&text, ", s "); sb_put_hex32(&text, slots[s].sampler_mask); sb_put(&text, ")");
                    shader_error(path, 1, 1, text.buf);
                    failed = 1;
                }
            }
            if (config == 1) {
                const char* symbol = cat2(set->symbol_prefix, base_name);
                sb_put(&table, "    ["); sb_put_shader_enum(&table, set->enum_prefix, base_name);
                sb_put(&table, "] = { \""); sb_put(&table, base_name); sb_put(&table, "\", ");
                sb_put(&table, symbol); sb_put(&table, "_vs, (i32)sizeof "); sb_put(&table, symbol);
                sb_put(&table, "_vs, "); sb_put(&table, symbol); sb_put(&table, "_ps, (i32)sizeof "); sb_put(&table, symbol);
                sb_put(&table, "_ps, "); sb_put_hex32(&table, slots[s].uniform_mask); sb_put(&table, ", ");
                sb_put_hex32(&table, slots[s].texture_mask); sb_put(&table, ", "); sb_put_hex32(&table, slots[s].sampler_mask); sb_put(&table, " },\n");
            }
        }
    }
    if (failed) {
        DeleteFileW(wide(stamp_path));
        return SHADERS_FAILED;
    }
    sb_put(&out, "#endif\n\n");
    if (tests) sb_put(&out, "static const gpu_d3d11_shader_code gpu_d3d11_test_shader_codes[BMF_GPU_MAX_SHADERS] = {\n");
    else sb_put(&out, "// Mutable: tests copy their test shaders in at ids GPU_TEST_SHADER_FIRST and up.\nstatic gpu_d3d11_shader_code gpu_d3d11_shader_codes[BMF_GPU_MAX_SHADERS] = {\n");
    if (count == 0) sb_put(&out, "    { 0 },\n");
    sb_put(&out, table.buf);
    sb_put(&out, "};\n\n#endif\n");

    make_dirs(gen_dir);
    DeleteFileW(wide(stamp_path));
    if (!write_file(out_path, out.buf, out.len)) fail_json("write_failed", out_path);
    if (!write_file(stamp_path, stamp.buf, stamp.len)) fail_json("write_failed", stamp_path);
    return SHADERS_BUILT;
}

// ================================================================ shader language sources (task 3-02)
// shader.exe (tools/shader, built by shader_tool when its sources changed) compiles the top-level
// <name>.bsl files of a folder into <out>\hlsl\<name>.hlsl, <out>\wgsl\<name>.wgsl, (task
// 3-04) <out>\spirv\<name>.vert.spv and .frag.spv and (task 3-05) <out>\msl\<name>.metal
// (`shader.exe --emit <out> FILE...`). It runs when the hash of every .bsl file (path and contents)
// and of shader.exe's bytes differs from the stamp <out>.stamp, or an output is missing; the old
// outputs are deleted first, so a removed .bsl file leaves nothing behind. shader.exe's error lines
// (clang format, D-12) are printed; its JSON line too when it fails. generate_shaders (HLSL) and
// generate_shaders_web (WGSL) and generate_shaders_vulkan (SPIR-V) read the outputs.
typedef struct {
    const char* source_dir;   // the .bsl files, under the root (top level only)
    const char* out_dir;      // under the root
} shader_emit_set;
static const shader_emit_set EMIT_RUNTIME = { "\\shaders", "\\out\\gen\\shaders" };
static const shader_emit_set EMIT_TESTS = { "\\tests\\shaders", "\\out\\gen\\test_shaders" };

static const char* shader_tool(const toolchain* tc);

static shaders_status emit_shaders(const toolchain* tc, const shader_emit_set* set, i32* file_count) {
    char* source_dir = cat2(tc->root, set->source_dir);
    char* out_dir = cat2(tc->root, set->out_dir);
    char* stamp_path = cat2(out_dir, ".stamp");
    static const char* const bsl_ext[] = { ".bsl", 0 };
    char* all_items[1024];
    path_list all = { all_items, 0, 1024 };
    list_files(&all, source_dir, bsl_ext);
    sort_paths(&all);
    char* files[SHADER_MAX_COUNT];
    i32 count = 0;
    for (i32 i = 0; i < all.count; i++) {
        if (!cstr_eq(path_dir(all.items[i]), source_dir)) continue;
        if (count == SHADER_MAX_COUNT) {
            shader_error(all.items[i], 1, 1, "more than 64 shaders (BMF_GPU_MAX_SHADERS)");
            return SHADERS_FAILED;
        }
        files[count++] = all.items[i];
    }
    *file_count = count;
    // Shaders are .bsl only (task 3-03): a hand-written .hlsl, .wgsl or (3-05) .metal next to them
    // is refused, so nothing can be edited that the build would ignore.
    static const char* const target_exts[] = { ".hlsl", ".wgsl", ".metal", 0 };
    char* leftover_items[256];
    path_list leftovers = { leftover_items, 0, 256 };
    list_files(&leftovers, source_dir, target_exts);
    for (i32 i = 0; i < leftovers.count; i++) {
        // Anywhere under shaders/; next to the test shaders (tests/shaders/expected/ holds the back
        // ends' expected outputs, tests/test_shader.c).
        if (set != &EMIT_RUNTIME && !cstr_eq(path_dir(leftovers.items[i]), source_dir)) continue;
        shader_error(leftovers.items[i], 1, 1, "hand-written HLSL, WGSL and MSL are not used (tasks 3-03, 3-05): write the shader in the bmf shader language (.bsl, shaders/README.md)");
        return SHADERS_FAILED;
    }
    const char* exe = shader_tool(tc);
    if (!exe) {
        shader_error(cat2(tc->root, "\\tools\\shader\\shader_main.c"), 1, 1, "shader.exe does not compile (the compiler's lines are above)");
        return SHADERS_FAILED;
    }
    u64 h = hash_cstr(HASH_SEED, "shader emit v3");
    i64 exe_len = 0;
    u8* exe_bytes = read_file(exe, &exe_len);
    if (!exe_bytes) fail_json("read_failed", exe);
    h = hash_bytes(h, exe_bytes, exe_len);
    b32 outputs_exist = 1;
    for (i32 i = 0; i < count; i++) {
        i64 len = 0;
        u8* data = read_file(files[i], &len);
        if (!data) fail_json("read_failed", files[i]);
        h = hash_cstr(h, files[i]);
        h = hash_bytes(h, &len, sizeof len);
        h = hash_bytes(h, data, len);
        char* name = shader_name_of(files[i], "");
        if (!file_exists(cat3(out_dir, "\\hlsl\\", cat2(name, ".hlsl"))) || !file_exists(cat3(out_dir, "\\wgsl\\", cat2(name, ".wgsl"))) ||
            !file_exists(cat3(out_dir, "\\spirv\\", cat2(name, ".vert.spv"))) || !file_exists(cat3(out_dir, "\\spirv\\", cat2(name, ".frag.spv"))) ||
            !file_exists(cat3(out_dir, "\\msl\\", cat2(name, ".metal")))) outputs_exist = 0;
    }
    sbuf stamp = sb_make(32);
    sb_put_hex64(&stamp, h);
    i64 old_len = 0;
    char* old_stamp = (char*)read_file(stamp_path, &old_len);
    if (old_stamp && cstr_eq(old_stamp, stamp.buf) && outputs_exist) return SHADERS_UP_TO_DATE;

    DeleteFileW(wide(stamp_path));
    static const char* const output_exts[] = { ".hlsl", ".wgsl", ".spv", ".metal", 0 };
    char* old_items[1024];
    path_list old_outputs = { old_items, 0, 1024 };
    list_files(&old_outputs, out_dir, output_exts);
    for (i32 i = 0; i < old_outputs.count; i++) DeleteFileW(wide(old_outputs.items[i]));
    make_dirs(out_dir);
    if (count == 0) {
        if (!write_file(stamp_path, stamp.buf, stamp.len)) fail_json("write_failed", stamp_path);
        return SHADERS_BUILT;
    }
    const char* args[SHADER_MAX_COUNT + 3];
    i32 n = 0;
    args[n++] = exe;
    args[n++] = "--emit";
    args[n++] = out_dir;
    for (i32 i = 0; i < count; i++) args[n++] = files[i];
    static char output[64 * 1024];
    i32 code = run_process(args, n, output, (i32)sizeof output);
    if (code != 0) {
        write_handle(WIN32_STD_OUTPUT_HANDLE, output);   // shader.exe's error line and JSON line
        return SHADERS_FAILED;
    }
    if (!write_file(stamp_path, stamp.buf, stamp.len)) fail_json("write_failed", stamp_path);
    return SHADERS_BUILT;
}

// ================================================================ Vulkan's shaders (task 3-04)
// out/gen/shaders_vulkan.h (and, for `build test`, out/gen/test_shaders_vulkan.h): the SPIR-V
// modules shader.exe wrote (<emit dir>\spirv\<name>.vert.spv and .frag.spv, each already accepted
// by its structural checker) as u32 arrays, and a table gpu_vulkan_shader_codes[] (tests:
// gpu_vulkan_test_shader_codes[]) with each stage's bindings, which the Vulkan backend (M20) turns
// into descriptor set layouts. Descriptor set 0: uniform(N) at binding N, texture2d(N) at 8 + N,
// sampler(N) at 16 + N; the masks come from the modules' Binding decorations and are cross-checked
// with the language's `// bmf_resources` line of the generated HLSL (both stages together). The
// ids are bmf_shader_id's (GPU_TEST_SHADER_* for tests), defined by whichever generated header a
// file includes first (BMF_SHADER_ID_ENUM) and asserted here. Entry point "main" in every module.
// Written only when the text changes. Returns 0 on success (errors printed as shader_error lines).
static i32 generate_shaders_vulkan(const toolchain* tc, b32 tests) {
    const char* emit_dir = tests ? "\\out\\gen\\test_shaders" : "\\out\\gen\\shaders";
    char* spirv_dir = cat3(tc->root, emit_dir, "\\spirv");
    char* hlsl_dir = cat3(tc->root, emit_dir, "\\hlsl");
    static const char* const spv_ext[] = { ".spv", 0 };
    char* items[1024];
    path_list files = { items, 0, 1024 };
    list_files(&files, spirv_dir, spv_ext);
    sort_paths(&files);
    char* names[SHADER_MAX_COUNT];
    i32 count = 0;
    for (i32 i = 0; i < files.count; i++) {
        char* name = shader_name_of(files.items[i], "");   // "<name>.vert" or "<name>.frag"
        i32 n = cstr_len(name);
        if (n <= 5 || !cstr_eq(name + n - 5, ".vert")) continue;
        if (count == (tests ? 8 : SHADER_MAX_COUNT)) {
            shader_error(files.items[i], 1, 1, tests ? "more than 8 test shaders (ids 56..63)" : "more than 64 shaders (BMF_GPU_MAX_SHADERS)");
            return 1;
        }
        name[n - 5] = 0;
        names[count++] = name;
    }
    const char* prefix = tests ? "gpu_vulkan_test_" : "gpu_vulkan_";
    const char* enum_prefix = tests ? "GPU_TEST_SHADER_" : "BMF_SHADER_";
    i32 first_id = tests ? 56 : 0;
    sbuf out = sb_make(32 << 20);
    sb_put(&out, "// Generated by build.c from "); sb_put(&out, slashes_forward(emit_dir + 1));
    sb_put(&out, "/spirv/*.spv (shader.exe from the .bsl files, task 3-04). Do not edit.\n");
    sb_put(&out, "// SPIR-V 1.0 modules for the Vulkan backend (M20), entry point \"main\" in each, and the bindings each\n"
                 "// stage uses in descriptor set 0: uniform(N) at binding N, texture2d(N) at 8 + N, sampler(N) at 16 + N.\n");
    sb_put(&out, tests ? "#ifndef BMF_TEST_SHADERS_VULKAN_H\n#define BMF_TEST_SHADERS_VULKAN_H\n\n" : "#ifndef BMF_SHADERS_VULKAN_H\n#define BMF_SHADERS_VULKAN_H\n\n");
    // The ids (unless another generated header defined them), then asserts that they are the same.
    sb_put(&out, tests ? "#ifndef BMF_TEST_SHADER_ID_ENUM\n#define BMF_TEST_SHADER_ID_ENUM\nenum {\n    GPU_TEST_SHADER_FIRST = 56,\n"
                       : "#ifndef BMF_SHADER_ID_ENUM\n#define BMF_SHADER_ID_ENUM\ntypedef enum bmf_shader_id {\n");
    for (i32 s = 0; s < count; s++) {
        sb_put(&out, "    "); sb_put_shader_enum(&out, enum_prefix, names[s]); sb_put(&out, " = "); sb_put_i64(&out, first_id + s); sb_put(&out, ",\n");
    }
    if (tests) { sb_put(&out, "    GPU_TEST_SHADER_END = "); sb_put_i64(&out, first_id + count); sb_put(&out, ",\n};\n#endif\n"); }
    else { sb_put(&out, "    BMF_SHADER_COUNT = "); sb_put_i64(&out, count); sb_put(&out, ",\n} bmf_shader_id;\n#endif\n"); }
    sb_put(&out, tests ? "BMF_STATIC_ASSERT(GPU_TEST_SHADER_END == " : "BMF_STATIC_ASSERT(BMF_SHADER_COUNT == ");
    sb_put_i64(&out, first_id + count); sb_put(&out, ", \"the shader ids of another generated header differ\");\n");
    for (i32 s = 0; s < count; s++) {
        sb_put(&out, "BMF_STATIC_ASSERT("); sb_put_shader_enum(&out, enum_prefix, names[s]); sb_put(&out, " == "); sb_put_i64(&out, first_id + s);
        sb_put(&out, ", \"the shader ids of another generated header differ\");\n");
    }
    sb_put(&out, "\n#ifndef GPU_VULKAN_SHADER_CODE_DEFINED\n#define GPU_VULKAN_SHADER_CODE_DEFINED\n"
                 "typedef struct gpu_vulkan_shader_code {\n"
                 "    const char* name;\n"
                 "    const u32* vertex_words;           // the vertex module (SPIR-V words)\n"
                 "    i32 vertex_word_count;\n"
                 "    const u32* fragment_words;         // the fragment module\n"
                 "    i32 fragment_word_count;\n"
                 "    u32 vertex_uniform_mask;           // bit i: uniform(i) at binding i, read by the vertex stage\n"
                 "    u32 vertex_texture_mask;           // bit i: texture2d(i) at binding 8 + i\n"
                 "    u32 vertex_sampler_mask;           // bit i: sampler(i) at binding 16 + i\n"
                 "    u32 fragment_uniform_mask;\n"
                 "    u32 fragment_texture_mask;\n"
                 "    u32 fragment_sampler_mask;\n"
                 "} gpu_vulkan_shader_code;\n#endif\n\n");
    sbuf table = sb_make(64 * 1024);
    static const char* const stage_suffixes[2] = { "_vert", "_frag" };
    static const char* const stage_files[2] = { ".vert.spv", ".frag.spv" };
    for (i32 s = 0; s < count; s++) {
        shader_slots stage_slots[2];
        for (i32 stage = 0; stage < 2; stage++) {
            char* path = cat3(spirv_dir, "\\", cat2(names[s], stage_files[stage]));
            i64 length = 0;
            u8* bytes = file_exists(path) ? read_file(path, &length) : 0;
            if (!bytes || length < 20 || length % 4 != 0 || ((const u32*)bytes)[0] != 0x07230203u) {
                shader_error(path, 1, 1, "missing, or not a SPIR-V module (shader.exe --emit writes both stages)");
                return 1;
            }
            const u32* words = (const u32*)bytes;
            i32 word_count = (i32)(length / 4);
            shader_slots slots = { 0, 0, 0 };
            for (i32 at = 5; at < word_count;) {   // OpDecorate <id> Binding <n>
                u32 op = words[at] & 0xFFFFu, n = words[at] >> 16;
                if (n == 0 || at + (i32)n > word_count) { shader_error(path, 1, 1, "a malformed SPIR-V instruction"); return 1; }
                if (op == 71 && n == 4 && words[at + 2] == 33) {
                    u32 binding = words[at + 3];
                    if (binding < 4) slots.uniform_mask |= 1u << binding;
                    else if (binding >= 8 && binding < 16) slots.texture_mask |= 1u << (binding - 8);
                    else if (binding >= 16 && binding < 20) slots.sampler_mask |= 1u << (binding - 16);
                    else { shader_error(path, 1, 1, "a binding outside 0..3, 8..15 and 16..19"); return 1; }
                }
                at += (i32)n;
            }
            stage_slots[stage] = slots;
            sb_put(&out, "static const u32 "); sb_put(&out, prefix); sb_put(&out, names[s]); sb_put(&out, stage_suffixes[stage]);
            sb_put(&out, "["); sb_put_i64(&out, word_count); sb_put(&out, "] = {");
            for (i32 i = 0; i < word_count; i++) {
                if (i % 8 == 0) sb_put(&out, "\n   ");
                sb_put_char(&out, ' ');
                sb_put_hex32(&out, words[i]);
                sb_put_char(&out, ',');
            }
            sb_put(&out, "\n};\n");
        }
        // The bindings must be the language's (the HLSL's `// bmf_resources` line, both stages).
        char* hlsl_path = cat3(hlsl_dir, "\\", cat2(names[s], ".hlsl"));
        i64 hlsl_length = 0;
        char* hlsl = file_exists(hlsl_path) ? (char*)read_file(hlsl_path, &hlsl_length) : 0;
        shader_slots language = { 0, 0, 0 };
        if (!hlsl || !shader_language_slots(hlsl, &language) || language.uniform_mask != (stage_slots[0].uniform_mask | stage_slots[1].uniform_mask) ||
            language.texture_mask != (stage_slots[0].texture_mask | stage_slots[1].texture_mask) ||
            language.sampler_mask != (stage_slots[0].sampler_mask | stage_slots[1].sampler_mask)) {
            shader_error(cat3(spirv_dir, "\\", cat2(names[s], ".vert.spv")), 1, 1, "the SPIR-V bindings differ from the language's resources (the '// bmf_resources' line of the HLSL)");
            return 1;
        }
        sb_put(&table, "    ["); sb_put_shader_enum(&table, enum_prefix, names[s]); sb_put(&table, "] = { \""); sb_put(&table, names[s]); sb_put(&table, "\", ");
        for (i32 stage = 0; stage < 2; stage++) {
            char* symbol = cat3(prefix, names[s], stage_suffixes[stage]);
            sb_put(&table, symbol); sb_put(&table, ", (i32)(sizeof "); sb_put(&table, symbol); sb_put(&table, " / 4), ");
        }
        for (i32 stage = 0; stage < 2; stage++) {
            sb_put_hex32(&table, stage_slots[stage].uniform_mask); sb_put(&table, ", ");
            sb_put_hex32(&table, stage_slots[stage].texture_mask); sb_put(&table, ", ");
            sb_put_hex32(&table, stage_slots[stage].sampler_mask); sb_put(&table, stage == 0 ? ", " : " },\n");
        }
    }
    sb_put(&out, tests ? "\nstatic const gpu_vulkan_shader_code gpu_vulkan_test_shader_codes[BMF_GPU_MAX_SHADERS] = {\n"
                       : "\n// Mutable: tests copy their test shaders in at ids GPU_TEST_SHADER_FIRST and up.\nstatic gpu_vulkan_shader_code gpu_vulkan_shader_codes[BMF_GPU_MAX_SHADERS] = {\n");
    if (count == 0) sb_put(&out, "    { 0 },\n");
    sb_put(&out, table.buf);
    sb_put(&out, "};\n\n#endif\n");
    char* path = cat3(tc->root, "\\out\\gen\\", tests ? "test_shaders_vulkan.h" : "shaders_vulkan.h");
    i64 old_len = 0;
    char* old = file_exists(path) ? (char*)read_file(path, &old_len) : 0;
    if (old && old_len == out.len && cstr_eq(old, out.buf)) return 0;
    make_dirs(cat2(tc->root, "\\out\\gen"));
    return write_file(path, out.buf, out.len) ? 0 : 1;
}

// ================================================================ commands
static void usage(void) {
    out_line("usage: build win64 debug|release <game_dir> [--agent] | build wasm debug|release <game_dir> [--agent] | build linux64 debug|release <game_dir> [--agent] | build linux-arm64 debug|release <game_dir> [--agent] | build android debug|release <game_dir> [--agent] | build macos debug|release <game_dir> [--agent] | build ios debug|release <game_dir> [--agent] | build apple-check | build ios-check | build android-control <game_dir> [--runner] [--agent] [--serial S] [-- <game flags>] | build serve <game_dir> [--control [-- <game flags>]] | build test [unit[.<text>] | host.<name> | host.linux_unit[.<text>] [--build-only] | filter] [--update-golden NAME] | build bake <game_dir> [--force] | build api | build shaders | build clean (a game's own flags: out/<game>/win64-debug/game.exe --help)");
    fail_json("usage", 0);
}

// Runs emit_shaders and generate_shaders (the test sets too for `test`). On failure prints the
// command's summary line (after the compiler diagnostics) and returns 0; otherwise returns
// "built" (something was regenerated) or "up_to_date".
static const char* shaders_step(const toolchain* tc, const char* target) {
    i32 shader_count = 0;
    shaders_status s = emit_shaders(tc, &EMIT_RUNTIME, &shader_count);
    if (s != SHADERS_FAILED && cstr_eq(target, "test")) {
        shaders_status test_status = emit_shaders(tc, &EMIT_TESTS, &shader_count);
        if (test_status != SHADERS_UP_TO_DATE) s = test_status;
    }
    if (s != SHADERS_FAILED) {
        shaders_status d3d11_status = generate_shaders(tc, &SHADERS_RUNTIME, &shader_count);
        if (d3d11_status != SHADERS_UP_TO_DATE) s = d3d11_status;
    }
    if (s != SHADERS_FAILED && cstr_eq(target, "test")) {
        shaders_status test_status = generate_shaders(tc, &SHADERS_TESTS, &shader_count);
        if (test_status != SHADERS_UP_TO_DATE) s = test_status;
    }
    // Vulkan's SPIR-V headers (task 3-04): read by the test runner now, by the Vulkan backend from M20.
    if (s != SHADERS_FAILED && generate_shaders_vulkan(tc, 0) != 0) s = SHADERS_FAILED;
    if (s != SHADERS_FAILED && cstr_eq(target, "test") && generate_shaders_vulkan(tc, 1) != 0) s = SHADERS_FAILED;
    if (s != SHADERS_FAILED) return s == SHADERS_BUILT ? "built" : "up_to_date";
    sbuf b = sb_make(1024);
    sb_put(&b, "{\"build\":\"fail\",\"target\":"); sb_put_json(&b, target);
    sb_put(&b, ",\"error\":\"shader_compile_failed\",\"ms\":"); sb_put_i64(&b, elapsed_ms()); sb_put(&b, "}");
    out_line(b.buf);
    return 0;
}

// ================================================================ bake (task 1B-31)
// Builds out/tools/win64-debug/bake.exe (-O2 with the debug asserts and UBSan traps, task 2-06:
// FLAGS_WIN64_BAKE) when its sources changed. Returns its path, or 0 when it does not compile (the compiler printed why).
static const char* bake_tool(const toolchain* tc) {
    binary_desc bake = { BIN_TOOL_BAKE, "bake", 0, 0, cat2(tc->root, "\\out\\gen\\tools\\win64-debug"),
                         cat2(tc->root, "\\out\\tools\\win64-debug\\bake.exe"), 0, 0 };
    return build_binary(tc, &bake) == BUILD_FAILED ? 0 : bake.out_file;
}

// Builds out/tools/win64-debug/shader.exe (task 3-01; the flags of bake.exe) when its sources
// changed. Returns its path, or 0 when it does not compile (the compiler printed why).
static const char* shader_tool(const toolchain* tc) {
    binary_desc shader = { BIN_TOOL_SHADER, "shader", 0, 0, cat2(tc->root, "\\out\\gen\\tools\\win64-debug"),
                           cat2(tc->root, "\\out\\tools\\win64-debug\\shader.exe"), 0, 0 };
    return build_binary(tc, &shader) == BUILD_FAILED ? 0 : shader.out_file;
}

// Host check `shader` (task 3-01): shader.exe builds and `shader.exe --check` accepts every .bsl
// file under shaders/ and tests/shaders/ (its diagnostics and JSON line are printed as they come).
static i32 host_check_shader(const toolchain* tc) {
    const char* exe = shader_tool(tc);
    if (!exe) {
        host_check_line("shader", "\"ok\":0,\"detail\":\"tools/shader does not compile (see above)\"");
        return 1;
    }
    static const char* const bsl[] = { ".bsl", 0 };
    char* items[256];
    path_list files = { items, 0, 256 };
    list_files(&files, cat2(tc->root, "\\shaders"), bsl);
    list_files(&files, cat2(tc->root, "\\tests\\shaders"), bsl);
    sort_paths(&files);
    const char* args[260];
    i32 count = 0;
    args[count++] = exe;
    args[count++] = "--check";
    for (i32 i = 0; i < files.count; i++) args[count++] = files.items[i];
    i32 code = files.count > 0 ? run_process(args, count, 0, 0) : 1;
    sbuf b = sb_make(512);
    sb_put(&b, code == 0 ? "\"ok\":1,\"files\":" : "\"ok\":0,\"files\":"); sb_put_i64(&b, files.count);
    if (code != 0) sb_put(&b, files.count > 0 ? ",\"detail\":\"shader.exe --check failed (lines above)\"" : ",\"detail\":\"no .bsl files found\"");
    host_check_line("shader", b.buf);
    return code == 0 ? 0 : 1;
}

// Builds out/tools/win64-debug/serve.exe (task 1B-45) when its sources changed. Returns its path,
// or 0 when it does not compile (the compiler printed why).
static const char* serve_tool(const toolchain* tc) {
    binary_desc serve = { BIN_TOOL_SERVE, "serve", 0, 0, cat2(tc->root, "\\out\\gen\\tools\\win64-debug"),
                          cat2(tc->root, "\\out\\tools\\win64-debug\\serve.exe"), 0, 0 };
    return build_binary(tc, &serve) == BUILD_FAILED ? 0 : serve.out_file;
}

// Bakes <game_dir>/assets into out/gen/<game>/ (game.pak, assets.h); bake.exe prints its own
// {"bake":...} line. Returns 0 when the game has no assets folder or the bake succeeded.
static i32 bake_step(const toolchain* tc, const char* game_dir, b32 force) {
    if (!dir_exists(cat2(game_dir, "\\assets"))) return 0;
    const char* exe = bake_tool(tc);
    if (!exe) {
        out_line("{\"bake\":\"fail\",\"error\":\"bake_tool_compile_failed\",\"detail\":\"tools/bake does not compile (see above)\"}");
        return 1;
    }
    char* out_dir = cat3(tc->root, "\\out\\gen\\", path_name(game_dir));
    make_dirs(out_dir);
    const char* args[4] = { exe, game_dir, out_dir, "--force" };
    return run_process(args, force ? 4 : 3, 0, 0) == 0 ? 0 : 1;
}

static i32 command_bake(const toolchain* tc, const char* game_arg, b32 force) {
    char* game_dir = full_path(game_arg);
    if (!game_dir || !dir_exists(game_dir)) fail_json("game_dir_not_found", game_arg);
    if (!dir_exists(cat2(game_dir, "\\assets"))) fail_json("assets_not_found", slashes_forward(cat2(game_dir, "\\assets")));
    return bake_step(tc, game_dir, force);
}

// Copies out/gen/<game>/game.pak next to the game's exe when it differs (or removes a stale one
// when the game no longer has a pak). Returns 0 on success.
static i32 copy_pak(const toolchain* tc, const char* game, const char* out_dir) {
    char* source = cat3(tc->root, "\\out\\gen\\", cat2(game, "\\game.pak"));
    char* target = cat2(out_dir, "\\game.pak");
    i64 source_len = 0, target_len = 0;
    u8* data = file_exists(source) ? read_file(source, &source_len) : 0;
    if (!data) {
        if (file_exists(target)) DeleteFileW(wide(target));
        return 0;
    }
    u8* old = file_exists(target) ? read_file(target, &target_len) : 0;
    b32 same = old && target_len == source_len;
    for (i64 i = 0; same && i < source_len; i++) same = old[i] == data[i];
    if (same) return 0;
    return write_file(target, data, source_len) ? 0 : 1;
}

static i32 generate_shaders_web(const toolchain* tc);

// build shaders (task 3-02, the 3-01 friction entry): builds shader.exe when its sources changed,
// emits shaders/*.bsl, then the D3D11 header (d3dcompiler), the web header and the Vulkan header (3-04). One JSON line with
// each step's status ("built", "up_to_date", "fail").
static i32 command_shaders(const toolchain* tc) {
    i32 bsl_count = 0, shader_count = 0;
    shaders_status emitted = emit_shaders(tc, &EMIT_RUNTIME, &bsl_count);
    shaders_status d3d11 = emitted == SHADERS_FAILED ? SHADERS_FAILED : generate_shaders(tc, &SHADERS_RUNTIME, &shader_count);
    i32 web = d3d11 == SHADERS_FAILED ? 1 : generate_shaders_web(tc);
    i32 vulkan = d3d11 == SHADERS_FAILED ? 1 : generate_shaders_vulkan(tc, 0);
    b32 failed = d3d11 == SHADERS_FAILED || web != 0 || vulkan != 0;
    static const char* const names[3] = { "fail", "built", "up_to_date" };
    sbuf b = sb_make(1024);
    sb_put(&b, "{\"build\":"); sb_put_json(&b, failed ? "fail" : "ok");
    sb_put(&b, ",\"target\":\"shaders\",\"bsl\":"); sb_put_i64(&b, bsl_count);
    sb_put(&b, ",\"emit\":"); sb_put_json(&b, names[emitted]);
    sb_put(&b, ",\"d3d11\":"); sb_put_json(&b, names[d3d11]);
    sb_put(&b, ",\"web\":"); sb_put_json(&b, web == 0 ? "ok" : "fail");
    sb_put(&b, ",\"vulkan\":"); sb_put_json(&b, vulkan == 0 ? "ok" : "fail");
    sb_put(&b, ",\"shaders\":"); sb_put_i64(&b, shader_count);
    if (failed) sb_put(&b, ",\"error\":\"shader_compile_failed\"");
    sb_put(&b, ",\"out\":"); sb_put_json(&b, slashes_forward(cat2(tc->root, "\\out\\gen")));
    sb_put(&b, ",\"ms\":"); sb_put_i64(&b, elapsed_ms()); sb_put(&b, "}");
    out_line(b.buf);
    return failed ? 1 : 0;
}

// `agent`: a release build with BMF_AGENT=1 (--agent; out/<game>/win64-release-agent).
static i32 command_win64(const toolchain* tc, const char* config, const char* game_arg, b32 agent) {
    b32 release;
    if (cstr_eq(config, "debug")) release = 0;
    else if (cstr_eq(config, "release")) release = 1;
    else { usage(); return 1; }
    if (agent && !release) usage();   // debug builds always have the agent tools
    char* game_dir = full_path(game_arg);
    if (!game_dir || !dir_exists(game_dir)) fail_json("game_dir_not_found", game_arg);
    if (!file_exists(cat2(game_dir, "\\game.c"))) fail_json("game_c_not_found", cat2(game_dir, "\\game.c"));
    const char* game = path_name(game_dir);
    char* target_config = cat3("win64-", config, agent ? "-agent" : "");
    char* out_dir = cat3(tc->root, "\\out\\", cat3(game, "\\", target_config));
    char* gen_dir = cat3(tc->root, "\\out\\gen\\", cat3(game, "\\", target_config));
    const char* shaders = shaders_step(tc, "win64");
    if (!shaders) return 1;
    if (bake_step(tc, game_dir, 0) != 0) {   // assets.h must exist before the game compiles
        sbuf f = sb_make(1024);
        sb_put(&f, "{\"build\":\"fail\",\"target\":\"win64\",\"game\":"); sb_put_json(&f, game);
        sb_put(&f, ",\"error\":\"bake_failed\",\"ms\":"); sb_put_i64(&f, elapsed_ms()); sb_put(&f, "}");
        out_line(f.buf);
        return 1;
    }

    // Debug builds the exe first: the game DLL links against its import library (game.lib). The
    // debug exe does not include the game, so editing only the game leaves it up to date and the
    // DLL still rebuilds while a running game.exe keeps the exe locked (hot reload).
    binary_desc bins[2];
    i32 bin_count = 0;
    binary_desc exe = { BIN_RUNTIME_EXE, "runtime", release, game_dir, gen_dir, cat2(out_dir, "\\game.exe"), agent, 0 };
    bins[bin_count++] = exe;
    if (!release) {
        binary_desc dll = { BIN_GAME_DLL, "game_dll", 0, game_dir, gen_dir, cat2(out_dir, "\\game.dll"), 0, 0 };
        bins[bin_count++] = dll;
    }
    const char* status[2] = { "skipped", "skipped" };
    b32 failed = 0, any_built = 0;
    for (i32 i = 0; i < bin_count && !failed; i++) {
        build_status s = build_binary(tc, &bins[i]);
        status[i] = status_name(s);
        failed = s == BUILD_FAILED;
        any_built |= s == BUILD_BUILT;
    }
    if (!failed && copy_pak(tc, game, out_dir) != 0) fail_json("write_failed", slashes_forward(cat2(out_dir, "\\game.pak")));
    sbuf b = sb_make(8192);
    sb_put(&b, "{\"build\":"); sb_put(&b, failed ? "\"fail\"" : any_built ? "\"ok\"" : "\"up_to_date\"");
    sb_put(&b, ",\"target\":\"win64\",\"config\":"); sb_put_json(&b, config);
    if (agent) sb_put(&b, ",\"agent\":true");
    sb_put(&b, ",\"game\":"); sb_put_json(&b, game);
    sb_put(&b, ",\"ms\":"); sb_put_i64(&b, elapsed_ms());
    sb_put(&b, ",\"out\":"); sb_put_json(&b, slashes_forward(out_dir));
    sb_put(&b, ",\"shaders\":"); sb_put_json(&b, shaders);
    sb_put(&b, ",\"binaries\":{");
    for (i32 i = 0; i < bin_count; i++) {
        if (i) sb_put_char(&b, ',');
        sb_put_json(&b, bins[i].name); sb_put_char(&b, ':'); sb_put_json(&b, status[i]);
    }
    sb_put(&b, "}}");
    out_line(b.buf);
    return failed ? 1 : 0;
}

static i32 command_win64(const toolchain* tc, const char* config, const char* game_arg, b32 agent);

// ================================================================ wasm (task 1B-40)
// Reads one unsigned LEB128 number at data[*at] (bounded by len). Returns 0 when it runs past.
static b32 wasm_leb(const u8* data, i64 len, i64* at, u64* out) {
    u64 value = 0;
    for (i32 shift = 0; shift < 64; shift += 7) {
        if (*at >= len) return 0;
        u8 byte = data[(*at)++];
        value |= (u64)(byte & 0x7F) << shift;
        if (!(byte & 0x80)) { *out = value; return 1; }
    }
    return 0;
}

// Checks the import section of the module at `wasm_path`: the memory import "env.memory" plus
// only functions "env.<name>" listed in `imports_path` (one name per line). Writes the memory's
// page limits and the import count. Returns 0 when it passes, else 1 with the reason in *detail.
static i32 wasm_check(const char* wasm_path, const char* imports_path, sbuf* detail, u64* initial_pages, u64* maximum_pages, i32* import_count) {
    i64 len = 0, list_len = 0;
    u8* data = read_file(wasm_path, &len);
    char* list = (char*)read_file(imports_path, &list_len);
    *initial_pages = 0; *maximum_pages = 0; *import_count = 0;
    if (!data || len < 8 || data[0] != 0 || data[1] != 'a' || data[2] != 's' || data[3] != 'm') { sb_put(detail, "not a wasm module"); return 1; }
    if (!list) { sb_put(detail, "src/platform/web/imports.txt is missing"); return 1; }
    i64 at = 8;
    b32 memory_seen = 0;
    while (at < len) {
        u8 id = data[at++];
        u64 size = 0;
        if (!wasm_leb(data, len, &at, &size) || size > (u64)(len - at)) { sb_put(detail, "truncated section"); return 1; }
        i64 end = at + (i64)size;
        if (id != 2) { at = end; continue; }
        u64 count = 0;
        if (!wasm_leb(data, end, &at, &count)) { sb_put(detail, "truncated import section"); return 1; }
        for (u64 i = 0; i < count; i++) {
            u64 module_len = 0, field_len = 0;
            if (!wasm_leb(data, end, &at, &module_len) || module_len > (u64)(end - at)) { sb_put(detail, "truncated import"); return 1; }
            const u8* module = data + at; at += (i64)module_len;
            if (!wasm_leb(data, end, &at, &field_len) || field_len > (u64)(end - at)) { sb_put(detail, "truncated import"); return 1; }
            const u8* field = data + at; at += (i64)field_len;
            if (at >= end) { sb_put(detail, "truncated import"); return 1; }
            u8 kind = data[at++];
            sbuf name = sb_make((i32)(module_len + field_len + 2));
            for (u64 k = 0; k < module_len; k++) sb_put_char(&name, (char)module[k]);
            sb_put_char(&name, '.');
            for (u64 k = 0; k < field_len; k++) sb_put_char(&name, (char)field[k]);
            u64 skip = 0;
            b32 allowed = 0;
            if (kind == 0) {   // function: type index
                if (!wasm_leb(data, end, &at, &skip)) { sb_put(detail, "truncated import"); return 1; }
                if (module_len == 3 && module[0] == 'e' && module[1] == 'n' && module[2] == 'v') {
                    // Listed in imports.txt?
                    i64 line_start = 0;
                    for (i64 c = 0; c <= list_len && !allowed; c++) {
                        if (c < list_len && list[c] != '\n' && list[c] != '\r') continue;
                        i64 line_len = c - line_start;
                        if (line_len == (i64)field_len) {
                            b32 same = 1;
                            for (u64 k = 0; k < field_len && same; k++) same = (u8)list[line_start + (i64)k] == field[k];
                            allowed = same;
                        }
                        line_start = c + 1;
                    }
                }
            } else if (kind == 2) {   // memory: limits
                if (at >= end) { sb_put(detail, "truncated import"); return 1; }
                u8 flags = data[at++];
                if (!wasm_leb(data, end, &at, initial_pages)) { sb_put(detail, "truncated memory limits"); return 1; }
                if ((flags & 1) && !wasm_leb(data, end, &at, maximum_pages)) { sb_put(detail, "truncated memory limits"); return 1; }
                allowed = cstr_eq(name.buf, "env.memory") && (flags & 1) && !(flags & 2);
                memory_seen = 1;
            } else {
                sb_put(detail, "unexpected import kind (table or global): "); sb_put(detail, name.buf);
                return 1;
            }
            if (!allowed) {
                sb_put(detail, "import not declared in src/platform/web/imports.txt: "); sb_put(detail, name.buf);
                return 1;
            }
            (*import_count)++;
        }
        at = end;
    }
    if (!memory_seen) { sb_put(detail, "the module does not import env.memory (link with --import-memory)"); return 1; }
    return 0;
}

// Copies `source` to `target` with each "{{KEY}}" replaced (keys[i] -> values[i]). Returns 0 on success.
static i32 write_template(const char* source, const char* target, const char* const* keys, const char* const* values, i32 count) {
    i64 len = 0;
    char* text = (char*)read_file(source, &len);
    if (!text) return 1;
    sbuf out = sb_make((i32)len + 4096);
    for (i64 i = 0; i < len; i++) {
        b32 replaced = 0;
        for (i32 k = 0; k < count && !replaced; k++) {
            const char* key = keys[k];
            i32 key_len = cstr_len(key);
            if (i + key_len + 4 > len || text[i] != '{' || text[i + 1] != '{') continue;
            b32 same = text[i + 2 + key_len] == '}' && text[i + 3 + key_len] == '}';
            for (i32 c = 0; c < key_len && same; c++) same = text[i + 2 + c] == key[c];
            if (!same) continue;
            sb_put(&out, values[k]);
            i += key_len + 3;
            replaced = 1;
        }
        if (!replaced) sb_put_char(&out, text[i]);
    }
    return write_file(target, out.buf, out.len) ? 0 : 1;
}

// The web's shaders (tasks 1B-40, 1B-42; 3-03): out/gen/shaders_web.h with the same enum
// bmf_shader_id as shaders_d3d11.h and the WGSL source of each shader (out/gen/shaders/wgsl/
// <name>.wgsl from shaders/<name>.bsl, emit_shaders; compiled by the browser). Writes the header
// only when its text changes. Returns 0 on success.
static i32 generate_shaders_web(const toolchain* tc) {
    static const char* const wgsl_ext[] = { ".wgsl", 0 };
    char* items[256];
    path_list generated = { items, 0, 256 };
    list_files(&generated, cat2(tc->root, "\\out\\gen\\shaders\\wgsl"), wgsl_ext);
    sort_paths(&generated);
    i32 count = generated.count;
    char* names[256];
    for (i32 i = 0; i < count; i++) names[i] = shader_name_of(items[i], "");
    sbuf out = sb_make(256 * 1024);
    sb_put(&out, "// Generated by build.c from out/gen/shaders/wgsl/*.wgsl (shader.exe from the .bsl files, tasks 1B-40, 1B-42, 3-02). Do not edit.\n");
    sb_put(&out, "// Shader ids in name order (the same enum as shaders_d3d11.h) and each shader's WGSL source.\n");
    sb_put(&out, "#ifndef BMF_SHADERS_WEB_H\n#define BMF_SHADERS_WEB_H\n\n#ifndef BMF_SHADER_ID_ENUM\n#define BMF_SHADER_ID_ENUM\ntypedef enum bmf_shader_id {\n");
    for (i32 i = 0; i < count; i++) {
        sb_put(&out, "    "); sb_put_shader_enum(&out, "BMF_SHADER_", names[i]);
        sb_put(&out, " = "); sb_put_i64(&out, i); sb_put(&out, ",\n");
    }
    sb_put(&out, "    BMF_SHADER_COUNT = "); sb_put_i64(&out, count); sb_put(&out, ",\n} bmf_shader_id;\n#endif\n\n");
    sb_put(&out, "static const char* const gpu_webgpu_shader_names[BMF_SHADER_COUNT] = {\n");
    for (i32 i = 0; i < count; i++) { sb_put(&out, "    "); sb_put_json(&out, names[i]); sb_put(&out, ",\n"); }
    sb_put(&out, "};\n\nstatic const char* const gpu_webgpu_shader_sources[BMF_SHADER_COUNT] = {\n");
    for (i32 i = 0; i < count; i++) {
        i64 len = 0;
        char* text = (char*)read_file(items[i], &len);
        if (!text) fail_json("read_failed", items[i]);
        sb_put(&out, "    \"");
        for (i64 k = 0; k < len; k++) {
            char c = text[k];
            if (c == '\r') continue;
            if (c == '\n') { sb_put(&out, "\\n\"\n    \""); continue; }
            if (c == '\"' || c == '\\') sb_put_char(&out, '\\');
            sb_put_char(&out, c);
        }
        sb_put(&out, "\",\n");
    }
    sb_put(&out, "};\n\n#endif\n");
    char* path = cat2(tc->root, "\\out\\gen\\shaders_web.h");
    i64 old_len = 0;
    char* old = file_exists(path) ? (char*)read_file(path, &old_len) : 0;
    if (old && old_len == out.len && cstr_eq(old, out.buf)) return 0;
    make_dirs(cat2(tc->root, "\\out\\gen"));
    return write_file(path, out.buf, out.len) ? 0 : 1;
}

// Release copies of bmf_web.js lose whole-line comments, blank lines and indentation (task 1B-41):
// a line-based strip that never touches code (no tokenizer, so a "//" inside a line stays).
static sbuf web_js_strip(const u8* js, i64 len) {
    sbuf out = sb_make((i32)len + 1);
    i64 at = 0;
    while (at < len) {
        i64 end = at;
        while (end < len && js[end] != '\n') end++;
        i64 start = at;
        while (start < end && (js[start] == ' ' || js[start] == '\t' || js[start] == '\r')) start++;
        i64 stop = end;
        while (stop > start && (js[stop - 1] == ' ' || js[stop - 1] == '\t' || js[stop - 1] == '\r')) stop--;
        b32 comment = stop - start >= 2 && js[start] == '/' && js[start + 1] == '/';
        if (stop > start && !comment) {
            for (i64 i = start; i < stop; i++) sb_put_char(&out, (char)js[i]);
            sb_put_char(&out, '\n');
        }
        at = end + 1;
    }
    return out;
}

// build wasm debug|release <game_dir>: out/<game>/wasm-<config>/ with game.wasm, index.html (from
// src/platform/web/index.html), bmf_web.js and game.pak (when the game has assets). The game is
// linked into the module. The import check runs on every call, also when the module is up to date.
static i32 command_wasm(const toolchain* tc, const char* config, const char* game_arg, b32 agent) {
    b32 release;
    if (cstr_eq(config, "debug")) release = 0;
    else if (cstr_eq(config, "release")) release = 1;
    else { usage(); return 1; }
    if (agent && !release) usage();   // debug builds always have the agent tools
    char* game_dir = full_path(game_arg);
    if (!game_dir || !dir_exists(game_dir)) fail_json("game_dir_not_found", game_arg);
    if (!file_exists(cat2(game_dir, "\\game.c"))) fail_json("game_c_not_found", cat2(game_dir, "\\game.c"));
    const char* game = path_name(game_dir);
    char* target_config = cat3("wasm-", config, agent ? "-agent" : "");
    char* out_dir = cat3(tc->root, "\\out\\", cat3(game, "\\", target_config));
    char* gen_dir = cat3(tc->root, "\\out\\gen\\", cat3(game, "\\", target_config));
    sbuf f = sb_make(4096);
    sb_put(&f, "{\"build\":\"fail\",\"target\":\"wasm\",\"config\":"); sb_put_json(&f, config);
    sb_put(&f, ",\"game\":"); sb_put_json(&f, game);
    if (bake_step(tc, game_dir, 0) != 0) {
        sb_put(&f, ",\"error\":\"bake_failed\",\"ms\":"); sb_put_i64(&f, elapsed_ms()); sb_put(&f, "}");
        out_line(f.buf);
        return 1;
    }
    i32 bsl_count = 0;
    if (emit_shaders(tc, &EMIT_RUNTIME, &bsl_count) == SHADERS_FAILED) {
        sb_put(&f, ",\"error\":\"shader_compile_failed\",\"ms\":"); sb_put_i64(&f, elapsed_ms()); sb_put(&f, "}");
        out_line(f.buf);
        return 1;
    }
    if (generate_shaders_web(tc) != 0) fail_json("write_failed", slashes_forward(cat2(tc->root, "\\out\\gen\\shaders_web.h")));
    binary_desc module = { BIN_RUNTIME_EXE, "runtime", release, game_dir, gen_dir, cat2(out_dir, "\\game.wasm"), agent, TARGET_WASM };
    build_status s = build_binary(tc, &module);
    if (s == BUILD_FAILED) {
        sb_put(&f, ",\"error\":\"compile_failed\",\"ms\":"); sb_put_i64(&f, elapsed_ms()); sb_put(&f, "}");
        out_line(f.buf);
        return 1;
    }
    char* web_dir = cat2(tc->root, "\\src\\platform\\web");
    sbuf detail = sb_make(1024);
    u64 initial_pages = 0, maximum_pages = 0;
    i32 import_count = 0;
    if (wasm_check(module.out_file, cat2(web_dir, "\\imports.txt"), &detail, &initial_pages, &maximum_pages, &import_count) != 0) {
        sb_put(&f, ",\"error\":\"wasm_imports\",\"detail\":"); sb_put_json(&f, detail.buf);
        sb_put(&f, ",\"ms\":"); sb_put_i64(&f, elapsed_ms()); sb_put(&f, "}");
        out_line(f.buf);
        return 1;
    }
    sbuf initial = sb_make(32), maximum = sb_make(32);
    sb_put_i64(&initial, (i64)initial_pages);
    sb_put_i64(&maximum, (i64)maximum_pages);
    const char* keys[3] = { "GAME", "MEMORY_INITIAL_PAGES", "MEMORY_MAXIMUM_PAGES" };
    const char* values[3] = { game, initial.buf, maximum.buf };
    i64 js_len = 0;
    u8* js = read_file(cat2(web_dir, "\\bmf_web.js"), &js_len);
    sbuf stripped = { 0, 0, 0 };
    if (js && release) stripped = web_js_strip(js, js_len);
    if (write_template(cat2(web_dir, "\\index.html"), cat2(out_dir, "\\index.html"), keys, values, 3) != 0 || !js ||
        !write_file(cat2(out_dir, "\\bmf_web.js"), release ? (const u8*)stripped.buf : js, release ? stripped.len : js_len))
        fail_json("write_failed", slashes_forward(out_dir));
    if (copy_pak(tc, game, out_dir) != 0) fail_json("write_failed", slashes_forward(cat2(out_dir, "\\game.pak")));
    i64 wasm_bytes = 0;
    read_file(module.out_file, &wasm_bytes);
    sbuf b = sb_make(4096);
    sb_put(&b, "{\"build\":"); sb_put(&b, s == BUILD_BUILT ? "\"ok\"" : "\"up_to_date\"");
    sb_put(&b, ",\"target\":\"wasm\",\"config\":"); sb_put_json(&b, config);
    if (agent) sb_put(&b, ",\"agent\":true");
    sb_put(&b, ",\"game\":"); sb_put_json(&b, game);
    sb_put(&b, ",\"ms\":"); sb_put_i64(&b, elapsed_ms());
    sb_put(&b, ",\"out\":"); sb_put_json(&b, slashes_forward(out_dir));
    sb_put(&b, ",\"wasm_bytes\":"); sb_put_i64(&b, wasm_bytes);
    sb_put(&b, ",\"imports\":"); sb_put_i64(&b, import_count);
    sb_put(&b, ",\"memory_pages\":{\"initial\":"); sb_put_i64(&b, (i64)initial_pages);
    sb_put(&b, ",\"maximum\":"); sb_put_i64(&b, (i64)maximum_pages); sb_put(&b, "}");
    sb_put(&b, ",\"binaries\":{\"runtime\":"); sb_put_json(&b, status_name(s)); sb_put(&b, "}}");
    out_line(b.buf);
    return 0;
}

// ================================================================ linux64 (task 3-21)
// `build linux64 debug|release <game_dir> [--agent]`: out/<game>/linux64-<config>/game (plus
// game.so in debug), cross-built here with clang and ld.lld (flags: FLAGS_LINUX64 above) and run
// in WSL2 (wsl_run). The recipe is spike 3-20's (docs/spikes/linux-elf.md).

// The import list (src/platform/linux/linux_imports.txt): one line per soname, in DT_NEEDED order,
// `<soname> <version> [<symbol> ...]`; '#' starts a comment line.
enum { LINUX_IMPORT_MAX_LINES = 8, LINUX_IMPORT_MAX_SYMBOLS = 64 };   // 64: libandroid.so has 38 (task 3-32b)
typedef struct linux_import_line {
    char* soname;
    char* version;
    char* symbols[LINUX_IMPORT_MAX_SYMBOLS];
    i32 symbol_count;
} linux_import_line;

// Splits an import list: linux64's, or android-arm64's of the same shape (task 3-31; its second
// word names the binaries instead of a version). `name` (linux, android) prefixes the error codes.
// Returns the line count, or -1 after printing why (one JSON line).
static i32 import_list_read(const toolchain* tc, const char* relative_path, const char* name, linux_import_line* lines, i64* out_len, u64* out_hash) {
    char* path = cat2(tc->root, relative_path);
    char* invalid = cat3("{\"build\":\"fail\",\"error\":\"", name, "_imports_invalid\",\"detail\":");
    i64 len = 0;
    char* text = (char*)read_file(path, &len);
    if (!text) { out_line(cat3(cat3("{\"build\":\"fail\",\"error\":\"", name, "_imports_missing\",\"detail\":\""), slashes_forward(relative_path + 1), "\"}")); return -1; }
    if (out_len) *out_len = len;
    if (out_hash) *out_hash = hash_bytes(HASH_SEED, text, len);
    i32 count = 0;
    char* c = text;
    while (*c) {
        char* line_end = c;
        while (*line_end && *line_end != '\n') line_end++;
        char saved = *line_end;
        *line_end = 0;
        char* words[2 + LINUX_IMPORT_MAX_SYMBOLS];
        i32 word_count = 0;
        if (*c != '#') {
            for (char* w = c; *w;) {
                while (*w == ' ' || *w == '\t' || *w == '\r') *w++ = 0;
                if (!*w) break;
                if (word_count == 2 + LINUX_IMPORT_MAX_SYMBOLS) { out_line(cat2(invalid, "\"more than 64 symbols on one line\"}")); return -1; }
                words[word_count++] = w;
                while (*w && *w != ' ' && *w != '\t' && *w != '\r') w++;
            }
        }
        if (word_count == 1 || (word_count >= 2 && count == LINUX_IMPORT_MAX_LINES)) {
            out_line(cat2(invalid, "\"a line is <soname> <version or binaries> [<symbol> ...], at most 8 lines\"}"));
            return -1;
        }
        if (word_count >= 2) {
            for (i32 i = 0; i < count; i++) {
                if (cstr_eq(lines[i].soname, words[0])) {
                    out_line(cat3(invalid, cat2("\"soname listed twice: ", words[0]), "\"}"));
                    return -1;
                }
            }
            linux_import_line* l = &lines[count++];
            l->soname = words[0];
            l->version = words[1];
            l->symbol_count = word_count - 2;
            for (i32 i = 2; i < word_count; i++) l->symbols[i - 2] = words[i];
        }
        if (!saved) break;
        c = line_end + 1;
    }
    return count;
}

static i32 linux_imports_read(const toolchain* tc, linux_import_line* lines, i64* out_len, u64* out_hash) {
    return import_list_read(tc, "\\src\\platform\\linux\\linux_imports.txt", "linux", lines, out_len, out_hash);
}

static char* llvm_tool(const toolchain* tc, const char* name) { return cat3(path_dir(tc->clang), "\\", cat2(name, ".exe")); }

// The symbol version a linux_imports.txt line names, for the target: the list is written with
// x86_64's glibc baseline GLIBC_2.2.5, which is GLIBC_2.17 on aarch64 (glibc's first aarch64
// release; the same symbols, task 3-36). Other versions are the same on both.
static const char* linux_import_version(const char* version, b32 arm64) {
    return arm64 && cstr_eq(version, "GLIBC_2.2.5") ? "GLIBC_2.17" : version;
}

// The link stubs (D-03 as amended by A-16; R1: generated from our own list): per soname a C file
// with `void <symbol>(void) {}` per symbol and a version script `<version> { global: ...; local: *; };`
// linked by clang/ld.lld with -shared -soname into out/gen/linux64/stubs/<soname> (linux-arm64:
// out/gen/linux-arm64/stubs, task 3-36). Rebuilt only when the list or the clang version changed
// (a stamp). Writes the stub paths in DT_NEEDED order into out[0..cap) and returns their count,
// or -1 after printing why.
static i32 linux_stubs(const toolchain* tc, b32 arm64, char** out, i32 cap) {
    linux_import_line lines[LINUX_IMPORT_MAX_LINES];
    u64 list_hash = 0;
    i32 count = linux_imports_read(tc, lines, 0, &list_hash);
    if (count < 0) return -1;
    if (count > cap) fail_json("linux_imports_invalid", "too many sonames");
    char* dir = cat2(tc->root, arm64 ? "\\out\\gen\\linux-arm64\\stubs" : "\\out\\gen\\linux64\\stubs");
    b32 all_exist = 1;
    for (i32 i = 0; i < count; i++) {
        out[i] = cat3(dir, "\\", lines[i].soname);
        all_exist &= file_exists(out[i]);
    }
    sbuf stamp = sb_make(64);
    sb_put_hex64(&stamp, hash_cstr(list_hash, tc->clang_version));
    char* stamp_path = cat2(dir, "\\stubs.stamp");
    i64 old_len = 0;
    char* old = file_exists(stamp_path) ? (char*)read_file(stamp_path, &old_len) : 0;
    if (all_exist && old && cstr_eq(old, stamp.buf)) return count;
    make_dirs(dir);
    DeleteFileW(wide(stamp_path));
    for (i32 i = 0; i < count; i++) {
        const linux_import_line* l = &lines[i];
        sbuf c = sb_make(4096), map = sb_make(4096);
        sb_put(&c, "// Generated by build.c from src/platform/linux/linux_imports.txt: a link stub (no code runs). Do not edit.\n");
        sb_put(&map, linux_import_version(l->version, arm64)); sb_put(&map, " {\n");
        if (l->symbol_count) sb_put(&map, "  global:\n");
        for (i32 s = 0; s < l->symbol_count; s++) {
            sb_put(&c, "void "); sb_put(&c, l->symbols[s]); sb_put(&c, "(void);\nvoid "); sb_put(&c, l->symbols[s]); sb_put(&c, "(void) {}\n");
            sb_put(&map, "    "); sb_put(&map, l->symbols[s]); sb_put(&map, ";\n");
        }
        sb_put(&map, "  local: *;\n};\n");
        char* c_path = cat3(dir, "\\", cat2(l->soname, ".c"));
        char* map_path = cat3(dir, "\\", cat2(l->soname, ".map"));
        if (!write_file(c_path, c.buf, c.len) || !write_file(map_path, map.buf, map.len)) fail_json("write_failed", slashes_forward(dir));
        const char* args[] = { tc->clang, arm64 ? "--target=aarch64-linux-gnu" : "--target=x86_64-linux-gnu", "-fuse-ld=lld", "-ffreestanding", "-nostdlib", "-fPIC", "-O1", "-shared",
                               cat2("-Wl,-soname,", l->soname), cat2("-Wl,--version-script,", slashes_forward(map_path)), "-Wl,--hash-style=gnu",
                               "-Wl,--build-id=none", slashes_forward(c_path), "-o", slashes_forward(out[i]) };
        if (run_process(args, (i32)(sizeof args / sizeof args[0]), 0, 0) != 0) {
            out_line(cat3("{\"build\":\"fail\",\"error\":\"linux_stub_failed\",\"detail\":", "\"the stub link failed (clang lines above)\"", "}"));
            return -1;
        }
    }
    if (!write_file(stamp_path, stamp.buf, stamp.len)) fail_json("write_failed", stamp_path);
    return count;
}

// What linux_check reads from an ELF file, through llvm-readobj and llvm-nm (the toolchain's).
enum { LINUX_ELF_MAX_SYMBOLS = 8192, LINUX_ELF_MAX_NEEDED = 16 };
typedef struct linux_elf {
    char* interpreter;   // PT_INTERP's path, "" when there is none
    char* soname;        // DT_SONAME, "" when there is none
    char* needed[LINUX_ELF_MAX_NEEDED];
    i32 needed_count;
    b32 textrel;         // DT_TEXTREL, or TEXTREL in DT_FLAGS
    char** undefined;    // dynamic symbols the file imports: "name@version" or "name"
    i32 undefined_count;
    char** exported;     // dynamic symbols the file defines
    i32 exported_count;
} linux_elf;

// Splits llvm-nm output lines ("<address> <type> <name>" or "<spaces> U <name>") into names.
static i32 linux_nm_names(char* text, char** out, i32 cap) {
    i32 count = 0;
    for (char* c = text; *c;) {
        char* end = c;
        while (*end && *end != '\n') end++;
        char saved = *end;
        *end = 0;
        char* last = 0;
        b32 note = contains(c, "no symbols") || starts_with(c, "llvm-nm");   // "llvm-nm: <file>: no symbols" for a file without any
        for (char* w = c; *w && !note; w++) if ((w == c || w[-1] == ' ') && *w != ' ' && *w != '\r') last = w;
        if (last && last != c) {   // a name after the type letter (the first word is never the name)
            for (char* r = last; *r; r++) if (*r == '\r') *r = 0;
            if (count < cap) out[count++] = last;
        }
        if (!saved) break;
        c = end + 1;
    }
    return count;
}

// Text between `[` and `]` after `marker` on the line at `line` ("" when missing).
static char* linux_bracketed(const char* line) {
    const char* open = line;
    while (*open && *open != '\n' && *open != '[') open++;
    if (*open != '[') return cat2("", "");
    const char* close = open + 1;
    while (*close && *close != ']' && *close != '\n') close++;
    sbuf b = sb_make((i32)(close - open) + 1);
    sb_put_n(&b, open + 1, (i32)(close - open - 1));
    return b.buf;
}

// Reads the facts of `path`. Returns 0, or 1 when a tool failed (detail appended to `problems`).
static i32 linux_elf_read(const toolchain* tc, const char* path, linux_elf* e, sbuf* problems) {
    static char text[4 << 20];
    bmf_memset(e, 0, sizeof *e);
    e->interpreter = "";
    e->soname = "";
    char* readobj = llvm_tool(tc, "llvm-readobj");
    char* nm = llvm_tool(tc, "llvm-nm");
    const char* dynamic_args[3] = { readobj, "--dynamic-table", path };
    if (run_process(dynamic_args, 3, text, (i32)sizeof text) != 0) { sb_put(problems, "llvm-readobj --dynamic-table failed; "); return 1; }
    for (const char* c = text; *c; c++) {
        if (c != text && c[-1] != '\n') continue;
        if (contains_before_newline(c, " NEEDED ") && e->needed_count < LINUX_ELF_MAX_NEEDED) e->needed[e->needed_count++] = linux_bracketed(c);
        if (contains_before_newline(c, " SONAME ")) e->soname = linux_bracketed(c);
        if (contains_before_newline(c, "TEXTREL")) e->textrel = 1;
    }
    // .interp holds the PT_INTERP path ("[     0] /lib64/..."); a shared library has none (the
    // tool then warns and prints no string line).
    const char* interp_args[3] = { readobj, "--string-dump=.interp", path };
    run_process(interp_args, 3, text, (i32)sizeof text);
    for (const char* c = text; *c; c++) {
        if ((c == text || c[-1] == '\n') && starts_with(c, "[") && contains_before_newline(c, "]")) {
            const char* at = c;
            while (*at != ']') at++;
            at++;
            while (*at == ' ') at++;
            sbuf b = sb_make(256);
            while (*at && *at != '\n' && *at != '\r') sb_put_char(&b, *at++);
            e->interpreter = b.buf;
            break;
        }
    }
    e->undefined = (char**)push(LINUX_ELF_MAX_SYMBOLS * (i64)sizeof(char*));
    e->exported = (char**)push(LINUX_ELF_MAX_SYMBOLS * (i64)sizeof(char*));
    const char* undefined_args[4] = { nm, "-D", "--undefined-only", path };
    if (run_process(undefined_args, 4, text, (i32)sizeof text) != 0) { sb_put(problems, "llvm-nm -D --undefined-only failed; "); return 1; }
    e->undefined_count = linux_nm_names(cat2(text, ""), e->undefined, LINUX_ELF_MAX_SYMBOLS);
    const char* defined_args[4] = { nm, "-D", "--defined-only", path };
    if (run_process(defined_args, 4, text, (i32)sizeof text) != 0) { sb_put(problems, "llvm-nm -D --defined-only failed; "); return 1; }
    e->exported_count = linux_nm_names(cat2(text, ""), e->exported, LINUX_ELF_MAX_SYMBOLS);
    return 0;
}

// The rules every linux64 binary must meet (task 3-21), checked after every build and by the
// linux_elf host check. Appends one "<what>; " per problem to `problems`; returns the count.
// - exe: PT_INTERP is /lib64/ld-linux-x86-64.so.2; DT_NEEDED is exactly the import list's
//   sonames in order; every undefined dynamic symbol is `<symbol>@<version>` of that list; no
//   TEXTREL; it exports bmf_* only (debug: the engine for game.so; release: nothing). An exported
//   memcpy would interpose glibc's in every system library loaded later.
// linux-arm64 (`arm64`, task 3-36): the same rules with PT_INTERP /lib/ld-linux-aarch64.so.1 and
// the versions of linux_import_version.
// - game.so (`exe_exports` = the debug exe's facts): no PT_INTERP, no DT_NEEDED, soname game.so,
//   no TEXTREL, it exports bmf_* only, and it imports only functions the exe exports (unversioned).
static i32 linux_elf_problems(const linux_elf* e, b32 shared, b32 arm64, const linux_import_line* lines, i32 line_count, const linux_elf* exe_exports, sbuf* problems) {
    const char* interpreter = arm64 ? LINUX_ARM64_INTERPRETER : LINUX64_INTERPRETER;   // linux-arm64: task 3-36
    i32 count = 0;
    if (shared) {
        if (e->interpreter[0]) { sb_put(problems, cat3("PT_INTERP ", e->interpreter, " in a shared library; ")); count++; }
        if (e->needed_count) { sb_put(problems, cat3("DT_NEEDED ", e->needed[0], " in game.so (it needs nothing); ")); count++; }
        if (!cstr_eq(e->soname, "game.so")) { sb_put(problems, cat3("soname \"", e->soname, "\" is not game.so; ")); count++; }
    } else {
        if (!cstr_eq(e->interpreter, interpreter)) { sb_put(problems, cat3("PT_INTERP \"", e->interpreter, "\" (expected " ) ); sb_put(problems, interpreter); sb_put(problems, "); "); count++; }
        b32 same = e->needed_count == line_count;
        for (i32 i = 0; same && i < line_count; i++) same = cstr_eq(e->needed[i], lines[i].soname);
        if (!same) {
            sb_put(problems, "DT_NEEDED is");
            for (i32 i = 0; i < e->needed_count; i++) { sb_put(problems, " "); sb_put(problems, e->needed[i]); }
            sb_put(problems, " (expected");
            for (i32 i = 0; i < line_count; i++) { sb_put(problems, " "); sb_put(problems, lines[i].soname); }
            sb_put(problems, "); ");
            count++;
        }
    }
    if (e->textrel) { sb_put(problems, "TEXTREL (text relocations); "); count++; }
    for (i32 u = 0; u < e->undefined_count; u++) {
        const char* name = e->undefined[u];
        b32 allowed = 0;
        if (shared) {
            for (i32 x = 0; exe_exports && !allowed && x < exe_exports->exported_count; x++) allowed = cstr_eq(name, exe_exports->exported[x]);
        } else {
            for (i32 l = 0; !allowed && l < line_count; l++)
                for (i32 s = 0; !allowed && s < lines[l].symbol_count; s++)
                    allowed = cstr_eq(name, cat3(lines[l].symbols[s], "@", linux_import_version(lines[l].version, arm64)));
        }
        if (!allowed) {
            sb_put(problems, shared ? "imports " : "imports ");
            sb_put(problems, name);
            sb_put(problems, shared ? " (not exported by the debug exe); " : " (not in src/platform/linux/linux_imports.txt); ");
            count++;
        }
    }
    for (i32 x = 0; x < e->exported_count; x++) {
        if (starts_with(e->exported[x], "bmf_")) continue;
        sb_put(problems, cat3("exports ", e->exported[x], " (only bmf_* may be exported); "));
        count++;
    }
    return count;
}

// Runs linux_elf_problems on a built binary (the exe's facts are read for game.so). Returns 0
// when it passes; otherwise prints one {"build":"fail",...,"error":"linux_elf"} line.
static i32 linux_check(const toolchain* tc, const char* path, b32 shared, b32 arm64, const char* exe_path, i32* undefined_count, i32* exported_count) {
    linux_import_line lines[LINUX_IMPORT_MAX_LINES];
    i32 line_count = linux_imports_read(tc, lines, 0, 0);
    if (line_count < 0) return 1;
    sbuf problems = sb_make(64 * 1024);
    linux_elf e, exe;
    i32 failed = linux_elf_read(tc, path, &e, &problems);
    if (!failed && shared) failed = linux_elf_read(tc, exe_path, &exe, &problems);
    if (!failed) failed = linux_elf_problems(&e, shared, arm64, lines, line_count, shared ? &exe : 0, &problems) != 0;
    if (undefined_count) *undefined_count = e.undefined_count;
    if (exported_count) *exported_count = e.exported_count;
    if (!failed) return 0;
    sbuf b = sb_make(problems.len + 1024);
    sb_put(&b, arm64 ? "{\"build\":\"fail\",\"target\":\"linux-arm64\",\"error\":\"linux_elf\",\"file\":" : "{\"build\":\"fail\",\"target\":\"linux64\",\"error\":\"linux_elf\",\"file\":"); sb_put_json(&b, slashes_forward(path));
    sb_put(&b, ",\"detail\":"); sb_put_json(&b, problems.buf); sb_put(&b, "}");
    out_line(b.buf);
    return 1;
}

// The linux64 shader headers (task 3-27; 3-21 to 3-26 had the null backend and an ids-only
// header): shader.exe's SPIR-V for shaders/*.bsl into out/gen/shaders_vulkan.h (the ids and the
// Vulkan backend's modules) and, for the test runner (`tests`), tests/shaders/*.bsl into
// out/gen/test_shaders_vulkan.h. No d3dcompiler: emit_shaders and generate_shaders_vulkan only.
// Returns 0 on success (errors printed as shader_error lines).
static i32 linux_shaders(const toolchain* tc, b32 tests) {
    i32 count = 0;
    if (emit_shaders(tc, &EMIT_RUNTIME, &count) == SHADERS_FAILED) return 1;
    if (tests && emit_shaders(tc, &EMIT_TESTS, &count) == SHADERS_FAILED) return 1;
    if (generate_shaders_vulkan(tc, 0) != 0) return 1;
    if (tests && generate_shaders_vulkan(tc, 1) != 0) return 1;
    return 0;
}

// `agent`: a release build with BMF_AGENT=1 (--agent; out/<game>/linux64-release-agent).
// `build linux-arm64 debug|release <game_dir> [--agent]` (task 3-36) is the same recipe for
// aarch64 (TARGET_LINUX_ARM64): out/<game>/linux-arm64-<config>/game (+ game.so in debug).
static i32 command_linux(const toolchain* tc, binary_target target, const char* config, const char* game_arg, b32 agent) {
    b32 arm64 = target == TARGET_LINUX_ARM64;
    const char* target_name = arm64 ? "linux-arm64" : "linux64";
    b32 release;
    if (cstr_eq(config, "debug")) release = 0;
    else if (cstr_eq(config, "release")) release = 1;
    else { usage(); return 1; }
    if (agent && !release) usage();   // debug builds always have the agent tools
    char* game_dir = full_path(game_arg);
    if (!game_dir || !dir_exists(game_dir)) fail_json("game_dir_not_found", game_arg);
    if (!file_exists(cat2(game_dir, "\\game.c"))) fail_json("game_c_not_found", cat2(game_dir, "\\game.c"));
    const char* game = path_name(game_dir);
    char* target_config = cat3(cat2(target_name, "-"), config, agent ? "-agent" : "");
    char* out_dir = cat3(tc->root, "\\out\\", cat3(game, "\\", target_config));
    char* gen_dir = cat3(tc->root, "\\out\\gen\\", cat3(game, "\\", target_config));
    sbuf f = sb_make(4096);
    sb_put(&f, "{\"build\":\"fail\",\"target\":"); sb_put_json(&f, target_name); sb_put(&f, ",\"config\":"); sb_put_json(&f, config);
    sb_put(&f, ",\"game\":"); sb_put_json(&f, game);
    const char* error = 0;
    char* stubs[16];
    if (bake_step(tc, game_dir, 0) != 0) error = "bake_failed";   // assets.h must exist before the game compiles
    else if (linux_shaders(tc, 0) != 0) error = "shader_compile_failed";
    else if (linux_stubs(tc, arm64, stubs, 16) < 0) error = "linux_stub_failed";
    if (error) {
        sb_put(&f, ",\"error\":"); sb_put_json(&f, error); sb_put(&f, ",\"ms\":"); sb_put_i64(&f, elapsed_ms()); sb_put(&f, "}");
        out_line(f.buf);
        return 1;
    }
    // Debug: the exe first, then game.so, which linux_check matches against the exe's exports.
    binary_desc bins[2];
    i32 bin_count = 0;
    binary_desc exe = { BIN_RUNTIME_EXE, "runtime", release, game_dir, gen_dir, cat2(out_dir, "\\game"), agent, target };
    bins[bin_count++] = exe;
    if (!release) {
        binary_desc so = { BIN_GAME_DLL, "game_so", 0, game_dir, gen_dir, cat2(out_dir, "\\game.so"), 0, target };
        bins[bin_count++] = so;
    }
    const char* status[2] = { "skipped", "skipped" };
    b32 failed = 0, any_built = 0;
    i32 undefined[2] = { 0, 0 }, exported[2] = { 0, 0 };
    for (i32 i = 0; i < bin_count && !failed; i++) {
        build_status s = build_binary(tc, &bins[i]);
        status[i] = status_name(s);
        failed = s == BUILD_FAILED;
        any_built |= s == BUILD_BUILT;
        // Checked on every command, built or not (like wasm_check): a binary that fails stays
        // reported until the cause is fixed.
        if (!failed && linux_check(tc, bins[i].out_file, i == 1, arm64, bins[0].out_file, &undefined[i], &exported[i]) != 0) { failed = 1; status[i] = "linux_elf"; }
    }
    if (!failed && copy_pak(tc, game, out_dir) != 0) fail_json("write_failed", slashes_forward(cat2(out_dir, "\\game.pak")));
    sbuf b = sb_make(8192);
    sb_put(&b, "{\"build\":"); sb_put(&b, failed ? "\"fail\"" : any_built ? "\"ok\"" : "\"up_to_date\"");
    sb_put(&b, ",\"target\":"); sb_put_json(&b, target_name); sb_put(&b, ",\"config\":"); sb_put_json(&b, config);
    if (agent) sb_put(&b, ",\"agent\":true");
    sb_put(&b, ",\"game\":"); sb_put_json(&b, game);
    sb_put(&b, ",\"ms\":"); sb_put_i64(&b, elapsed_ms());
    sb_put(&b, ",\"out\":"); sb_put_json(&b, slashes_forward(out_dir));
    sb_put(&b, ",\"binaries\":{");
    for (i32 i = 0; i < bin_count; i++) {
        if (i) sb_put_char(&b, ',');
        sb_put_json(&b, bins[i].name); sb_put_char(&b, ':'); sb_put_json(&b, status[i]);
    }
    sb_put(&b, "},\"imports\":"); sb_put_i64(&b, undefined[0]); sb_put(&b, ",\"exports\":"); sb_put_i64(&b, exported[0]);
    if (!release) { sb_put(&b, ",\"game_so_imports\":"); sb_put_i64(&b, undefined[1]); }
    sb_put(&b, "}");
    out_line(b.buf);
    return failed ? 1 : 0;
}

static i32 command_linux64(const toolchain* tc, const char* config, const char* game_arg, b32 agent) {
    return command_linux(tc, TARGET_LINUX64, config, game_arg, agent);
}

// ---------------------------------------------------------------- WSL (running linux64 binaries here)
WIN32_IMPORT i32 SetEnvironmentVariableW(const WCHAR* name, const WCHAR* value);   // SetEnvironmentVariableW (build.c only)

// The WSL path of a Windows path: C:\a\b -> /mnt/c/a/b (WSL's default automount root).
static char* wsl_path(const char* windows_path) {
    sbuf b = sb_make(cstr_len(windows_path) + 16);
    const char* p = windows_path;
    if (p[0] && p[1] == ':') {
        sb_put(&b, "/mnt/");
        sb_put_char(&b, (char)(p[0] >= 'A' && p[0] <= 'Z' ? p[0] - 'A' + 'a' : p[0]));
        p += 2;
    }
    for (; *p; p++) sb_put_char(&b, *p == '\\' ? '/' : *p);
    return b.buf;
}

// The distro: BMF_WSL_DISTRO, default Ubuntu (docs/setup.md).
static char* wsl_distro(void) {
    char* distro = env_var("BMF_WSL_DISTRO");
    return distro && distro[0] ? distro : "Ubuntu";
}

// Removes wsl.exe's own notice lines ("wsl: Failed to mount E:\..." when a drive cannot be
// mounted; harmless) from captured output, in place.
static void wsl_filter(char* text) {
    char* write = text;
    for (char* c = text; *c;) {
        char* end = c;
        while (*end && *end != '\n') end++;
        b32 notice = starts_with(c, "wsl: ");
        i64 length = (end - c) + (*end ? 1 : 0);
        if (!notice) { for (i64 i = 0; i < length; i++) *write++ = c[i]; }
        c += length;
    }
    *write = 0;
}

// Runs a Linux command in WSL: `wsl.exe -d <distro> -- args...` (paths in args already WSL
// paths), stdout and stderr into capture (wsl.exe notices filtered). Returns its exit code, or
// -2 when WSL or the distro is not available (`why` says what; the caller skips loudly, D-04).
static i32 wsl_run(const char* const* args, i32 arg_count, char* capture, i32 capture_cap, sbuf* why) {
    static i32 available = -1;   // -1 unknown, 0 no, 1 yes
    static char* reason = "";
    SetEnvironmentVariableW(wide("WSL_UTF8"), wide("1"));   // wsl.exe's own messages as UTF-8, not UTF-16
    char* system_root = env_var("SystemRoot");
    char* wsl = cat2(system_root ? system_root : "C:\\Windows", "\\System32\\wsl.exe");
    if (available < 0) {
        available = 0;
        if (!file_exists(wsl)) reason = cat3("no ", slashes_forward(wsl), " (install WSL2: docs/setup.md)");
        else {
            char probe[4096];
            const char* probe_args[5] = { wsl, "-d", wsl_distro(), "--", "true" };
            i32 code = run_process(probe_args, 5, probe, (i32)sizeof probe);
            if (code == 0) available = 1;
            else {
                sbuf r = sb_make(512);
                sb_put(&r, "WSL distro "); sb_put(&r, wsl_distro()); sb_put(&r, " does not run (exit "); sb_put_i64(&r, code);
                sb_put(&r, "; set BMF_WSL_DISTRO or see docs/setup.md)");
                reason = r.buf;
            }
        }
    }
    if (!available) { if (why) sb_put(why, reason); return -2; }
    const char* full[64];
    i32 count = 0;
    full[count++] = wsl;
    full[count++] = "-d";
    full[count++] = wsl_distro();
    full[count++] = "--";
    for (i32 i = 0; i < arg_count && count < 64; i++) full[count++] = args[i];
    i32 code = run_process(full, count, capture, capture_cap);
    if (capture) wsl_filter(capture);
    return code;
}

// Host check `linux_elf` (task 3-21): hello's linux64 debug exe, game.so and release exe meet
// linux_elf_problems' rules, read again with llvm-readobj and llvm-nm, and the rules catch what
// they are for, on small fixtures linked here: a stray libc call (strlen) fails the link naming the
// symbol; an exported memcpy, a wrong DT_NEEDED order, a game.so importing a symbol the exe does
// not export, and a text relocation are each reported. Since task 3-36 also hello's linux-arm64
// release exe (built and checked against the aarch64 rules), and the x86_64 release exe must fail
// those rules (interpreter, symbol versions). No WSL needed.
static i32 host_check_linux_elf(const toolchain* tc) {
    char* hello = cat2(tc->root, "\\games\\hello");
    if (command_linux64(tc, "debug", hello, 0) != 0 || command_linux64(tc, "release", hello, 0) != 0) {
        host_check_line("linux_elf", "\"ok\":0,\"detail\":\"games/hello does not build for linux64 (build lines above)\"");
        return 1;
    }
    linux_import_line lines[LINUX_IMPORT_MAX_LINES];
    i32 line_count = linux_imports_read(tc, lines, 0, 0);
    char* stubs[16];
    i32 stub_count = linux_stubs(tc, 0, stubs, 16);
    if (line_count < 0 || stub_count < 0) { host_check_line("linux_elf", "\"ok\":0,\"detail\":\"the import list or the stubs failed (lines above)\""); return 1; }
    sbuf problems = sb_make(64 * 1024);
    char* debug_exe = cat2(tc->root, "\\out\\hello\\linux64-debug\\game");
    char* release_exe = cat2(tc->root, "\\out\\hello\\linux64-release\\game");
    char* game_so = cat2(tc->root, "\\out\\hello\\linux64-debug\\game.so");
    linux_elf debug, release, so;
    if (linux_elf_read(tc, debug_exe, &debug, &problems) || linux_elf_read(tc, release_exe, &release, &problems) || linux_elf_read(tc, game_so, &so, &problems)) {
        host_check_line("linux_elf", cat3("\"ok\":0,\"detail\":\"", problems.buf, "\""));
        return 1;
    }
    linux_elf_problems(&debug, 0, 0, lines, line_count, 0, &problems);
    linux_elf_problems(&release, 0, 0, lines, line_count, 0, &problems);
    linux_elf_problems(&so, 1, 0, lines, line_count, &debug, &problems);
    if (release.exported_count) sb_put(&problems, "the release exe exports symbols; ");
    if (debug.exported_count < 100) sb_put(&problems, "the debug exe exports fewer than 100 bmf_* functions; ");
    // linux-arm64 (task 3-36): hello's release exe builds and meets the aarch64 rules (it ran them
    // after its link), and the x86_64 exe does not meet them (interpreter and symbol versions).
    linux_elf arm64_release;
    arm64_release.interpreter = "";
    arm64_release.undefined_count = 0;
    if (command_linux(tc, TARGET_LINUX_ARM64, "release", hello, 0) != 0) sb_put(&problems, "games/hello does not build for linux-arm64 (build lines above); ");
    else if (linux_elf_read(tc, cat2(tc->root, "\\out\\hello\\linux-arm64-release\\game"), &arm64_release, &problems) == 0) {
        linux_elf_problems(&arm64_release, 0, 1, lines, line_count, 0, &problems);
        sbuf crossed = sb_make(4096);
        linux_elf_problems(&release, 0, 1, lines, line_count, 0, &crossed);
        if (!contains(crossed.buf, "PT_INTERP") || !contains(crossed.buf, "@GLIBC_2.2.5 (not in")) { sb_put(&problems, "the x86_64 exe passes the linux-arm64 rules (found: "); sb_put(&problems, crossed.buf); sb_put(&problems, "); "); }
    }

    // Fixtures: out/gen/linux64/check/.
    char* dir = cat2(tc->root, "\\out\\gen\\linux64\\check");
    make_dirs(dir);
    static char output[64 * 1024];
    i32 fixtures = 0;
    // 1. A stray libc call must fail the link, naming the symbol.
    static const char stray_c[] = "extern unsigned long strlen(const char* s);\n"
                                  "__attribute__((visibility(\"hidden\"))) void fixture_start(void);\n"
                                  "void fixture_start(void) { volatile unsigned long n = strlen(\"x\"); (void)n; for (;;) {} }\n";
    char* stray_path = cat2(dir, "\\stray.c");
    if (!write_file(stray_path, stray_c, (i64)sizeof stray_c - 1)) fail_json("write_failed", stray_path);
    const char* stray_args[24];
    i32 stray_count = 0;
    stray_args[stray_count++] = tc->clang;
    for (i32 i = 0; FLAGS_LINUX64[i]; i++) stray_args[stray_count++] = FLAGS_LINUX64[i];
    stray_args[stray_count++] = "-ffreestanding"; stray_args[stray_count++] = "-nostdlib"; stray_args[stray_count++] = "-fno-builtin";
    stray_args[stray_count++] = "-pie"; stray_args[stray_count++] = "-Wl,-e,fixture_start";
    stray_args[stray_count++] = stray_path;
    for (i32 i = 0; i < stub_count; i++) stray_args[stray_count++] = stubs[i];
    stray_args[stray_count++] = "-o"; stray_args[stray_count++] = cat2(dir, "\\stray");
    i32 code = run_process(stray_args, stray_count, output, (i32)sizeof output);
    fixtures++;
    if (code == 0 || !contains(output, "undefined symbol: strlen")) sb_put(&problems, "fixture stray strlen: the link did not fail naming strlen; ");
    // 2. Exported memcpy, 3. DT_NEEDED order, 4. TEXTREL: exes and a .so built from one source.
    static const char exe_c[] = "__attribute__((visibility(\"default\"))) void* memcpy(void* d, const void* s, unsigned long n);\n"
                                "void* memcpy(void* d, const void* s, unsigned long n) { char* a = d; const char* b = s; while (n--) *a++ = *b++; return d; }\n"
                                "extern int bmf_fixture_value;\n"
                                "__attribute__((visibility(\"default\"))) int bmf_fixture_get(void);\n"
                                "int bmf_fixture_get(void) { return bmf_fixture_value; }\n"
                                "__attribute__((visibility(\"hidden\"))) void fixture_start(void);\n"
                                "void fixture_start(void) { for (;;) {} }\n";
    char* exe_path = cat2(dir, "\\fixture.c");
    if (!write_file(exe_path, exe_c, (i64)sizeof exe_c - 1)) fail_json("write_failed", exe_path);
    struct { const char* name; const char* pic; const char* extra[4]; b32 shared; b32 reversed; const char* expect; } cases[] = {
        { "memcpy_exported", "-fPIE", { "-pie", "-Wl,-e,fixture_start", "-Wl,--export-dynamic-symbol=memcpy", "-Wl,--defsym=bmf_fixture_value=0" }, 0, 0, "exports memcpy" },
        { "needed_order", "-fPIE", { "-pie", "-Wl,-e,fixture_start", "-Wl,--defsym=bmf_fixture_value=0", 0 }, 0, 1, "DT_NEEDED is" },
        { "game_so_import", "-fPIC", { "-shared", "-Wl,-soname,game.so", 0, 0 }, 1, 0, "imports bmf_fixture_value (not exported by the debug exe)" },
        { "textrel", "-fno-pic", { "-shared", "-Wl,-soname,game.so", "-Wl,-z,notext", "-mcmodel=large" }, 1, 0, "TEXTREL" },
    };
    for (i32 k = 0; k < (i32)(sizeof cases / sizeof cases[0]); k++) {
        const char* args[32];
        i32 count = 0;
        args[count++] = tc->clang;
        for (i32 i = 0; FLAGS_LINUX64[i]; i++) args[count++] = FLAGS_LINUX64[i];
        args[count++] = "-ffreestanding"; args[count++] = "-nostdlib"; args[count++] = "-fno-builtin"; args[count++] = "-O1";
        args[count++] = cases[k].pic;
        for (i32 i = 0; i < 4 && cases[k].extra[i]; i++) args[count++] = cases[k].extra[i];
        args[count++] = exe_path;
        if (!cases[k].shared) for (i32 i = 0; i < stub_count; i++) args[count++] = stubs[cases[k].reversed ? stub_count - 1 - i : i];
        char* out_path = cat3(dir, "\\", cases[k].name);
        args[count++] = "-o"; args[count++] = out_path;
        fixtures++;
        if (run_process(args, count, output, (i32)sizeof output) != 0) { sb_put(&problems, cat3("fixture ", cases[k].name, " does not link: ")); sb_put(&problems, output); sb_put(&problems, "; "); continue; }
        linux_elf fixture;
        sbuf found = sb_make(4096);
        if (linux_elf_read(tc, out_path, &fixture, &found) != 0) { sb_put(&problems, cat3("fixture ", cases[k].name, " unreadable; ")); continue; }
        linux_elf_problems(&fixture, cases[k].shared, 0, lines, line_count, &debug, &found);
        if (!contains(found.buf, cases[k].expect)) { sb_put(&problems, cat3("fixture ", cases[k].name, " not caught (found: ")); sb_put(&problems, found.buf); sb_put(&problems, "); "); }
    }
    sbuf result = sb_make(problems.len + 1024);
    sb_put(&result, problems.len ? "\"ok\":0" : "\"ok\":1");
    sb_put(&result, ",\"interpreter\":"); sb_put_json(&result, debug.interpreter);
    sb_put(&result, ",\"needed\":\"");
    for (i32 i = 0; i < debug.needed_count; i++) { if (i) sb_put(&result, " "); sb_put(&result, debug.needed[i]); }
    sb_put(&result, "\",\"debug_imports\":"); sb_put_i64(&result, debug.undefined_count);
    sb_put(&result, ",\"debug_exports\":"); sb_put_i64(&result, debug.exported_count);
    sb_put(&result, ",\"release_imports\":"); sb_put_i64(&result, release.undefined_count);
    sb_put(&result, ",\"release_exports\":"); sb_put_i64(&result, release.exported_count);
    sb_put(&result, ",\"game_so_imports\":"); sb_put_i64(&result, so.undefined_count);
    sb_put(&result, ",\"game_so_exports\":"); sb_put_i64(&result, so.exported_count);
    sb_put(&result, ",\"arm64_interpreter\":"); sb_put_json(&result, arm64_release.interpreter);
    sb_put(&result, ",\"arm64_release_imports\":"); sb_put_i64(&result, arm64_release.undefined_count);
    sb_put(&result, ",\"fixtures\":"); sb_put_i64(&result, fixtures);
    if (problems.len) { sb_put(&result, ",\"detail\":"); sb_put_json(&result, problems.buf); }
    host_check_line("linux_elf", result.buf);
    return problems.len ? 1 : 0;
}

// Host check `linux_help` (task 3-21): hello's linux64 debug and release exes, run in WSL, print
// exactly win64's `--help` text (exit 0), the same text for `--seed x --help`, and the bad_args
// line with exit 1 for `--bogus`. Skipped loudly without WSL (D-04).
static i32 host_check_linux_help(const toolchain* tc) {
    char* hello = cat2(tc->root, "\\games\\hello");
    if (command_win64(tc, "debug", hello, 0) != 0 || command_linux64(tc, "debug", hello, 0) != 0 || command_linux64(tc, "release", hello, 0) != 0) {
        host_check_line("linux_help", "\"ok\":0,\"detail\":\"games/hello does not build (build lines above)\"");
        return 1;
    }
    static char windows_help[16 * 1024], linux_out[16 * 1024];
    const char* help_args[2] = { cat2(tc->root, "\\out\\hello\\win64-debug\\game.exe"), "--help" };
    if (run_process(help_args, 2, windows_help, (i32)sizeof windows_help) != 0) {
        host_check_line("linux_help", "\"ok\":0,\"detail\":\"win64 game.exe --help failed\"");
        return 1;
    }
    sbuf problems = sb_make(16 * 1024);
    sbuf why = sb_make(1024);
    const char* configs[2] = { "linux64-debug", "linux64-release" };
    i64 started = elapsed_ms();
    for (i32 c = 0; c < 2; c++) {
        char* exe = wsl_path(cat3(tc->root, "\\out\\hello\\", cat2(configs[c], "\\game")));
        const char* help[2] = { exe, "--help" };
        i32 code = wsl_run(help, 2, linux_out, (i32)sizeof linux_out, &why);
        if (code == -2) {
            sbuf skip = sb_make(1024);
            sb_put(&skip, "\"ok\":1,\"skipped\":"); sb_put_json(&skip, why.buf);
            host_check_line("linux_help", skip.buf);
            return 0;
        }
        if (code != 0 || !cstr_eq(linux_out, windows_help)) {
            sb_put(&problems, cat3(configs[c], " --help differs (exit ", "")); sb_put_i64(&problems, code); sb_put(&problems, "): ");
            sb_put(&problems, linux_out); sb_put(&problems, "; ");
        }
        const char* seed_help[4] = { exe, "--seed", "x", "--help" };
        code = wsl_run(seed_help, 4, linux_out, (i32)sizeof linux_out, 0);
        if (code != 0 || !cstr_eq(linux_out, windows_help)) sb_put(&problems, cat2(configs[c], " --seed x --help differs; "));
        const char* bogus[2] = { exe, "--bogus" };
        code = wsl_run(bogus, 2, linux_out, (i32)sizeof linux_out, 0);
        if (code != 1 || !starts_with(linux_out, "{\"event\":\"error\",\"error\":\"bad_args\"")) {
            sb_put(&problems, cat2(configs[c], " --bogus: exit ")); sb_put_i64(&problems, code); sb_put(&problems, ", "); sb_put(&problems, linux_out); sb_put(&problems, "; ");
        }
    }
    sbuf result = sb_make(problems.len + 1024);
    sb_put(&result, problems.len ? "\"ok\":0" : "\"ok\":1");
    sb_put(&result, ",\"distro\":"); sb_put_json(&result, wsl_distro());
    sb_put(&result, ",\"runs\":6,\"help_bytes\":"); sb_put_i64(&result, cstr_len(windows_help));
    sb_put(&result, ",\"ms\":"); sb_put_i64(&result, elapsed_ms() - started);
    if (problems.len) { sb_put(&result, ",\"detail\":"); sb_put_json(&result, problems.buf); }
    host_check_line("linux_help", result.buf);
    return problems.len ? 1 : 0;
}

// The shape of a JSON line (task 3-29): every number becomes 0 and every string value "" (keys,
// nesting, order, true/false/null kept), so two responses with the same structure compare equal.
static char* json_shape(const char* line) {
    sbuf b = sb_make(cstr_len(line) + 16);
    for (const char* c = line; *c;) {
        if (*c == '"') {
            const char* end = c + 1;
            while (*end && *end != '"') { if (*end == '\\' && end[1]) end++; end++; }
            if (*end) end++;
            const char* next = end;
            while (*next == ' ') next++;
            if (*next == ':') { for (const char* k = c; k < end; k++) sb_put_char(&b, *k); }   // a key
            else sb_put(&b, "\"\"");
            c = end;
        } else if (*c == '-' || (*c >= '0' && *c <= '9')) {
            while (*c == '-' || *c == '+' || *c == '.' || *c == 'e' || *c == 'E' || (*c >= '0' && *c <= '9')) c++;
            sb_put_char(&b, '0');
        } else {
            sb_put_char(&b, *c++);
        }
    }
    return b.buf;
}

// Host check `linux_protocol` (task 3-29): one `--headless --control` session of hello on win64
// and on Linux in WSL (both release --agent builds, the same requests from the framework root)
// must give byte-equal responses for help, step, get, dump, hash, snap, expect (a pass and a
// failure), record, mem and audio, and shape-equal ones (json_shape) for profile and shot. Session
// A runs on the null GPU (--no-gpu); session B on each platform's default renderer (WARP, lavapipe)
// for `shot` and a profile with GPU times. One exception, by design: `audio`'s frames_rendered
// counts real time on the null device, so it is compared as a number (masked to 0) and the rest
// of the line byte for byte. Only response lines ({"ok":...}) are compared, in order; event lines
// (start, log, quit) differ by platform (the GPU's name) and are left out. Skipped loudly without WSL.
static void sh_quote(sbuf* b, const char* s);   // below (the .linux gate)
static i32 host_check_linux_protocol(const toolchain* tc) {
    char* hello = cat2(tc->root, "\\games\\hello");
    if (command_win64(tc, "release", hello, 1) != 0 || command_linux64(tc, "release", hello, 1) != 0) {
        host_check_line("linux_protocol", "\"ok\":0,\"detail\":\"games/hello does not build for win64 or linux64 release --agent (build lines above)\"");
        return 1;
    }
    char* dir = cat2(tc->root, "\\out\\test\\linux_protocol");
    make_dirs(dir);
    // {request, compared by shape}; the requests of each session end with quit.
    static const struct { const char* request; b32 shape; } session_a[] = {
        { "help", 0 }, { "step 30", 0 }, { "get circle_count", 0 }, { "get position[0]", 0 }, { "get velocity[*]", 0 }, { "dump", 0 },
        { "hash", 0 }, { "snap save a", 0 }, { "step 12", 0 }, { "hash", 0 }, { "snap load a", 0 }, { "hash", 0 }, { "get tick", 0 },
        { "expect circle_count 1", 0 }, { "expect circle_count 99", 0 }, { "get nothing_here", 0 },
        { "record start out/test/linux_protocol/session.bmfr", 0 }, { "press jump", 0 }, { "step 20", 0 }, { "record stop", 0 },
        { "mem", 0 }, { "audio", 0 }, { "profile 10", 1 }, { "hash", 0 },
    };
    static const struct { const char* request; b32 shape; } session_b[] = {
        { "step 10", 0 }, { "shot out/test/linux_protocol/shot.png", 1 }, { "profile 5", 1 }, { "hash", 0 },
    };
    i32 count_a = (i32)(sizeof session_a / sizeof session_a[0]), count_b = (i32)(sizeof session_b / sizeof session_b[0]);
    sbuf requests_a = sb_make(4096), requests_b = sb_make(1024);
    for (i32 i = 0; i < count_a; i++) { sb_put(&requests_a, session_a[i].request); sb_put(&requests_a, "\n"); }
    for (i32 i = 0; i < count_b; i++) { sb_put(&requests_b, session_b[i].request); sb_put(&requests_b, "\n"); }
    sb_put(&requests_a, "quit\n");
    sb_put(&requests_b, "quit\n");
    char* path_a = cat2(dir, "\\session_a.txt");
    char* path_b = cat2(dir, "\\session_b.txt");
    if (!write_file(path_a, requests_a.buf, requests_a.len) || !write_file(path_b, requests_b.buf, requests_b.len)) fail_json("write_failed", slashes_forward(dir));
    // win64, from the framework root (build.exe's working directory).
    static char win_a[512 * 1024], win_b[64 * 1024], linux_out[1024 * 1024];
    char* win_exe = cat2(tc->root, "\\out\\hello\\win64-release-agent\\game.exe");
    const char* args_a[6] = { win_exe, "--headless", "--control", "--no-gpu", "--seed", "3" };
    const char* args_b[5] = { win_exe, "--headless", "--control", "--seed", "3" };
    i64 started = elapsed_ms();
    i32 code_a = run_process_input(args_a, 6, path_a, win_a, (i32)sizeof win_a);
    i32 code_b = run_process_input(args_b, 5, path_b, win_b, (i32)sizeof win_b);
    // Linux: one script, both sessions, separated by @@ lines.
    char* exe = wsl_path(cat2(tc->root, "\\out\\hello\\linux64-release-agent\\game"));
    sbuf script = sb_make(4096);
    sb_put(&script, "#!/bin/sh\n# Generated by build.c (host check linux_protocol, task 3-29).\ncd "); sh_quote(&script, wsl_path(tc->root));
    sb_put(&script, " || exit 3\necho '@@ a'\n"); sh_quote(&script, exe); sb_put(&script, " --headless --control --no-gpu --seed 3 < "); sh_quote(&script, wsl_path(path_a));
    sb_put(&script, " 2>&1\necho \"@@ a $?\"\necho '@@ b'\n"); sh_quote(&script, exe); sb_put(&script, " --headless --control --seed 3 < "); sh_quote(&script, wsl_path(path_b));
    sb_put(&script, " 2>&1\necho \"@@ b $?\"\n");
    char* script_path = cat2(dir, "\\linux_protocol.sh");
    if (!write_file(script_path, script.buf, script.len)) fail_json("write_failed", slashes_forward(script_path));
    const char* sh_args[2] = { "/bin/sh", wsl_path(script_path) };
    sbuf why = sb_make(1024);
    i32 code = wsl_run(sh_args, 2, linux_out, (i32)sizeof linux_out, &why);
    if (code == -2) {
        sbuf skip = sb_make(1024);
        sb_put(&skip, "\"ok\":1,\"skipped\":"); sb_put_json(&skip, why.buf);
        host_check_line("linux_protocol", skip.buf);
        return 0;
    }
    // The response lines of each output, in order: win64's two outputs and Linux's two parts.
    sbuf problems = sb_make(64 * 1024);
    if (code_a != 0 || code_b != 0) { sb_put(&problems, "win64 sessions exit "); sb_put_i64(&problems, code_a); sb_put(&problems, ", "); sb_put_i64(&problems, code_b); sb_put(&problems, "; "); }
    if (code != 0 || !contains(linux_out, "\n@@ a 0\n") || !contains(linux_out, "\n@@ b 0\n")) { sb_put(&problems, "the Linux sessions did not both exit 0; "); }
    i32 compared = 0, by_shape = 0;
    for (i32 s = 0; s < 2; s++) {
        char* win_text = s == 0 ? win_a : win_b;
        i32 request_count = s == 0 ? count_a : count_b;
        char* lin_start = contains(linux_out, s == 0 ? "@@ a\n" : "@@ b\n") ? linux_out : 0;
        if (lin_start) {   // the part between "@@ a\n" (or b) and the "@@ a <exit>" line
            const char* marker = s == 0 ? "@@ a\n" : "@@ b\n";
            while (*lin_start && !starts_with(lin_start, marker)) { while (*lin_start && *lin_start != '\n') lin_start++; if (*lin_start) lin_start++; }
            if (*lin_start) lin_start += 5;
        }
        char* win_lines[64];
        char* lin_lines[64];
        i32 win_count = 0, lin_count = 0;
        for (i32 side = 0; side < 2; side++) {
            char* text = side == 0 ? win_text : lin_start;
            char** lines = side == 0 ? win_lines : lin_lines;
            i32* n = side == 0 ? &win_count : &lin_count;
            for (char* line = text; line && *line && !starts_with(line, "@@ ");) {
                char* end = line;
                while (*end && *end != '\n') end++;
                char saved = *end;
                *end = 0;
                if (starts_with(line, "{\"ok\":") && *n < 64) {
                    sbuf copy = sb_make(cstr_len(line) + 1);
                    sb_put(&copy, line);
                    if (copy.len && copy.buf[copy.len - 1] == '\r') copy.buf[--copy.len] = 0;
                    lines[(*n)++] = copy.buf;
                }
                *end = saved;
                line = *end ? end + 1 : end;
            }
        }
        // quit may answer too: the requests (plus quit) bound what is compared.
        if (win_count < request_count || lin_count < request_count) {
            sb_put(&problems, s == 0 ? "session a" : "session b"); sb_put(&problems, ": responses win64 "); sb_put_i64(&problems, win_count);
            sb_put(&problems, ", linux "); sb_put_i64(&problems, lin_count); sb_put(&problems, " for "); sb_put_i64(&problems, request_count); sb_put(&problems, " requests; ");
            continue;
        }
        for (i32 i = 0; i < request_count; i++) {
            const char* request = s == 0 ? session_a[i].request : session_b[i].request;
            b32 shape = s == 0 ? session_a[i].shape : session_b[i].shape;
            char* left = win_lines[i];
            char* right = lin_lines[i];
            if (cstr_eq(request, "audio")) {   // frames_rendered: real time on the null device
                for (i32 side = 0; side < 2; side++) {
                    char* text = side == 0 ? left : right;
                    char* at = text;
                    while (*at && !starts_with(at, "\"frames_rendered\":")) at++;
                    if (!*at) continue;
                    at += 18;
                    char* digits_end = at;
                    while (*digits_end >= '0' && *digits_end <= '9') digits_end++;
                    sbuf masked = sb_make(cstr_len(text) + 4);
                    for (char* k = text; k < at; k++) sb_put_char(&masked, *k);
                    sb_put(&masked, digits_end > at ? "N" : "");
                    sb_put(&masked, digits_end);
                    if (side == 0) left = masked.buf; else right = masked.buf;
                }
            }
            b32 equal = shape ? cstr_eq(json_shape(left), json_shape(right)) : cstr_eq(left, right);
            compared++;
            by_shape += shape;
            if (equal) continue;
            sb_put(&problems, "'"); sb_put(&problems, request); sb_put(&problems, shape ? "' differs in shape: win64 " : "' differs: win64 ");
            i32 left_length = cstr_len(left), right_length = cstr_len(right);
            if (left_length > 600) left[600] = 0;
            if (right_length > 600) right[600] = 0;
            sb_put(&problems, left); sb_put(&problems, " | linux "); sb_put(&problems, right); sb_put(&problems, "; ");
        }
    }
    if (problems.len) out_line(cat3(cat3("linux_protocol check, win64 session a:\n", win_a, "\nwin64 session b:\n"), win_b, cat2("\nlinux:\n", linux_out)));
    sbuf result = sb_make(problems.len + 1024);
    sb_put(&result, problems.len ? "\"ok\":0" : "\"ok\":1");
    sb_put(&result, ",\"distro\":"); sb_put_json(&result, wsl_distro());
    sb_put(&result, ",\"compared\":"); sb_put_i64(&result, compared);
    sb_put(&result, ",\"by_shape\":"); sb_put_i64(&result, by_shape);
    sb_put(&result, ",\"ms\":"); sb_put_i64(&result, elapsed_ms() - started);
    if (problems.len) { sb_put(&result, ",\"detail\":"); sb_put_json(&result, problems.buf); }
    host_check_line("linux_protocol", result.buf);
    return problems.len ? 1 : 0;
}

// Host check `linux_unit` (task 3-22b): the unit-test runner built for linux64 (debug: asserts and
// UBSan traps, as win64's; out/test/linux64-debug/test, checked by linux_check) and run in WSL from
// the framework root (the tests' relative paths resolve there; `env -C`), with --no-host-checks
// (webgpu.goldens reads a host check's output). Every test in its table must pass: the tests
// marked Windows-only in tests/tests.c are not in it. One line with the counts and every failing
// test's line. Skipped loudly without WSL (D-04).
// The linux64 test runner (out/test/linux64-debug/test), built when its inputs changed: the Vulkan
// shader headers and the link stubs first, then linux_check's rules on it. Returns its path, or 0
// when it does not build (the build lines say why). `status` gets the build's status.
static const char* linux_test_runner(const toolchain* tc, build_status* status) {
    char* stubs[16];
    *status = BUILD_FAILED;
    if (linux_shaders(tc, 1) != 0 || linux_stubs(tc, 0, stubs, 16) < 0) return 0;
    binary_desc tests = { BIN_TESTS, "tests", 0, 0, cat2(tc->root, "\\out\\gen\\test\\linux64-debug"), cat2(tc->root, "\\out\\test\\linux64-debug\\test"), 0, TARGET_LINUX64 };
    *status = build_binary(tc, &tests);
    if (*status == BUILD_FAILED || linux_check(tc, tests.out_file, 0, 0, 0, 0, 0) != 0) return 0;
    return tests.out_file;
}

// Runs the linux64 runner in WSL from the framework root with one mode (`--golden-linux` or
// `--perf`, task 3-29) and a filter, and passes its lines on: each {"test":...} line is counted in
// *run and, when it says "ok":1, in *passed. Returns the exit code, or -2 without WSL (`why`).
static i32 linux_runner_mode(const toolchain* tc, const char* runner, const char* mode, const char* filter, i32* run, i32* passed, sbuf* why) {
    static char output[1 << 20];
    output[0] = 0;
    const char* args[6] = { "/usr/bin/env", "-C", wsl_path(tc->root), wsl_path(runner), mode, filter ? filter : "" };
    i32 code = wsl_run(args, 6, output, (i32)sizeof output, why);
    if (code == -2) return code;
    for (char* line = output; *line;) {
        char* end = line;
        while (*end && *end != '\n') end++;
        char saved = *end;
        *end = 0;
        if (starts_with(line, "{\"test\":")) {
            (*run)++;
            if (contains(line, "\"ok\":1,")) (*passed)++;
        }
        if (line[0]) out_line(line);
        *end = saved;
        line = *end ? end + 1 : end;
    }
    return code;
}

// `build test host.linux_unit.<text>` sets the filter (the runner's own: test names containing
// <text>) and `--build-only` builds and checks the runner without running it (task 3-91, the
// 3-24 and 3-28 friction entries: the whole suite costs 90 to 100 s per iteration).
static const char* linux_unit_filter = "";
static b32 linux_unit_build_only;

static i32 host_check_linux_unit(const toolchain* tc) {
    build_status s;
    const char* runner = linux_test_runner(tc, &s);
    if (!runner) {
        host_check_line("linux_unit", "\"ok\":0,\"detail\":\"the Vulkan shader headers, the link stubs or the linux64 test runner do not build (lines above)\"");
        return 1;
    }
    if (linux_unit_build_only) {
        sbuf command = sb_make(2048);   // what the check would run, for a run by hand
        sb_put(&command, "wsl.exe -d "); sb_put(&command, wsl_distro()); sb_put(&command, " -- /usr/bin/env -C ");
        sh_quote(&command, wsl_path(tc->root)); sb_put(&command, " ");
        sh_quote(&command, wsl_path(runner)); sb_put(&command, " ");
        if (linux_unit_filter[0]) { sh_quote(&command, linux_unit_filter); sb_put(&command, " "); }
        sb_put(&command, "--no-host-checks");
        sbuf result = sb_make(4096);
        sb_put(&result, "\"ok\":1,\"build\":"); sb_put_json(&result, status_name(s));
        sb_put(&result, ",\"runner\":"); sb_put_json(&result, slashes_forward(runner));
        sb_put(&result, ",\"run\":\"skipped: --build-only\",\"command\":"); sb_put_json(&result, command.buf);
        host_check_line("linux_unit", result.buf);
        return 0;
    }
    static char output[4 << 20];
    const char* args[6] = { "/usr/bin/env", "-C", wsl_path(tc->root), wsl_path(runner), linux_unit_filter, "--no-host-checks" };
    i32 arg_count = 6;
    if (!linux_unit_filter[0]) { args[4] = "--no-host-checks"; arg_count = 5; }
    sbuf why = sb_make(1024);
    i64 started = elapsed_ms();
    i32 code = wsl_run(args, arg_count, output, (i32)sizeof output, &why);
    if (code == -2) {
        sbuf skip = sb_make(1024);
        sb_put(&skip, "\"ok\":1,\"skipped\":"); sb_put_json(&skip, why.buf);
        host_check_line("linux_unit", skip.buf);
        return 0;
    }
    i32 passed = 0, failed = 0, skipped = 0;
    b32 summary = 0;
    sbuf failures = sb_make(64 * 1024);
    for (char* line = output; *line;) {
        char* end = line;
        while (*end && *end != '\n') end++;
        char saved = *end;
        *end = 0;
        if (starts_with(line, "{\"test\":")) {
            if (contains(line, "\"skipped\":")) skipped++;
            else if (contains(line, ",\"ok\":1,")) passed++;
            else { failed++; sb_put(&failures, line); sb_put(&failures, "; "); }
        } else if (starts_with(line, "{\"tests\":")) {
            summary = 1;
        } else if (line[0]) {
            sb_put(&failures, "output: "); sb_put(&failures, line); sb_put(&failures, "; ");   // a crash line or anything unexpected
        }
        *end = saved;
        line = *end ? end + 1 : end;
    }
    b32 ok = code == 0 && summary && failed == 0 && passed > 0;
    sbuf result = sb_make(failures.len + 1024);
    sb_put(&result, ok ? "\"ok\":1" : "\"ok\":0");
    sb_put(&result, ",\"distro\":"); sb_put_json(&result, wsl_distro());
    sb_put(&result, ",\"build\":"); sb_put_json(&result, status_name(s));
    if (linux_unit_filter[0]) { sb_put(&result, ",\"filter\":"); sb_put_json(&result, linux_unit_filter); }
    if (summary && passed + failed + skipped == 0) sb_put(&result, ",\"error\":\"no Linux unit test name contains the filter\"");
    sb_put(&result, ",\"tests\":"); sb_put_i64(&result, passed + failed);
    sb_put(&result, ",\"passed\":"); sb_put_i64(&result, passed);
    sb_put(&result, ",\"failed\":"); sb_put_i64(&result, failed);
    sb_put(&result, ",\"skipped\":"); sb_put_i64(&result, skipped);
    sb_put(&result, ",\"exit\":"); sb_put_i64(&result, code);
    sb_put(&result, ",\"ms\":"); sb_put_i64(&result, elapsed_ms() - started);
    if (!summary) sb_put(&result, ",\"error\":\"no summary line: the runner died (its last lines are in detail)\"");
    if (failures.len) { sb_put(&result, ",\"detail\":"); sb_put_json(&result, failures.buf); }
    host_check_line("linux_unit", result.buf);
    return ok ? 0 : 1;
}

// Host check `linux_reload` (task 3-22b): debug hot reload in WSL. games/_loop's linux64 debug exe
// and game.so plus a second game.so built from another source (a file that includes _loop's
// game.c, so its build id differs) are copied to out/test/linux_reload/, and a generated script
// runs the exe there under the control protocol: 30 ticks and a hash, then the second game.so
// replaces game.so (written next to it and renamed, as a linker does) and `reload` must answer
// "kept" with the same state hash; the first copy's file (game_0.so) is gone and exactly one
// game_<n>.so is left (Linux loads every copy under a new name and never unloads).
static i32 host_check_linux_reload(const toolchain* tc) {
    char* loop = cat2(tc->root, "\\games\\_loop");
    char* dir = cat2(tc->root, "\\out\\test\\linux_reload");
    char* variant = cat2(tc->root, "\\out\\gen\\linux64\\reload\\_loop");
    make_dirs(dir);
    make_dirs(variant);
    sbuf source = sb_make(1024);
    sb_put(&source, "// Generated by build.c (host check linux_reload, task 3-22b): games/_loop rebuilt from another file, so the build id differs.\n#include \"");
    sb_put(&source, slashes_forward(cat2(loop, "\\game.c"))); sb_put(&source, "\"\n");
    if (!write_file(cat2(variant, "\\game.c"), source.buf, source.len)) fail_json("write_failed", variant);
    binary_desc next = { BIN_GAME_DLL, "game_so", 0, variant, cat2(variant, "\\gen"), cat2(dir, "\\next.so"), 0, TARGET_LINUX64 };
    if (command_linux64(tc, "debug", loop, 0) != 0 || build_binary(tc, &next) == BUILD_FAILED) {
        host_check_line("linux_reload", "\"ok\":0,\"detail\":\"games/_loop does not build for linux64 (lines above)\"");
        return 1;
    }
    const char* copies[2][2] = { { "\\out\\_loop\\linux64-debug\\game", "\\game" }, { "\\out\\_loop\\linux64-debug\\game.so", "\\first.so" } };
    for (i32 i = 0; i < 2; i++) {
        i64 len = 0;
        u8* data = read_file(cat2(tc->root, copies[i][0]), &len);
        if (!data || !write_file(cat2(dir, copies[i][1]), data, len)) fail_json("write_failed", cat2(dir, copies[i][1]));
    }
    static const char script[] =
        "#!/bin/sh\n"
        "# Generated by build.c (host check linux_reload, task 3-22b).\n"
        "cd \"$(dirname \"$0\")\" || exit 2\n"
        "rm -f game_*.so game.so.new\n"
        "cp first.so game.so\n"
        "{ printf 'step 30\\nhash\\n'; sleep 1; cp next.so game.so.new; mv game.so.new game.so; printf 'reload\\nhash\\nstep 5\\nquit\\n'; } | ./game --headless --control --no-gpu\n"
        "echo \"copies: $(ls game_*.so | tr '\\n' ' ')\"\n";
    if (!write_file(cat2(dir, "\\run.sh"), script, (i64)sizeof script - 1)) fail_json("write_failed", dir);
    static char output[64 * 1024];
    const char* args[2] = { "/bin/sh", wsl_path(cat2(dir, "\\run.sh")) };
    sbuf why = sb_make(1024);
    i64 started = elapsed_ms();
    i32 code = wsl_run(args, 2, output, (i32)sizeof output, &why);
    if (code == -2) {
        sbuf skip = sb_make(1024);
        sb_put(&skip, "\"ok\":1,\"skipped\":"); sb_put_json(&skip, why.buf);
        host_check_line("linux_reload", skip.buf);
        return 0;
    }
    // The two hash responses at tick 30 (before and after the reload) must be the same line.
    char* hashes[2] = { 0, 0 };
    i32 hash_count = 0;
    for (char* c = output; *c && hash_count < 2; c++) {
        if (!starts_with(c, "{\"ok\":1,\"tick\":30,\"hash\":\"")) continue;
        hashes[hash_count++] = c;
        while (*c && *c != '\n') c++;
        if (!*c) break;
    }
    b32 same_hash = hash_count == 2 && starts_with(hashes[1], "{\"ok\":1,\"tick\":30,\"hash\":\"") && cstr_len(hashes[0]) > 45;
    for (i32 i = 0; same_hash && i < 45; i++) same_hash = hashes[0][i] == hashes[1][i];
    b32 kept = contains(output, "{\"ok\":1,\"state\":\"kept\",\"tick\":30}");
    b32 one_copy = contains(output, "copies: game_") && !contains(output, "game_0.so") && !contains(output, ".so game_");
    b32 ok = code == 0 && kept && same_hash && one_copy && contains(output, "{\"event\":\"quit\",\"tick\":35,");
    sbuf result = sb_make(64 * 1024);
    sb_put(&result, ok ? "\"ok\":1" : "\"ok\":0");
    sb_put(&result, ",\"kept\":"); sb_put_i64(&result, kept);
    sb_put(&result, ",\"same_hash\":"); sb_put_i64(&result, same_hash);
    sb_put(&result, ",\"one_copy\":"); sb_put_i64(&result, one_copy);
    sb_put(&result, ",\"ms\":"); sb_put_i64(&result, elapsed_ms() - started);
    if (!ok) { sb_put(&result, ",\"exit\":"); sb_put_i64(&result, code); sb_put(&result, ",\"detail\":"); sb_put_json(&result, output); }
    host_check_line("linux_reload", result.buf);
    return ok ? 0 : 1;
}

// Host check `dll_copy` (task 3-91): the win64 debug loader's copy names (core.c, core_dll_load).
// games/_loop's win64 debug game.exe and game.dll are copied to out/test/dll_copy/ and run under
// the control protocol (`step 1`, `hash`, `quit`, --no-gpu) three times: with nothing held, the
// copy is game_0.dll (no spare name written); with game_0.dll held open without sharing (what a
// second debug game.exe of the folder, or a scanner, does), it starts on the spare game_2.dll; with
// game_0.dll and all 8 spare names held, it stops with the error that names them.
static i32 host_check_dll_copy(const toolchain* tc) {
    char* loop = cat2(tc->root, "\\games\\_loop");
    char* dir = cat2(tc->root, "\\out\\test\\dll_copy");
    if (command_win64(tc, "debug", loop, 0) != 0) {
        host_check_line("dll_copy", "\"ok\":0,\"detail\":\"games/_loop does not build for win64 debug (lines above)\"");
        return 1;
    }
    delete_tree(dir);
    make_dirs(dir);
    const char* names[2] = { "\\game.exe", "\\game.dll" };
    for (i32 i = 0; i < 2; i++) {
        i64 len = 0;
        u8* data = read_file(cat3(tc->root, "\\out\\_loop\\win64-debug", names[i]), &len);
        if (!data || !write_file(cat2(dir, names[i]), data, len)) fail_json("write_failed", cat2(dir, names[i]));
    }
    char* requests = cat2(dir, "\\requests.txt");
    const char* request_text = "step 1\nhash\nquit\n";
    if (!write_file(requests, request_text, cstr_len(request_text))) fail_json("write_failed", requests);
    struct { const char* name; i32 held; b32 starts; const char* copy; } cases[3] = {
        { "nothing held",                 0, 1, "\\game_0.dll" },
        { "game_0.dll held",              1, 1, "\\game_2.dll" },
        { "game_0.dll and 8 spares held", 9, 0, 0 },
    };
    sbuf problems = sb_make(16 * 1024);
    static char output[64 * 1024];
    for (i32 c = 0; c < 3; c++) {
        for (i32 n = 0; n < 20; n++) {   // no copy left from the case before
            sbuf copy = sb_make(1024);
            sb_put(&copy, dir); sb_put(&copy, "\\game_"); sb_put_i64(&copy, n); sb_put(&copy, ".dll");
            DeleteFileW(wide(copy.buf));
        }
        HANDLE held[9];
        for (i32 h = 0; h < cases[c].held; h++) {
            sbuf copy = sb_make(1024);
            sb_put(&copy, dir); sb_put(&copy, "\\game_"); sb_put_i64(&copy, 2 * h); sb_put(&copy, ".dll");
            held[h] = CreateFileW(wide(copy.buf), (u32)WIN32_GENERIC_WRITE, 0, 0, WIN32_CREATE_ALWAYS, 0, 0);
        }
        const char* args[5] = { cat2(dir, "\\game.exe"), "--headless", "--control", "--no-gpu", 0 };
        i32 code = run_process_input(args, 4, requests, output, (i32)sizeof output);
        for (i32 h = 0; h < cases[c].held; h++) if (held[h] != WIN32_INVALID_HANDLE_VALUE) CloseHandle(held[h]);
        b32 started = code == 0 && contains(output, "{\"ok\":1,\"tick\":1,\"hash\":");
        b32 ok = started == cases[c].starts;
        if (cases[c].copy) {
            ok = ok && file_exists(cat2(dir, cases[c].copy));
            if (c == 0) ok = ok && !file_exists(cat2(dir, "\\game_2.dll"));
        } else {
            ok = ok && contains(output, "nor its 8 spare names up to game_16.dll");
        }
        if (ok) continue;
        sb_put(&problems, cases[c].name); sb_put(&problems, ": exit "); sb_put_i64(&problems, code);
        sb_put(&problems, ", output: "); sb_put(&problems, cstr_len(output) > 2000 ? output + cstr_len(output) - 2000 : output); sb_put(&problems, "; ");
    }
    sbuf result = sb_make(problems.len + 256);
    sb_put(&result, problems.len ? "\"ok\":0" : "\"ok\":1");
    sb_put(&result, ",\"cases\":3");
    if (problems.len) { sb_put(&result, ",\"detail\":"); sb_put_json(&result, problems.buf); }
    host_check_line("dll_copy", result.buf);
    return problems.len ? 1 : 0;
}


// ================================================================ android-arm64 (tasks 3-30, 3-31)
// `build android debug|release <game_dir> [--agent]` writes out/<game>/android-arm64-<config>/:
//   game.apk    AndroidManifest.xml (NativeActivity, android:hasCode="false"), lib/arm64-v8a/libbmf.so
//               (stored at a 16 KiB boundary: loaded in place) and, when the game has assets,
//               assets/game.pak (stored at 4 KiB: mapped); signed with APK Signature Scheme v2 and
//               the debug key (android_key)
//   libbmf.so   the library inside the APK (kept for the checks)
//   game        the headless runner: a plain executable for adb shell (PT_INTERP /system/bin/linker64)
//   game.pak    next to `game`, as on the other targets
// Cross-built here with clang and ld.lld, without the NDK and without SDK tools (D-02 as amended by
// A-17, route B: tools/apk writes and signs the APK; spike 3-30, docs/spikes/android-apk.md).
// android_check and android_apk_problems verify the binaries and the APK after every build; the
// android_build host check runs them on hello and _assets and proves each rule on fixtures.
#include "tools/apk/apk.c"

// The import list's second word: `apk+exe` (both binaries) or `apk` (libbmf.so only).
static b32 android_line_for(const linux_import_line* l, b32 library) {
    return cstr_eq(l->version, "apk+exe") || (library && cstr_eq(l->version, "apk"));
}

// A symbol of the import list as `library` (libbmf.so) or the runner may import it: the word itself,
// or for `apk:<symbol>` (task 3-32c: libbmf.so's only, on an `apk+exe` line) the name after the
// prefix for libbmf.so and 0 for the runner; 0 too when the line is not this binary's.
static const char* android_symbol_for(const linux_import_line* l, i32 s, b32 library) {
    if (!android_line_for(l, library)) return 0;
    const char* word = l->symbols[s];
    if (starts_with(word, "apk:")) return library ? word + 4 : 0;
    return word;
}

// The imports libbmf.so must have (task 3-32c, D-03 as amended 2026-12-06): libc's sigaction, the
// APK's only way to install its crash handlers (ART's libsigchain interposes it). An APK that
// installed them with the raw rt_sigaction (replacing ART's SIGSEGV handler) would not import it.
static const char* const ANDROID_APK_REQUIRED_IMPORTS[] = { "sigaction" };

static i32 android_imports_read(const toolchain* tc, linux_import_line* lines, u64* out_hash) {
    i32 count = import_list_read(tc, "\\src\\platform\\android\\android_imports.txt", "android", lines, 0, out_hash);
    for (i32 i = 0; i < count; i++) {
        if (cstr_eq(lines[i].version, "apk") || cstr_eq(lines[i].version, "apk+exe")) continue;
        out_line(cat3("{\"build\":\"fail\",\"error\":\"android_imports_invalid\",\"detail\":\"the second word of ", lines[i].soname, "'s line must be apk or apk+exe\"}"));
        return -1;
    }
    return count;
}

// The link stubs (R1: generated from our own list). Bionic binds an unversioned reference to the
// library's default version (spike 3-30), so there are no version scripts: per soname a C file with
// `void <symbol>(void) {}` per symbol, linked -shared -soname into out/gen/android-arm64/stubs/<soname>,
// plus libbmf.map, libbmf.so's version script (it exports ANativeActivity_onCreate only). Rebuilt
// when the list or the clang version changed (a stamp). Writes the stubs of libbmf.so's sonames
// (`library`) or the runner's, in DT_NEEDED order, into out[0..cap), the version script's path into
// *version_script (may be 0), and returns their count, or -1 after printing why.
static i32 android_stubs(const toolchain* tc, b32 library, char** out, i32 cap, char** version_script) {
    linux_import_line lines[LINUX_IMPORT_MAX_LINES];
    u64 list_hash = 0;
    i32 count = android_imports_read(tc, lines, &list_hash);
    if (count < 0) return -1;
    char* dir = cat2(tc->root, "\\out\\gen\\android-arm64\\stubs");
    char* map_path = cat2(dir, "\\libbmf.map");
    if (version_script) *version_script = map_path;
    b32 all_exist = file_exists(map_path);
    i32 n = 0;
    for (i32 i = 0; i < count; i++) {
        char* path = cat3(dir, "\\", lines[i].soname);
        all_exist &= file_exists(path);
        if (!android_line_for(&lines[i], library)) continue;
        if (n == cap) fail_json("android_imports_invalid", "too many sonames");
        out[n++] = path;
    }
    sbuf stamp = sb_make(64);
    sb_put_hex64(&stamp, hash_cstr(list_hash, tc->clang_version));
    char* stamp_path = cat2(dir, "\\stubs.stamp");
    i64 old_len = 0;
    char* old = file_exists(stamp_path) ? (char*)read_file(stamp_path, &old_len) : 0;
    if (all_exist && old && cstr_eq(old, stamp.buf)) return n;
    make_dirs(dir);
    DeleteFileW(wide(stamp_path));
    static const char map[] = "{\n  global:\n    ANativeActivity_onCreate;\n  local: *;\n};\n";
    if (!write_file(map_path, map, (i64)sizeof map - 1)) fail_json("write_failed", slashes_forward(map_path));
    for (i32 i = 0; i < count; i++) {
        const linux_import_line* l = &lines[i];
        sbuf c = sb_make(4096);
        sb_put(&c, "// Generated by build.c from src/platform/android/android_imports.txt: a link stub (no code runs). Do not edit.\n");
        for (i32 s = 0; s < l->symbol_count; s++) {
            const char* name = starts_with(l->symbols[s], "apk:") ? l->symbols[s] + 4 : l->symbols[s];   // one stub for both binaries: android_elf_problems tells them apart (3-32c)
            sb_put(&c, "void "); sb_put(&c, name); sb_put(&c, "(void);\nvoid "); sb_put(&c, name); sb_put(&c, "(void) {}\n");
        }
        char* c_path = cat3(dir, "\\", cat2(l->soname, ".c"));
        if (!write_file(c_path, c.buf, c.len)) fail_json("write_failed", slashes_forward(c_path));
        const char* args[] = { tc->clang, "--target=aarch64-linux-android26", "-fuse-ld=lld", "-ffreestanding", "-nostdlib", "-fPIC", "-O1", "-shared",
                               cat2("-Wl,-soname,", l->soname), "-Wl,--hash-style=gnu", "-Wl,--build-id=none", slashes_forward(c_path),
                               "-o", slashes_forward(cat3(dir, "\\", l->soname)) };
        if (run_process(args, (i32)(sizeof args / sizeof args[0]), 0, 0) != 0) {
            out_line("{\"build\":\"fail\",\"error\":\"android_stub_failed\",\"detail\":\"the stub link failed (clang lines above)\"}");
            return -1;
        }
    }
    if (!write_file(stamp_path, stamp.buf, stamp.len)) fail_json("write_failed", stamp_path);
    return n;
}

// The alignments of the PT_LOAD segments (llvm-readobj --program-headers) into out[0..cap).
// Returns their count, or -1 when the tool failed.
static i32 android_load_alignments(const toolchain* tc, const char* path, i64* out, i32 cap) {
    static char text[1 << 20];
    const char* args[3] = { llvm_tool(tc, "llvm-readobj"), "--program-headers", path };
    if (run_process(args, 3, text, (i32)sizeof text) != 0) return -1;
    i32 count = 0;
    b32 load = 0;
    for (const char* c = text; *c; c++) {
        if (c != text && c[-1] != '\n') continue;
        const char* p = c;
        while (*p == ' ') p++;
        if (starts_with(p, "Type: ")) load = starts_with(p, "Type: PT_LOAD ");
        else if (load && starts_with(p, "Alignment: ")) {
            i64 value = 0;
            for (p += 11; *p >= '0' && *p <= '9'; p++) value = value * 10 + (*p - '0');
            if (count < cap) out[count++] = value;
            load = 0;
        }
    }
    return count;
}

// The rules every android-arm64 binary meets (task 3-31: spike 3-30's rules plus the exports),
// checked after every build and by the android_build host check. `library`: libbmf.so, else the
// runner. Appends "<what>; " per problem to `problems`; returns the count.
// - both: every PT_LOAD aligned to 16 KiB or more (a 4 KiB-aligned library does not load on 16
//   KiB-page devices); no TEXTREL (bionic refuses it from API 23); DT_NEEDED exactly the import
//   list's sonames of this binary, in order; every undefined dynamic symbol in those sonames' lists.
// - libbmf.so: no PT_INTERP, soname libbmf.so, exactly one export: ANativeActivity_onCreate;
//   it imports libc's sigaction (task 3-32c: ANDROID_APK_REQUIRED_IMPORTS).
// - game: PT_INTERP /system/bin/linker64, no export beyond bmf_* (none today: the game is linked in);
//   no `apk:` symbol of the list (sigaction: the runner uses the raw rt_sigaction).
static i32 android_elf_problems(const linux_elf* e, const i64* alignments, i32 alignment_count, b32 library, const linux_import_line* lines, i32 line_count, sbuf* problems) {
    i32 count = 0;
    if (alignment_count <= 0) { sb_put(problems, "no PT_LOAD segment found; "); count++; }
    for (i32 i = 0; i < alignment_count; i++) {
        i64 a = alignments[i];
        if (a >= ANDROID_PAGE && (a & (a - 1)) == 0) continue;
        sb_put(problems, "PT_LOAD alignment "); sb_put_i64(problems, a); sb_put(problems, " (16384 or more: 16 KiB-page devices); ");
        count++;
        break;
    }
    if (e->textrel) { sb_put(problems, "TEXTREL (text relocations); "); count++; }
    if (library) {
        if (e->interpreter[0]) { sb_put(problems, cat3("PT_INTERP ", e->interpreter, " in libbmf.so; ")); count++; }
        if (!cstr_eq(e->soname, "libbmf.so")) { sb_put(problems, cat3("soname \"", e->soname, "\" is not libbmf.so; ")); count++; }
    } else if (!cstr_eq(e->interpreter, ANDROID_INTERPRETER)) {
        sb_put(problems, cat3("PT_INTERP \"", e->interpreter, "\" (expected /system/bin/linker64); "));
        count++;
    }
    const char* expected[LINUX_IMPORT_MAX_LINES];
    i32 expected_count = 0;
    for (i32 l = 0; l < line_count; l++) if (android_line_for(&lines[l], library)) expected[expected_count++] = lines[l].soname;
    b32 same = e->needed_count == expected_count;
    for (i32 i = 0; same && i < expected_count; i++) same = cstr_eq(e->needed[i], expected[i]);
    if (!same) {
        sb_put(problems, "DT_NEEDED is");
        for (i32 i = 0; i < e->needed_count; i++) { sb_put(problems, " "); sb_put(problems, e->needed[i]); }
        sb_put(problems, " (expected");
        for (i32 i = 0; i < expected_count; i++) { sb_put(problems, " "); sb_put(problems, expected[i]); }
        sb_put(problems, "); ");
        count++;
    }
    for (i32 u = 0; u < e->undefined_count; u++) {
        b32 allowed = 0, apk_only = 0;
        for (i32 l = 0; !allowed && l < line_count; l++) {
            for (i32 s = 0; !allowed && s < lines[l].symbol_count; s++) {
                const char* name = android_symbol_for(&lines[l], s, library);
                allowed = name && cstr_eq(e->undefined[u], name);
                apk_only |= !library && starts_with(lines[l].symbols[s], "apk:") && cstr_eq(e->undefined[u], lines[l].symbols[s] + 4);
            }
        }
        if (allowed) continue;
        if (apk_only) sb_put(problems, cat3("imports ", e->undefined[u], " (the APK's only: the runner installs its crash handlers with the raw rt_sigaction, D-03); "));
        else sb_put(problems, cat3("imports ", e->undefined[u], " (not in src/platform/android/android_imports.txt for this binary); "));
        count++;
    }
    for (i32 r = 0; library && r < (i32)(sizeof ANDROID_APK_REQUIRED_IMPORTS / sizeof ANDROID_APK_REQUIRED_IMPORTS[0]); r++) {
        b32 found = 0;
        for (i32 u = 0; !found && u < e->undefined_count; u++) found = cstr_eq(e->undefined[u], ANDROID_APK_REQUIRED_IMPORTS[r]);
        if (found) continue;
        sb_put(problems, cat3("does not import ", ANDROID_APK_REQUIRED_IMPORTS[r], " (the APK installs its crash handlers through libc's sigaction so ART's libsigchain stays first, D-03 as amended 2026-12-06: a raw rt_sigaction?); "));
        count++;
    }
    b32 entry = 0;
    for (i32 x = 0; x < e->exported_count; x++) {
        if (library && cstr_eq(e->exported[x], "ANativeActivity_onCreate")) { entry = 1; continue; }
        if (!library && starts_with(e->exported[x], "bmf_")) continue;
        sb_put(problems, cat3("exports ", e->exported[x], library ? " (libbmf.so exports ANativeActivity_onCreate only); " : " (only bmf_* may be exported); "));
        count++;
    }
    if (library && !entry) { sb_put(problems, "does not export ANativeActivity_onCreate; "); count++; }
    return count;
}

// FPCR (task 3-32a; D-37 rule 10): every Android binary writes the arm64 FP control register at the
// start of each platform thread (linux_thread_main) and of bmf's main thread (bmf_platform_init, or
// what release builds inline it into: the runner's bmf_linux_entry or linux_start, the APK's
// android_engine_main). `text` is llvm-objdump's disassembly of those functions
// (ANDROID_FPCR_SYMBOLS); a function writes FPCR when it holds an `msr FPCR` or calls
// bmf_fpu_setup and that holds one (debug builds do not inline it). Appends "<what>; " per problem;
// returns the count. Pure text: the android_build host check also runs it on fixtures.
static const char ANDROID_FPCR_SYMBOLS[] = "linux_thread_main,bmf_platform_init,bmf_linux_entry,linux_start,android_engine_main,bmf_fpu_setup";
static i32 android_fpcr_problems(const char* text, sbuf* problems) {
    enum { FUNCTION_MAX = 16 };
    struct { char name[64]; b32 writes, calls_setup; } f[FUNCTION_MAX];
    i32 count = 0;
    for (const char* c = text; *c; ) {
        const char* end = c;
        while (*end && *end != '\n') end++;
        // "0000000000021678 <linux_thread_main>:" starts a function; instruction lines start with spaces.
        const char* open = c;
        while (open < end && *open != '<') open++;
        if (c[0] != ' ' && open < end && end > c && end[-1] == ':' && count < FUNCTION_MAX) {
            i32 n = 0;
            for (const char* p = open + 1; p < end && *p != '>' && n < 63; p++) f[count].name[n++] = *p;
            f[count].name[n] = 0;
            f[count].writes = f[count].calls_setup = 0;
            count++;
        } else if (count > 0) {
            b32 msr = 0, fpcr = 0;
            for (const char* p = c; p < end; p++) {
                if ((p[0] == 'm' || p[0] == 'M') && (p[1] == 's' || p[1] == 'S') && (p[2] == 'r' || p[2] == 'R') && (p[3] == '\t' || p[3] == ' ')) msr = 1;
                if (msr && (p[0] == 'F' || p[0] == 'f') && (p[1] == 'P' || p[1] == 'p') && (p[2] == 'C' || p[2] == 'c') && (p[3] == 'R' || p[3] == 'r')) fpcr = 1;
            }
            if (msr && fpcr) f[count - 1].writes = 1;
            for (const char* p = c; p + 2 < end; p++)
                if (p[0] == 'b' && p[1] == 'l' && (p[2] == '\t' || p[2] == ' ') && contains_before_newline(p, "<bmf_fpu_setup>")) f[count - 1].calls_setup = 1;
        }
        c = *end ? end + 1 : end;
    }
    b32 setup_writes = 0;
    for (i32 i = 0; i < count; i++) if (cstr_eq(f[i].name, "bmf_fpu_setup") && f[i].writes) setup_writes = 1;
    b32 thread_ok = 0, init_ok = 0;
    for (i32 i = 0; i < count; i++) {
        b32 ok = f[i].writes || (f[i].calls_setup && setup_writes);
        if (cstr_eq(f[i].name, "linux_thread_main")) thread_ok |= ok;
        else if (!cstr_eq(f[i].name, "bmf_fpu_setup")) init_ok |= ok;
    }
    i32 problems_found = 0;
    if (!thread_ok) { sb_put(problems, "FPCR: linux_thread_main does not write FPCR (msr fpcr, or a call to bmf_fpu_setup that does): platform threads would inherit their creator's FP mode; "); problems_found++; }
    if (!init_ok) { sb_put(problems, "FPCR: the main thread's start (bmf_platform_init, bmf_linux_entry, linux_start or android_engine_main) does not write FPCR; "); problems_found++; }
    return problems_found;
}

// The raw rt_sigaction system calls in llvm-objdump's disassembly `text` of an arm64 binary (task
// 3-32c): an `svc` whose nearest earlier write of w8/x8 in the same function (a `bl`/`blr` clobbers
// it) is `mov w8|x8, #0x86` (134, LINUX_SYS_rt_sigaction on arm64). Release builds inline
// linux_syscall6, so the number is an immediate near its svc; -O0 builds pass it through
// linux_syscall6's parameter and are not counted (there the import rule stands alone). A linear
// scan, no control flow: an approximation that the android_build host check keeps honest (the
// release runner, which installs its handlers with rt_sigaction, must count some). Pure text.
static i32 android_rt_sigaction_sites(const char* text) {
    i32 sites = 0;
    i64 x8 = -1;   // the immediate last moved into w8/x8, -1 when unknown
    for (const char* c = text; *c; ) {
        const char* end = c;
        while (*end && *end != '\n') end++;
        if (c[0] != ' ' && c[0] != '\t') {
            x8 = -1;   // "0000000000009a10 <linux_crash_install>:" starts a function; other lines too
        } else {
            const char* p = c;
            while (p < end && *p != ':') p++;   // "    9a48:      \tmov\tw8, #0x86"
            if (p < end) p++;
            while (p < end && (*p == ' ' || *p == '\t')) p++;
            const char* mnemonic = p;
            while (p < end && *p != ' ' && *p != '\t') p++;
            i64 mnemonic_len = p - mnemonic;
            while (p < end && (*p == ' ' || *p == '\t')) p++;
            b32 to_x8 = (p + 3 <= end) && (p[0] == 'w' || p[0] == 'x') && p[1] == '8' && p[2] == ',';
            if (mnemonic_len == 3 && starts_with(mnemonic, "svc")) {
                if (x8 == 134) sites++;
            } else if ((mnemonic_len == 2 && starts_with(mnemonic, "bl")) || (mnemonic_len == 3 && starts_with(mnemonic, "blr"))) {
                x8 = -1;
            } else if (to_x8) {
                x8 = -1;
                const char* value = p + 3;
                while (value < end && *value == ' ') value++;
                if (mnemonic_len == 3 && starts_with(mnemonic, "mov") && starts_with(value, "#0x")) {
                    i64 v = 0;
                    for (value += 3; value < end; value++) {
                        char h = *value;
                        i32 digit = h >= '0' && h <= '9' ? h - '0' : h >= 'a' && h <= 'f' ? h - 'a' + 10 : -1;
                        if (digit < 0) break;
                        v = v * 16 + digit;
                    }
                    x8 = v;
                } else if (mnemonic_len == 3 && starts_with(mnemonic, "mov") && value < end && *value == '#') {
                    i64 v = 0;
                    for (value++; value < end && *value >= '0' && *value <= '9'; value++) v = v * 10 + (*value - '0');
                    x8 = v;
                }
            }
        }
        c = *end ? end + 1 : end;
    }
    return sites;
}

// Reads `path` with llvm-readobj and llvm-nm and applies android_elf_problems, then the FPCR rule
// on llvm-objdump's disassembly; a `release` libbmf.so is disassembled whole and must make no raw
// rt_sigaction system call (task 3-32c, android_rt_sigaction_sites). Returns 0 when it passes;
// otherwise prints one {"build":"fail",...,"error":"android_elf"} line.
static i32 android_check(const toolchain* tc, const char* path, b32 library, b32 release, i32* undefined_count, i32* exported_count) {
    linux_import_line lines[LINUX_IMPORT_MAX_LINES];
    i32 line_count = android_imports_read(tc, lines, 0);
    if (line_count < 0) return 1;
    sbuf problems = sb_make(64 * 1024);
    linux_elf e;
    i64 alignments[16];
    i32 failed = linux_elf_read(tc, path, &e, &problems);
    i32 alignment_count = failed ? 0 : android_load_alignments(tc, path, alignments, 16);
    if (alignment_count < 0) { sb_put(&problems, "llvm-readobj --program-headers failed; "); failed = 1; }
    if (!failed) failed = android_elf_problems(&e, alignments, alignment_count, library, lines, line_count, &problems) != 0;
    if (!failed) {
        static char disassembly[1 << 20];
        const char* args[5] = { llvm_tool(tc, "llvm-objdump"), "-d", "--no-show-raw-insn", cat2("--disassemble-symbols=", ANDROID_FPCR_SYMBOLS), path };
        if (run_process(args, 5, disassembly, (i32)sizeof disassembly) != 0) { sb_put(&problems, "llvm-objdump -d failed; "); failed = 1; }
        else failed = android_fpcr_problems(disassembly, &problems) != 0;
    }
    if (!failed && library && release) {
        static char whole[32 << 20];
        const char* args[4] = { llvm_tool(tc, "llvm-objdump"), "-d", "--no-show-raw-insn", path };
        i32 sites = run_process(args, 4, whole, (i32)sizeof whole) != 0 ? -1 : android_rt_sigaction_sites(whole);
        if (sites < 0) { sb_put(&problems, "llvm-objdump -d (whole) failed; "); failed = 1; }
        else if (sites > 0) {
            sb_put(&problems, "makes the raw rt_sigaction system call ("); sb_put_i64(&problems, sites);
            sb_put(&problems, " sites): the APK installs its crash handlers through libc's sigaction only, so ART's libsigchain keeps its SIGSEGV handler first (D-03 as amended 2026-12-06); ");
            failed = 1;
        }
    }
    if (undefined_count) *undefined_count = e.undefined_count;
    if (exported_count) *exported_count = e.exported_count;
    if (!failed) return 0;
    sbuf b = sb_make(problems.len + 1024);
    sb_put(&b, "{\"build\":\"fail\",\"target\":\"android-arm64\",\"error\":\"android_elf\",\"file\":"); sb_put_json(&b, slashes_forward(path));
    sb_put(&b, ",\"detail\":"); sb_put_json(&b, problems.buf); sb_put(&b, "}");
    out_line(b.buf);
    return 1;
}

// The APK rules (task 3-31): our zip reader accepts it (every local header equal to the central
// directory, every CRC-32); the entries are AndroidManifest.xml, lib/arm64-v8a/libbmf.so and, with
// a pak, assets/game.pak, all stored; the library at a 16 KiB boundary and byte-equal to libbmf.so,
// the pak at 4 KiB and byte-equal to game.pak; the manifest is valid binary XML for NativeActivity
// without code, with "bmf" as android.app.lib_name and debuggable as the config; the v2 signature
// verifies (apk_verify_v2). Appends "<what>; " per problem to `problems`; returns the count.
static i32 android_apk_problems(const u8* apk, i64 len, const u8* library, i64 library_len, const u8* pak, i64 pak_len, b32 debuggable, apk_verify_info* info, sbuf* problems) {
    i32 count = 0;
    const char* why = "";
    apk_zip_entry entries[8];
    apk_zip_info zip;
    if (!apk_zip_read(apk, len, entries, 8, &zip, &why)) { sb_put(problems, cat3("zip: ", why, "; ")); return 1; }
    i32 expected_entries = pak ? 3 : 2;
    static const char* const names[3] = { "AndroidManifest.xml", "lib/arm64-v8a/libbmf.so", "assets/game.pak" };
    if (zip.entry_count != expected_entries) { sb_put(problems, "entry count "); sb_put_i64(problems, zip.entry_count); sb_put(problems, " (expected "); sb_put_i64(problems, expected_entries); sb_put(problems, "); "); count++; }
    for (i32 i = 0; i < zip.entry_count && i < expected_entries; i++) {
        const apk_zip_entry* x = &entries[i];
        if (!cstr_eq(x->name, names[i])) { sb_put(problems, cat3("entry ", x->name, " where ")); sb_put(problems, cat2(names[i], " belongs; ")); count++; continue; }
        if (x->method != 0) { sb_put(problems, cat2(x->name, " is compressed (it must be stored); ")); count++; }
        if (i == 1 && x->data_offset % ANDROID_PAGE) { sb_put(problems, "lib/arm64-v8a/libbmf.so is not at a 16 KiB boundary (offset "); sb_put_i64(problems, x->data_offset); sb_put(problems, "); "); count++; }
        if (i == 2 && x->data_offset % 4096) { sb_put(problems, "assets/game.pak is not at a 4 KiB boundary; "); count++; }
        if (i == 1 && (x->size != library_len || bmf_memcmp(apk + x->data_offset, library, library_len) != 0)) { sb_put(problems, "the APK's library differs from libbmf.so; "); count++; }
        if (i == 2 && (x->size != pak_len || bmf_memcmp(apk + x->data_offset, pak, pak_len) != 0)) { sb_put(problems, "the APK's pak differs from game.pak; "); count++; }
        if (i == 0) {
            static u8 text_memory[64 * 1024];
            apk_buf text = apk_buf_make(text_memory, (i64)sizeof text_memory - 1);
            if (!apk_axml_dump(apk + x->data_offset, x->size, &text, &why)) { sb_put(problems, cat3("manifest: ", why, "; ")); count++; continue; }
            text.data[text.len] = 0;
            const char* t = (const char*)text.data;
            const char* required[5] = { "A: android:name(0x01010003)=\"android.app.NativeActivity\"", "A: android:hasCode(0x0101000c)=false",
                                        "A: android:value(0x01010024)=\"bmf\"", debuggable ? "A: android:debuggable(0x0101000f)=true" : "A: android:debuggable(0x0101000f)=false",
                                        "A: android:name(0x01010003)=\"android.permission.VIBRATE\"" };   // bmf_vibrate (3-32b)
            for (i32 r = 0; r < 5; r++) if (!contains(t, required[r])) { sb_put(problems, cat3("manifest lacks ", required[r], "; ")); count++; }
        }
    }
    if (!apk_verify_v2(apk, len, info, &why)) { sb_put(problems, cat3("v2 signature: ", why, "; ")); count++; }
    return count;
}

// ---------------------------------------------------------------- the debug key (O-8)
// 64 bits from the CPU's RDSEED (NIST SP 800-90B/C entropy source), RDRAND when there is none.
// 0 when the CPU has neither or it keeps failing.
static b32 cpu_random_u64(u64* out) {
    u32 a = 0, b = 0, c = 0, d = 0;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0), "c"(0));
    b32 rdseed = 0;
    if (a >= 7) {
        __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(7), "c"(0));
        rdseed = (b >> 18) & 1u;
    }
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1), "c"(0));
    b32 rdrand = (c >> 30) & 1u;
    for (i32 tries = 0; tries < 10000; tries++) {
        u64 value = 0;
        u8 ok = 0;
        if (rdseed) __asm__ volatile("rdseed %0\n\tsetc %1" : "=r"(value), "=qm"(ok) : : "cc");
        else if (rdrand) __asm__ volatile("rdrand %0\n\tsetc %1" : "=r"(value), "=qm"(ok) : : "cc");
        else return 0;
        if (ok) { *out = value; return 1; }
        __builtin_ia32_pause();
    }
    return 0;
}

// The debug signing key (O-8; docs/decisions.md 2026-12-06): the PEM file BMF_ANDROID_KEY names
// (unencrypted PKCS #8 "PRIVATE KEY" or PKCS #1 "RSA PRIVATE KEY": a key of the owner's), else
// keys/android_debug.pem in the framework folder (git-ignored), made on the first `build android`:
// 2048-bit RSA from 64 bytes of RDSEED and the time, hashed (SHA-256) into apk_random's seed. The key
// is written once and never printed; the line says where it is and the certificate's SHA-256.
static void android_key(const toolchain* tc, apk_rsa_key* key) {
    char* env = env_var("BMF_ANDROID_KEY");
    char* path = env && env[0] ? env : cat2(tc->root, "\\keys\\android_debug.pem");
    if (!file_exists(path)) {
        if (env && env[0]) fail_json("android_key_missing", slashes_forward(path));
        i64 started = elapsed_ms();
        u8 entropy[72];
        for (i32 i = 0; i < 8; i++) {
            u64 value = 0;
            if (!cpu_random_u64(&value)) fail_json("android_key_no_entropy", "the CPU has neither RDSEED nor RDRAND: make a key elsewhere (openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:2048) and name it in BMF_ANDROID_KEY");
            bmf_memcpy(entropy + 8 * i, &value, 8);
        }
        i64 ticks = 0;
        QueryPerformanceCounter(&ticks);
        bmf_memcpy(entropy + 64, &ticks, 8);
        u8 seed[32];
        apk_sha256(entropy, (i64)sizeof entropy, seed);
        apk_random random;
        apk_random_init(&random, seed);
        static apk_rsa_key fresh;
        if (!apk_rsa_generate(&fresh, 2048, &random)) fail_json("android_key_failed", "key generation");
        static u8 pem_memory[8192];
        apk_buf pem = apk_buf_make(pem_memory, (i64)sizeof pem_memory);
        apk_key_write_pem(&fresh, &pem);
        make_dirs(path_dir(path));
        b32 written = !pem.overflow && write_file(path, pem.data, pem.len);
        bmf_memset(pem_memory, 0, (i64)sizeof pem_memory);
        bmf_memset(&fresh, 0, (i64)sizeof fresh);
        bmf_memset(&random, 0, (i64)sizeof random);
        bmf_memset(seed, 0, 32);
        bmf_memset(entropy, 0, (i64)sizeof entropy);
        if (!written) fail_json("write_failed", slashes_forward(path));
        sbuf b = sb_make(1024);
        sb_put(&b, "{\"android_key\":\"generated\",\"path\":"); sb_put_json(&b, slashes_forward(path));
        sb_put(&b, ",\"bits\":2048,\"ms\":"); sb_put_i64(&b, elapsed_ms() - started); sb_put(&b, "}");
        out_line(b.buf);
    }
    i64 len = 0;
    u8* text = read_file(path, &len);
    const char* why = "";
    if (!text || !apk_key_read_pem(text, len, key, &why)) fail_json("android_key_invalid", cat3(slashes_forward(path), ": ", text ? why : "unreadable"));
    bmf_memset(text, 0, len);
}

// The package name: org.bmf.<game folder> with other bytes as _ and a letter first ("_assets" ->
// org.bmf.g_assets): Java package segments start with a letter.
static char* android_package(const char* game) {
    sbuf b = sb_make(cstr_len(game) + 16);
    sb_put(&b, "org.bmf.");
    b32 letter = (game[0] >= 'a' && game[0] <= 'z') || (game[0] >= 'A' && game[0] <= 'Z');
    if (!letter) sb_put_char(&b, 'g');
    for (const char* c = game; *c; c++) {
        b32 ok = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9');
        sb_put_char(&b, ok ? *c : '_');
    }
    return b.buf;
}

static void sb_put_hex_bytes(sbuf* b, const u8* data, i32 n) {
    for (i32 i = 0; i < n; i++) { char s[3] = { "0123456789abcdef"[data[i] >> 4], "0123456789abcdef"[data[i] & 15], 0 }; sb_put(b, s); }
}

// `agent`: a release build with BMF_AGENT=1 (--agent; out/<game>/android-arm64-release-agent).
static i32 command_android(const toolchain* tc, const char* config, const char* game_arg, b32 agent) {
    b32 release;
    if (cstr_eq(config, "debug")) release = 0;
    else if (cstr_eq(config, "release")) release = 1;
    else { usage(); return 1; }
    if (agent && !release) usage();   // debug builds always have the agent tools
    char* game_dir = full_path(game_arg);
    if (!game_dir || !dir_exists(game_dir)) fail_json("game_dir_not_found", game_arg);
    if (!file_exists(cat2(game_dir, "\\game.c"))) fail_json("game_c_not_found", cat2(game_dir, "\\game.c"));
    const char* game = path_name(game_dir);
    char* target_config = cat3("android-arm64-", config, agent ? "-agent" : "");
    char* out_dir = cat3(tc->root, "\\out\\", cat3(game, "\\", target_config));
    char* gen_dir = cat3(tc->root, "\\out\\gen\\", cat3(game, "\\", target_config));
    sbuf f = sb_make(4096);
    sb_put(&f, "{\"build\":\"fail\",\"target\":\"android-arm64\",\"config\":"); sb_put_json(&f, config);
    sb_put(&f, ",\"game\":"); sb_put_json(&f, game);
    const char* error = 0;
    char* stubs[16];
    if (bake_step(tc, game_dir, 0) != 0) error = "bake_failed";   // assets.h must exist before the game compiles
    else if (linux_shaders(tc, 0) != 0) error = "shader_compile_failed";   // shaders_vulkan.h (the backend is compiled in, gpu.h)
    else if (android_stubs(tc, 1, stubs, 16, 0) < 0) error = "android_stub_failed";
    if (error) {
        sb_put(&f, ",\"error\":"); sb_put_json(&f, error); sb_put(&f, ",\"ms\":"); sb_put_i64(&f, elapsed_ms()); sb_put(&f, "}");
        out_line(f.buf);
        return 1;
    }
    binary_desc bins[2] = {
        { BIN_RUNTIME_EXE, "runtime", release, game_dir, gen_dir, cat2(out_dir, "\\game"), agent, TARGET_ANDROID_ARM64 },
        { BIN_ANDROID_ACTIVITY, "library", release, game_dir, gen_dir, cat2(out_dir, "\\libbmf.so"), agent, TARGET_ANDROID_ARM64 },
    };
    const char* status[2] = { "skipped", "skipped" };
    b32 failed = 0, any_built = 0;
    i32 undefined[2] = { 0, 0 }, exported[2] = { 0, 0 };
    for (i32 i = 0; i < 2 && !failed; i++) {
        build_status s = build_binary(tc, &bins[i]);
        status[i] = status_name(s);
        failed = s == BUILD_FAILED;
        any_built |= s == BUILD_BUILT;
        // Checked on every command, built or not (as linux_check): a failing binary stays reported.
        if (!failed && android_check(tc, bins[i].out_file, i == 1, release, &undefined[i], &exported[i]) != 0) { failed = 1; status[i] = "android_elf"; }
    }
    if (!failed && copy_pak(tc, game, out_dir) != 0) fail_json("write_failed", slashes_forward(cat2(out_dir, "\\game.pak")));
    // The APK: rebuilt every time (a deterministic function of its inputs), written only when it changed.
    const char* apk_status = "skipped";
    i64 apk_len = 0, library_len = 0, runner_len = 0;
    u8 certificate_hash[32];
    bmf_memset(certificate_hash, 0, 32);
    if (!failed) {
        u8* library = read_file(bins[1].out_file, &library_len);
        u8* runner = read_file(bins[0].out_file, &runner_len);
        char* pak_path = cat3(tc->root, "\\out\\gen\\", cat2(game, "\\game.pak"));
        i64 pak_len = 0;
        u8* pak = file_exists(pak_path) ? read_file(pak_path, &pak_len) : 0;
        if (!library || !runner) fail_json("read_failed", slashes_forward(bins[1].out_file));
        static apk_rsa_key key;
        android_key(tc, &key);
        static u8 cert_memory[4096];
        apk_buf certificate = apk_buf_make(cert_memory, (i64)sizeof cert_memory);
        if (!apk_x509_self_signed(&key, "bmf Android Debug", &certificate)) fail_json("android_key_invalid", "no certificate could be made for the key");
        apk_sha256(certificate.data, certificate.len, certificate_hash);
        i64 cap = library_len + pak_len + (1 << 20);
        apk_buf scratch = apk_buf_make(push(cap), cap);
        apk_buf apk = apk_buf_make(push(cap), cap);
        apk_build_desc d = { { android_package(game), game, "bmf", 1, "1.0", 26, 34, !release || agent }, library, library_len, pak, pak_len, &key, certificate.data, certificate.len };
        const char* why = "";
        b32 built = apk_build(&d, &scratch, &apk, &why);
        bmf_memset(&key, 0, (i64)sizeof key);
        sbuf problems = sb_make(16 * 1024);
        apk_verify_info info;
        if (!built) sb_put(&problems, why);
        else android_apk_problems(apk.data, apk.len, library, library_len, pak, pak_len, !release || agent, &info, &problems);
        if (problems.len) {
            sbuf b = sb_make(problems.len + 1024);
            sb_put(&b, "{\"build\":\"fail\",\"target\":\"android-arm64\",\"error\":\"android_apk\",\"detail\":"); sb_put_json(&b, problems.buf); sb_put(&b, "}");
            out_line(b.buf);
            failed = 1;
            apk_status = "android_apk";
        } else {
            char* apk_path = cat2(out_dir, "\\game.apk");
            i64 old_len = 0;
            u8* old = file_exists(apk_path) ? read_file(apk_path, &old_len) : 0;
            b32 same = old && old_len == apk.len && bmf_memcmp(old, apk.data, apk.len) == 0;
            if (!same && !write_file(apk_path, apk.data, apk.len)) fail_json("write_failed", slashes_forward(apk_path));
            apk_status = same ? "up_to_date" : "built";
            any_built |= !same;
            apk_len = apk.len;
        }
    }
    sbuf b = sb_make(8192);
    sb_put(&b, "{\"build\":"); sb_put(&b, failed ? "\"fail\"" : any_built ? "\"ok\"" : "\"up_to_date\"");
    sb_put(&b, ",\"target\":\"android-arm64\",\"config\":"); sb_put_json(&b, config);
    if (agent) sb_put(&b, ",\"agent\":true");
    sb_put(&b, ",\"game\":"); sb_put_json(&b, game);
    sb_put(&b, ",\"ms\":"); sb_put_i64(&b, elapsed_ms());
    sb_put(&b, ",\"out\":"); sb_put_json(&b, slashes_forward(out_dir));
    sb_put(&b, ",\"binaries\":{\"runtime\":"); sb_put_json(&b, status[0]); sb_put(&b, ",\"library\":"); sb_put_json(&b, status[1]);
    sb_put(&b, ",\"apk\":"); sb_put_json(&b, apk_status); sb_put(&b, "}");
    if (!failed) {
        sb_put(&b, ",\"apk_bytes\":"); sb_put_i64(&b, apk_len);
        sb_put(&b, ",\"library_bytes\":"); sb_put_i64(&b, library_len);
        sb_put(&b, ",\"runner_bytes\":"); sb_put_i64(&b, runner_len);
        sb_put(&b, ",\"library_imports\":"); sb_put_i64(&b, undefined[1]);
        sb_put(&b, ",\"runner_imports\":"); sb_put_i64(&b, undefined[0]);
        sb_put(&b, ",\"certificate_sha256\":\""); sb_put_hex_bytes(&b, certificate_hash, 32); sb_put(&b, "\"");
    }
    sb_put(&b, "}");
    out_line(b.buf);
    return failed ? 1 : 0;
}

// The unit-test runner as an Android executable (task 3-32): out/test/android-arm64-debug/test,
// built when its inputs changed (the Vulkan shader headers and the runner's link stubs first), then
// android_check's runner rules. Returns its path, or 0 when it does not build. No phone runs it
// here: `adb push` it to /data/local/tmp and run it from the framework's copy there (owner).
static const char* android_test_runner(const toolchain* tc, build_status* status) {
    char* stubs[16];
    *status = BUILD_FAILED;
    if (linux_shaders(tc, 1) != 0 || android_stubs(tc, 0, stubs, 16, 0) < 0) return 0;
    binary_desc tests = { BIN_TESTS, "tests", 0, 0, cat2(tc->root, "\\out\\gen\\test\\android-arm64-debug"), cat2(tc->root, "\\out\\test\\android-arm64-debug\\test"), 0, TARGET_ANDROID_ARM64 };
    *status = build_binary(tc, &tests);
    if (*status == BUILD_FAILED || android_check(tc, tests.out_file, 0, 0, 0, 0) != 0) return 0;
    return tests.out_file;
}

// Host check `android_build` (task 3-31): hello (debug and release) and _assets (release, the APK
// with assets/game.pak) build for android-arm64 and meet android_check's and android_apk_problems'
// rules (read again here), and the rules catch what they are for, on fixtures linked here:
// outline atomics left on (the link fails naming __aarch64_cas4_acq_rel), a stray libc call (the
// runner's link fails naming strlen), 4 KiB segments, an extra export of libbmf.so, an APK whose
// library byte changed after signing, and an APK with the library at a 4 KiB boundary. No phone.
static i32 host_check_android_build(const toolchain* tc) {
    struct { const char* game; const char* config; } runs[3] = { { "hello", "debug" }, { "hello", "release" }, { "_assets", "release" } };
    sbuf problems = sb_make(64 * 1024);
    i64 started = elapsed_ms();
    for (i32 r = 0; r < 3; r++) {
        if (command_android(tc, runs[r].config, cat3(tc->root, "\\games\\", runs[r].game), 0) != 0) { sb_put(&problems, cat3("games/", runs[r].game, cat3(" ", runs[r].config, " does not build (lines above); "))); }
    }
    if (problems.len) {
        sbuf fail = sb_make(2 * problems.len + 256);
        sb_put(&fail, "\"ok\":0,\"detail\":"); sb_put_json(&fail, problems.buf);
        host_check_line("android_build", fail.buf);
        return 1;
    }
    linux_import_line lines[LINUX_IMPORT_MAX_LINES];
    i32 line_count = android_imports_read(tc, lines, 0);
    char* library_stubs[16];
    char* runner_stubs[16];
    char* version_script = 0;
    i32 library_stub_count = android_stubs(tc, 1, library_stubs, 16, &version_script);
    i32 runner_stub_count = android_stubs(tc, 0, runner_stubs, 16, 0);
    if (line_count < 0 || library_stub_count < 0 || runner_stub_count < 0) { host_check_line("android_build", "\"ok\":0,\"detail\":\"the import list or the stubs failed (lines above)\""); return 1; }
    // The built files, read again.
    i32 binaries = 0, apks = 0, fpcr_checked = 0;
    i64 hello_release_apk = 0, hello_release_library = 0, hello_release_runner = 0, assets_pak_offset = 0;
    linux_elf facts[2], other;
    bmf_memset(facts, 0, (i64)sizeof facts);
    facts[0].interpreter = facts[1].interpreter = "";
    for (i32 r = 0; r < 3; r++) {
        char* dir = cat3(tc->root, "\\out\\", cat3(runs[r].game, "\\android-arm64-", runs[r].config));
        const char* files[2] = { "\\game", "\\libbmf.so" };
        for (i32 k = 0; k < 2; k++) {
            char* path = cat2(dir, files[k]);
            i64 alignments[16];
            i32 alignment_count = android_load_alignments(tc, path, alignments, 16);
            linux_elf* e = r == 1 ? &facts[k] : &other;   // hello release: the facts reported
            if (linux_elf_read(tc, path, e, &problems) || alignment_count < 0) continue;
            android_elf_problems(e, alignments, alignment_count, k == 1, lines, line_count, &problems);
            static char disassembly[1 << 20];
            const char* objdump[5] = { llvm_tool(tc, "llvm-objdump"), "-d", "--no-show-raw-insn", cat2("--disassemble-symbols=", ANDROID_FPCR_SYMBOLS), path };
            if (run_process(objdump, 5, disassembly, (i32)sizeof disassembly) != 0) sb_put(&problems, cat3("llvm-objdump failed on ", slashes_forward(path), "; "));
            else if (android_fpcr_problems(disassembly, &problems) == 0) fpcr_checked++;
            binaries++;
        }
        i64 apk_len = 0, library_len = 0, pak_len = 0, runner_len = 0;
        u8* apk = read_file(cat2(dir, "\\game.apk"), &apk_len);
        u8* library = read_file(cat2(dir, "\\libbmf.so"), &library_len);
        if (!read_file(cat2(dir, "\\game"), &runner_len)) sb_put(&problems, cat3("missing ", runs[r].game, " runner; "));
        char* pak_path = cat3(tc->root, "\\out\\gen\\", cat2(runs[r].game, "\\game.pak"));
        u8* pak = file_exists(pak_path) ? read_file(pak_path, &pak_len) : 0;
        apk_verify_info info;
        if (!apk || !library) { sb_put(&problems, cat3("missing ", runs[r].game, " APK or library; ")); continue; }
        if (android_apk_problems(apk, apk_len, library, library_len, pak, pak_len, cstr_eq(runs[r].config, "debug"), &info, &problems) == 0) apks++;
        if (r == 2 && !pak) sb_put(&problems, "games/_assets has no game.pak (the APK pak check did not run); ");
        if (r == 2 && pak) {
            apk_zip_entry entries[8];
            apk_zip_info zip;
            const char* why = "";
            if (apk_zip_read(apk, apk_len, entries, 8, &zip, &why) && zip.entry_count == 3) assets_pak_offset = entries[2].data_offset;
        }
        if (r == 1) { hello_release_apk = apk_len; hello_release_library = library_len; hello_release_runner = runner_len; }
    }

    // Fixtures: out/gen/android-arm64/check/.
    char* dir = cat2(tc->root, "\\out\\gen\\android-arm64\\check");
    make_dirs(dir);
    static char output[64 * 1024];
    i32 fixtures = 0;
    static const char fixture_c[] = "__attribute__((visibility(\"default\"))) int ANativeActivity_onCreate(int* p);\n"
                                    "int ANativeActivity_onCreate(int* p) { int expected = 0; return __atomic_compare_exchange_n(p, &expected, 1, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); }\n"
                                    "__attribute__((visibility(\"default\"))) int fixture_extra(void);\n"
                                    "int fixture_extra(void) { return 7; }\n";
    char* fixture_path = cat2(dir, "\\fixture.c");
    if (!write_file(fixture_path, fixture_c, (i64)sizeof fixture_c - 1)) fail_json("write_failed", fixture_path);
    struct { const char* name; b32 outline; b32 version_script; const char* pages; const char* expect; b32 link_fails; } cases[] = {
        { "outline_atomics", 1, 1, "-Wl,-z,max-page-size=16384", "undefined symbol: __aarch64_cas4_acq_rel", 1 },
        { "pages_4k", 0, 1, "-Wl,-z,max-page-size=4096", "PT_LOAD alignment 4096", 0 },
        { "extra_export", 0, 0, "-Wl,-z,max-page-size=16384", "exports fixture_extra", 0 },
        { "no_sigaction", 0, 1, "-Wl,-z,max-page-size=16384", "does not import sigaction", 0 },   // 3-32c: crash handlers through a raw rt_sigaction
    };
    for (i32 k = 0; k < (i32)(sizeof cases / sizeof cases[0]); k++) {
        const char* args[48];
        i32 count = 0;
        args[count++] = tc->clang;
        for (i32 i = 0; FLAGS_ANDROID_ARM64[i]; i++) if (!cases[k].outline || !cstr_eq(FLAGS_ANDROID_ARM64[i], "-mno-outline-atomics")) args[count++] = FLAGS_ANDROID_ARM64[i];
        args[count++] = "-ffreestanding"; args[count++] = "-nostdlib"; args[count++] = "-fno-builtin"; args[count++] = "-O1"; args[count++] = "-fvisibility=hidden";
        for (i32 i = 0; LINK_ANDROID_COMMON[i]; i++) args[count++] = LINK_ANDROID_COMMON[i];
        for (i32 i = 0; LINK_ANDROID_SO[i]; i++) args[count++] = LINK_ANDROID_SO[i];
        if (cases[k].version_script) args[count++] = cat2("-Wl,--version-script,", slashes_forward(version_script));
        args[count++] = cases[k].pages;
        args[count++] = fixture_path;
        for (i32 i = 0; i < library_stub_count; i++) args[count++] = library_stubs[i];
        char* out_path = cat3(dir, "\\", cat2(cases[k].name, ".so"));
        args[count++] = "-o"; args[count++] = out_path;
        fixtures++;
        i32 code = run_process(args, count, output, (i32)sizeof output);
        if (cases[k].link_fails) {
            if (code == 0 || !contains(output, cases[k].expect)) sb_put(&problems, cat3("fixture ", cases[k].name, ": the link did not fail naming the helper; "));
            continue;
        }
        if (code != 0) { sb_put(&problems, cat3("fixture ", cases[k].name, " does not link: ")); sb_put(&problems, output); sb_put(&problems, "; "); continue; }
        linux_elf fixture;
        sbuf found = sb_make(4096);
        i64 alignments[16];
        i32 alignment_count = android_load_alignments(tc, out_path, alignments, 16);
        if (linux_elf_read(tc, out_path, &fixture, &found) != 0 || alignment_count < 0) { sb_put(&problems, cat3("fixture ", cases[k].name, " unreadable; ")); continue; }
        android_elf_problems(&fixture, alignments, alignment_count, 1, lines, line_count, &found);
        if (!contains(found.buf, cases[k].expect)) { sb_put(&problems, cat3("fixture ", cases[k].name, " not caught (found: ")); sb_put(&problems, found.buf); sb_put(&problems, "); "); }
    }
    // A stray libc call in the runner: its link fails naming the symbol.
    static const char stray_c[] = "extern unsigned long strlen(const char* s);\n"
                                  "__attribute__((visibility(\"hidden\"))) void fixture_start(void);\n"
                                  "void fixture_start(void) { volatile unsigned long n = strlen(\"x\"); (void)n; for (;;) {} }\n";
    char* stray_path = cat2(dir, "\\stray.c");
    if (!write_file(stray_path, stray_c, (i64)sizeof stray_c - 1)) fail_json("write_failed", stray_path);
    {
        const char* args[40];
        i32 count = 0;
        args[count++] = tc->clang;
        for (i32 i = 0; FLAGS_ANDROID_ARM64[i]; i++) args[count++] = FLAGS_ANDROID_ARM64[i];
        args[count++] = "-ffreestanding"; args[count++] = "-nostdlib"; args[count++] = "-fno-builtin";
        for (i32 i = 0; LINK_ANDROID_COMMON[i]; i++) args[count++] = LINK_ANDROID_COMMON[i];
        args[count++] = "-pie"; args[count++] = "-Wl,-e,fixture_start";
        args[count++] = stray_path;
        for (i32 i = 0; i < runner_stub_count; i++) args[count++] = runner_stubs[i];
        args[count++] = "-o"; args[count++] = cat2(dir, "\\stray");
        i32 code = run_process(args, count, output, (i32)sizeof output);
        fixtures++;
        if (code == 0 || !contains(output, "undefined symbol: strlen")) sb_put(&problems, "fixture stray strlen: the link did not fail naming strlen; ");
    }
    // Task 3-32c: the runner calling sigaction (the APK's only) links against the shared libc.so stub
    // and is refused by the rules.
    static const char runner_sigaction_c[] = "extern int sigaction(int signal, const void* action, void* old);\n"
                                             "__attribute__((visibility(\"hidden\"))) void fixture_start(void);\n"
                                             "void fixture_start(void) { sigaction(11, 0, 0); for (;;) {} }\n";
    char* runner_sigaction_path = cat2(dir, "\\runner_sigaction.c");
    if (!write_file(runner_sigaction_path, runner_sigaction_c, (i64)sizeof runner_sigaction_c - 1)) fail_json("write_failed", runner_sigaction_path);
    {
        const char* args[40];
        i32 count = 0;
        args[count++] = tc->clang;
        for (i32 i = 0; FLAGS_ANDROID_ARM64[i]; i++) args[count++] = FLAGS_ANDROID_ARM64[i];
        args[count++] = "-ffreestanding"; args[count++] = "-nostdlib"; args[count++] = "-fno-builtin";
        for (i32 i = 0; LINK_ANDROID_COMMON[i]; i++) args[count++] = LINK_ANDROID_COMMON[i];
        args[count++] = "-pie"; args[count++] = "-Wl,-e,fixture_start";
        args[count++] = runner_sigaction_path;
        for (i32 i = 0; i < runner_stub_count; i++) args[count++] = runner_stubs[i];
        char* out_path = cat2(dir, "\\runner_sigaction");
        args[count++] = "-o"; args[count++] = out_path;
        fixtures++;
        linux_elf fixture;
        sbuf found = sb_make(4096);
        i64 alignments[16];
        if (run_process(args, count, output, (i32)sizeof output) != 0) { sb_put(&problems, "fixture runner_sigaction does not link: "); sb_put(&problems, output); sb_put(&problems, "; "); }
        else if (linux_elf_read(tc, out_path, &fixture, &found) != 0) sb_put(&problems, "fixture runner_sigaction unreadable; ");
        else {
            i32 alignment_count = android_load_alignments(tc, out_path, alignments, 16);
            android_elf_problems(&fixture, alignments, alignment_count, 0, lines, line_count, &found);
            if (!contains(found.buf, "imports sigaction (the APK's only")) { sb_put(&problems, "fixture runner_sigaction not caught (found: "); sb_put(&problems, found.buf); sb_put(&problems, "); "); }
        }
    }
    // APK fixtures from hello's release APK: a library byte changed after signing; the library at a
    // 4 KiB boundary (zipped and signed here).
    char* hello_dir = cat2(tc->root, "\\out\\hello\\android-arm64-release");
    i64 apk_len = 0, library_len = 0;
    u8* apk = read_file(cat2(hello_dir, "\\game.apk"), &apk_len);
    u8* library = read_file(cat2(hello_dir, "\\libbmf.so"), &library_len);
    if (apk && library) {
        apk_verify_info info;
        u8* tampered = (u8*)push(apk_len);
        bmf_memcpy(tampered, apk, apk_len);
        tampered[ANDROID_PAGE + library_len / 2] ^= 0x01;   // inside the library (its data starts at 16 KiB)
        // The CRC-32 fixed in the local header and the central directory too, so that only the
        // signature can notice (a plain corruption is caught by the zip reader first).
        apk_zip_entry original[8];
        apk_zip_info original_zip;
        const char* original_why = "";
        if (apk_zip_read(apk, apk_len, original, 8, &original_zip, &original_why) && original_zip.entry_count >= 2) {
            u32 crc = apk_crc32(0, tampered + original[1].data_offset, original[1].size);
            i64 central = original_zip.central_offset;
            for (i32 i = 0; i < 1; i++) central += 46 + read_u16_le(apk + central + 28) + read_u16_le(apk + central + 30) + read_u16_le(apk + central + 32);   // to the library's central entry
            for (i32 b = 0; b < 4; b++) {
                tampered[original[1].header_offset + 14 + b] = (u8)(crc >> (8 * b));
                tampered[central + 16 + b] = (u8)(crc >> (8 * b));
            }
        }
        sbuf found = sb_make(4096);
        android_apk_problems(tampered, apk_len, library, library_len, 0, 0, 0, &info, &found);
        fixtures++;
        if (!contains(found.buf, "v2 signature: the APK content digest does not match") || contains(found.buf, "zip: ")) { sb_put(&problems, "fixture apk_tampered not caught by the signature (found: "); sb_put(&problems, found.buf); sb_put(&problems, "); "); }
        static apk_rsa_key key;
        android_key(tc, &key);
        static u8 cert_memory[4096];
        apk_buf certificate = apk_buf_make(cert_memory, (i64)sizeof cert_memory);
        apk_x509_self_signed(&key, "bmf Android Debug", &certificate);
        apk_zip_entry entries[8];
        apk_zip_info zip;
        const char* why = "";
        if (apk_zip_read(apk, apk_len, entries, 8, &zip, &why)) {
            apk_zip_input inputs[2] = { { "AndroidManifest.xml", apk + entries[0].data_offset, entries[0].size, 4 }, { "lib/arm64-v8a/libbmf.so", library, library_len, 4096 } };
            i64 cap = library_len + (1 << 20);
            apk_buf zip_buf = apk_buf_make(push(cap), cap), signed_buf = apk_buf_make(push(cap), cap);
            b32 made = apk_zip_write(inputs, 2, &zip_buf) > 0 && apk_sign_v2(zip_buf.data, zip_buf.len, &key, certificate.data, certificate.len, &signed_buf, &why);
            sbuf misaligned = sb_make(4096);
            if (made) android_apk_problems(signed_buf.data, signed_buf.len, library, library_len, 0, 0, 0, &info, &misaligned);
            fixtures++;
            if (!made || !contains(misaligned.buf, "lib/arm64-v8a/libbmf.so is not at a 16 KiB boundary")) { sb_put(&problems, "fixture apk_4k_library not caught (found: "); sb_put(&problems, misaligned.buf); sb_put(&problems, "); "); }
        }
        bmf_memset(&key, 0, (i64)sizeof key);
    } else {
        sb_put(&problems, "hello's release APK or library missing; ");
    }
    // FPCR fixtures (task 3-32a): disassembly texts in llvm-objdump's form. The first two pass (a
    // debug build: the call to bmf_fpu_setup; a release build: inlined msr), the others must be caught.
    struct { const char* name; const char* text; i32 expected; } fpcr_cases[5] = {
        { "fpcr_debug", "0000000000063400 <linux_thread_main>:\n   63410:      \tbl\t0x5b544 <bmf_fpu_setup>\n"
                        "000000000005b25c <bmf_platform_init>:\n   5b26c:      \tbl\t0x5b544 <bmf_fpu_setup>\n"
                        "000000000005b544 <bmf_fpu_setup>:\n   5b548:      \tmsr\tFPCR, x8\n   5b54c:      \tret\n", 0 },
        { "fpcr_release", "0000000000021678 <linux_thread_main>:\n   2169c:      \tmsr\tFPCR, x8\n"
                          "00000000000098d0 <linux_start>:\n    98e0:      \tmsr\tFPCR, x0\n", 0 },
        { "fpcr_none", "0000000000063400 <linux_thread_main>:\n   63410:      \tbl\t0x5b544 <bmf_fpu_setup>\n"
                       "000000000005b25c <bmf_platform_init>:\n   5b26c:      \tbl\t0x5b544 <bmf_fpu_setup>\n"
                       "000000000005b544 <bmf_fpu_setup>:\n   5b548:      \tret\n", 2 },
        { "fpcr_thread_missing", "0000000000021678 <linux_thread_main>:\n   2169c:      \tmov\tx0, x8\n"
                                 "00000000000098d0 <linux_start>:\n    98e0:      \tmsr\tFPCR, x0\n", 1 },
        { "fpcr_read_only", "0000000000021678 <linux_thread_main>:\n   2169c:      \tmrs\tx8, FPCR\n"
                            "00000000000098d0 <android_engine_main>:\n    98e0:      \tmrs\tx0, FPCR\n", 2 },
    };
    for (i32 k = 0; k < 5; k++) {
        sbuf found = sb_make(1024);
        i32 got = android_fpcr_problems(fpcr_cases[k].text, &found);
        fixtures++;
        if (got != fpcr_cases[k].expected) { sb_put(&problems, cat3("fixture ", fpcr_cases[k].name, " gave ")); sb_put_i64(&problems, got); sb_put(&problems, " FPCR problems (expected "); sb_put_i64(&problems, fpcr_cases[k].expected); sb_put(&problems, cat3("): ", found.buf, "; ")); }
    }
    // Task 3-32c: the raw rt_sigaction scan. The release runner installs its handlers with the raw
    // system call, so it must count sites (the pattern still matches the code clang emits); hello's
    // release libbmf.so must count none (android_check refused it otherwise). Then text fixtures.
    i32 runner_rt_sigaction = -1, library_rt_sigaction = -1;
    {
        static char whole[32 << 20];
        const char* names[2] = { "\\game", "\\libbmf.so" };
        for (i32 k = 0; k < 2; k++) {
            const char* args[4] = { llvm_tool(tc, "llvm-objdump"), "-d", "--no-show-raw-insn", cat2(hello_dir, names[k]) };
            i32 sites = run_process(args, 4, whole, (i32)sizeof whole) != 0 ? -1 : android_rt_sigaction_sites(whole);
            if (k == 0) runner_rt_sigaction = sites; else library_rt_sigaction = sites;
        }
        if (runner_rt_sigaction <= 0) sb_put(&problems, "the release runner shows no rt_sigaction system call: android_rt_sigaction_sites no longer matches clang's code; ");
        if (library_rt_sigaction != 0) sb_put(&problems, "hello's release libbmf.so makes the raw rt_sigaction system call; ");
    }
    struct { const char* name; const char* text; i32 expected; } sigaction_cases[4] = {
        { "rt_sigaction_svc", "0000000000009a10 <f>:\n    9a48:      \tmov\tw8, #0x86               // =134\n    9a4c:      \tsvc\t#0\n", 1 },
        { "rt_sigaction_x8_kept", "0000000000009a10 <f>:\n    9a48:      \tmov\tx8, #0x86\n    9a4c:      \tmov\tx0, #0xb\n    9a50:      \tsvc\t#0\n    9a54:      \tsvc\t#0\n", 2 },
        { "rt_sigaction_bl_clobbers", "0000000000009a10 <f>:\n    9a48:      \tmov\tw8, #0x86\n    9a4c:      \tbl\t0x1234 <g>\n    9a50:      \tsvc\t#0\n", 0 },
        { "other_system_call", "0000000000009a10 <f>:\n    9a48:      \tmov\tw8, #0x86\n0000000000009b00 <g>:\n    9b04:      \tmov\tw8, #0x40\n    9b08:      \tsvc\t#0\n", 0 },
    };
    for (i32 k = 0; k < 4; k++) {
        i32 got = android_rt_sigaction_sites(sigaction_cases[k].text);
        fixtures++;
        if (got != sigaction_cases[k].expected) { sb_put(&problems, cat3("fixture ", sigaction_cases[k].name, " counted ")); sb_put_i64(&problems, got); sb_put(&problems, " rt_sigaction sites (expected "); sb_put_i64(&problems, sigaction_cases[k].expected); sb_put(&problems, "); "); }
    }
    // The unit-test runner as an Android executable (task 3-32): it compiles with every warning
    // flag and links under the runner's rules (android_check). It runs only on a phone (owner).
    build_status test_status;
    const char* test_runner = android_test_runner(tc, &test_status);
    i64 test_runner_bytes = 0;
    if (!test_runner) sb_put(&problems, "the Android unit-test runner does not build or fails android_check (lines above); ");
    else read_file(test_runner, &test_runner_bytes);
    sbuf result = sb_make(problems.len + 1024);
    sb_put(&result, problems.len ? "\"ok\":0" : "\"ok\":1");
    sb_put(&result, ",\"binaries\":"); sb_put_i64(&result, binaries);
    sb_put(&result, ",\"fpcr_checked\":"); sb_put_i64(&result, fpcr_checked);
    sb_put(&result, ",\"test_runner\":"); sb_put_json(&result, status_name(test_status));
    sb_put(&result, ",\"test_runner_bytes\":"); sb_put_i64(&result, test_runner_bytes);
    sb_put(&result, ",\"apks\":"); sb_put_i64(&result, apks);
    sb_put(&result, ",\"interpreter\":"); sb_put_json(&result, facts[0].interpreter);
    sb_put(&result, ",\"library_needed\":\"");
    for (i32 i = 0; i < facts[1].needed_count; i++) { if (i) sb_put(&result, " "); sb_put(&result, facts[1].needed[i]); }
    sb_put(&result, "\",\"library_imports\":"); sb_put_i64(&result, facts[1].undefined_count);
    sb_put(&result, ",\"library_exports\":"); sb_put_i64(&result, facts[1].exported_count);
    sb_put(&result, ",\"runner_imports\":"); sb_put_i64(&result, facts[0].undefined_count);
    sb_put(&result, ",\"runner_exports\":"); sb_put_i64(&result, facts[0].exported_count);
    sb_put(&result, ",\"runner_rt_sigaction_sites\":"); sb_put_i64(&result, runner_rt_sigaction);
    sb_put(&result, ",\"library_rt_sigaction_sites\":"); sb_put_i64(&result, library_rt_sigaction);
    sb_put(&result, ",\"hello_release_apk_bytes\":"); sb_put_i64(&result, hello_release_apk);
    sb_put(&result, ",\"hello_release_library_bytes\":"); sb_put_i64(&result, hello_release_library);
    sb_put(&result, ",\"hello_release_runner_bytes\":"); sb_put_i64(&result, hello_release_runner);
    sb_put(&result, ",\"assets_pak_offset\":"); sb_put_i64(&result, assets_pak_offset);
    sb_put(&result, ",\"fixtures\":"); sb_put_i64(&result, fixtures);
    sb_put(&result, ",\"ms\":"); sb_put_i64(&result, elapsed_ms() - started);
    if (problems.len) { sb_put(&result, ",\"detail\":"); sb_put_json(&result, problems.buf); }
    host_check_line("android_build", result.buf);
    return problems.len ? 1 : 0;
}
// ================================================================ macOS and iOS (task 3-40)
// Mach-O executables for macOS arm64 and x86_64 (one universal file) and iOS arm64, built here
// with clang and ld64.lld (D-02 as amended by A-17: no Apple SDK on Windows). libSystem, libobjc
// and the frameworks are linked against .tbd text stubs (TAPI v4) generated from our own list,
// src/platform/apple/apple_imports.txt (R1: no SDK file is read or copied), so a call to anything
// else fails the link naming the symbol. ld64.lld writes LC_BUILD_VERSION (-platform_version from
// the target triple: macOS 11.0, iOS 14.0, docs/decisions.md 2026-12-06), LC_MAIN (-e
// _bmf_apple_main) and an ad-hoc, linker-signed code signature (-adhoc_codesign: arm64 macOS
// refuses unsigned code; every slice is signed, x86_64 and iOS too: codesign on the owner's Mac
// replaces the signature, 3-45). Our own fat writer makes the universal file (no lipo) and our
// own reader checks every binary (apple_macho_problems: load commands, minimum OS, entry, dylibs,
// imports against the list, and the code signature's SHA-256 page hashes recomputed from the file,
// against the published CodeDirectory format, xnu's cs_blobs.h). The bundle is written beside it:
//   macOS: out/<g>/macos-<config>/<g>.app/Contents/{Info.plist, PkgInfo, MacOS/game, Resources/game.pak}
//   iOS:   out/<g>/ios-arm64-<config>/<g>.app/{Info.plist, PkgInfo, game, game.pak}
// Nothing here can run a Mach-O: the owner's Mac does (O-9; docs/setup.md).
enum { APPLE_MACOS = 0, APPLE_IOS = 1 };
enum { APPLE_MAX_LIBRARIES = 24, APPLE_MAX_SYMBOLS = 256 };   // libraries of both platforms together (3-45: 17)
enum { APPLE_ARCH_ANY = 0, APPLE_ARCH_X86_64 = 1, APPLE_ARCH_ARM64 = 2 };
enum { APPLE_CPU_X86_64 = 0x01000007, APPLE_CPU_ARM64 = 0x0100000C };
enum { APPLE_PAGE = 16384 };   // arm64's page: universal slices start at multiples of it
static const char* const APPLE_PLATFORM_NAMES[2] = { "macos", "ios" };

// Writes `data` to `path` unless the file already holds exactly it. Returns 1 when it wrote.
static b32 write_if_changed(const char* path, const void* data, i64 len) {
    i64 old_len = 0;
    u8* old = file_exists(path) ? read_file(path, &old_len) : 0;
    if (old && old_len == len && bmf_memcmp(old, data, len) == 0) return 0;
    make_dirs(path_dir(path));
    if (!write_file(path, data, len)) fail_json("write_failed", slashes_forward(path));
    return 1;
}


typedef struct {
    char* install_name;
    b32 platforms[2];                  // [APPLE_MACOS], [APPLE_IOS]
    char* symbols[APPLE_MAX_SYMBOLS];  // Mach-O names (with the C underscore: _write, __exit; dyld_stub_binder)
    i32 arch[APPLE_MAX_SYMBOLS];       // APPLE_ARCH_*
    i32 symbol_count;
} apple_library;

typedef struct {
    apple_library libraries[APPLE_MAX_LIBRARIES];
    i32 count;
    u64 hash;   // of the list's bytes
} apple_imports;

// Reads apple_imports.txt into `out`. Returns 0, or -1 after printing why (one JSON line).
static i32 apple_imports_read(const toolchain* tc, apple_imports* out) {
    const char* relative = "\\src\\platform\\apple\\apple_imports.txt";
    i64 len = 0;
    char* text = (char*)read_file(cat2(tc->root, relative), &len);
    if (!text) { out_line("{\"build\":\"fail\",\"error\":\"apple_imports_missing\",\"detail\":\"src/platform/apple/apple_imports.txt\"}"); return -1; }
    out->hash = hash_bytes(HASH_SEED, text, len);
    out->count = 0;
    const char* invalid = "{\"build\":\"fail\",\"error\":\"apple_imports_invalid\",\"detail\":";
    i32 line_number = 0;
    for (char* c = text; *c;) {
        char* line_end = c;
        while (*line_end && *line_end != '\n') line_end++;
        char saved = *line_end;
        *line_end = 0;
        line_number++;
        char* words[2 + APPLE_MAX_SYMBOLS];
        i32 word_count = 0;
        if (*c != '#') {
            for (char* w = c; *w;) {
                while (*w == ' ' || *w == '\t' || *w == '\r') *w++ = 0;
                if (!*w) break;
                if (word_count == 2 + APPLE_MAX_SYMBOLS) { out_line(cat2(invalid, "\"too many symbols on one line\"}")); return -1; }
                words[word_count++] = w;
                while (*w && *w != ' ' && *w != '\t' && *w != '\r') w++;
            }
        }
        if (word_count == 1 || (word_count >= 2 && words[0][0] != '/')) {
            sbuf b = sb_make(256);
            sb_put(&b, "\"line "); sb_put_i64(&b, line_number); sb_put(&b, ": <install name: /...> <macos|ios|macos,ios> [<symbol>[@x86_64|@arm64] ...]\"}");
            out_line(cat2(invalid, b.buf));
            return -1;
        }
        if (word_count >= 2) {
            b32 platforms[2] = { cstr_eq(words[1], "macos") || cstr_eq(words[1], "macos,ios"), cstr_eq(words[1], "ios") || cstr_eq(words[1], "macos,ios") };
            if (!platforms[0] && !platforms[1]) { out_line(cat3(invalid, cat2("\"unknown platforms: ", words[1]), "\"}")); return -1; }
            apple_library* l = 0;
            for (i32 i = 0; i < out->count; i++) if (cstr_eq(out->libraries[i].install_name, words[0])) l = &out->libraries[i];
            if (l && (l->platforms[0] != platforms[0] || l->platforms[1] != platforms[1])) { out_line(cat3(invalid, cat2("\"one install name, two platform sets: ", words[0]), "\"}")); return -1; }
            if (!l) {
                if (out->count == APPLE_MAX_LIBRARIES) { out_line(cat2(invalid, "\"more than 16 libraries\"}")); return -1; }
                l = &out->libraries[out->count++];
                l->install_name = words[0];
                l->platforms[0] = platforms[0];
                l->platforms[1] = platforms[1];
                l->symbol_count = 0;
            }
            for (i32 i = 2; i < word_count; i++) {
                if (l->symbol_count == APPLE_MAX_SYMBOLS) { out_line(cat3(invalid, cat2("\"more than 256 symbols for ", l->install_name), "\"}")); return -1; }
                char* at = words[i];
                while (*at && *at != '@') at++;
                i32 arch = APPLE_ARCH_ANY;
                if (*at) {
                    if (cstr_eq(at, "@x86_64")) arch = APPLE_ARCH_X86_64;
                    else if (cstr_eq(at, "@arm64")) arch = APPLE_ARCH_ARM64;
                    else { out_line(cat3(invalid, cat2("\"unknown architecture suffix: ", words[i]), "\"}")); return -1; }
                    *at = 0;
                }
                l->symbols[l->symbol_count] = words[i];
                l->arch[l->symbol_count] = arch;
                l->symbol_count++;
            }
        }
        if (!saved) break;
        c = line_end + 1;
    }
    return 0;
}

// The list's entry for `install_name` on `platform`, or 0.
static const apple_library* apple_library_find(const apple_imports* imports, i32 platform, const char* install_name) {
    for (i32 i = 0; i < imports->count; i++)
        if (imports->libraries[i].platforms[platform] && cstr_eq(imports->libraries[i].install_name, install_name)) return &imports->libraries[i];
    return 0;
}

// 1 when `symbol` is listed for `library` on the architecture (x86_64 or arm64).
static b32 apple_library_has(const apple_library* library, const char* symbol, b32 x86_64) {
    for (i32 s = 0; s < library->symbol_count; s++) {
        i32 arch = library->arch[s];
        if (arch != APPLE_ARCH_ANY && arch != (x86_64 ? APPLE_ARCH_X86_64 : APPLE_ARCH_ARM64)) continue;
        if (cstr_eq(library->symbols[s], symbol)) return 1;
    }
    return 0;
}

// The .tbd text stubs of `platform` (D-02 as amended by A-17): one TAPI v4 file per library,
// out/gen/apple/<macos|ios>/stubs/<last path part>.tbd, with the install name, the targets
// (x86_64-macos and arm64-macos, or arm64-ios) and the listed symbols per architecture. Rewritten
// only when the list or the clang version changed (a stamp). Writes the paths in link order (the
// LC_LOAD_DYLIB order) into out[0..cap) and returns their count, or -1 after printing why.
static i32 apple_stubs(const toolchain* tc, const apple_imports* imports, i32 platform, char** out, i32 cap) {
    char* dir = cat3(tc->root, "\\out\\gen\\apple\\", cat2(APPLE_PLATFORM_NAMES[platform], "\\stubs"));
    i32 count = 0;
    b32 all_exist = 1;
    for (i32 i = 0; i < imports->count; i++) {
        const apple_library* l = &imports->libraries[i];
        if (!l->platforms[platform]) continue;
        if (count == cap) fail_json("apple_imports_invalid", "too many libraries");
        const char* last = l->install_name;
        for (const char* p = l->install_name; *p; p++) if (*p == '/') last = p + 1;
        out[count] = cat3(dir, "\\", cat2(last, ".tbd"));
        all_exist &= file_exists(out[count]);
        count++;
    }
    sbuf stamp = sb_make(64);
    sb_put_hex64(&stamp, hash_cstr(hash_cstr(imports->hash, tc->clang_version), APPLE_PLATFORM_NAMES[platform]));
    char* stamp_path = cat2(dir, "\\stubs.stamp");
    i64 old_len = 0;
    char* old = file_exists(stamp_path) ? (char*)read_file(stamp_path, &old_len) : 0;
    if (all_exist && old && cstr_eq(old, stamp.buf)) return count;
    make_dirs(dir);
    DeleteFileW(wide(stamp_path));
    const char* targets = platform == APPLE_IOS ? "[ arm64-ios ]" : "[ x86_64-macos, arm64-macos ]";
    const char* target_x86_64 = "[ x86_64-macos ]";
    const char* target_arm64 = platform == APPLE_IOS ? "[ arm64-ios ]" : "[ arm64-macos ]";
    i32 written = 0;
    for (i32 i = 0; i < imports->count; i++) {
        const apple_library* l = &imports->libraries[i];
        if (!l->platforms[platform]) continue;
        sbuf t = sb_make(16 * 1024);
        sb_put(&t, "--- !tapi-tbd\n# Generated by build.c from src/platform/apple/apple_imports.txt: a link stub (no code). Do not edit.\n");
        sb_put(&t, "tbd-version:     4\ntargets:         "); sb_put(&t, targets);
        sb_put(&t, "\ninstall-name:    '"); sb_put(&t, l->install_name); sb_put(&t, "'\ncurrent-version: 1\n");
        b32 any = 0;
        for (i32 group = 0; group < 3; group++) {   // all architectures, x86_64 only, arm64 only
            if (group == APPLE_ARCH_X86_64 && platform == APPLE_IOS) continue;   // no x86_64 on iOS devices
            b32 first = 1;
            for (i32 s = 0; s < l->symbol_count; s++) {
                if (l->arch[s] != group) continue;
                if (!any) sb_put(&t, "exports:\n");
                any = 1;
                if (first) {
                    sb_put(&t, "  - targets:         ");
                    sb_put(&t, group == APPLE_ARCH_ANY ? targets : group == APPLE_ARCH_X86_64 ? target_x86_64 : target_arm64);
                    sb_put(&t, "\n    symbols:         [ ");
                } else {
                    sb_put(&t, ", ");
                }
                sb_put(&t, l->symbols[s]);
                first = 0;
            }
            if (!first) sb_put(&t, " ]\n");
        }
        sb_put(&t, "...\n");
        if (!write_file(out[written], t.buf, t.len)) fail_json("write_failed", slashes_forward(out[written]));
        written++;
    }
    if (!write_file(stamp_path, stamp.buf, stamp.len)) fail_json("write_failed", stamp_path);
    return count;
}

// The stub paths build_binary links an Apple slice with (the list read, the stubs made when stale).
static i32 apple_link_stubs(const toolchain* tc, b32 ios, char** out, i32 cap) {
    static apple_imports imports;
    if (apple_imports_read(tc, &imports) != 0) return -1;
    return apple_stubs(tc, &imports, ios ? APPLE_IOS : APPLE_MACOS, out, cap);
}

// out/gen/shaders_metal.h (task 3-43): the shader ids in name order (the same enum as the other
// backends' headers), each shader's MSL text from shader.exe (out/gen/shaders/msl/<name>.metal,
// 3-05) as a C string, and its resource masks from the text's `// bmf_resources uniform_mask=0x...
// texture_mask=0x... sampler_mask=0x...` line (the Metal backend checks bind sets against them).
// The Metal backend compiles the text at run time (D-14 as amended 2026-12-06: no Apple shader
// compiler on Windows). Written only when its text changes. Returns 0, or 1 after printing why.
static i32 generate_shaders_metal(const toolchain* tc) {
    static const char* const msl_ext[] = { ".metal", 0 };
    char* items[256];
    path_list generated = { items, 0, 256 };
    list_files(&generated, cat2(tc->root, "\\out\\gen\\shaders\\msl"), msl_ext);
    sort_paths(&generated);
    i32 count = generated.count;
    sbuf out = sb_make(256 * 1024);
    sbuf masks = sb_make(4096);
    sb_put(&out, "// Generated by build.c from out/gen/shaders/msl/*.metal (shader.exe from the .bsl files, tasks 3-05, 3-43). Do not edit.\n");
    sb_put(&out, "// Shader ids in name order (the same enum as the other backends' headers), each shader's MSL source and its\n");
    sb_put(&out, "// resource masks {uniform, texture, sampler} (bit N = slot N, from the source's bmf_resources line).\n");
    sb_put(&out, "#ifndef BMF_SHADERS_METAL_H\n#define BMF_SHADERS_METAL_H\n\n#ifndef BMF_SHADER_ID_ENUM\n#define BMF_SHADER_ID_ENUM\ntypedef enum bmf_shader_id {\n");
    for (i32 i = 0; i < count; i++) {
        sb_put(&out, "    "); sb_put_shader_enum(&out, "BMF_SHADER_", shader_name_of(items[i], ""));
        sb_put(&out, " = "); sb_put_i64(&out, i); sb_put(&out, ",\n");
    }
    sb_put(&out, "    BMF_SHADER_COUNT = "); sb_put_i64(&out, count); sb_put(&out, ",\n} bmf_shader_id;\n#endif\n\n");
    sb_put(&out, "static const char* const gpu_metal_shader_names[BMF_SHADER_COUNT] = {\n");
    for (i32 i = 0; i < count; i++) { sb_put(&out, "    "); sb_put_json(&out, shader_name_of(items[i], "")); sb_put(&out, ",\n"); }
    sb_put(&out, "};\n\nstatic const char* const gpu_metal_shader_sources[BMF_SHADER_COUNT] = {\n");
    for (i32 i = 0; i < count; i++) {
        i64 len = 0;
        char* text = (char*)read_file(items[i], &len);
        if (!text) fail_json("read_failed", items[i]);
        static const char* const keys[3] = { "uniform_mask=0x", "texture_mask=0x", "sampler_mask=0x" };
        u32 values[3] = { 0, 0, 0 };
        b32 found = contains(text, "// bmf_resources ");
        for (i32 k = 0; k < 3 && found; k++) {
            const char* at = text;
            while (*at && !starts_with(at, keys[k])) at++;
            if (!*at) { found = 0; break; }
            at += cstr_len(keys[k]);
            for (; (*at >= '0' && *at <= '9') || (*at >= 'a' && *at <= 'f'); at++) values[k] = values[k] * 16 + (u32)(*at <= '9' ? *at - '0' : *at - 'a' + 10);
        }
        if (!found) {
            out_line(cat3("{\"build\":\"fail\",\"error\":\"shader_metal\",\"detail\":\"no bmf_resources line in ", slashes_forward(items[i]), "\"}"));
            return 1;
        }
        sb_put(&masks, "    { "); sb_put_hex32(&masks, values[0]); sb_put(&masks, "u, "); sb_put_hex32(&masks, values[1]); sb_put(&masks, "u, "); sb_put_hex32(&masks, values[2]); sb_put(&masks, "u },\n");
        sb_put(&out, "    \"");
        for (i64 k = 0; k < len; k++) {
            char c = text[k];
            if (c == '\r') continue;
            if (c == '\n') { sb_put(&out, "\\n\"\n    \""); continue; }
            if (c == '\"' || c == '\\') sb_put_char(&out, '\\');
            sb_put_char(&out, c);
        }
        sb_put(&out, "\",\n");
    }
    sb_put(&out, "};\n\nstatic const u32 gpu_metal_shader_resources[BMF_SHADER_COUNT][3] = {\n");
    sb_put(&out, masks.buf);
    sb_put(&out, "};\n\n#endif\n");
    write_if_changed(cat2(tc->root, "\\out\\gen\\shaders_metal.h"), out.buf, out.len);
    return 0;
}

// The Apple shader header: shader.exe's MSL for shaders/*.bsl (emit_shaders, as linux_shaders
// does for SPIR-V; no d3dcompiler), then shaders_metal.h. Returns 0, or 1 (errors printed).
static i32 apple_shaders(const toolchain* tc) {
    i32 count = 0;
    if (emit_shaders(tc, &EMIT_RUNTIME, &count) == SHADERS_FAILED) return 1;
    return generate_shaders_metal(tc);
}

// ---------------------------------------------------------------- Mach-O reader (apple_build)
static u32 read_u32_be(const u8* p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | (u32)p[3]; }
static u64 read_u64_be(const u8* p) { return (u64)read_u32_be(p) << 32 | read_u32_be(p + 4); }
static u64 read_u64_le(const u8* p) { return (u64)read_u32_le(p) | (u64)read_u32_le(p + 4) << 32; }

typedef struct {
    u32 cputype;              // APPLE_CPU_*
    i32 platform;             // APPLE_MACOS, APPLE_IOS
    const char* identifier;   // the code signature's identifier (the output's file name), or 0: any
} apple_slice_rules;

typedef struct {
    i32 load_commands;
    i32 dylibs;
    i32 imports;             // undefined external symbols
    i32 weak_imports;        // of them weak references (N_WEAK_REF: os_sync_*, AudioToolbox, CoreAudio)
    u32 minos, sdk;          // LC_BUILD_VERSION, X.Y.Z as xxxx.yy.zz nibbles
    u64 entry_offset;        // LC_MAIN
    i64 signature_offset, signature_size;
    i32 code_pages;          // CodeDirectory code slots, each checked
    u32 code_directory_flags;
    char identifier[64];
} apple_slice_info;

static void apple_problem(sbuf* problems, i32* count, const char* a, const char* b) {
    sb_put(problems, a);
    if (b) sb_put(problems, b);
    sb_put(problems, "; ");
    (*count)++;
}

static char* apple_version_text(u32 v) {
    sbuf b = sb_make(24);
    sb_put_i64(&b, v >> 16); sb_put_char(&b, '.'); sb_put_i64(&b, (v >> 8) & 0xFF);
    if (v & 0xFF) { sb_put_char(&b, '.'); sb_put_i64(&b, v & 0xFF); }
    return b.buf;
}

// The embedded signature of one slice (`data`, `len` = the slice) at [offset, offset + size):
// xnu's cs_blobs.h layout, big-endian. A SuperBlob (0xfade0cc0) whose CodeDirectory (slot 0,
// magic 0xfade0c02) uses SHA-256 (hashType 2, 32-byte hashes), covers the file up to the
// signature (codeLimit = the signature's offset), has one hash per page (pageSize log2) and each
// hash equals SHA-256 of that page of the file (the last page short); ad-hoc (CS_ADHOC 0x2); the
// executable segment (execSeg*) is __TEXT and marked main binary (version 0x20400 and later); the
// identifier is `identifier` when given (the output's file name: no build path in the binary).
static i32 apple_signature_problems(const u8* data, i64 len, i64 offset, i64 size, u64 text_offset, u64 text_size, const char* identifier, apple_slice_info* info, sbuf* problems) {
    i32 found = 0;
    if (offset <= 0 || size < 12 || offset + size > len || (offset & 15) != 0) { apple_problem(problems, &found, "code signature: LC_CODE_SIGNATURE outside the file or not 16-byte aligned", 0); return found; }
    const u8* blob = data + offset;
    if (read_u32_be(blob) != 0xFADE0CC0) { apple_problem(problems, &found, "code signature: no embedded-signature SuperBlob (magic 0xfade0cc0)", 0); return found; }
    u32 blob_len = read_u32_be(blob + 4), count = read_u32_be(blob + 8);
    if (blob_len > (u64)size || 12 + (u64)count * 8 > blob_len) { apple_problem(problems, &found, "code signature: SuperBlob length or index out of range", 0); return found; }
    const u8* cd = 0;
    u32 cd_len = 0;
    for (u32 i = 0; i < count; i++) {
        u32 type = read_u32_be(blob + 12 + i * 8), at = read_u32_be(blob + 16 + i * 8);
        if (type != 0) continue;
        if (at + 8 > blob_len) break;
        cd = blob + at;
        cd_len = read_u32_be(cd + 4);
        if (at + (u64)cd_len > blob_len) cd = 0;
    }
    if (!cd || cd_len < 44 || read_u32_be(cd) != 0xFADE0C02) { apple_problem(problems, &found, "code signature: no CodeDirectory (slot 0, magic 0xfade0c02)", 0); return found; }
    u32 version = read_u32_be(cd + 8), flags = read_u32_be(cd + 12), hash_offset = read_u32_be(cd + 16), ident_offset = read_u32_be(cd + 20);
    u32 code_slots = read_u32_be(cd + 28), code_limit = read_u32_be(cd + 32);
    u32 hash_size = cd[36], hash_type = cd[37], page_shift = cd[39];
    info->code_directory_flags = flags;
    if (hash_type != 2 || hash_size != 32) apple_problem(problems, &found, "code signature: the CodeDirectory is not SHA-256 (hashType 2, hashSize 32)", 0);
    if (!(flags & 0x2)) apple_problem(problems, &found, "code signature: not ad-hoc (CS_ADHOC)", 0);
    if (code_limit != (u64)offset) apple_problem(problems, &found, "code signature: codeLimit is not the signature's offset (the hashes must cover the whole file before it)", 0);
    if (page_shift < 12 || page_shift > 16) { apple_problem(problems, &found, "code signature: page size out of range (4 KiB..64 KiB)", 0); return found; }
    u64 page = 1ull << page_shift;
    if ((u64)code_slots != ((u64)code_limit + page - 1) / page) apple_problem(problems, &found, "code signature: nCodeSlots does not match codeLimit / page size", 0);
    if ((u64)hash_offset + (u64)code_slots * 32 > cd_len || ident_offset >= cd_len) { apple_problem(problems, &found, "code signature: hashes or identifier outside the CodeDirectory", 0); return found; }
    i32 n = 0;
    while (n < 63 && ident_offset + (u32)n < cd_len && cd[ident_offset + (u32)n]) { info->identifier[n] = (char)cd[ident_offset + (u32)n]; n++; }
    info->identifier[n] = 0;
    if (n == 0) apple_problem(problems, &found, "code signature: empty identifier", 0);
    else if (identifier && !cstr_eq(info->identifier, identifier)) apple_problem(problems, &found, "code signature: the identifier is not the output's file name (a build path went in?): ", info->identifier);
    i32 bad_pages = 0, first_bad = -1;
    for (u32 slot = 0; slot < code_slots && (u64)slot * page < code_limit; slot++) {
        u64 start = (u64)slot * page;
        u64 end = start + page < code_limit ? start + page : code_limit;
        u8 digest[32];
        apk_sha256(data + start, (i64)(end - start), digest);
        if (bmf_memcmp(digest, cd + hash_offset + slot * 32, 32) != 0) { if (first_bad < 0) first_bad = (i32)slot; bad_pages++; }
    }
    info->code_pages = (i32)code_slots;
    if (bad_pages) {
        sbuf b = sb_make(128);
        sb_put_i64(&b, bad_pages); sb_put(&b, " page hash(es) differ from SHA-256 of the file, first page "); sb_put_i64(&b, first_bad);
        apple_problem(problems, &found, "code signature: ", b.buf);
    }
    if (version >= 0x20400 && cd_len >= 88) {
        u64 exec_base = read_u64_be(cd + 64), exec_limit = read_u64_be(cd + 72), exec_flags = read_u64_be(cd + 80);
        if (exec_base != text_offset || exec_limit != text_size || !(exec_flags & 1)) apple_problem(problems, &found, "code signature: the executable segment is not __TEXT marked main binary (execSeg*)", 0);
    }
    return found;
}

// One thin Mach-O executable (`data`, `len`: a whole file or one slice of a universal file)
// against the rules: a 64-bit MH_EXECUTE of the expected CPU, PIE, dyld-linked, two-level
// namespace; LC_BUILD_VERSION for the platform with the minimum OS (macOS 11.0, iOS 14.0) and no
// LC_VERSION_MIN_*; LC_MAIN inside __TEXT; LC_LOAD_DYLINKER /usr/lib/dyld; every LC_LOAD_DYLIB
// in the list (apple_imports.txt) for the platform, no weak, re-exported or upward dylibs and no
// LC_RPATH; every undefined symbol bound to a listed library (two-level ordinal) that lists it
// for this architecture; LC_CODE_SIGNATURE last in the file and valid (apple_signature_problems).
// Appends "<what>; " per problem and returns the count. Pure: the host check runs it on fixtures.
static i32 apple_macho_problems(const u8* data, i64 len, const apple_slice_rules* rules, const apple_imports* imports, apple_slice_info* info, sbuf* problems) {
    i32 found = 0;
    bmf_memset(info, 0, sizeof *info);
    b32 x86_64 = rules->cputype == APPLE_CPU_X86_64;
    if (len < 32 || read_u32_le(data) != 0xFEEDFACF) { apple_problem(problems, &found, "not a 64-bit Mach-O file (magic 0xfeedfacf)", 0); return found; }
    if (read_u32_le(data + 4) != rules->cputype) apple_problem(problems, &found, x86_64 ? "CPU type is not x86_64" : "CPU type is not arm64", 0);
    if (read_u32_le(data + 12) != 2) apple_problem(problems, &found, "not an executable (MH_EXECUTE)", 0);
    u32 ncmds = read_u32_le(data + 16), sizeofcmds = read_u32_le(data + 20), flags = read_u32_le(data + 24);
    if ((flags & 0x200000) == 0) apple_problem(problems, &found, "not position independent (MH_PIE)", 0);
    if ((flags & 0x85) != 0x85) apple_problem(problems, &found, "not MH_NOUNDEFS | MH_DYLDLINK | MH_TWOLEVEL", 0);
    if (32 + (u64)sizeofcmds > (u64)len) { apple_problem(problems, &found, "load commands run past the file", 0); return found; }
    info->load_commands = (i32)ncmds;
    const char* dylibs[64];
    b32 dylib_weak[64];   // LC_LOAD_WEAK_DYLIB (task 3-44): allowed only when every symbol bound to it is a weak reference
    i32 dylib_count = 0;
    b32 build_version = 0, main_seen = 0, dylinker = 0;
    u64 text_offset = 0, text_size = 0, text_vmaddr = 0, linkedit_end = 0;
    i64 signature_offset = 0, signature_size = 0;
    u32 symoff = 0, nsyms = 0, stroff = 0, strsize = 0;
    u64 at = 32;
    for (u32 i = 0; i < ncmds; i++) {
        if (at + 8 > 32 + (u64)sizeofcmds) { apple_problem(problems, &found, "a load command runs past sizeofcmds", 0); return found; }
        const u8* lc = data + at;
        u32 cmd = read_u32_le(lc), cmdsize = read_u32_le(lc + 4);
        if (cmdsize < 8 || (cmdsize & 7) || at + cmdsize > 32 + (u64)sizeofcmds) { apple_problem(problems, &found, "a load command has a bad size", 0); return found; }
        if (cmd == 0x19 && cmdsize >= 72) {   // LC_SEGMENT_64
            u64 fileoff = read_u64_le(lc + 40), filesize = read_u64_le(lc + 48);
            if (bmf_memcmp(lc + 8, "__TEXT\0", 7) == 0) { text_offset = fileoff; text_size = filesize; text_vmaddr = read_u64_le(lc + 24); }
            if (bmf_memcmp(lc + 8, "__LINKEDIT\0", 11) == 0) linkedit_end = fileoff + filesize;
            if (fileoff + filesize > (u64)len) apple_problem(problems, &found, "a segment runs past the file", 0);
        } else if (cmd == 0x32 && cmdsize >= 24) {   // LC_BUILD_VERSION
            build_version = 1;
            u32 platform = read_u32_le(lc + 8);
            info->minos = read_u32_le(lc + 12);
            info->sdk = read_u32_le(lc + 16);
            if (platform != (rules->platform == APPLE_IOS ? 2u : 1u)) apple_problem(problems, &found, rules->platform == APPLE_IOS ? "LC_BUILD_VERSION platform is not iOS (2)" : "LC_BUILD_VERSION platform is not macOS (1)", 0);
            u32 wanted = rules->platform == APPLE_IOS ? 0x000E0000u : 0x000B0000u;
            if (info->minos != wanted) apple_problem(problems, &found, cat3("LC_BUILD_VERSION minos is ", apple_version_text(info->minos), rules->platform == APPLE_IOS ? ", not 14.0" : ", not 11.0"), 0);
        } else if (cmd == 0x24 || cmd == 0x25 || cmd == 0x2F || cmd == 0x30) {   // LC_VERSION_MIN_MACOSX, _IPHONEOS, _TVOS, _WATCHOS
            apple_problem(problems, &found, "an LC_VERSION_MIN_* command (LC_BUILD_VERSION only)", 0);
        } else if (cmd == 0x80000028 && cmdsize >= 24) {   // LC_MAIN
            main_seen = 1;
            info->entry_offset = read_u64_le(lc + 8);
        } else if (cmd == 0xE && cmdsize >= 12) {   // LC_LOAD_DYLINKER
            u32 name = read_u32_le(lc + 8);
            dylinker = name < cmdsize && cstr_eq((const char*)lc + name, "/usr/lib/dyld");
            if (!dylinker) apple_problem(problems, &found, "LC_LOAD_DYLINKER is not /usr/lib/dyld", 0);
        } else if (cmd == 0xC && cmdsize >= 24) {   // LC_LOAD_DYLIB
            u32 name = read_u32_le(lc + 8);
            const char* path = name < cmdsize ? (const char*)lc + name : "";
            if (dylib_count < 64) { dylib_weak[dylib_count] = 0; dylibs[dylib_count++] = path; }
            if (!apple_library_find(imports, rules->platform, path)) apple_problem(problems, &found, "a dylib that apple_imports.txt does not list for the platform: ", path);
        } else if (cmd == 0x80000018 && cmdsize >= 24) {   // LC_LOAD_WEAK_DYLIB: the linker's choice when every symbol from it is weak (task 3-44: AudioToolbox, CoreAudio)
            u32 name = read_u32_le(lc + 8);
            const char* path = name < cmdsize ? (const char*)lc + name : "";
            if (dylib_count < 64) { dylib_weak[dylib_count] = 1; dylibs[dylib_count++] = path; }
            if (!apple_library_find(imports, rules->platform, path)) apple_problem(problems, &found, "a dylib that apple_imports.txt does not list for the platform: ", path);
        } else if (cmd == 0x8000001F || cmd == 0x80000023 || cmd == 0x20) {   // LC_REEXPORT_DYLIB, LC_LOAD_UPWARD_DYLIB, LC_LAZY_LOAD_DYLIB
            apple_problem(problems, &found, "a re-exported, upward or lazy dylib", 0);
            if (dylib_count < 64) { dylib_weak[dylib_count] = 0; dylibs[dylib_count++] = ""; }
        } else if (cmd == 0x8000001C) {   // LC_RPATH
            apple_problem(problems, &found, "an LC_RPATH (the runtime loads nothing by search path)", 0);
        } else if (cmd == 0x1D && cmdsize >= 16) {   // LC_CODE_SIGNATURE
            signature_offset = read_u32_le(lc + 8);
            signature_size = read_u32_le(lc + 12);
        } else if (cmd == 0x2 && cmdsize >= 24) {   // LC_SYMTAB
            symoff = read_u32_le(lc + 8); nsyms = read_u32_le(lc + 12); stroff = read_u32_le(lc + 16); strsize = read_u32_le(lc + 20);
        }
        at += cmdsize;
    }
    info->dylibs = dylib_count;
    if (!build_version) apple_problem(problems, &found, "no LC_BUILD_VERSION", 0);
    if (!main_seen) apple_problem(problems, &found, "no LC_MAIN (the entry dyld calls)", 0);
    else if (info->entry_offset < text_offset || info->entry_offset >= text_offset + text_size) apple_problem(problems, &found, "LC_MAIN's entry is outside __TEXT", 0);
    if (!dylinker) apple_problem(problems, &found, "no LC_LOAD_DYLINKER", 0);
    if (dylib_count == 0 || !cstr_eq(dylibs[0], "/usr/lib/libSystem.B.dylib")) apple_problem(problems, &found, "libSystem is not the first dylib", 0);
    (void)text_vmaddr;
    // Undefined symbols: nlist_64 {n_strx u32, n_type u8, n_sect u8, n_desc u16, n_value u64}.
    if ((u64)symoff + (u64)nsyms * 16 > (u64)len || (u64)stroff + strsize > (u64)len) { apple_problem(problems, &found, "the symbol table runs past the file", 0); nsyms = 0; }
    for (u32 s = 0; s < nsyms; s++) {
        const u8* nl = data + symoff + (u64)s * 16;
        u32 strx = read_u32_le(nl);
        u32 type = nl[4];
        u32 desc = read_u16_le(nl + 6);
        if ((type & 0xE0) || (type & 0x0E) != 0 || !(type & 1)) continue;   // stabs, defined symbols, locals
        const char* name = strx < strsize ? (const char*)data + stroff + strx : "";
        info->imports++;
        u32 ordinal = (desc >> 8) & 0xFF;
        if (ordinal == 0 || ordinal > (u32)dylib_count) { apple_problem(problems, &found, "an undefined symbol bound to no dylib (flat namespace or dynamic lookup): ", name); continue; }
        const apple_library* library = apple_library_find(imports, rules->platform, dylibs[ordinal - 1]);
        if (library && !apple_library_has(library, name, x86_64))
            apple_problem(problems, &found, cat3("an import apple_imports.txt does not list for ", dylibs[ordinal - 1], ": "), name);
        if (dylib_weak[ordinal - 1] && !(desc & 0x40)) apple_problem(problems, &found, cat3("a strong import from the weak dylib ", dylibs[ordinal - 1], ": "), name);   // N_WEAK_REF
        if (desc & 0x40) info->weak_imports++;
    }
    if (!signature_offset) apple_problem(problems, &found, "no LC_CODE_SIGNATURE (arm64 macOS refuses unsigned code)", 0);
    else {
        info->signature_offset = signature_offset;
        info->signature_size = signature_size;
        if ((u64)(signature_offset + signature_size) != (u64)len || (linkedit_end && linkedit_end != (u64)len)) apple_problem(problems, &found, "the code signature is not the end of the file and of __LINKEDIT", 0);
        found += apple_signature_problems(data, len, signature_offset, signature_size, text_offset, text_size, rules->identifier, info, problems);
    }
    return found;
}

// The universal (fat) file: big-endian fat_header {0xcafebabe, nfat_arch} and fat_arch {cputype,
// cpusubtype, offset, size, align}. Slices in the given order, each at the next multiple of
// APPLE_PAGE (align 14), the gaps zero. `slices`/`lengths`: thin Mach-O files.
static u8* apple_fat_write(const u8* const* slices, const i64* lengths, i32 count, i64* out_len) {
    i64 total = APPLE_PAGE;
    for (i32 i = 0; i < count; i++) total = ((total + APPLE_PAGE - 1) / APPLE_PAGE) * APPLE_PAGE + lengths[i];
    u8* out = (u8*)push(total);
    bmf_memset(out, 0, total);
    u32 header[2] = { 0xCAFEBABE, (u32)count };
    for (i32 w = 0; w < 2; w++) { out[w * 4] = (u8)(header[w] >> 24); out[w * 4 + 1] = (u8)(header[w] >> 16); out[w * 4 + 2] = (u8)(header[w] >> 8); out[w * 4 + 3] = (u8)header[w]; }
    i64 offset = APPLE_PAGE;
    for (i32 i = 0; i < count; i++) {
        offset = ((offset + APPLE_PAGE - 1) / APPLE_PAGE) * APPLE_PAGE;
        u32 fields[5] = { read_u32_le(slices[i] + 4), read_u32_le(slices[i] + 8), (u32)offset, (u32)lengths[i], 14 };
        for (i32 f = 0; f < 5; f++) {
            u8* p = out + 8 + i * 20 + f * 4;
            p[0] = (u8)(fields[f] >> 24); p[1] = (u8)(fields[f] >> 16); p[2] = (u8)(fields[f] >> 8); p[3] = (u8)fields[f];
        }
        bmf_memcpy(out + offset, slices[i], lengths[i]);
        offset += lengths[i];
    }
    *out_len = total;
    return out;
}

// The fat header of `data` (a universal file): each slice inside the file, after the header, not
// overlapping the next, at a multiple of APPLE_PAGE (16 KiB: arm64's page; the kernel maps a
// slice from its offset) and of its own 2^align (align 12..16), each CPU type once. Writes the
// slices' offsets, sizes and CPU types (up to 4). Appends "<what>; " per problem; returns the count.
static i32 apple_fat_problems(const u8* data, i64 len, i64* offsets, i64* sizes, u32* cputypes, i32* slice_count, sbuf* problems) {
    i32 found = 0;
    *slice_count = 0;
    if (len < 8 || read_u32_be(data) != 0xCAFEBABE) { apple_problem(problems, &found, "not a universal file (fat magic 0xcafebabe)", 0); return found; }
    u32 count = read_u32_be(data + 4);
    if (count < 1 || count > 4 || 8 + (i64)count * 20 > len) { apple_problem(problems, &found, "fat header: 1..4 slices inside the file", 0); return found; }
    i64 previous_end = 8 + (i64)count * 20;
    for (u32 i = 0; i < count; i++) {
        const u8* a = data + 8 + i * 20;
        u32 cputype = read_u32_be(a), offset = read_u32_be(a + 8), size = read_u32_be(a + 12), align = read_u32_be(a + 16);
        for (u32 j = 0; j < i; j++) if (cputypes[j] == cputype) apple_problem(problems, &found, "fat header: a CPU type twice", 0);
        if (offset % APPLE_PAGE != 0) apple_problem(problems, &found, "fat header: a slice offset is not page-aligned (16 KiB)", 0);
        if (align < 12 || align > 16 || offset % (1u << (align < 31 ? align : 0)) != 0) apple_problem(problems, &found, "fat header: a slice offset is not a multiple of its 2^align (align 12..16)", 0);
        if ((i64)offset < previous_end || (i64)offset + size > len) apple_problem(problems, &found, "fat header: a slice overlaps the header or the previous slice, or runs past the file", 0);
        previous_end = (i64)offset + size;
        offsets[i] = offset;
        sizes[i] = size;
        cputypes[i] = cputype;
    }
    *slice_count = (i32)count;
    return found;
}

// A bundle identifier for the game folder: org.bmf.<name>, every character outside A-Z, a-z,
// 0-9 and '.' replaced by '-' (CFBundleIdentifier allows only those and '-').
static char* apple_bundle_id(const char* game) {
    sbuf b = sb_make(cstr_len(game) + 16);
    sb_put(&b, "org.bmf.");
    for (const char* c = game; *c; c++) {
        b32 ok = (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9');
        sb_put_char(&b, ok ? *c : '-');
    }
    return b.buf;
}

// The bundle's Info.plist (XML property list). Both: the executable `game`, identifier, name,
// APPL, version 1.0 (1). macOS: LSMinimumSystemVersion 11.0, high resolution. iOS: MinimumOSVersion
// 14.0, iPhoneOS, iPhone and iPad, arm64 and Metal required, full screen without a status bar, an
// empty UILaunchScreen (iOS 14: the whole screen, no storyboard).
static char* apple_info_plist(const char* game, b32 ios) {
    sbuf b = sb_make(4096);
    sb_put(&b, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n<plist version=\"1.0\">\n<dict>\n");
    sb_put(&b, "\t<key>CFBundleDevelopmentRegion</key>\n\t<string>en</string>\n");
    sb_put(&b, "\t<key>CFBundleExecutable</key>\n\t<string>game</string>\n");
    sb_put(&b, "\t<key>CFBundleIdentifier</key>\n\t<string>"); sb_put(&b, apple_bundle_id(game)); sb_put(&b, "</string>\n");
    sb_put(&b, "\t<key>CFBundleInfoDictionaryVersion</key>\n\t<string>6.0</string>\n");
    sb_put(&b, "\t<key>CFBundleName</key>\n\t<string>"); sb_put(&b, game); sb_put(&b, "</string>\n");
    sb_put(&b, "\t<key>CFBundlePackageType</key>\n\t<string>APPL</string>\n");
    sb_put(&b, "\t<key>CFBundleShortVersionString</key>\n\t<string>1.0</string>\n");
    sb_put(&b, "\t<key>CFBundleVersion</key>\n\t<string>1</string>\n");
    if (ios) {
        sb_put(&b, "\t<key>CFBundleSupportedPlatforms</key>\n\t<array>\n\t\t<string>iPhoneOS</string>\n\t</array>\n");
        sb_put(&b, "\t<key>LSRequiresIPhoneOS</key>\n\t<true/>\n");
        sb_put(&b, "\t<key>MinimumOSVersion</key>\n\t<string>14.0</string>\n");
        sb_put(&b, "\t<key>UIDeviceFamily</key>\n\t<array>\n\t\t<integer>1</integer>\n\t\t<integer>2</integer>\n\t</array>\n");
        sb_put(&b, "\t<key>UILaunchScreen</key>\n\t<dict/>\n");
        sb_put(&b, "\t<key>UIRequiredDeviceCapabilities</key>\n\t<array>\n\t\t<string>arm64</string>\n\t\t<string>metal</string>\n\t</array>\n");
        sb_put(&b, "\t<key>UIRequiresFullScreen</key>\n\t<true/>\n");
        sb_put(&b, "\t<key>UIStatusBarHidden</key>\n\t<true/>\n");
        // Task 3-45: every orientation the device allows (the game reads its view size), indirect
        // pointer events from an iPad trackpad as touches (UITouchTypeIndirectPointer).
        sb_put(&b, "\t<key>UISupportedInterfaceOrientations</key>\n\t<array>\n\t\t<string>UIInterfaceOrientationPortrait</string>\n"
                   "\t\t<string>UIInterfaceOrientationLandscapeLeft</string>\n\t\t<string>UIInterfaceOrientationLandscapeRight</string>\n\t</array>\n");
        sb_put(&b, "\t<key>UISupportedInterfaceOrientations~ipad</key>\n\t<array>\n\t\t<string>UIInterfaceOrientationPortrait</string>\n"
                   "\t\t<string>UIInterfaceOrientationPortraitUpsideDown</string>\n\t\t<string>UIInterfaceOrientationLandscapeLeft</string>\n"
                   "\t\t<string>UIInterfaceOrientationLandscapeRight</string>\n\t</array>\n");
        sb_put(&b, "\t<key>UIApplicationSupportsIndirectInputEvents</key>\n\t<true/>\n");
        // Task 3-45a: game controllers (the extended gamepad profile apple_gamepad.c reads),
        // declared as Apple asks of games that take them.
        sb_put(&b, "\t<key>GCSupportsControllerUserInteraction</key>\n\t<true/>\n");
        sb_put(&b, "\t<key>GCSupportedGameControllers</key>\n\t<array>\n\t\t<dict>\n\t\t\t<key>ProfileName</key>\n\t\t\t<string>ExtendedGamepad</string>\n\t\t</dict>\n\t</array>\n");
    } else {
        sb_put(&b, "\t<key>LSMinimumSystemVersion</key>\n\t<string>11.0</string>\n");
        sb_put(&b, "\t<key>NSHighResolutionCapable</key>\n\t<true/>\n");
    }
    sb_put(&b, "</dict>\n</plist>\n");
    return b.buf;
}

// The slices of a platform's build: macOS arm64 and x86_64, iOS arm64.
typedef struct { binary_target target; const char* arch; u32 cputype; } apple_slice;
static const apple_slice APPLE_SLICES_MACOS[2] = { { TARGET_MACOS_X64, "x86_64", APPLE_CPU_X86_64 }, { TARGET_MACOS_ARM64, "arm64", APPLE_CPU_ARM64 } };
static const apple_slice APPLE_SLICES_IOS[1] = { { TARGET_IOS_ARM64, "arm64", APPLE_CPU_ARM64 } };

// Reads `path` and applies apple_macho_problems; prints {"build":"fail",...,"error":"apple_macho"}
// with the problems and returns 1 on any.
static i32 apple_check(const char* path, const apple_slice_rules* rules, const apple_imports* imports, apple_slice_info* info) {
    i64 len = 0;
    u8* data = read_file(path, &len);
    sbuf problems = sb_make(8192);
    if (!data) sb_put(&problems, "cannot read the file; ");
    else apple_macho_problems(data, len, rules, imports, info, &problems);
    if (!problems.len) return 0;
    sbuf b = sb_make(problems.len + 1024);
    sb_put(&b, "{\"build\":\"fail\",\"error\":\"apple_macho\",\"file\":"); sb_put_json(&b, slashes_forward(path));
    sb_put(&b, ",\"detail\":"); sb_put_json(&b, problems.buf); sb_put(&b, "}");
    out_line(b.buf);
    return 1;
}

// `build macos|ios debug|release <game_dir> [--agent]`: the slices (out/<g>/<platform>-<config>/
// <arch>/game, each built when its inputs changed and checked every time), then the executable
// (macOS: our universal file of both slices, x86_64 first; iOS: the arm64 file) and the bundle.
// Apple runtimes link the game statically in every configuration (no hot reload yet).
static i32 command_apple(const toolchain* tc, b32 ios, const char* config, const char* game_arg, b32 agent) {
    b32 release;
    if (cstr_eq(config, "debug")) release = 0;
    else if (cstr_eq(config, "release")) release = 1;
    else { usage(); return 1; }
    if (agent && !release) usage();
    char* game_dir = full_path(game_arg);
    if (!game_dir || !dir_exists(game_dir)) fail_json("game_dir_not_found", game_arg);
    if (!file_exists(cat2(game_dir, "\\game.c"))) fail_json("game_c_not_found", cat2(game_dir, "\\game.c"));
    const char* game = path_name(game_dir);
    const char* target_name = ios ? "ios-arm64" : "macos";
    char* target_config = cat3(cat2(target_name, "-"), config, agent ? "-agent" : "");
    char* out_dir = cat3(tc->root, "\\out\\", cat3(game, "\\", target_config));
    char* gen_dir = cat3(tc->root, "\\out\\gen\\", cat3(game, "\\", target_config));
    i32 platform = ios ? APPLE_IOS : APPLE_MACOS;
    static apple_imports imports;
    char* stubs[APPLE_MAX_LIBRARIES];
    const char* error = 0;
    if (apple_shaders(tc) != 0) error = "shader_failed";   // the Metal backend's MSL (task 3-43)
    else if (bake_step(tc, game_dir, 0) != 0) error = "bake_failed";
    else if (apple_imports_read(tc, &imports) != 0 || apple_stubs(tc, &imports, platform, stubs, APPLE_MAX_LIBRARIES) < 0) error = "apple_stub_failed";
    if (error) {
        sbuf f = sb_make(1024);
        sb_put(&f, "{\"build\":\"fail\",\"target\":"); sb_put_json(&f, target_name); sb_put(&f, ",\"game\":"); sb_put_json(&f, game);
        sb_put(&f, ",\"error\":"); sb_put_json(&f, error); sb_put(&f, "}");
        out_line(f.buf);
        return 1;
    }
    const apple_slice* slices = ios ? APPLE_SLICES_IOS : APPLE_SLICES_MACOS;
    i32 slice_count = ios ? 1 : 2;
    const char* status[2] = { "skipped", "skipped" };
    apple_slice_info infos[2];
    bmf_memset(infos, 0, sizeof infos);
    const u8* slice_data[2] = { 0, 0 };
    i64 slice_len[2] = { 0, 0 };
    b32 failed = 0, any_built = 0;
    for (i32 i = 0; i < slice_count && !failed; i++) {
        binary_desc d = { BIN_RUNTIME_EXE, "runtime", release, game_dir, cat3(gen_dir, "\\", slices[i].arch), cat3(out_dir, "\\", cat2(slices[i].arch, "\\game")), agent, slices[i].target };
        build_status s = build_binary(tc, &d);
        status[i] = status_name(s);
        failed = s == BUILD_FAILED;
        any_built |= s == BUILD_BUILT;
        apple_slice_rules rules = { slices[i].cputype, platform, "game" };
        if (!failed && apple_check(d.out_file, &rules, &imports, &infos[i]) != 0) { failed = 1; status[i] = "apple_macho"; }
        if (!failed) slice_data[i] = read_file(d.out_file, &slice_len[i]);
    }
    i64 exe_len = 0;
    char* app = cat3(out_dir, "\\", cat2(game, ".app"));
    if (!failed) {
        const u8* exe = slice_data[0];
        exe_len = slice_len[0];
        if (!ios) {
            exe = apple_fat_write(slice_data, slice_len, 2, &exe_len);
            i64 offsets[4], sizes[4];
            u32 cputypes[4];
            i32 count = 0;
            sbuf problems = sb_make(4096);
            apple_fat_problems(exe, exe_len, offsets, sizes, cputypes, &count, &problems);
            if (problems.len) {
                sbuf f = sb_make(problems.len + 256);
                sb_put(&f, "{\"build\":\"fail\",\"error\":\"apple_fat\",\"detail\":"); sb_put_json(&f, problems.buf); sb_put(&f, "}");
                out_line(f.buf);
                failed = 1;
            }
        }
        char* contents = ios ? app : cat2(app, "\\Contents");
        char* exe_path = ios ? cat2(app, "\\game") : cat2(contents, "\\MacOS\\game");
        char* plist = apple_info_plist(game, ios);
        if (!failed) {
            any_built |= write_if_changed(exe_path, exe, exe_len);
            any_built |= write_if_changed(cat2(contents, "\\Info.plist"), plist, cstr_len(plist));
            any_built |= write_if_changed(cat2(contents, "\\PkgInfo"), "APPL????", 8);
            char* resources = ios ? app : cat2(contents, "\\Resources");
            make_dirs(resources);
            if (copy_pak(tc, game, resources) != 0) fail_json("write_failed", slashes_forward(cat2(resources, "\\game.pak")));
        }
    }
    sbuf b = sb_make(4096);
    sb_put(&b, "{\"build\":"); sb_put(&b, failed ? "\"fail\"" : any_built ? "\"ok\"" : "\"up_to_date\"");
    sb_put(&b, ",\"target\":"); sb_put_json(&b, target_name);
    sb_put(&b, ",\"config\":"); sb_put_json(&b, config);
    if (agent) sb_put(&b, ",\"agent\":true");
    sb_put(&b, ",\"game\":"); sb_put_json(&b, game);
    sb_put(&b, ",\"ms\":"); sb_put_i64(&b, elapsed_ms());
    sb_put(&b, ",\"bundle\":"); sb_put_json(&b, slashes_forward(app));
    sb_put(&b, ",\"slices\":{");
    for (i32 i = 0; i < slice_count; i++) {
        if (i) sb_put_char(&b, ',');
        sb_put_json(&b, slices[i].arch); sb_put(&b, ":{\"binary\":"); sb_put_json(&b, status[i]);
        if (!failed) {
            sb_put(&b, ",\"bytes\":"); sb_put_i64(&b, slice_len[i]);
            sb_put(&b, ",\"imports\":"); sb_put_i64(&b, infos[i].imports);
            sb_put(&b, ",\"dylibs\":"); sb_put_i64(&b, infos[i].dylibs);
            sb_put(&b, ",\"signed_pages\":"); sb_put_i64(&b, infos[i].code_pages);
        }
        sb_put_char(&b, '}');
    }
    sb_put_char(&b, '}');
    if (!failed) { sb_put(&b, ",\"executable_bytes\":"); sb_put_i64(&b, exe_len); sb_put(&b, ios ? ",\"universal\":false" : ",\"universal\":true"); }
    sb_put(&b, "}");
    out_line(b.buf);
    return failed ? 1 : 0;
}

// The FPU mode at thread start in an Apple slice (task 3-42, D-37 rule 10): llvm-objdump -d of
// APPLE_FPU_SYMBOLS. apple_thread_main (apple_core.c's trampoline) must write the mode (arm64:
// `msr FPCR`; x86_64: `ldmxcsr`, or a call of bmf_fpu_setup when that writes it) before its first
// indirect call (the thread's function), and the main thread's start (bmf_platform_init, or
// bmf_apple_entry / bmf_apple_main where LTO inlined it) must write it. Pure text: apple_build
// runs it on each slice and on fixtures with the writes removed.
static const char APPLE_FPU_SYMBOLS[] = "_apple_thread_main,_bmf_platform_init,_bmf_apple_entry,_bmf_apple_main,_bmf_fpu_setup";
static i32 apple_fpu_problems(const char* text, b32 x86_64, sbuf* problems) {
    enum { FUNCTION_MAX = 8 };
    struct { char name[64]; i32 first_write, first_setup_call, first_indirect; } f[FUNCTION_MAX];
    i32 count = 0, line = 0;
    for (const char* c = text; *c; line++) {
        const char* end = c;
        while (*end && *end != '\n') end++;
        const char* open = c;
        while (open < end && *open != '<') open++;
        if (c[0] != ' ' && open < end && end > c && end[-1] == ':' && count < FUNCTION_MAX) {   // "0000000100000980 <_apple_thread_main>:"
            i32 n = 0;
            for (const char* p = open + 1; p < end && *p != '>' && n < 63; p++) f[count].name[n++] = *p;
            f[count].name[n] = 0;
            f[count].first_write = f[count].first_setup_call = f[count].first_indirect = 1 << 30;
            count++;
        } else if (count > 0) {
            b32 write = 0, setup_call = 0, indirect = 0;
            for (const char* p = c; p < end; p++) {
                if (x86_64 && starts_with(p, "ldmxcsr")) write = 1;
                if (!x86_64 && (starts_with(p, "msr\tFPCR") || starts_with(p, "msr\tfpcr") || starts_with(p, "msr FPCR") || starts_with(p, "msr fpcr"))) write = 1;
                if ((starts_with(p, "bl\t") || starts_with(p, "callq\t") || starts_with(p, "call\t")) && contains_before_newline(p, "<_bmf_fpu_setup>")) setup_call = 1;
                if (starts_with(p, "blr\t") || starts_with(p, "callq\t*") || starts_with(p, "call\t*")) indirect = 1;
            }
            if (write && f[count - 1].first_write > line) f[count - 1].first_write = line;
            if (setup_call && f[count - 1].first_setup_call > line) f[count - 1].first_setup_call = line;
            if (indirect && f[count - 1].first_indirect > line) f[count - 1].first_indirect = line;
        }
        c = *end ? end + 1 : end;
    }
    b32 setup_writes = 0;
    for (i32 i = 0; i < count; i++) if (cstr_eq(f[i].name, "_bmf_fpu_setup") && f[i].first_write < (1 << 30)) setup_writes = 1;
    b32 thread_ok = 0, init_ok = 0, thread_seen = 0;
    for (i32 i = 0; i < count; i++) {
        i32 first = f[i].first_write;
        if (setup_writes && f[i].first_setup_call < first) first = f[i].first_setup_call;
        if (cstr_eq(f[i].name, "_apple_thread_main")) { thread_seen = 1; thread_ok = first < (1 << 30) && first < f[i].first_indirect; }
        else if (!cstr_eq(f[i].name, "_bmf_fpu_setup")) init_ok |= first < (1 << 30);
    }
    const char* reg = x86_64 ? "MXCSR (ldmxcsr)" : "FPCR (msr FPCR)";
    i32 found = 0;
    if (!thread_seen) { sb_put(problems, "FPU: no apple_thread_main in the disassembly; "); found++; }
    else if (!thread_ok) { sb_put(problems, cat3("FPU: apple_thread_main does not write ", reg, " before calling the thread's function: threads would inherit their creator's FP mode; ")); found++; }
    if (!init_ok) { sb_put(problems, cat3("FPU: the main thread's start (bmf_platform_init, bmf_apple_entry or bmf_apple_main) does not write ", reg, "; ")); found++; }
    return found;
}

// Task 3-44: the CoreAudio render callback (apple_audio_on_render, apple_audio.c) runs on the
// unit's I/O thread, which we did not make: it must save that thread's FPU control (arm64: mrs
// FPCR; x86_64: stmxcsr; or a call to bmf_fpu_save at -O0), set bmf's (msr FPCR / ldmxcsr /
// bmf_fpu_setup) and put the saved value back after its last call, before every return (msr FPCR /
// ldmxcsr / bmf_fpu_restore): at each `ret` a write must have come after the last call. Appends
// "<what>; " per problem; returns the count. Pure text: apple_build runs it on fixtures too.
static const char APPLE_FPU_CALLBACK_SYMBOLS[] = "_apple_audio_on_render";
static i32 apple_fpu_callback_problems(const char* text, b32 x86_64, sbuf* problems) {
    b32 seen = 0, saved = 0, set = 0, restored = 0;
    i32 returns = 0, bad_returns = 0;
    for (const char* c = text; *c; ) {
        const char* end = c;
        while (*end && *end != '\n') end++;
        const char* open = c;
        while (open < end && *open != '<') open++;
        if (c[0] != ' ' && open < end && end > c && end[-1] == ':') {   // "0000000100000974 <_apple_audio_on_render>:"
            seen |= contains_before_newline(open, "<_apple_audio_on_render>:");
        } else if (seen) {
            b32 save = 0, write = 0, call = 0, ret = 0;
            for (const char* p = c; p < end; p++) {
                if (x86_64 && starts_with(p, "stmxcsr")) save = 1;
                if (x86_64 && starts_with(p, "ldmxcsr")) write = 1;
                if (!x86_64 && (starts_with(p, "mrs\t") || starts_with(p, "mrs ")) && (contains_before_newline(p, "FPCR") || contains_before_newline(p, "fpcr"))) save = 1;
                if (!x86_64 && (starts_with(p, "msr\tFPCR") || starts_with(p, "msr\tfpcr") || starts_with(p, "msr FPCR") || starts_with(p, "msr fpcr"))) write = 1;
                if (starts_with(p, "bl\t") || starts_with(p, "blr\t") || starts_with(p, "callq\t") || starts_with(p, "call\t")) {
                    if (contains_before_newline(p, "<_bmf_fpu_save>")) save = 1;
                    else if (contains_before_newline(p, "<_bmf_fpu_setup>") || contains_before_newline(p, "<_bmf_fpu_restore>")) write = 1;
                    else call = 1;
                }
                if (starts_with(p, "ret\t") || starts_with(p, "retq") || (starts_with(p, "ret") && p + 3 == end)) ret = 1;
            }
            if (save && !set) saved = 1;
            if (write && saved && !set) set = 1;
            else if (write && set) restored = 1;
            if (call) restored = 0;
            if (ret) { returns++; if (!saved || !set || !restored) bad_returns++; }
        }
        c = *end ? end + 1 : end;
    }
    const char* reg = x86_64 ? "MXCSR (stmxcsr, ldmxcsr)" : "FPCR (mrs, msr FPCR)";
    i32 found = 0;
    if (!seen) { sb_put(problems, "FPU callback: no apple_audio_on_render in the disassembly; "); return 1; }
    if (!saved || !set) { sb_put(problems, cat3("FPU callback: apple_audio_on_render does not save and set ", reg, " before rendering; ")); found++; }
    if (returns == 0 || bad_returns > 0) { sb_put(problems, cat3("FPU callback: apple_audio_on_render returns without restoring the caller's ", reg, " after its last call (the unit's I/O thread would keep bmf's mode); ")); found++; }
    return found;
}

// Test-runner-only imports (apple_imports.txt's runner line): no runtime binary may import them.
static const char* const APPLE_RUNNER_ONLY[] = { "_fork", "_execve", "_pipe", "_dup", "_dup2", "_waitpid", "_rmdir", "_ioctl", "_connect", "_poll", 0 };   // _connect, _poll: the iOS bridge (task 3-45a)

// 1 when llvm-nm -u's output (one name per line, possibly indented) has the line `name`.
static b32 apple_nm_has(const char* text, const char* name) {
    i32 n = cstr_len(name);
    for (const char* c = text; *c;) {
        while (*c == ' ' || *c == '\t') c++;
        const char* end = c;
        while (*end && *end != '\n' && *end != '\r') end++;
        if (end - c == n && starts_with(c, name)) return 1;
        while (*end == '\n' || *end == '\r') end++;
        c = end;
    }
    return 0;
}

// The unit-test runner for macOS (task 3-42): out/test/macos-debug/test, our universal file of
// the x86_64 and arm64 debug runners (BIN_TESTS; slices in out/test/macos-debug/<arch>/test, each
// built when its inputs changed and read by apple_macho_problems with the identifier "test").
// Nothing here runs it (O-9). On a Mac, from a copy of the framework folder (the tests read
// tests/, games/ and shaders/ by relative path): `out/test/macos-debug/test` and
// `arch -x86_64 out/test/macos-debug/test` (docs/setup.md 7b). Returns its path, or 0 after
// appending the problem.
static const char* apple_test_runner(const toolchain* tc, i64* universal_bytes, sbuf* problems) {
    static apple_imports imports;
    if (apple_imports_read(tc, &imports) != 0) { sb_put(problems, "apple_imports.txt (line above); "); return 0; }
    if (apple_shaders(tc) != 0) { sb_put(problems, "the Metal shader header (lines above); "); return 0; }
    char* dir = cat2(tc->root, "\\out\\test\\macos-debug");
    const u8* data[2] = { 0, 0 };
    i64 lengths[2] = { 0, 0 };
    for (i32 i = 0; i < 2; i++) {
        const apple_slice* slice = &APPLE_SLICES_MACOS[i];
        binary_desc d = { BIN_TESTS, "tests", 0, 0, cat3(tc->root, "\\out\\gen\\test\\macos-debug\\", slice->arch), cat3(dir, "\\", cat2(slice->arch, "\\test")), 0, slice->target };
        if (build_binary(tc, &d) == BUILD_FAILED) { sb_put(problems, cat3("the macOS ", slice->arch, " test runner does not build (lines above); ")); return 0; }
        apple_slice_rules rules = { slice->cputype, APPLE_MACOS, "test" };
        apple_slice_info info;
        if (apple_check(d.out_file, &rules, &imports, &info) != 0) { sb_put(problems, cat3("the macOS ", slice->arch, " test runner fails the Mach-O rules (line above); ")); return 0; }
        data[i] = read_file(d.out_file, &lengths[i]);
    }
    i64 fat_len = 0;
    u8* fat = apple_fat_write(data, lengths, 2, &fat_len);
    char* path = cat2(dir, "\\test");
    write_if_changed(path, fat, fat_len);
    *universal_bytes = fat_len;
    return path;
}

// The Objective-C bridge (task 3-41): its call-shape table and the ABI rule, for apple_build.
#include "src/platform/apple/apple_objc.h"

// The Objective-C bridge's call shapes in a built probe slice (task 3-41). `indirect` is
// llvm-objdump --macho --indirect-symbols (the __stubs lines "0x<address> <index> <name>"),
// `disassembly` is llvm-objdump -d of every probe_shape_<row name> function. Each function must
// call or tail-jump to the stub of objc_msgSend_stret where the ABI rule says so
// (apple_objc_send_for: x86_64 and a struct over 16 bytes) and to objc_msgSend everywhere else,
// never both: the compiled wrappers are checked, not only their table rows (apple_objc.h).
// Appends "<what>; " per problem; returns the count. Pure text: apple_build runs it on fixtures.
static i32 apple_shape_problems(const char* disassembly, const char* indirect, b32 x86_64, sbuf* problems) {
    u64 plain = 0, stret = 0;
    b32 in_stubs = 0;
    for (const char* c = indirect; *c;) {
        const char* end = c;
        while (*end && *end != '\n') end++;
        if (starts_with(c, "Indirect symbols for ")) in_stubs = contains_before_newline(c, "(__TEXT,__stubs)");
        else if (in_stubs && starts_with(c, "0x")) {
            u64 address = 0;
            const char* p = c + 2;
            for (; (*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'f'); p++) address = address * 16 + (u64)(*p <= '9' ? *p - '0' : *p - 'a' + 10);
            const char* name = end;
            while (name > c && name[-1] != ' ') name--;
            i32 n = (i32)(end - name);
            if (n > 0 && name[n - 1] == '\r') n--;
            if (n == 13 && bmf_memcmp(name, "_objc_msgSend", 13) == 0) plain = address;
            if (n == 19 && bmf_memcmp(name, "_objc_msgSend_stret", 19) == 0) stret = address;
        }
        c = *end ? end + 1 : end;
    }
    i32 found = 0;
    if (!plain) { sb_put(problems, "no objc_msgSend stub in the probe; "); return 1; }
    for (i32 s = 0; s < APPLE_SHAPE_COUNT; s++) {
        const char* name = APPLE_OBJC_SHAPES[s].name;
        char* header = cat3("<_probe_shape_", name, ">:");
        b32 seen = 0, inside = 0, calls_plain = 0, calls_stret = 0;
        for (const char* c = disassembly; *c;) {
            const char* end = c;
            while (*end && *end != '\n') end++;
            const char* last = end;
            while (last > c && (last[-1] == '\r' || last[-1] == ' ')) last--;
            b32 function_line = last - c >= 2 && last[-2] == '>' && last[-1] == ':';   // "0000000100000780 <_probe_shape_rect>:"
            if (function_line) { inside = contains_before_newline(c, header); seen |= inside; }
            else if (inside) {
                // x86_64 "callq\t0x..." / "jmp\t0x..."; arm64 "bl\t0x..." / "b\t0x...".
                const char* p = c;
                while (p < end && *p != '\t') p++;
                const char* mnemonic = p < end ? p + 1 : end;
                b32 branch = starts_with(mnemonic, "callq\t0x") || starts_with(mnemonic, "jmp\t0x") || starts_with(mnemonic, "bl\t0x") || starts_with(mnemonic, "b\t0x");
                if (branch) {
                    const char* q = mnemonic;
                    while (*q != 'x') q++;
                    u64 target = 0;
                    for (q++; (*q >= '0' && *q <= '9') || (*q >= 'a' && *q <= 'f'); q++) target = target * 16 + (u64)(*q <= '9' ? *q - '0' : *q - 'a' + 10);
                    if (target == plain) calls_plain = 1;
                    if (stret && target == stret) calls_stret = 1;
                }
            }
            c = *end ? end + 1 : end;
        }
        b32 wants_stret = apple_objc_send_for(APPLE_OBJC_SHAPES[s].ret, x86_64) == APPLE_SEND_STRET;
        if (!seen) { sb_put(problems, cat3("probe_shape_", name, " not in the disassembly; ")); found++; }
        else if (wants_stret && (!calls_stret || calls_plain)) { sb_put(problems, cat3("probe_shape_", name, ": a struct over 16 bytes on x86_64 must go through objc_msgSend_stret only; ")); found++; }
        else if (!wants_stret && (!calls_plain || calls_stret)) { sb_put(problems, cat3("probe_shape_", name, x86_64 ? ": must go through objc_msgSend only (x86_64); " : ": must go through objc_msgSend only (arm64 has no stret); ")); found++; }
    }
    return found;
}

// The probe (tests/apple/objc_probe.c) for macOS (both slices, then our universal file
// out/test/apple/objc_probe) and iOS (out/test/apple/objc_probe_ios): release flags, the same
// stubs and link flags as the runtime. Writes each thin slice's path into slices[0..2] (macOS
// x86_64, macOS arm64, iOS arm64). Returns 0, or 1 after appending the problem.
static i32 apple_objc_probe_build(const toolchain* tc, char** slices, sbuf* problems) {
    static apple_imports imports;
    if (apple_imports_read(tc, &imports) != 0) { sb_put(problems, "apple_imports.txt (line above); "); return 1; }
    char* dir = cat2(tc->root, "\\out\\test\\apple");
    struct { const char* const* flags; i32 platform; const char* arch; } targets[3] = {
        { FLAGS_MACOS_X64, APPLE_MACOS, "x86_64" }, { FLAGS_MACOS_ARM64, APPLE_MACOS, "arm64" }, { FLAGS_IOS_ARM64, APPLE_IOS, "ios-arm64" },
    };
    const u8* data[2] = { 0, 0 };
    i64 lengths[2] = { 0, 0 };
    for (i32 t = 0; t < 3; t++) {
        char* stubs[APPLE_MAX_LIBRARIES];
        i32 stub_count = apple_stubs(tc, &imports, targets[t].platform, stubs, APPLE_MAX_LIBRARIES);
        if (stub_count < 0) { sb_put(problems, "the stubs failed; "); return 1; }
        slices[t] = cat3(dir, "\\", cat2(targets[t].arch, "\\objc_probe"));
        make_dirs(path_dir(slices[t]));
        const char* items[128];
        arg_list a = { items, 0 };
        args_add(&a, tc->clang);
        args_add_all(&a, FLAGS_COMMON);
        args_add_all(&a, targets[t].flags);
        args_add_all(&a, FLAGS_APPLE_RELEASE);
        args_add(&a, cat2("-I", slashes_forward(tc->root)));
        args_add(&a, slashes_forward(cat2(tc->root, "\\tests\\apple\\objc_probe.c")));
        args_add(&a, "-o");
        args_add(&a, slashes_forward(slices[t]));   // identifier "objc_probe" (ld64.lld cuts at the last '/')
        args_add_all(&a, LINK_APPLE_EXE);
        for (i32 i = 0; i < stub_count; i++) args_add(&a, stubs[i]);
        check_banned(&a);
        if (run_process(a.items, a.count, 0, 0) != 0) { sb_put(problems, cat3("the probe does not build for ", targets[t].arch, " (lines above); ")); return 1; }
        apple_slice_rules rules = { t == 0 ? APPLE_CPU_X86_64 : APPLE_CPU_ARM64, targets[t].platform, "objc_probe" };
        apple_slice_info info;
        i64 len = 0;
        u8* bytes = read_file(slices[t], &len);
        if (!bytes) { sb_put(problems, "cannot read the probe; "); return 1; }
        sbuf slice_problems = sb_make(4096);
        apple_macho_problems(bytes, len, &rules, &imports, &info, &slice_problems);
        if (slice_problems.len) sb_put(problems, cat3("objc_probe ", targets[t].arch, cat2(": ", slice_problems.buf)));
        if (t < 2) { data[t] = bytes; lengths[t] = len; }
    }
    i64 fat_len = 0;
    u8* fat = apple_fat_write(data, lengths, 2, &fat_len);
    write_if_changed(cat2(dir, "\\objc_probe"), fat, fat_len);
    i64 ios_len = 0;
    u8* ios = read_file(slices[2], &ios_len);
    if (ios) write_if_changed(cat2(dir, "\\objc_probe_ios"), ios, ios_len);
    return problems->len ? 1 : 0;
}

// The fixture copy of `data` with one change, for apple_build's planted cases.
static u8* apple_fixture_copy(const u8* data, i64 len) {
    u8* copy = (u8*)push(len);
    bmf_memcpy(copy, data, len);
    return copy;
}

// The offset of the first load command `cmd` in a thin Mach-O, or -1.
static i64 apple_find_command(const u8* data, i64 len, u32 cmd) {
    if (len < 32) return -1;
    u32 ncmds = read_u32_le(data + 16);
    i64 at = 32;
    for (u32 i = 0; i < ncmds && at + 8 <= len; i++) {
        if (read_u32_le(data + at) == cmd) return at;
        at += read_u32_le(data + at + 4);
    }
    return -1;
}

// Host check `apple_build` (task 3-40): hello builds for macOS (universal: x86_64 and arm64; debug
// and release) and iOS arm64 (release), and _assets for macOS release (the bundle's game.pak);
// every executable is read again: the universal file's fat header (apple_fat_problems) and every
// slice (apple_macho_problems: load commands, minimum OS, LC_MAIN, only the stub dylibs, imports
// against apple_imports.txt, the code signature's SHA-256 page hashes). llvm-objdump --macho is the
// second reader: LC_BUILD_VERSION with the platform and minos, LC_MAIN and LC_CODE_SIGNATURE in
// every slice, both slices at 2^14 in the fat header; llvm-nm -u lists the imports the reader
// counted. The bundles: Info.plist names the executable and the bundle id, the pak is the baked
// one. Planted fixtures, each must be caught: a symbol outside the list (the link fails naming
// it), a slice offset that is not page-aligned, a changed code byte (a page hash), minos 10.15, no
// LC_MAIN, a dylib outside the list, an import outside the list. Nothing here runs a Mach-O (O-9).
static i32 host_check_apple_build(const toolchain* tc) {
    struct { const char* game; b32 ios; const char* config; } runs[4] = { { "hello", 0, "release" }, { "hello", 0, "debug" }, { "hello", 1, "release" }, { "_assets", 0, "release" } };
    sbuf problems = sb_make(64 * 1024);
    for (i32 r = 0; r < 4; r++) {
        if (command_apple(tc, runs[r].ios, runs[r].config, cat3(tc->root, "\\games\\", runs[r].game), 0) != 0)
            sb_put(&problems, cat3("games/", runs[r].game, cat3(runs[r].ios ? " ios " : " macos ", runs[r].config, " does not build (lines above); ")));
    }
    if (problems.len) {
        sbuf fail = sb_make(2 * problems.len + 256);
        sb_put(&fail, "\"ok\":0,\"detail\":"); sb_put_json(&fail, problems.buf);
        host_check_line("apple_build", fail.buf);
        return 1;
    }
    static apple_imports imports;
    if (apple_imports_read(tc, &imports) != 0) { host_check_line("apple_build", "\"ok\":0,\"detail\":\"apple_imports.txt (line above)\""); return 1; }
    i32 slices_checked = 0, objdump_checked = 0, signed_pages = 0, bundles = 0;
    i32 fpu_checked = 0, fpu_callback_checked = 0;
    char* fixture_callback_arm64 = 0;    // a release slice's disassembly of apple_audio_on_render (task 3-44)
    char* fixture_callback_x86_64 = 0;
    char* fixture_fpu_arm64 = 0;   // a slice's disassembly of APPLE_FPU_SYMBOLS, for the FPU fixtures (task 3-42)
    char* fixture_fpu_x86_64 = 0;
    i64 hello_universal = 0, hello_ios = 0, hello_arm64 = 0, hello_x86_64 = 0;
    u8* fixture_slice = 0;   // hello's macOS release arm64 slice
    i64 fixture_slice_len = 0;
    u8* fixture_fat = 0;
    i64 fixture_fat_len = 0;
    for (i32 r = 0; r < 4; r++) {
        char* dir = cat3(tc->root, "\\out\\", cat3(runs[r].game, runs[r].ios ? "\\ios-arm64-" : "\\macos-", runs[r].config));
        char* app = cat3(dir, "\\", cat2(runs[r].game, ".app"));
        char* contents = runs[r].ios ? app : cat2(app, "\\Contents");
        char* exe_path = runs[r].ios ? cat2(app, "\\game") : cat2(contents, "\\MacOS\\game");
        i64 exe_len = 0;
        u8* exe = read_file(exe_path, &exe_len);
        if (!exe) { sb_put(&problems, cat3("missing ", slashes_forward(exe_path), "; ")); continue; }
        // The slices: the fat header's (macOS) or the file itself (iOS).
        i64 offsets[4] = { 0 }, sizes[4] = { exe_len };
        u32 cputypes[4] = { APPLE_CPU_ARM64 };
        i32 count = 1;
        if (!runs[r].ios) {
            apple_fat_problems(exe, exe_len, offsets, sizes, cputypes, &count, &problems);
            if (count != 2 || cputypes[0] != APPLE_CPU_X86_64 || cputypes[1] != APPLE_CPU_ARM64) sb_put(&problems, cat3(slashes_forward(exe_path), ": not x86_64 then arm64", "; "));
        }
        for (i32 s = 0; s < count; s++) {
            apple_slice_rules rules = { cputypes[s], runs[r].ios ? APPLE_IOS : APPLE_MACOS, "game" };
            apple_slice_info info;
            sbuf slice_problems = sb_make(4096);
            apple_macho_problems(exe + offsets[s], sizes[s], &rules, &imports, &info, &slice_problems);
            if (slice_problems.len) sb_put(&problems, cat3(slashes_forward(exe_path), ": ", slice_problems.buf));
            slices_checked++;
            signed_pages += info.code_pages;
            // llvm-objdump and llvm-nm on the thin file the slice was built as (byte-identical: checked).
            const char* arch = cputypes[s] == APPLE_CPU_X86_64 ? "x86_64" : "arm64";
            char* thin = cat3(dir, "\\", cat2(arch, "\\game"));
            i64 thin_len = 0;
            u8* thin_data = read_file(thin, &thin_len);
            if (!thin_data || thin_len != sizes[s] || bmf_memcmp(thin_data, exe + offsets[s], thin_len) != 0) sb_put(&problems, cat3(slashes_forward(thin), ": differs from its slice in the executable", "; "));
            static char text[1 << 18];
            const char* objdump[4] = { llvm_tool(tc, "llvm-objdump"), "--macho", "--private-headers", thin };
            if (run_process(objdump, 4, text, (i32)sizeof text) != 0) { sb_put(&problems, cat3("llvm-objdump failed on ", slashes_forward(thin), "; ")); continue; }
            b32 ok = contains(text, "LC_BUILD_VERSION") && contains(text, "LC_MAIN") && contains(text, "LC_CODE_SIGNATURE") && contains(text, "/usr/lib/dyld") &&
                     contains(text, runs[r].ios ? "platform ios" : "platform macos") && contains(text, runs[r].ios ? "minos 14.0" : "minos 11.0");
            if (!ok) sb_put(&problems, cat3("llvm-objdump --macho --private-headers ", slashes_forward(thin), ": LC_BUILD_VERSION (platform, minos), LC_MAIN, LC_LOAD_DYLINKER or LC_CODE_SIGNATURE missing; "));
            const char* nm[3] = { llvm_tool(tc, "llvm-nm"), "-u", thin };
            if (run_process(nm, 3, text, (i32)sizeof text) != 0) { sb_put(&problems, cat3("llvm-nm failed on ", slashes_forward(thin), "; ")); continue; }
            i32 lines = 0;
            for (const char* c = text; *c; c++) lines += *c == '\n';
            if (lines != info.imports) sb_put(&problems, cat3("llvm-nm -u ", slashes_forward(thin), ": a different import count than the reader's; "));
            for (i32 k = 0; APPLE_RUNNER_ONLY[k]; k++)   // task 3-42: the test runner's process calls never in a runtime
                if (apple_nm_has(text, APPLE_RUNNER_ONLY[k])) sb_put(&problems, cat3(slashes_forward(thin), ": imports the test-runner-only ", cat2(APPLE_RUNNER_ONLY[k], "; ")));
            // Task 3-45: the iOS runtime enters through UIKit, pumps the run loop and logs through NSLog; macOS does none of it.
            if (runs[r].ios && (!apple_nm_has(text, "_UIApplicationMain") || !apple_nm_has(text, "_CFRunLoopRunInMode") || !apple_nm_has(text, "_NSLog")))
                sb_put(&problems, cat3(slashes_forward(thin), ": the iOS runtime does not import UIApplicationMain, CFRunLoopRunInMode and NSLog (ios_main.c)", "; "));
            if (!runs[r].ios && (apple_nm_has(text, "_UIApplicationMain") || apple_nm_has(text, "_NSLog")))
                sb_put(&problems, cat3(slashes_forward(thin), ": a macOS runtime imports UIKit's UIApplicationMain or NSLog", "; "));
            // Task 3-42: the FPU mode at the main thread's start and in the thread trampoline.
            {
                static char disassembly[1 << 20];
                const char* dis[5] = { llvm_tool(tc, "llvm-objdump"), "-d", "--no-show-raw-insn", cat2("--disassemble-symbols=", APPLE_FPU_SYMBOLS), thin };
                b32 x86_64 = cputypes[s] == APPLE_CPU_X86_64;
                if (run_process(dis, 5, disassembly, (i32)sizeof disassembly) != 0) sb_put(&problems, cat3("llvm-objdump -d failed on ", slashes_forward(thin), "; "));
                else {
                    sbuf fpu = sb_make(1024);
                    if (apple_fpu_problems(disassembly, x86_64, &fpu) == 0) fpu_checked++;
                    else sb_put(&problems, cat3(slashes_forward(thin), ": ", fpu.buf));
                    char** keep = x86_64 ? &fixture_fpu_x86_64 : &fixture_fpu_arm64;
                    if (!*keep) { i32 m = cstr_len(disassembly); *keep = (char*)push(m + 1); bmf_memcpy(*keep, disassembly, m + 1); }
                }
                // Task 3-44: the CoreAudio render callback saves, sets and restores the FPU mode.
                const char* dis_callback[5] = { llvm_tool(tc, "llvm-objdump"), "-d", "--no-show-raw-insn", cat2("--disassemble-symbols=", APPLE_FPU_CALLBACK_SYMBOLS), thin };
                if (run_process(dis_callback, 5, disassembly, (i32)sizeof disassembly) != 0) sb_put(&problems, cat3("llvm-objdump -d failed on ", slashes_forward(thin), "; "));
                else {
                    sbuf fpu = sb_make(1024);
                    if (apple_fpu_callback_problems(disassembly, x86_64, &fpu) == 0) fpu_callback_checked++;
                    else sb_put(&problems, cat3(slashes_forward(thin), ": ", fpu.buf));
                    char** keep = x86_64 ? &fixture_callback_x86_64 : &fixture_callback_arm64;
                    if (!*keep && r == 0) { i32 m = cstr_len(disassembly); *keep = (char*)push(m + 1); bmf_memcpy(*keep, disassembly, m + 1); }
                }
            }
            if (ok) objdump_checked++;
            if (r == 0 && s == 1) { fixture_slice = thin_data; fixture_slice_len = thin_len; hello_arm64 = thin_len; }
            if (r == 0 && s == 0) hello_x86_64 = thin_len;
        }
        if (!runs[r].ios) {
            static char text[1 << 16];
            const char* objdump[4] = { llvm_tool(tc, "llvm-objdump"), "--macho", "--universal-headers", exe_path };
            if (run_process(objdump, 4, text, (i32)sizeof text) != 0 || !contains(text, "nfat_arch 2") || !contains(text, "align 2^14 (16384)") ||
                !contains(text, "CPU_TYPE_X86_64") || !contains(text, "CPU_TYPE_ARM64"))
                sb_put(&problems, cat3("llvm-objdump --macho --universal-headers ", slashes_forward(exe_path), ": not 2 slices (x86_64, arm64) at 2^14; "));
        }
        if (r == 0) { fixture_fat = exe; fixture_fat_len = exe_len; hello_universal = exe_len; }
        if (r == 2) hello_ios = exe_len;
        // The bundle.
        i64 plist_len = 0;
        char* plist = (char*)read_file(cat2(contents, "\\Info.plist"), &plist_len);
        if (!plist || !contains(plist, "<key>CFBundleExecutable</key>\n\t<string>game</string>") || !contains(plist, cat3("<string>", apple_bundle_id(runs[r].game), "</string>")) ||
            !contains(plist, runs[r].ios ? "<key>MinimumOSVersion</key>\n\t<string>14.0</string>" : "<key>LSMinimumSystemVersion</key>\n\t<string>11.0</string>"))
            sb_put(&problems, cat3(slashes_forward(app), ": Info.plist lacks the executable, the bundle id or the minimum OS", "; "));
        if (runs[r].ios && (!plist || !contains(plist, "<key>UISupportedInterfaceOrientations</key>") || !contains(plist, "<key>UILaunchScreen</key>") ||
                            !contains(plist, "<string>iPhoneOS</string>") || !contains(plist, "<string>ExtendedGamepad</string>")))
            sb_put(&problems, cat3(slashes_forward(app), ": the iOS Info.plist lacks the orientations, the launch screen, iPhoneOS or the gamepad profile (tasks 3-45, 3-45a)", "; "));
        char* pak_source = cat3(tc->root, "\\out\\gen\\", cat2(runs[r].game, "\\game.pak"));
        char* pak_target = cat2(runs[r].ios ? app : cat2(contents, "\\Resources"), "\\game.pak");
        i64 source_len = 0, target_len = 0;
        u8* source = file_exists(pak_source) ? read_file(pak_source, &source_len) : 0;
        u8* target = file_exists(pak_target) ? read_file(pak_target, &target_len) : 0;
        if ((source != 0) != (target != 0) || (source && (source_len != target_len || bmf_memcmp(source, target, source_len) != 0)))
            sb_put(&problems, cat3(slashes_forward(app), ": game.pak is not the baked pak", "; "));
        if (r == 3 && !target) sb_put(&problems, "games/_assets: no game.pak in the bundle (the pak check did not run); ");
        bundles++;
    }
    // Fixtures: each must give a problem naming what it plants.
    i32 fixtures = 0;
    if (fixture_slice && fixture_fat) {
        apple_slice_rules rules = { APPLE_CPU_ARM64, APPLE_MACOS, "game" };
        apple_slice_info info;
        struct { const char* name; const char* expected; } cases[5] = {
            { "code_byte", "page hash(es) differ" }, { "minos_10_15", "minos is 10.15" }, { "no_main", "no LC_MAIN" },
            { "dylib_outside_list", "a dylib that apple_imports.txt does not list" }, { "import_outside_list", "an import apple_imports.txt does not list" },
        };
        for (i32 k = 0; k < 5; k++) {
            u8* copy = apple_fixture_copy(fixture_slice, fixture_slice_len);
            b32 planted = 0;
            if (k == 0) {
                i64 main_at = apple_find_command(copy, fixture_slice_len, 0x80000028);
                if (main_at > 0) { copy[read_u64_le(copy + main_at + 8)] ^= 0x01; planted = 1; }
            } else if (k == 1) {
                i64 at = apple_find_command(copy, fixture_slice_len, 0x32);
                if (at > 0) { u32 v = 0x000A0F00; for (i32 b = 0; b < 4; b++) copy[at + 12 + b] = (u8)(v >> (8 * b)); planted = 1; }
            } else if (k == 2) {
                i64 at = apple_find_command(copy, fixture_slice_len, 0x80000028);
                if (at > 0) { copy[at + 3] = 0x70; planted = 1; }   // 0x70000028: no known command
            } else if (k == 3) {
                for (i64 i = 0; i + 24 < fixture_slice_len && !planted; i++) if (bmf_memcmp(copy + i, "/usr/lib/libobjc.A.dylib", 24) == 0) { copy[i + 13] = 'd'; planted = 1; }   // libobjd
            } else {
                for (i64 i = 0; i + 8 < fixture_slice_len && !planted; i++) if (bmf_memcmp(copy + i, "\0_mmap\0", 7) == 0) { copy[i + 3] = 'n'; planted = 1; }   // _mnap
            }
            sbuf found = sb_make(4096);
            if (planted) apple_macho_problems(copy, fixture_slice_len, &rules, &imports, &info, &found);
            if (!planted || !contains(found.buf, cases[k].expected)) {
                sb_put(&problems, cat3("fixture ", cases[k].name, cat3(planted ? " not caught (" : " could not be planted (", found.buf, "); ")));
            } else fixtures++;
        }
        // The universal file with the arm64 slice moved by 4 KiB (a multiple of x86_64's page only).
        u8* fat = apple_fixture_copy(fixture_fat, fixture_fat_len);
        u32 offset = read_u32_be(fat + 8 + 20 + 8) + 4096;
        for (i32 b = 0; b < 4; b++) fat[8 + 20 + 8 + b] = (u8)(offset >> (24 - 8 * b));
        i64 offsets[4], sizes[4];
        u32 cputypes[4];
        i32 count = 0;
        sbuf found = sb_make(1024);
        apple_fat_problems(fat, fixture_fat_len, offsets, sizes, cputypes, &count, &found);
        if (!contains(found.buf, "not page-aligned")) sb_put(&problems, cat3("fixture slice_offset not caught (", found.buf, "); "));
        else fixtures++;
    } else sb_put(&problems, "no hello slice for the fixtures; ");
    // A symbol outside the list: the link fails naming it (D-03: libSystem's syscall wrappers only).
    {
        char* dir = cat2(tc->root, "\\out\\gen\\apple\\fixture");
        make_dirs(dir);
        char* source = cat2(dir, "\\stray.c");
        const char* text = "// Generated by build.c (host check apple_build): a libc call outside apple_imports.txt.\n"
                           "extern unsigned long strlen(const char* s);\nint bmf_apple_main(int argc, char** argv);\nint bmf_apple_main(int argc, char** argv) { return (int)strlen(argv[argc - 1]); }\n";
        if (!write_file(source, text, cstr_len(text))) fail_json("write_failed", slashes_forward(source));
        char* stubs[APPLE_MAX_LIBRARIES];
        i32 stub_count = apple_stubs(tc, &imports, APPLE_MACOS, stubs, APPLE_MAX_LIBRARIES);
        const char* items[64];
        arg_list link = { items, 0 };
        args_add(&link, tc->clang);
        args_add_all(&link, FLAGS_MACOS_ARM64);
        args_add(&link, "-ffreestanding");
        args_add(&link, "-nostdlib");
        args_add_all(&link, LINK_APPLE_EXE);
        args_add(&link, source);
        args_add(&link, "-o");
        args_add(&link, slashes_forward(cat2(dir, "\\stray")));
        for (i32 i = 0; i < stub_count; i++) args_add(&link, stubs[i]);
        static char output[16384];
        i32 code = run_process(link.items, link.count, output, (i32)sizeof output);
        if (code == 0 || !contains(output, "undefined symbol: strlen")) sb_put(&problems, "fixture stray_symbol: the link did not fail naming strlen; ");
        else fixtures++;
    }
    // The unit-test runner (task 3-42): both slices built, read by the Mach-O reader, universal.
    i64 runner_bytes = 0;
    const char* runner = apple_test_runner(tc, &runner_bytes, &problems);
    // Task 3-42 fixtures, each must be caught. The FPU rule on the slices' own disassembly with
    // the writes turned into reads (msr FPCR -> mrs, ldmxcsr -> stmxcsr).
    for (i32 k = 0; k < 2; k++) {
        const char* source = k == 0 ? fixture_fpu_arm64 : fixture_fpu_x86_64;
        if (!source) { sb_put(&problems, "no disassembly for the FPU fixtures; "); continue; }
        i32 m = cstr_len(source);
        char* copy = (char*)push(m + 1);
        bmf_memcpy(copy, source, m + 1);
        for (i32 i = 0; i + 7 <= m; i++) {
            if (k == 0 && (starts_with(copy + i, "msr\tFPCR") || starts_with(copy + i, "msr\tfpcr"))) { copy[i] = 'm'; copy[i + 1] = 'r'; copy[i + 2] = 's'; }
            if (k == 1 && starts_with(copy + i, "ldmxcsr")) { copy[i] = 's'; copy[i + 1] = 't'; }
        }
        sbuf found = sb_make(1024);
        if (apple_fpu_problems(copy, k == 1, &found) >= 1 && contains(found.buf, "apple_thread_main")) fixtures++;
        else sb_put(&problems, cat3("fixture fpu_", k == 0 ? "arm64" : "x86_64", cat3(" not caught (", found.buf, "); ")));
    }
    // Task 3-44: the callback with its restore removed (the last FPCR / MXCSR write turned into a
    // read) must be caught on both architectures.
    for (i32 k = 0; k < 2; k++) {
        const char* source = k == 0 ? fixture_callback_arm64 : fixture_callback_x86_64;
        if (!source) { sb_put(&problems, "no disassembly for the FPU callback fixtures; "); continue; }
        i32 m = cstr_len(source);
        char* copy = (char*)push(m + 1);
        bmf_memcpy(copy, source, m + 1);
        i32 last = -1;
        for (i32 i = 0; i + 7 <= m; i++)
            if ((k == 0 && (starts_with(copy + i, "msr\tFPCR") || starts_with(copy + i, "msr\tfpcr"))) || (k == 1 && starts_with(copy + i, "ldmxcsr"))) last = i;
        if (last >= 0 && k == 0) { copy[last] = 'm'; copy[last + 1] = 'r'; copy[last + 2] = 's'; }
        if (last >= 0 && k == 1) { copy[last] = 's'; copy[last + 1] = 't'; }
        sbuf found = sb_make(1024);
        if (last >= 0 && apple_fpu_callback_problems(copy, k == 1, &found) >= 1 && contains(found.buf, "without restoring")) fixtures++;
        else sb_put(&problems, cat3("fixture fpu_callback_", k == 0 ? "arm64" : "x86_64", cat3(" not caught (", found.buf, "); ")));
    }
    // The frame limit: APPLE_FRAME_LIMIT in apple_core.c equals the flag, and a 40 000-byte frame
    // fails both a compile (-Werror) and an LTO link (-fatal_warnings).
    {
        i64 core_len = 0;
        char* core = (char*)read_file(cat2(tc->root, "\\src\\platform\\apple\\apple_core.c"), &core_len);
        const char* flag_value = &APPLE_FRAME_LIMIT_FLAG[20];   // after "-Wframe-larger-than="
        i64 limit = 0;
        for (const char* p = flag_value; *p >= '0' && *p <= '9'; p++) limit = limit * 10 + (*p - '0');
        sbuf wanted = sb_make(64);
        sb_put(&wanted, "APPLE_FRAME_LIMIT = "); sb_put_i64(&wanted, limit / 1024); sb_put(&wanted, " * 1024,");
        if (!core || limit % 1024 != 0 || !contains(core, wanted.buf)) sb_put(&problems, cat3("apple_core.c's APPLE_FRAME_LIMIT is not ", APPLE_FRAME_LIMIT_FLAG, "'s value; "));
        char* dir = cat2(tc->root, "\\out\\gen\\apple\\fixture");
        make_dirs(dir);
        char* source = cat2(dir, "\\big_frame.c");
        const char* text = "// Generated by build.c (host check apple_build, task 3-42): a frame over the Apple limit.\n"
                           "extern void big_frame_use(volatile char* p);\nvoid big_frame_use(volatile char* p) { p[0] = 1; }\n"
                           "int bmf_apple_main(int argc, char** argv);\nint bmf_apple_main(int argc, char** argv) { volatile char big[40000]; big_frame_use(big); (void)argv; return big[argc]; }\n";
        if (!write_file(source, text, cstr_len(text))) fail_json("write_failed", slashes_forward(source));
        char* stubs[APPLE_MAX_LIBRARIES];
        i32 stub_count = apple_stubs(tc, &imports, APPLE_MACOS, stubs, APPLE_MAX_LIBRARIES);
        for (i32 lto = 0; lto < 2; lto++) {
            const char* items[64];
            arg_list a = { items, 0 };
            args_add(&a, tc->clang);
            args_add_all(&a, FLAGS_COMMON);
            args_add_all(&a, FLAGS_MACOS_ARM64);
            args_add(&a, lto ? "-O2" : "-O0");
            if (lto) { args_add(&a, "-flto"); args_add(&a, "-Wno-error"); args_add_all(&a, LINK_APPLE_EXE); }   // -Wno-error: the compile passes; the LTO link must refuse
            else { args_add(&a, "-c"); args_add(&a, "-Wno-unused-command-line-argument"); }   // -fuse-ld is unused by -c
            args_add(&a, source);
            args_add(&a, "-o");
            args_add(&a, slashes_forward(cat2(dir, lto ? "\\big_frame" : "\\big_frame.o")));
            if (lto) for (i32 i = 0; i < stub_count; i++) args_add(&a, stubs[i]);
            static char output[16384];
            i32 code = run_process(a.items, a.count, output, (i32)sizeof output);
            if (code != 0 && contains(output, "stack frame size") && contains(output, "exceeds limit (32768)")) fixtures++;
            else sb_put(&problems, cat3("fixture big_frame_", lto ? "lto_link" : "compile", ": a 40000-byte frame was not refused; "));
        }
    }
    // The test runner imports the runner-only calls (the detector works on a real binary).
    if (runner) {
        static char nm_text[1 << 18];
        const char* nm[3] = { llvm_tool(tc, "llvm-nm"), "-u", slashes_forward(cat2(tc->root, "\\out\\test\\macos-debug\\arm64\\test")) };
        if (run_process(nm, 3, nm_text, (i32)sizeof nm_text) == 0 && apple_nm_has(nm_text, "_fork") && apple_nm_has(nm_text, "_execve")) fixtures++;
        else sb_put(&problems, "fixture runner_only: the test runner's _fork/_execve imports were not seen; ");
    }
    // The Objective-C bridge (task 3-41): tests/apple/objc_probe.c for the three slices (checked by
    // the reader like the runtime), then every call shape's compiled path in each slice
    // (apple_shape_problems), and x86_64 imports objc_msgSend_stret. Fixtures: each slice's text
    // checked against the other architecture's rule must fail (the checker tells them apart).
    i32 shapes_checked = 0, probe_slices = 0;
    {
        char* probe[3] = { 0, 0, 0 };
        static char indirect[3][1 << 16];
        static char disassembly[3][1 << 18];
        if (apple_objc_probe_build(tc, probe, &problems) == 0) {
            sbuf symbols = sb_make(4096);
            sb_put(&symbols, "--disassemble-symbols=");
            for (i32 s = 0; s < APPLE_SHAPE_COUNT; s++) { if (s) sb_put_char(&symbols, ','); sb_put(&symbols, "_probe_shape_"); sb_put(&symbols, APPLE_OBJC_SHAPES[s].name); }
            for (i32 t = 0; t < 3; t++) {
                const char* list[4] = { llvm_tool(tc, "llvm-objdump"), "--macho", "--indirect-symbols", probe[t] };
                const char* dis[5] = { llvm_tool(tc, "llvm-objdump"), "-d", "--no-show-raw-insn", symbols.buf, probe[t] };
                if (run_process(list, 4, indirect[t], (i32)sizeof indirect[t]) != 0 || run_process(dis, 5, disassembly[t], (i32)sizeof disassembly[t]) != 0) {
                    sb_put(&problems, cat3("llvm-objdump failed on ", slashes_forward(probe[t]), "; "));
                    continue;
                }
                probe_slices++;
                if (apple_shape_problems(disassembly[t], indirect[t], t == 0, &problems) == 0) shapes_checked += APPLE_SHAPE_COUNT;
                if ((t == 0) != (contains(indirect[t], "_objc_msgSend_stret") != 0)) sb_put(&problems, cat3("objc_probe ", slashes_forward(probe[t]), t == 0 ? ": x86_64 does not import objc_msgSend_stret; " : ": arm64 imports objc_msgSend_stret; "));
            }
            if (probe_slices == 3) {
                for (i32 t = 0; t < 2; t++) {   // x86_64's text under arm64's rule, arm64's under x86_64's
                    sbuf found = sb_make(4096);
                    if (apple_shape_problems(disassembly[t], indirect[t], t == 1, &found) >= 2 && contains(found.buf, "probe_shape_rect")) fixtures++;
                    else sb_put(&problems, cat3("fixture shape_rule_", t == 0 ? "x86_64_as_arm64" : "arm64_as_x86_64", cat3(" not caught (", found.buf, "); ")));
                }
            }
        }
    }
    sbuf result = sb_make(2 * problems.len + 2048);   // the detail is JSON-escaped
    sb_put(&result, problems.len ? "\"ok\":0" : "\"ok\":1");
    sb_put(&result, ",\"bundles\":"); sb_put_i64(&result, bundles);
    sb_put(&result, ",\"slices_checked\":"); sb_put_i64(&result, slices_checked);
    sb_put(&result, ",\"objdump_checked\":"); sb_put_i64(&result, objdump_checked);
    sb_put(&result, ",\"signed_pages_verified\":"); sb_put_i64(&result, signed_pages);
    sb_put(&result, ",\"hello_release_universal_bytes\":"); sb_put_i64(&result, hello_universal);
    sb_put(&result, ",\"hello_release_arm64_bytes\":"); sb_put_i64(&result, hello_arm64);
    sb_put(&result, ",\"hello_release_x86_64_bytes\":"); sb_put_i64(&result, hello_x86_64);
    sb_put(&result, ",\"hello_release_ios_bytes\":"); sb_put_i64(&result, hello_ios);
    sb_put(&result, ",\"test_runner_universal_bytes\":"); sb_put_i64(&result, runner ? runner_bytes : 0);
    sb_put(&result, ",\"fpu_checked\":"); sb_put_i64(&result, fpu_checked);
    sb_put(&result, ",\"fpu_callback_checked\":"); sb_put_i64(&result, fpu_callback_checked);
    sb_put(&result, ",\"objc_probe_slices\":"); sb_put_i64(&result, probe_slices);
    sb_put(&result, ",\"objc_shapes_checked\":"); sb_put_i64(&result, shapes_checked);
    sb_put(&result, ",\"fixtures\":"); sb_put_i64(&result, fixtures);
    if (problems.len) { sb_put(&result, ",\"detail\":"); sb_put_json(&result, problems.buf); }
    host_check_line("apple_build", result.buf);
    return problems.len ? 1 : 0;
}

// Host check `build_inputs` (task 3-21, the 3-02 friction entry): which generated shader headers
// each binary takes as inputs (binary_inputs). Only the runtime exe and the test runner include
// the GPU backends, so only they may list them: a shader change must not rebuild the debug game
// DLL (game.so) or a tool. Every header is written first, so each one is listed if it is an input.
static i32 host_check_build_inputs(const toolchain* tc) {
    if (generate_shaders_web(tc) != 0 || linux_shaders(tc, 1) != 0) {
        host_check_line("build_inputs", "\"ok\":0,\"detail\":\"shaders_web.h or the Vulkan shader headers could not be written\"");
        return 1;
    }
    apple_shaders(tc);
    static const char* const headers[6] = { "\\out\\gen\\shaders_d3d11.h", "\\out\\gen\\test_shaders_d3d11.h", "\\out\\gen\\shaders_web.h",
                                            "\\out\\gen\\shaders_vulkan.h", "\\out\\gen\\test_shaders_vulkan.h",
                                            "\\out\\gen\\shaders_metal.h" };   // the Apple runtimes' Metal header (task 3-43)
    char* hello = cat2(tc->root, "\\games\\hello");
    char* gen = cat2(tc->root, "\\out\\gen\\build_inputs");
    struct { const char* name; binary_kind kind; b32 release; binary_target target; u32 expected; } cases[] = {   // expected: bit i = headers[i]
        { "win64 debug exe",    BIN_RUNTIME_EXE, 0, TARGET_WIN64,   1u },
        { "win64 release exe",  BIN_RUNTIME_EXE, 1, TARGET_WIN64,   1u },
        { "win64 game.dll",     BIN_GAME_DLL,    0, TARGET_WIN64,   0u },
        { "test runner",        BIN_TESTS,       0, TARGET_WIN64,   0x1Bu },
        { "bake.exe",           BIN_TOOL_BAKE,   0, TARGET_WIN64,   0u },
        { "serve.exe",          BIN_TOOL_SERVE,  0, TARGET_WIN64,   0u },
        { "shader.exe",         BIN_TOOL_SHADER, 0, TARGET_WIN64,   0u },
        { "wasm module",        BIN_RUNTIME_EXE, 1, TARGET_WASM,    4u },
        { "linux64 debug exe",  BIN_RUNTIME_EXE, 0, TARGET_LINUX64, 8u },   // shaders_vulkan.h (task 3-27)
        { "linux64 game.so",    BIN_GAME_DLL,    0, TARGET_LINUX64, 0u },
        { "linux64 test runner", BIN_TESTS,      0, TARGET_LINUX64, 0x18u },
        { "linux-arm64 release exe", BIN_RUNTIME_EXE, 1, TARGET_LINUX_ARM64, 8u },   // task 3-36
        { "linux-arm64 game.so", BIN_GAME_DLL,   0, TARGET_LINUX_ARM64, 0u },
        { "android runner",     BIN_RUNTIME_EXE, 0, TARGET_ANDROID_ARM64, 8u },        // shaders_vulkan.h (task 3-31)
        { "android libbmf.so",  BIN_ANDROID_ACTIVITY, 1, TARGET_ANDROID_ARM64, 8u },
        { "android test runner", BIN_TESTS,      0, TARGET_ANDROID_ARM64, 0x18u },   // task 3-32: shaders_vulkan.h, test_shaders_vulkan.h
        { "macos arm64 exe",    BIN_RUNTIME_EXE, 1, TARGET_MACOS_ARM64, 0x20u },     // task 3-43: shaders_metal.h
        { "macos x86_64 exe",   BIN_RUNTIME_EXE, 0, TARGET_MACOS_X64, 0x20u },
        { "ios arm64 exe",      BIN_RUNTIME_EXE, 1, TARGET_IOS_ARM64, 0x20u },
    };
    i32 case_count = (i32)(sizeof cases / sizeof cases[0]);
    sbuf problems = sb_make(4096);
    for (i32 c = 0; c < case_count; c++) {
        b32 game = cases[c].kind == BIN_RUNTIME_EXE || cases[c].kind == BIN_GAME_DLL || cases[c].kind == BIN_ANDROID_ACTIVITY;
        binary_desc d = { cases[c].kind, "check", cases[c].release, game ? hello : 0, gen, cat2(gen, "\\check"), 0, cases[c].target };
        char* items[8192];
        path_list inputs = { items, 0, 8192 };
        binary_inputs(tc, &d, &inputs);
        u32 found = 0;
        for (i32 h = 0; h < 6; h++) {
            char* header = cat2(tc->root, headers[h]);
            for (i32 i = 0; i < inputs.count; i++) if (cstr_eq(inputs.items[i], header)) found |= 1u << h;
        }
        // A header that does not exist (shaders_d3d11.h before the first win64 build) cannot be listed.
        u32 expected = cases[c].expected;
        for (i32 h = 0; h < 6; h++) if (!file_exists(cat2(tc->root, headers[h]))) expected &= ~(1u << h);
        if (found == expected) continue;
        sb_put(&problems, cases[c].name); sb_put(&problems, " lists");
        for (i32 h = 0; h < 6; h++) if (found & (1u << h)) { sb_put(&problems, " "); sb_put(&problems, path_name(headers[h])); }
        sb_put(&problems, " (expected");
        for (i32 h = 0; h < 6; h++) if (expected & (1u << h)) { sb_put(&problems, " "); sb_put(&problems, path_name(headers[h])); }
        sb_put(&problems, "); ");
    }
    sbuf result = sb_make(problems.len + 256);
    sb_put(&result, problems.len ? "\"ok\":0" : "\"ok\":1");
    sb_put(&result, ",\"binaries\":"); sb_put_i64(&result, case_count);
    if (problems.len) { sb_put(&result, ",\"detail\":"); sb_put_json(&result, problems.buf); }
    host_check_line("build_inputs", result.buf);
    return problems.len ? 1 : 0;
}

// Host check `build_stale` (task 3-91): build.exe's own staleness rule (build_exe_newer_input). The
// dependency-file parser on a fixture (drive colon, continuations, escaped blanks, "$$"); then
// files in out/test/build_stale/ with set write times: inputs older than the fake build.exe are
// fresh, one newer input (a name with a blank, listed after a continuation) is named, a listed
// file that is gone is named, and without a dependency file build.c alone decides. Last, the real
// build.d (written by bootstrap.bat) lists build.c and the files it includes.
static i32 host_check_build_stale(const toolchain* tc) {
    sbuf problems = sb_make(8192);
    const char* fixture = "C:\\x\\build.exe: C:\\x\\build.c C:\\x\\src/bmf.h \\\r\n  C:\\x\\a\\ b$$.h \\\n  rel/c\\#.h\n";
    static const char* const expected_names[4] = { "C:\\x\\build.c", "C:\\x\\src/bmf.h", "C:\\x\\a b$.h", "rel/c#.h" };
    char* names[8];
    i32 name_count = depfile_inputs(fixture, names, 8);
    b32 parsed = name_count == 4;
    for (i32 i = 0; i < name_count && parsed; i++) parsed = cstr_eq(names[i], expected_names[i]);
    if (!parsed) sb_put(&problems, "the dependency-file fixture does not parse into its 4 names; ");

    char* dir = cat2(tc->root, "\\out\\test\\build_stale");
    delete_tree(dir);
    make_dirs(dir);
    char* exe = cat2(dir, "\\build.exe");
    char* source = cat2(dir, "\\build.c");
    char* header = cat2(dir, "\\dep one.h");
    char* depfile = cat2(dir, "\\build.d");
    sbuf deps = sb_make(4096);
    sb_put(&deps, exe); sb_put(&deps, ": "); sb_put(&deps, source); sb_put(&deps, " \\\r\n  ");
    for (const char* p = header; *p; p++) { if (*p == ' ') sb_put_char(&deps, '\\'); sb_put_char(&deps, *p); }
    sb_put(&deps, "\r\n");
    const u64 base_time = 133800000000000000ull;   // 2025-01: fixed, so the clock does not matter
    struct { const char* path; const char* text; } files[4] = { { exe, "exe" }, { source, "c" }, { header, "h" }, { depfile, deps.buf } };
    for (i32 i = 0; i < 4; i++) write_file(files[i].path, files[i].text, cstr_len(files[i].text));
    // Write times: build.exe at base_time, every other file 10 s before it unless set otherwise.
    u64 times[3] = { base_time, base_time - 100000000ull, base_time - 100000000ull };   // exe, build.c, dep one.h
    struct { const char* name; i64 header_offset; i64 source_offset; b32 drop_depfile; b32 drop_header; const char* expected; } cases[] = {
        { "all inputs older",            0,           0,          0, 0, 0 },
        { "the header 20 s newer",       200000000,   0,          0, 0, header },
        { "build.c newer, header newest", 300000000,  200000000,  0, 0, header },
        { "the header gone",             0,           0,          0, 1, header },
        { "no build.d, build.c older",   200000000,   0,          1, 0, 0 },
        { "no build.d, build.c newer",   0,           200000000,  1, 0, source },
    };
    i32 case_count = (i32)(sizeof cases / sizeof cases[0]);
    for (i32 c = 0; c < case_count; c++) {
        write_file(depfile, deps.buf, deps.len);
        write_file(header, "h", 1);
        u64 set[3] = { times[0], times[1] + (u64)cases[c].source_offset, times[2] + (u64)cases[c].header_offset };
        const char* paths[3] = { exe, source, header };
        for (i32 f = 0; f < 3; f++) {
            HANDLE h = CreateFileW(wide(paths[f]), (u32)WIN32_GENERIC_WRITE, WIN32_FILE_SHARE_READ, 0, WIN32_OPEN_EXISTING, 0, 0);
            FILETIME t = { (u32)set[f], (u32)(set[f] >> 32) };
            if (h == WIN32_INVALID_HANDLE_VALUE || !SetFileTime(h, 0, 0, &t)) { sb_put(&problems, "cannot set a write time; "); }
            if (h != WIN32_INVALID_HANDLE_VALUE) CloseHandle(h);
        }
        if (cases[c].drop_depfile) DeleteFileW(wide(depfile));
        if (cases[c].drop_header) DeleteFileW(wide(header));
        const char* got = build_exe_newer_input(dir, exe, depfile);
        if (got == cases[c].expected || (got && cases[c].expected && cstr_eq(got, cases[c].expected))) continue;
        sb_put(&problems, cases[c].name); sb_put(&problems, ": got "); sb_put(&problems, got ? slashes_forward(got) : "(fresh)");
        sb_put(&problems, ", expected "); sb_put(&problems, cases[c].expected ? slashes_forward(cases[c].expected) : "(fresh)"); sb_put(&problems, "; ");
    }

    // The real dependency file: bootstrap.bat writes it next to build.exe.
    i64 real_len = 0;
    char* real = (char*)read_file(cat2(tc->root, "\\build.d"), &real_len);
    char* real_names[256];
    i32 real_count = real ? depfile_inputs(real, real_names, 256) : 0;
    b32 lists_source = 0, lists_header = 0;
    for (i32 i = 0; i < real_count; i++) {
        char* name = slashes_forward(real_names[i]);
        lists_source |= cstr_ends_with(name, "/build.c");
        lists_header |= cstr_ends_with(name, "/src/bmf.h");
    }
    if (!real) sb_put(&problems, "no build.d next to build.exe: run bootstrap.bat (it writes build.d with clang -MMD); ");
    else if (!lists_source || !lists_header) sb_put(&problems, "build.d does not list build.c and src/bmf.h; ");
    sbuf result = sb_make(problems.len + 256);
    sb_put(&result, problems.len ? "\"ok\":0" : "\"ok\":1");
    sb_put(&result, ",\"cases\":"); sb_put_i64(&result, case_count);
    sb_put(&result, ",\"build_d_inputs\":"); sb_put_i64(&result, real_count);
    if (problems.len) { sb_put(&result, ",\"detail\":"); sb_put_json(&result, problems.buf); }
    host_check_line("build_stale", result.buf);
    return problems.len ? 1 : 0;
}

// build serve <game_dir> [serve flags]: builds the game for wasm (debug: the control protocol is
// there), builds serve.exe, then runs `serve out/<game>/wasm-debug <serve flags>` with this
// process's stdin, stdout and stderr; the exit code is serve's (the game's with --control).
static i32 command_serve(const toolchain* tc, const char* game_arg, char** flags, i32 flag_count) {
    if (command_wasm(tc, "debug", game_arg, 0) != 0) return 1;
    const char* exe = serve_tool(tc);
    if (!exe) {
        out_line("{\"build\":\"fail\",\"target\":\"serve\",\"error\":\"serve_tool_compile_failed\",\"detail\":\"tools/serve does not compile (see above)\"}");
        return 1;
    }
    char* game_dir = full_path(game_arg);
    const char* args[64];
    i32 count = 0;
    args[count++] = exe;
    args[count++] = cat3(tc->root, "\\out\\", cat2(path_name(game_dir), "\\wasm-debug"));
    for (i32 i = 0; i < flag_count && count < 64; i++) args[count++] = flags[i];
    i32 code = run_process(args, count, 0, 0);
    return code < 0 ? 1 : code;
}

// ================================================================ android-control (task 3-35)
// `build android-control <game_dir> [--runner | --wsl] [--agent] [--serial S] [-- <game flags>]`:
// the device control bridge. It builds the game, starts it on the device and connects this
// process's stdin and stdout to the run's control protocol, so an agent drives a phone (or the
// emulator) exactly like `game.exe --headless --control`: one request per line in, the run's
// stdout lines out (the start line, one response per request, events, the quit line), in order.
//   APK (default): `build android debug` (release --agent with --agent), `adb install -r`, `adb
//     shell am start -S -W -n org.bmf.<g>/android.app.NativeActivity --es bmf_args '--control
//     socket <flags>'` (android_main.c reads the extra as the run's arguments), `adb forward
//     tcp:0 localabstract:bmf.<g>` (the socket of `--control socket`: linux_control.c; <g> is the
//     game folder's name, which must equal bmf_game_desc.name, as in every game here), then a TCP
//     connection to that port (retried until the app listens, at most 30 s). stderr lines of the
//     run go to logcat (`adb logcat -s bmf`), not here.
//   --runner: the headless runner `game` pushed to /data/local/tmp/bmf/<g>/ (with game.pak) and
//     run by `adb shell -T` with `--headless --control <flags>`: its stdin and stdout directly
//     (stderr too); the exit code is the runner's.
//   --wsl: the test transport (host check linux_control_socket): the linux64 debug build in WSL
//     with `--control socket`, reached by the Linux test runner's `--control-client bmf.<g>`.
// `shot PATH [W H]` lines are rewritten to `shot bmf_shot_<n>.png [W H]` (a file in the run's
// folder: internalDataPath for the APK, A-20); when the response comes, the bridge copies the file
// to PATH (relative to this process's working folder, as a native run writes it), deletes it on
// the device and puts PATH back into the response, so the line reads as a native run's. A pull
// that fails becomes the run's own error response for a file it cannot write. Other file paths in
// requests (record, replay, audio export) are the device's, relative to the run's folder.
// The end of stdin ends the run (as for a native run); a `quit` ends it too, and with it the APK
// (the activity finishes when its run ends). Exit code: the runner's (--runner, --wsl: the
// client's), else 0 when the run's quit line came and 1 when the connection ended without it
// (then the last logcat lines of tag bmf follow on stderr). The bridge's own lines go to stderr:
// {"bridge":"connected",...} and {"bridge":"error","error":CODE,"detail":...} (exit 3); the
// build's lines go to stderr too, so stdout carries only the run's lines.
// adb: BMF_ADB, else platform-tools\adb.exe under ANDROID_HOME, ANDROID_SDK_ROOT,
// %LOCALAPPDATA%\Android\Sdk and %ProgramFiles(x86)%\Android\android-sdk, else adb.exe on PATH.
// --serial S (or adb's own ANDROID_SERIAL) picks the device when several are attached.
// Winsock (ws2_32.dll, D-02's dev-server DLL) is loaded at run time: build.exe links kernel32 only.

WIN32_IMPORT i32 SetStdHandle(u32 std_handle, HANDLE handle);   // SetStdHandle (kernel32)

typedef struct bridge_sockaddr_in { i16 family; u16 port; u32 address; char zero[8]; } bridge_sockaddr_in;   // sockaddr_in
BMF_STATIC_ASSERT(sizeof(bridge_sockaddr_in) == 16, "sockaddr_in layout");

enum {
    BRIDGE_SHOTS = 256,             // shot requests in flight (a ring by number)
    BRIDGE_PATH_MAX = 1024,
    BRIDGE_LINE_MAX = 1 << 20,      // longer lines pass through in pieces (never a shot line)
    BRIDGE_CONNECT_MS = 30000,
};

typedef enum bridge_mode { BRIDGE_APK = 0, BRIDGE_RUNNER = 1, BRIDGE_WSL = 2 } bridge_mode;

static struct {
    bridge_mode mode;
    const char* adb;
    const char* serial;            // 0: adb's default
    const char* package;           // org.bmf.<g> (APK)
    const char* device_dir;        // the runner's folder on the device (--runner), the WSL folder (--wsl)
    const char* wsl_dir;           // --wsl: that folder as a Windows path (the pull scripts)
    i32 chunk;                     // bytes per read (BMF_BRIDGE_CHUNK, a test knob)
    // transport: a TCP socket (APK) or a child's pipes (--runner, --wsl)
    u64 socket;
    HANDLE child_in, child_out, process;
    // shots: written by the stdin thread before it sends the request, read by the output side
    i32 shot_count;
    char shot_local[BRIDGE_SHOTS][BRIDGE_PATH_MAX];
    // Winsock, loaded at run time
    i32 (*wsa_startup)(u16 version, void* data);
    u64 (*ws_socket)(i32 family, i32 type, i32 protocol);
    i32 (*ws_connect)(u64 s, const bridge_sockaddr_in* address, i32 length);
    i32 (*ws_send)(u64 s, const char* data, i32 length, i32 flags);
    i32 (*ws_recv)(u64 s, char* data, i32 length, i32 flags);
    i32 (*ws_shutdown)(u64 s, i32 how);
    i32 (*ws_closesocket)(u64 s);
    i32 (*ws_setsockopt)(u64 s, i32 level, i32 name, const char* value, i32 length);
} bridge;

// Writes `prefix`, the decimal `value` (>= 0) and `suffix` into out (room for them assumed); returns
// the length (no terminator counted; one is written). No arena: the request thread uses it.
static i32 bridge_put_number(char* out, const char* prefix, i64 value, const char* suffix) {
    i32 n = 0;
    for (const char* p = prefix; *p; p++) out[n++] = *p;
    char digits[24];
    i32 count = 0;
    do { digits[count++] = (char)('0' + value % 10); value /= 10; } while (value > 0);
    while (count > 0) out[n++] = digits[--count];
    for (const char* s = suffix; *s; s++) out[n++] = *s;
    out[n] = 0;
    return n;
}

// 1 when line[0..length) starts with `prefix`.
static b32 bridge_starts(const char* line, i32 length, const char* prefix) {
    i32 n = cstr_len(prefix);
    if (length < n) return 0;
    for (i32 i = 0; i < n; i++) if (line[i] != prefix[i]) return 0;
    return 1;
}

static void bridge_stderr_line(const char* s) { write_handle(WIN32_STD_ERROR_HANDLE, s); write_handle(WIN32_STD_ERROR_HANDLE, "\n"); }

static __attribute__((noreturn)) void bridge_fail(const char* error, const char* detail) {
    sbuf b = sb_make(cstr_len(detail) + 256);
    sb_put(&b, "{\"bridge\":\"error\",\"error\":"); sb_put_json(&b, error); sb_put(&b, ",\"detail\":"); sb_put_json(&b, detail); sb_put(&b, "}");
    bridge_stderr_line(b.buf);
    ExitProcess(3);
}

static HANDLE bridge_null_handle(void) {
    SECURITY_ATTRIBUTES sa = { sizeof(SECURITY_ATTRIBUTES), 0, 1 };
    return CreateFileW(wide("NUL"), (u32)(WIN32_GENERIC_READ | WIN32_GENERIC_WRITE), WIN32_FILE_SHARE_READ | WIN32_FILE_SHARE_WRITE, &sa, WIN32_OPEN_EXISTING, 0, 0);
}

// Runs args[0..count) with stdin from NUL (a helper must never take the agent's request bytes) and
// waits. stdout goes to `out` when given (stderr to NUL), else stdout and stderr into capture
// (NUL-terminated). Returns the exit code, -1 when it did not start.
static i32 bridge_exec(const char* const* args, i32 count, HANDLE out, char* capture, i32 capture_cap) {
    sbuf cmd = sb_make(16 * 1024);
    for (i32 i = 0; i < count; i++) sb_put_arg(&cmd, args[i]);
    HANDLE null_handle = bridge_null_handle();
    STARTUPINFOW si;
    bmf_memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = WIN32_STARTF_USESTDHANDLES;
    si.hStdInput = null_handle;
    si.hStdOutput = out ? out : null_handle;
    si.hStdError = null_handle;
    HANDLE pipe_read = 0, pipe_write = 0;
    if (capture) {
        SECURITY_ATTRIBUTES sa = { sizeof(SECURITY_ATTRIBUTES), 0, 1 };
        if (!CreatePipe(&pipe_read, &pipe_write, &sa, 0)) { CloseHandle(null_handle); return -1; }
        SetHandleInformation(pipe_read, WIN32_HANDLE_FLAG_INHERIT, 0);
        si.hStdOutput = pipe_write;
        si.hStdError = pipe_write;
    }
    PROCESS_INFORMATION pi;
    bmf_memset(&pi, 0, sizeof pi);
    b32 started = CreateProcessW(wide(args[0]), wide(cmd.buf), 0, 0, 1, 0, 0, 0, &si, &pi) != 0;
    if (capture) CloseHandle(pipe_write);
    CloseHandle(null_handle);
    if (!started) { if (capture) CloseHandle(pipe_read); return -1; }
    if (capture) {
        i32 len = 0;
        for (;;) {
            u32 got = 0;
            if (len >= capture_cap - 1) break;
            if (!ReadFile(pipe_read, capture + len, (u32)(capture_cap - 1 - len), &got, 0) || got == 0) break;
            len += (i32)got;
        }
        capture[len] = 0;
        CloseHandle(pipe_read);
    }
    WaitForSingleObject(pi.hProcess, (u32)WIN32_INFINITE);
    u32 code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (i32)code;
}

// adb with the device selection, then the given arguments; output captured. Returns adb's code.
static i32 bridge_adb(const char* const* args, i32 count, char* capture, i32 capture_cap) {
    const char* full[32];
    i32 n = 0;
    full[n++] = bridge.adb;
    if (bridge.serial) { full[n++] = "-s"; full[n++] = bridge.serial; }
    for (i32 i = 0; i < count && n < 32; i++) full[n++] = args[i];
    return bridge_exec(full, n, 0, capture, capture_cap);
}

static const char* bridge_find_adb(void) {
    char* env = env_var("BMF_ADB");
    if (env && env[0]) return file_exists(env) ? env : 0;
    const char* roots[4] = { env_var("ANDROID_HOME"), env_var("ANDROID_SDK_ROOT"), 0, 0 };
    char* local = env_var("LOCALAPPDATA");
    char* program_files = env_var("ProgramFiles(x86)");
    if (local) roots[2] = cat2(local, "\\Android\\Sdk");
    if (program_files) roots[3] = cat2(program_files, "\\Android\\android-sdk");
    for (i32 i = 0; i < 4; i++) {
        if (!roots[i] || !roots[i][0]) continue;
        char* candidate = cat2(roots[i], "\\platform-tools\\adb.exe");
        if (file_exists(candidate)) return candidate;
    }
    WCHAR found[2048];
    if (SearchPathW(0, wide("adb.exe"), 0, 2048, found, 0) > 0) return narrow(found);
    return 0;
}

// The single-quoted form of `s` for the device's shell ('\'' for a quote).
static void bridge_sh_quote(sbuf* b, const char* s) {
    sb_put_char(b, '\'');
    for (; *s; s++) { if (*s == '\'') sb_put(b, "'\\''"); else sb_put_char(b, *s); }
    sb_put_char(b, '\'');
}

// The shell command line (device or WSL) that writes the run's file `name` to stdout and deletes it.
static char* bridge_pull_command(const char* name) {
    sbuf b = sb_make(1024);
    if (bridge.mode == BRIDGE_APK) {   // run-as starts in the app's data folder; internalDataPath is files/
        sb_put(&b, "run-as "); sb_put(&b, bridge.package); sb_put(&b, " sh -c 'cat files/"); sb_put(&b, name); sb_put(&b, " && rm -f files/"); sb_put(&b, name); sb_put(&b, "'");
    } else {
        sb_put(&b, "cd "); bridge_sh_quote(&b, bridge.device_dir); sb_put(&b, " && cat "); sb_put(&b, name); sb_put(&b, " && rm -f "); sb_put(&b, name);
    }
    return b.buf;
}

// Copies the run's file `name` to `local`. Returns 0 on success, else writes why into `why`.
static b32 bridge_pull(const char* name, const char* local, sbuf* why) {
    SECURITY_ATTRIBUTES sa = { sizeof(SECURITY_ATTRIBUTES), 0, 1 };
    HANDLE file = CreateFileW(wide(local), (u32)WIN32_GENERIC_WRITE, 0, &sa, WIN32_CREATE_ALWAYS, 0, 0);
    b32 writable = file != WIN32_INVALID_HANDLE_VALUE;
    if (!writable) file = 0;   // the run's file is still deleted (its bytes go to NUL)
    char* command = bridge_pull_command(name);
    i32 code = -1;
    if (bridge.mode == BRIDGE_WSL) {   // through a script file: wsl.exe joins its arguments into one command line again
        char* script_path = cat3(bridge.wsl_dir, "\\pull_", cat2(name, ".sh"));
        char* script = cat2(command, "\n");
        if (write_file(script_path, script, cstr_len(script))) {
            char* system_root = env_var("SystemRoot");
            const char* args[6] = { cat2(system_root ? system_root : "C:\\Windows", "\\System32\\wsl.exe"), "-d", wsl_distro(), "--", "/bin/sh", wsl_path(script_path) };
            code = bridge_exec(args, 6, file, 0, 0);
            DeleteFileW(wide(script_path));
        }
    } else {
        const char* full[6];
        i32 n = 0;
        full[n++] = bridge.adb;
        if (bridge.serial) { full[n++] = "-s"; full[n++] = bridge.serial; }
        full[n++] = "exec-out";
        full[n++] = command;
        code = bridge_exec(full, n, file, 0, 0);
    }
    if (!writable) {   // the native run's text for a file it cannot write (shot.c)
        sb_put(why, "cannot write '"); sb_put(why, local); sb_put(why, "' (folder missing, or the file is locked)");
        return 0;
    }
    CloseHandle(file);
    if (code != 0) {
        DeleteFileW(wide(local));
        sb_put(why, "bridge: copying the run's "); sb_put(why, name); sb_put(why, " to '"); sb_put(why, local); sb_put(why, "' failed (exit ");
        sb_put_i64(why, code); sb_put(why, ")");
        return 0;
    }
    return 1;
}

// ---------------------------------------------------------------- the transport
static b32 bridge_send_bytes(const char* data, i32 length) {
    while (length > 0) {
        i32 sent = 0;
        if (bridge.mode == BRIDGE_APK) {
            sent = bridge.ws_send(bridge.socket, data, length, 0);
            if (sent <= 0) return 0;
        } else {
            u32 written = 0;
            if (!WriteFile(bridge.child_in, data, (u32)length, &written, 0) || written == 0) return 0;
            sent = (i32)written;
        }
        data += sent;
        length -= sent;
    }
    return 1;
}

static i32 bridge_receive(char* data, i32 capacity) {
    if (bridge.mode == BRIDGE_APK) return bridge.ws_recv(bridge.socket, data, capacity, 0);
    u32 got = 0;
    if (!ReadFile(bridge.child_out, data, (u32)capacity, &got, 0)) return 0;
    return (i32)got;
}

// The request side (its own thread): stdin lines to the run, `shot` paths rewritten. Uses only
// static buffers (the arena belongs to the output side).
static char bridge_in_line[BRIDGE_LINE_MAX + 64];
static char bridge_in_chunk[64 * 1024];
static char bridge_in_rewrite[BRIDGE_PATH_MAX + 4096];

// Sends one request line (without its newline). A `shot PATH [W H]` line goes out as
// `shot bmf_shot_<n>.png [W H]` and PATH is kept for the response.
static b32 bridge_send_line(const char* line, i32 length) {
    i32 at = 0;
    if (length >= 3 && (u8)line[0] == 0xEF && (u8)line[1] == 0xBB && (u8)line[2] == 0xBF) at = 3;   // a UTF-8 byte order mark (the protocol skips it too)
    while (at < length && (line[at] == ' ' || line[at] == '\t')) at++;
    b32 shot =length - at > 5 && line[at] == 's' && line[at + 1] == 'h' && line[at + 2] == 'o' && line[at + 3] == 't' && (line[at + 4] == ' ' || line[at + 4] == '\t');
    if (shot) {
        i32 path_start = at + 4;
        while (path_start < length && (line[path_start] == ' ' || line[path_start] == '\t')) path_start++;
        i32 path_end = path_start;
        while (path_end < length && line[path_end] != ' ' && line[path_end] != '\t' && line[path_end] != '\r') path_end++;
        i32 path_length = path_end - path_start;
        if (path_length > 0 && path_length < BRIDGE_PATH_MAX && length - path_end < 2048) {
            i32 number = ++bridge.shot_count;
            char* local = bridge.shot_local[number % BRIDGE_SHOTS];
            bmf_memcpy(local, line + path_start, path_length);
            local[path_length] = 0;
            __atomic_thread_fence(__ATOMIC_SEQ_CST);   // the output side reads it after the response
            i32 n = bridge_put_number(bridge_in_rewrite, "shot bmf_shot_", number, ".png");
            bmf_memcpy(bridge_in_rewrite + n, line + path_end, length - path_end);
            n += length - path_end;
            bridge_in_rewrite[n++] = '\n';
            return bridge_send_bytes(bridge_in_rewrite, n);
        }
    }
    return bridge_send_bytes(line, length) && bridge_send_bytes("\n", 1);
}

static u32 bridge_request_thread(void* parameter) {
    (void)parameter;
    HANDLE input = GetStdHandle((u32)WIN32_STD_INPUT_HANDLE);
    i32 line_length = 0;
    b32 open = 1;
    for (;;) {
        u32 got = 0;
        if (!ReadFile(input, bridge_in_chunk, (u32)bridge.chunk, &got, 0) || got == 0) break;
        for (u32 i = 0; i < got && open; i++) {
            char c = bridge_in_chunk[i];
            if (c == '\n') { open = bridge_send_line(bridge_in_line, line_length); line_length = 0; continue; }
            if (line_length == BRIDGE_LINE_MAX) { open = bridge_send_bytes(bridge_in_line, line_length); line_length = 0; }   // too long for a request: through unchanged
            bridge_in_line[line_length++] = c;
        }
        if (!open) break;
    }
    if (open && line_length > 0) bridge_send_line(bridge_in_line, line_length);   // a last line without a newline
    // The end of input ends the run, as the end of stdin does natively. A socket run (the APK,
    // --wsl) gets an EOT byte: adb forward drops the whole connection at a half-close, losing the
    // run's last lines. The runner's stdin is the protocol itself: it gets the pipe's end.
    if (open && bridge.mode != BRIDGE_RUNNER) bridge_send_bytes("\x04", 1);
    if (bridge.mode != BRIDGE_APK) CloseHandle(bridge.child_in);
    return 0;
}

// The output side: one complete line from the run (without its newline) to stdout; a shot
// response gets its file copied and its path put back.
static b32 bridge_saw_quit;
static void bridge_output_line(const char* line, i32 length) {
    static const char shot_prefix[] = "{\"ok\":1,\"path\":\"bmf_shot_";
    i32 prefix_length = (i32)sizeof shot_prefix - 1;
    HANDLE out = GetStdHandle((u32)WIN32_STD_OUTPUT_HANDLE);
    u32 written = 0;
    if (bridge.mode == BRIDGE_WSL && bridge_starts(line, length, "wsl: ")) return;   // wsl.exe's own notices (a drive it cannot mount)
    if (bridge_starts(line, length, "{\"event\":\"quit\",")) bridge_saw_quit = 1;
    if (length > prefix_length && bridge_starts(line, length, shot_prefix)) {
        i32 number = 0, at = prefix_length;
        while (at < length && line[at] >= '0' && line[at] <= '9') number = number * 10 + (line[at++] - '0');
        static const char suffix[] = ".png\"";
        if (number >= 1 && number <= bridge.shot_count && bridge_starts(line + at, length - at, suffix)) {
            __atomic_thread_fence(__ATOMIC_SEQ_CST);
            const char* local = bridge.shot_local[number % BRIDGE_SHOTS];
            char name[64];
            bridge_put_number(name, "bmf_shot_", number, ".png");
            sbuf why = sb_make(2048);
            sbuf rewritten = sb_make(length + BRIDGE_PATH_MAX + 2048);
            if (bridge_pull(name, local, &why)) {
                sb_put(&rewritten, "{\"ok\":1,\"path\":"); sb_put_json(&rewritten, local);
                sb_put_n(&rewritten, line + at + 5, length - at - 5);
            } else {
                sb_put(&rewritten, "{\"ok\":0,\"error\":\"io_failed\",\"detail\":"); sb_put_json(&rewritten, why.buf); sb_put(&rewritten, "}");
            }
            sb_put_char(&rewritten, '\n');
            WriteFile(out, rewritten.buf, (u32)rewritten.len, &written, 0);
            return;
        }
    }
    WriteFile(out, line, (u32)length, &written, 0);
    WriteFile(out, "\n", 1, &written, 0);
}

// Relays until the run's output ends; `first` holds bytes already received (the APK's probe).
static void bridge_relay(const char* first, i32 first_length) {
    HANDLE thread = CreateThread(0, 0, bridge_request_thread, 0, 0, 0);
    if (!thread) bridge_fail("thread_failed", "CreateThread for the request side failed");
    char* line = (char*)push(BRIDGE_LINE_MAX + 64);
    i32 line_length = 0;
    static char chunk[64 * 1024];
    i32 got = first_length;
    if (got > 0) bmf_memcpy(chunk, first, got);
    for (;;) {
        if (got <= 0) got = bridge_receive(chunk, bridge.chunk);
        if (got <= 0) break;
        for (i32 i = 0; i < got; i++) {
            char c = chunk[i];
            if (c == '\n') { bridge_output_line(line, line_length); line_length = 0; continue; }
            if (line_length == BRIDGE_LINE_MAX) { u32 w = 0; WriteFile(GetStdHandle((u32)WIN32_STD_OUTPUT_HANDLE), line, (u32)line_length, &w, 0); line_length = 0; }
            line[line_length++] = c;
        }
        got = 0;
    }
    if (line_length > 0) { u32 w = 0; WriteFile(GetStdHandle((u32)WIN32_STD_OUTPUT_HANDLE), line, (u32)line_length, &w, 0); }
}

// Starts args[0..count) with its stdin and stdout on pipes (bridge.child_in, bridge.child_out) and
// its stderr on this process's.
static void bridge_spawn(const char* const* args, i32 count) {
    sbuf cmd = sb_make(16 * 1024);
    for (i32 i = 0; i < count; i++) sb_put_arg(&cmd, args[i]);
    SECURITY_ATTRIBUTES sa = { sizeof(SECURITY_ATTRIBUTES), 0, 1 };
    HANDLE in_read = 0, in_write = 0, out_read = 0, out_write = 0;
    if (!CreatePipe(&in_read, &in_write, &sa, 0) || !CreatePipe(&out_read, &out_write, &sa, 0)) bridge_fail("spawn_failed", "CreatePipe failed");
    SetHandleInformation(in_write, WIN32_HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(out_read, WIN32_HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si;
    bmf_memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = WIN32_STARTF_USESTDHANDLES;
    si.hStdInput = in_read;
    si.hStdOutput = out_write;
    si.hStdError = GetStdHandle((u32)WIN32_STD_ERROR_HANDLE);
    PROCESS_INFORMATION pi;
    bmf_memset(&pi, 0, sizeof pi);
    if (!CreateProcessW(wide(args[0]), wide(cmd.buf), 0, 0, 1, 0, 0, 0, &si, &pi)) bridge_fail("spawn_failed", cat2("cannot start ", slashes_forward(args[0])));
    CloseHandle(in_read);
    CloseHandle(out_write);
    CloseHandle(pi.hThread);
    bridge.child_in = in_write;
    bridge.child_out = out_read;
    bridge.process = pi.hProcess;
}

static void bridge_load_winsock(void) {
    HMODULE ws = LoadLibraryExW(wide("ws2_32.dll"), 0, WIN32_LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!ws) bridge_fail("winsock_missing", "LoadLibraryExW(ws2_32.dll) failed");
    bridge.wsa_startup = (i32 (*)(u16, void*))GetProcAddress(ws, "WSAStartup");
    bridge.ws_socket = (u64 (*)(i32, i32, i32))GetProcAddress(ws, "socket");
    bridge.ws_connect = (i32 (*)(u64, const bridge_sockaddr_in*, i32))GetProcAddress(ws, "connect");
    bridge.ws_send = (i32 (*)(u64, const char*, i32, i32))GetProcAddress(ws, "send");
    bridge.ws_recv = (i32 (*)(u64, char*, i32, i32))GetProcAddress(ws, "recv");
    bridge.ws_shutdown = (i32 (*)(u64, i32))GetProcAddress(ws, "shutdown");
    bridge.ws_closesocket = (i32 (*)(u64))GetProcAddress(ws, "closesocket");
    bridge.ws_setsockopt = (i32 (*)(u64, i32, i32, const char*, i32))GetProcAddress(ws, "setsockopt");
    u8 data[512];
    if (!bridge.wsa_startup || !bridge.ws_socket || !bridge.ws_connect || !bridge.ws_send || !bridge.ws_recv || !bridge.ws_shutdown || !bridge.ws_closesocket ||
        !bridge.ws_setsockopt || bridge.wsa_startup(0x0202, data) != 0)
        bridge_fail("winsock_missing", "ws2_32.dll lacks a function, or WSAStartup failed");
}

// The last lines of tag bmf in logcat, on stderr (why an APK run did not connect or ended).
static void bridge_logcat_tail(void) {
    static char log[64 * 1024];
    const char* args[6] = { "logcat", "-d", "-s", "bmf", "-t", "40" };
    if (bridge_adb(args, 6, log, (i32)sizeof log) == 0) { write_handle(WIN32_STD_ERROR_HANDLE, "{\"bridge\":\"logcat\",\"lines\":\"follow\"}\n"); write_handle(WIN32_STD_ERROR_HANDLE, log); }
}

static i32 command_android_control(const toolchain* tc, const char* game_arg, bridge_mode mode, b32 agent, const char* serial, char** flags, i32 flag_count) {
    char* game_dir = full_path(game_arg);
    const char* game = path_name(game_dir);
    bridge.mode = mode;
    // BMF_BRIDGE_CHUNK (1..65536, default 65536): the most bytes one read takes on either side; the
    // host check sets 7, so lines arrive split across reads and the line assembly is exercised.
    bridge.chunk = 64 * 1024;
    char* chunk_env = env_var("BMF_BRIDGE_CHUNK");
    if (chunk_env && chunk_env[0]) {
        i32 value = 0;
        for (const char* c = chunk_env; *c >= '0' && *c <= '9' && value < 1000000; c++) value = value * 10 + (*c - '0');
        if (value >= 1 && value <= 64 * 1024) bridge.chunk = value;
    }
    bridge.serial = serial;
    i64 started = elapsed_ms();
    // The build's lines go to stderr: stdout carries only the run's.
    HANDLE saved_stdout = GetStdHandle((u32)WIN32_STD_OUTPUT_HANDLE);
    SetStdHandle((u32)WIN32_STD_OUTPUT_HANDLE, GetStdHandle((u32)WIN32_STD_ERROR_HANDLE));
    i32 built = 0;
    const char* test_runner = 0;
    if (mode == BRIDGE_WSL) {
        built = command_linux64(tc, "debug", game_dir, 0);
        build_status status = BUILD_FAILED;
        if (built == 0) test_runner = linux_test_runner(tc, &status);
        if (built == 0 && !test_runner) built = 1;
    } else {
        built = command_android(tc, agent ? "release" : "debug", game_dir, agent);
    }
    SetStdHandle((u32)WIN32_STD_OUTPUT_HANDLE, saved_stdout);
    if (built != 0) bridge_fail("build_failed", "the build failed (its lines above, on stderr)");
    char* out_dir = cat3(tc->root, "\\out\\", cat2(game, mode == BRIDGE_WSL ? "\\linux64-debug" : agent ? "\\android-arm64-release-agent" : "\\android-arm64-debug"));
    // The game's own flags after the bridge's.
    sbuf game_flags = sb_make(4096);
    for (i32 i = 0; i < flag_count; i++) {
        const char* f = flags[i];
        b32 spaces = 0;
        for (const char* c = f; *c; c++) spaces |= *c == ' ' || *c == '\t' || *c == '\'' || *c == '"';
        sb_put_char(&game_flags, ' ');
        if (spaces) { sb_put_char(&game_flags, '"'); sb_put(&game_flags, f); sb_put_char(&game_flags, '"'); }   // android_input.c's split keeps it whole
        else sb_put(&game_flags, f);
    }
    char* socket_name = cat2("bmf.", game);
    static char capture[64 * 1024];
    if (mode == BRIDGE_WSL) {
        char* device_dir = cat2(tc->root, "\\out\\test\\control_socket\\device");
        make_dirs(device_dir);
        bridge.wsl_dir = device_dir;
        bridge.device_dir = wsl_path(device_dir);
        // The run in the background (its stdout is the socket's; what it writes before the client
        // connects also goes to its own stdout: /dev/null here), the client in front.
        sbuf script = sb_make(4096);
        sb_put(&script, "#!/bin/sh\n# Generated by build.c (build android-control --wsl, task 3-35).\ncd "); sh_quote(&script, bridge.device_dir); sb_put(&script, " || exit 3\n");
        sh_quote(&script, wsl_path(cat2(out_dir, "\\game"))); sb_put(&script, " --headless --control socket"); sb_put(&script, game_flags.buf); sb_put(&script, " > /dev/null &\n");
        sb_put(&script, "exec "); sh_quote(&script, wsl_path(test_runner)); sb_put(&script, " --control-client "); sh_quote(&script, socket_name); sb_put(&script, "\n");
        char* script_path = cat2(device_dir, "\\bridge.sh");
        if (!write_file(script_path, script.buf, script.len)) bridge_fail("write_failed", slashes_forward(script_path));
        char* system_root = env_var("SystemRoot");
        const char* args[6] = { cat2(system_root ? system_root : "C:\\Windows", "\\System32\\wsl.exe"), "-d", wsl_distro(), "--", "/bin/sh", wsl_path(script_path) };
        SetEnvironmentVariableW(wide("WSL_UTF8"), wide("1"));
        bridge_spawn(args, 6);
        bridge_relay(0, 0);
        WaitForSingleObject(bridge.process, (u32)WIN32_INFINITE);
        u32 code = 1;
        GetExitCodeProcess(bridge.process, &code);
        return (i32)code;
    }
    bridge.adb = bridge_find_adb();
    if (!bridge.adb) bridge_fail("adb_missing", "no adb.exe: install the Android SDK platform tools (docs/setup.md 7a) or set BMF_ADB");
    const char* state_args[1] = { "get-state" };
    if (bridge_adb(state_args, 1, capture, (i32)sizeof capture) != 0 || !starts_with(capture, "device")) bridge_fail("no_device", capture[0] ? capture : "adb get-state failed");
    if (mode == BRIDGE_RUNNER) {
        bridge.device_dir = cat2("/data/local/tmp/bmf/", game);
        const char* mkdir_args[4] = { "shell", "mkdir", "-p", bridge.device_dir };
        bridge_adb(mkdir_args, 4, capture, (i32)sizeof capture);
        const char* push_args[3] = { "push", cat2(out_dir, "\\game"), cat2(bridge.device_dir, "/game") };
        if (bridge_adb(push_args, 3, capture, (i32)sizeof capture) != 0) bridge_fail("push_failed", capture);
        char* pak = cat2(out_dir, "\\game.pak");
        if (file_exists(pak)) {
            const char* pak_args[3] = { "push", pak, cat2(bridge.device_dir, "/game.pak") };
            if (bridge_adb(pak_args, 3, capture, (i32)sizeof capture) != 0) bridge_fail("push_failed", capture);
        }
        sbuf command = sb_make(4096);
        sb_put(&command, "cd "); bridge_sh_quote(&command, bridge.device_dir); sb_put(&command, " && chmod 755 game && exec ./game --headless --control"); sb_put(&command, game_flags.buf);
        const char* args[7];
        i32 n = 0;
        args[n++] = bridge.adb;
        if (bridge.serial) { args[n++] = "-s"; args[n++] = bridge.serial; }
        args[n++] = "shell";
        args[n++] = "-T";
        args[n++] = command.buf;
        sbuf ready = sb_make(512);
        sb_put(&ready, "{\"bridge\":\"connected\",\"mode\":\"runner\",\"dir\":"); sb_put_json(&ready, bridge.device_dir); sb_put(&ready, ",\"ms\":"); sb_put_i64(&ready, elapsed_ms() - started); sb_put(&ready, "}");
        bridge_stderr_line(ready.buf);
        bridge_spawn(args, n);
        bridge_relay(0, 0);
        WaitForSingleObject(bridge.process, (u32)WIN32_INFINITE);
        u32 code = 1;
        GetExitCodeProcess(bridge.process, &code);
        return (i32)code;
    }
    // The APK.
    bridge.package = android_package(game);
    const char* install_args[3] = { "install", "-r", cat2(out_dir, "\\game.apk") };
    if (bridge_adb(install_args, 3, capture, (i32)sizeof capture) != 0 || !contains(capture, "Success")) bridge_fail("install_failed", capture);
    sbuf start = sb_make(4096);
    sb_put(&start, "am start -S -W -n "); sb_put(&start, bridge.package); sb_put(&start, "/android.app.NativeActivity --es bmf_args ");
    bridge_sh_quote(&start, cat2("--control socket", game_flags.buf));
    const char* start_args[2] = { "shell", start.buf };
    if (bridge_adb(start_args, 2, capture, (i32)sizeof capture) != 0 || contains(capture, "Error")) bridge_fail("start_failed", capture);
    const char* forward_args[3] = { "forward", "tcp:0", cat2("localabstract:", socket_name) };
    if (bridge_adb(forward_args, 3, capture, (i32)sizeof capture) != 0) bridge_fail("forward_failed", capture);
    i32 port = 0;
    for (const char* c = capture; *c >= '0' && *c <= '9'; c++) port = port * 10 + (*c - '0');
    if (port <= 0 || port > 65535) bridge_fail("forward_failed", capture);
    char port_text[16];
    bridge_put_number(port_text, "tcp:", port, "");
    bridge_load_winsock();
    // adb accepts the TCP connection at once and closes it when the app does not listen yet: retry
    // until the first bytes (the run's start line) arrive.
    static char first[64 * 1024];
    i32 first_length = 0;
    i64 deadline = elapsed_ms() + BRIDGE_CONNECT_MS;
    for (;;) {
        u64 s = bridge.ws_socket(2, 1, 6);   // AF_INET, SOCK_STREAM, IPPROTO_TCP
        bridge_sockaddr_in address = { 2, (u16)(((u32)port >> 8) | (((u32)port & 0xFF) << 8)), 0x0100007Fu, { 0 } };
        i32 no_delay = 1;
        bridge.ws_setsockopt(s, 6, 1, (const char*)&no_delay, 4);   // IPPROTO_TCP, TCP_NODELAY
        if (bridge.ws_connect(s, &address, (i32)sizeof address) == 0) {
            first_length = bridge.ws_recv(s, first, (i32)sizeof first, 0);
            if (first_length > 0) { bridge.socket = s; break; }
        }
        bridge.ws_closesocket(s);
        if (elapsed_ms() > deadline) {
            const char* remove_args[3] = { "forward", "--remove", port_text };
            bridge_adb(remove_args, 3, capture, (i32)sizeof capture);
            bridge_logcat_tail();
            bridge_fail("connect_timeout", cat3("the APK did not serve @", socket_name, " within 30 s (logcat lines above; is bmf_game_desc.name the folder name?)"));
        }
        Sleep(100);
    }
    sbuf ready = sb_make(512);
    sb_put(&ready, "{\"bridge\":\"connected\",\"mode\":\"apk\",\"package\":"); sb_put_json(&ready, bridge.package); sb_put(&ready, ",\"socket\":"); sb_put_json(&ready, socket_name);
    sb_put(&ready, ",\"port\":"); sb_put_i64(&ready, port); sb_put(&ready, ",\"ms\":"); sb_put_i64(&ready, elapsed_ms() - started); sb_put(&ready, "}");
    bridge_stderr_line(ready.buf);
    bridge_relay(first, first_length);
    bridge.ws_closesocket(bridge.socket);
    const char* remove_args[3] = { "forward", "--remove", port_text };
    bridge_adb(remove_args, 3, capture, (i32)sizeof capture);
    if (!bridge_saw_quit) {
        bridge_logcat_tail();
        bridge_stderr_line("{\"bridge\":\"error\",\"error\":\"connection_lost\",\"detail\":\"the run's output ended without its quit line (logcat lines above)\"}");
        return 1;
    }
    return 0;
}
// Runs args[0..count) with stdin from `stdin_path`, stdout into the file `stdout_path` and stderr
// into the file `stderr_path`, and waits. Returns the exit code, -1 when it did not start.
static i32 run_process_files(const char* const* args, i32 count, const char* stdin_path, const char* stdout_path, const char* stderr_path) {
    sbuf cmd = sb_make(16 * 1024);
    for (i32 i = 0; i < count; i++) sb_put_arg(&cmd, args[i]);
    SECURITY_ATTRIBUTES sa = { sizeof(SECURITY_ATTRIBUTES), 0, 1 };
    HANDLE input = CreateFileW(wide(stdin_path), (u32)WIN32_GENERIC_READ, WIN32_FILE_SHARE_READ, &sa, WIN32_OPEN_EXISTING, 0, 0);
    HANDLE output = CreateFileW(wide(stdout_path), (u32)WIN32_GENERIC_WRITE, WIN32_FILE_SHARE_READ, &sa, WIN32_CREATE_ALWAYS, 0, 0);
    HANDLE errors = CreateFileW(wide(stderr_path), (u32)WIN32_GENERIC_WRITE, WIN32_FILE_SHARE_READ, &sa, WIN32_CREATE_ALWAYS, 0, 0);
    if (input == WIN32_INVALID_HANDLE_VALUE || output == WIN32_INVALID_HANDLE_VALUE || errors == WIN32_INVALID_HANDLE_VALUE) return -1;
    STARTUPINFOW si;
    bmf_memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = WIN32_STARTF_USESTDHANDLES;
    si.hStdInput = input;
    si.hStdOutput = output;
    si.hStdError = errors;
    PROCESS_INFORMATION pi;
    bmf_memset(&pi, 0, sizeof pi);
    b32 started = CreateProcessW(wide(args[0]), wide(cmd.buf), 0, 0, 1, 0, 0, 0, &si, &pi) != 0;
    CloseHandle(input);
    CloseHandle(output);
    CloseHandle(errors);
    if (!started) return -1;
    WaitForSingleObject(pi.hProcess, (u32)WIN32_INFINITE);
    u32 code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (i32)code;
}

// The lines of `text` for the control_socket comparison: wsl.exe's own notices dropped, the quit
// line's frame count masked (it depends on how requests were batched into frames).
static i32 control_socket_lines(char* text, char** lines, i32 cap) {
    i32 n = 0;
    for (char* c = text; *c && n < cap;) {
        char* end = c;
        while (*end && *end != '\n') end++;
        b32 more = *end != 0;
        *end = 0;
        if (end > c && end[-1] == '\r') end[-1] = 0;
        if (!starts_with(c, "wsl: ")) {
            if (starts_with(c, "{\"event\":\"quit\",")) {
                for (char* f = c; *f; f++) if (starts_with(f, "\"frames\":")) { f += 9; while (*f >= '0' && *f <= '9') *f++ = '#'; break; }
            }
            lines[n++] = c;
        }
        c = more ? end + 1 : end;
    }
    return n;
}

// Host check `linux_control_socket` (task 3-35): `--control socket` and the device control bridge,
// in WSL. games/hello's linux64 debug build answers one script twice: on stdin (the reference) and
// through `build android-control games/hello --wsl` (the bridge's request and output sides and its
// shot copy, the run's socket transport (linux_control.c) and the Linux test runner's
// `--control-client` in adbd's place). The stdout lines must be identical (the quit line's frame
// count masked) and the shots byte-identical, with none left in the run's folder. The script: a
// 5000-byte line, a comment and a blank line, an unknown command, watches, a burst of 160 requests
// (more than the protocol's 64-line queue), two shots and one into a missing folder, and no quit
// (the end of input ends the run). Skipped loudly without WSL.
static i32 host_check_linux_control_socket(const toolchain* tc) {
    char* hello = cat2(tc->root, "\\games\\hello");
    build_status status = BUILD_FAILED;
    const char* runner = command_linux64(tc, "debug", hello, 0) == 0 ? linux_test_runner(tc, &status) : 0;
    if (!runner) {
        host_check_line("linux_control_socket", "\"ok\":0,\"detail\":\"games/hello or the Linux test runner does not build for linux64 debug (build lines above)\"");
        return 1;
    }
    char* dir = cat2(tc->root, "\\out\\test\\control_socket");
    char* shots = cat2(dir, "\\shots");
    make_dirs(shots);
    sbuf requests = sb_make(64 * 1024);
    sb_put(&requests, "step 30\nget circle_count\nhash\n# a comment\n\nnonsense 1 2\nwatch tick\nstep 3\nunwatch tick\n");
    for (i32 i = 0; i < 5000; i++) sb_put_char(&requests, 'x');
    sb_put(&requests, "\nshot out/test/control_socket/shots/a.png\npress jump\nstep 20\ndump\n");
    for (i32 i = 0; i < 160; i++) sb_put(&requests, i % 2 ? "get tick\n" : "step 1\n");
    sb_put(&requests, "shot out/test/control_socket/shots/b.png 64 36\nshot out/test/control_socket/missing/c.png\nget tick\nhash\n");
    char* requests_path = cat2(dir, "\\requests.txt");
    if (!write_file(requests_path, requests.buf, requests.len)) fail_json("write_failed", slashes_forward(requests_path));
    // The reference: the same binary on stdin, from the framework root (the shot paths are relative to it).
    char* exe = wsl_path(cat2(tc->root, "\\out\\hello\\linux64-debug\\game"));
    sbuf script = sb_make(4096);
    sb_put(&script, "#!/bin/sh\n# Generated by build.c (host check linux_control_socket, task 3-35).\ncd "); sh_quote(&script, wsl_path(tc->root));
    sb_put(&script, " || exit 3\nrm -f out/test/control_socket/shots/*.png\n"); sh_quote(&script, exe);
    sb_put(&script, " --headless --control --seed 3 < "); sh_quote(&script, wsl_path(requests_path)); sb_put(&script, " 2>/dev/null\nrc=$?\n");
    sb_put(&script, "mv out/test/control_socket/shots/a.png out/test/control_socket/shots/a_stdin.png && mv out/test/control_socket/shots/b.png out/test/control_socket/shots/b_stdin.png\nexit $rc\n");
    char* script_path = cat2(dir, "\\reference.sh");
    if (!write_file(script_path, script.buf, script.len)) fail_json("write_failed", slashes_forward(script_path));
    static char reference[2 * 1024 * 1024];
    const char* sh_args[2] = { "/bin/sh", wsl_path(script_path) };
    sbuf why = sb_make(1024);
    i64 started = elapsed_ms();
    i32 reference_code = wsl_run(sh_args, 2, reference, (i32)sizeof reference, &why);
    if (reference_code == -2) {
        sbuf skip = sb_make(1024);
        sb_put(&skip, "\"ok\":1,\"skipped\":"); sb_put_json(&skip, why.buf);
        host_check_line("linux_control_socket", skip.buf);
        return 0;
    }
    i64 reference_ms = elapsed_ms() - started;
    // Through the bridge: this build.exe again, as an agent runs it.
    WCHAR self[2048];
    GetModuleFileNameW(0, self, 2048);
    const char* bridge_args[7] = { narrow(self), "android-control", hello, "--wsl", "--", "--seed", "3" };
    char* bridged_path = cat2(dir, "\\bridged.txt");
    char* bridged_errors = cat2(dir, "\\bridged_stderr.txt");
    started = elapsed_ms();
    SetEnvironmentVariableW(wide("BMF_BRIDGE_CHUNK"), wide("7"));   // every line split across reads
    i32 bridge_code = run_process_files(bridge_args, 7, requests_path, bridged_path, bridged_errors);
    SetEnvironmentVariableW(wide("BMF_BRIDGE_CHUNK"), 0);
    i64 bridge_ms = elapsed_ms() - started;
    i64 bridged_length = 0;
    u8* bridged = read_file(bridged_path, &bridged_length);
    sbuf problems = sb_make(16 * 1024);
    if (reference_code != 0) { sb_put(&problems, "the stdin run exits "); sb_put_i64(&problems, reference_code); sb_put(&problems, "; "); }
    if (bridge_code != 0) { sb_put(&problems, "the bridge exits "); sb_put_i64(&problems, bridge_code); sb_put(&problems, " (out/test/control_socket/bridged_stderr.txt); "); }
    static char* reference_lines[1024];
    static char* bridged_lines[1024];
    i32 reference_count = control_socket_lines(reference, reference_lines, 1024);
    i32 bridged_count = bridged ? control_socket_lines((char*)bridged, bridged_lines, 1024) : 0;
    if (reference_count < 175 || !starts_with(reference_lines[0], "{\"event\":\"start\"")) { sb_put(&problems, "the stdin run answered "); sb_put_i64(&problems, reference_count); sb_put(&problems, " lines; "); }
    i32 compared = reference_count < bridged_count ? reference_count : bridged_count;
    for (i32 i = 0; i < compared; i++) {
        if (cstr_eq(reference_lines[i], bridged_lines[i])) continue;
        sb_put(&problems, "line "); sb_put_i64(&problems, i + 1); sb_put(&problems, " differs: stdin ");
        sbuf a = sb_make(256), b = sb_make(256);
        for (i32 k = 0; k < 160 && reference_lines[i][k]; k++) sb_put_char(&a, reference_lines[i][k]);
        for (i32 k = 0; k < 160 && bridged_lines[i][k]; k++) sb_put_char(&b, bridged_lines[i][k]);
        sb_put(&problems, a.buf); sb_put(&problems, " | bridge "); sb_put(&problems, b.buf); sb_put(&problems, "; ");
        break;
    }
    if (reference_count != bridged_count) {
        sb_put(&problems, "line counts "); sb_put_i64(&problems, reference_count); sb_put(&problems, " (stdin) and "); sb_put_i64(&problems, bridged_count); sb_put(&problems, " (bridge); ");
    }
    for (i32 s = 0; s < 2; s++) {
        i64 a_length = 0, b_length = 0;
        u8* a = read_file(cat3(shots, s ? "\\b" : "\\a", "_stdin.png"), &a_length);
        u8* b = read_file(cat3(shots, s ? "\\b" : "\\a", ".png"), &b_length);
        b32 same = a && b && a_length == b_length && a_length > 0;
        for (i64 i = 0; same && i < a_length; i++) same = a[i] == b[i];
        if (!same) { sb_put(&problems, s ? "shot b" : "shot a"); sb_put(&problems, " differs or is missing; "); }
    }
    path_list left = { (char**)push(64 * (i64)sizeof(char*)), 0, 64 };
    static const char* const png[] = { ".png", 0 };
    list_files(&left, cat2(dir, "\\device"), png);
    if (left.count > 0) { sb_put(&problems, "shots left in the run's folder: "); sb_put(&problems, slashes_forward(left.items[0])); sb_put(&problems, "; "); }
    sbuf result = sb_make(problems.len + 512);
    if (problems.len) {
        sb_put(&result, "\"ok\":0,\"detail\":"); sb_put_json(&result, problems.buf);
        host_check_line("linux_control_socket", result.buf);
        return 1;
    }
    sb_put(&result, "\"ok\":1,\"lines\":"); sb_put_i64(&result, reference_count); sb_put(&result, ",\"shots\":2,\"stdin_ms\":"); sb_put_i64(&result, reference_ms);
    sb_put(&result, ",\"bridge_ms\":"); sb_put_i64(&result, bridge_ms);
    host_check_line("linux_control_socket", result.buf);
    return 0;
}

// Normalizes captured game output for the web/native comparison: drops the server's own lines,
// the start line's link kind ("dll" natively in debug, "static" on the web) and the quit line's
// frame count (it depends on how request lines were batched into frames).
static void serve_check_normalize(const char* in, sbuf* out) {
    const char* p = in;
    while (*p) {
        const char* end = p;
        while (*end && *end != '\n') end++;
        i32 n = (i32)(end - p);
        if (n > 0 && p[n - 1] == '\r') n--;
        b32 server_line = starts_with(p, "{\"serve\":");
        if (!server_line) {
            sbuf line = sb_make(n + 1);
            for (i32 i = 0; i < n; i++) sb_put_char(&line, p[i]);
            const char* text = line.buf;
            if (starts_with(text, "{\"event\":\"quit\"")) {
                for (i32 i = 0; i < line.len; i++)
                    if (starts_with(text + i, ",\"frames\":")) { line.buf[i] = 0; break; }
            }
            for (i32 i = 0; i < line.len; i++)
                if (starts_with(text + i, "\"link\":\"dll\"")) {
                    sb_put_n(out, text, i);
                    sb_put(out, "\"link\":\"static\"");
                    text += i + 12;
                    break;
                }
            sb_put(out, text);
            sb_put_char(out, '\n');
        }
        p = *end ? end + 1 : end;
    }
}

// Host check (build test, task 1B-45): the 1A-31-style protocol script against games/hello, natively
// (win64 debug) and on the web through serve.exe in each installed browser (Edge, Chrome, headless,
// SwiftShader); the normalized outputs must be identical, state hashes and float text included.
static i32 host_check_serve(const toolchain* tc) {
    char* hello = cat2(tc->root, "\\games\\hello");
    if (command_win64(tc, "debug", hello, 0) != 0 || command_wasm(tc, "debug", hello, 0) != 0) {
        host_check_line("serve", "\"ok\":0,\"detail\":\"games/hello does not build (build lines above)\"");
        return 1;
    }
    const char* serve_exe = serve_tool(tc);
    if (!serve_exe) {
        host_check_line("serve", "\"ok\":0,\"detail\":\"tools/serve does not compile (see above)\"");
        return 1;
    }
    sbuf script = sb_make(16 * 1024);
    sb_put(&script, "hello\r\nstep 3\npress jump\nwatch position[0]\nstep 2\nget velocity[1]\ndump circle_count\n");
    for (i32 i = 0; i < 5000; i++) sb_put_char(&script, 'x');
    sb_put(&script, "\nbogus\n# a comment\n\nset circle_count 5\nstep 30\nhash\nget rng\n");
    // More lines than the protocol queue holds (64), arriving together: the web feeds the rest later.
    for (i32 i = 0; i < 80; i++) { sb_put(&script, "get position["); sb_put_i64(&script, i % 8); sb_put(&script, "]\nstep 1\n"); }
    sb_put(&script, "hash\n");   // no quit: the run ends at the end of the input (the agent closed the pipe)
    char* dir = cat2(tc->root, "\\out\\test\\serve");
    make_dirs(dir);
    char* script_path = cat2(dir, "\\protocol.txt");
    if (!write_file(script_path, script.buf, script.len)) fail_json("write_failed", slashes_forward(script_path));
    static char native_out[64 * 1024], web_out[64 * 1024];
    const char* native_args[4] = { cat3(tc->root, "\\out\\hello\\", "win64-debug\\game.exe"), "--headless", "--control", "--no-gpu" };
    i32 native_code = run_process_input(native_args, 4, script_path, native_out, (i32)sizeof native_out);
    sbuf expected = sb_make(64 * 1024);
    serve_check_normalize(native_out, &expected);
    i32 failed = native_code != 0;
    sbuf result = sb_make(64 * 1024);
    sbuf browsers = sb_make(256);
    static const char* const names[2] = { "edge", "chrome" };
    for (i32 b = 0; b < 2; b++) {
        const char* web_args[8] = { serve_exe, cat3(tc->root, "\\out\\hello\\", "wasm-debug"), "--control", "--browser", names[b], "--timeout", "60", "--" };
        const char* all_args[10];
        for (i32 i = 0; i < 8; i++) all_args[i] = web_args[i];
        all_args[8] = "--headless";
        all_args[9] = "--no-gpu";   // as the native run: this check is about the protocol
        i32 code = run_process_input(all_args, 10, script_path, web_out, (i32)sizeof web_out);
        if (code == 3 && starts_with(web_out, "{\"serve\":\"error\",\"error\":\"no_browser\"")) continue;   // not installed
        sbuf got = sb_make(64 * 1024);
        serve_check_normalize(web_out, &got);
        if (browsers.len) sb_put_char(&browsers, ',');
        sb_put_json(&browsers, names[b]);
        if (code != 0 || got.len != expected.len || !cstr_eq(got.buf, expected.buf)) {
            failed = 1;
            out_line(cat3("serve check: native output:\n", expected.buf, cat3("web output (", names[b], cat2("):\n", got.buf))));
        }
    }
    i32 lines = 0;
    for (i32 i = 0; i < expected.len; i++) lines += expected.buf[i] == '\n';
    if (!browsers.len) failed = 1;
    sb_put(&result, failed ? "\"ok\":0" : "\"ok\":1");
    sb_put(&result, ",\"browsers\":["); sb_put(&result, browsers.buf); sb_put(&result, "],\"lines\":"); sb_put_i64(&result, lines);
    if (!browsers.len) sb_put(&result, ",\"detail\":\"no browser found (Edge or Chrome)\"");
    host_check_line("serve", result.buf);
    return failed;
}

// ================================================================ host check: vk_layout (3-11, optional under A-18)
// tests/test_vk_layout.c compares every type size, struct member offset and constant of the
// hand-written src/gpu/vulkan/vk_api.h with the system's vulkan_core.h: BMF_VULKAN_INCLUDE (a
// folder with vulkan/vulkan_core.h), the Vulkan SDK (%VULKAN_SDK%\Include) or WSL's libvulkan-dev
// (\\wsl.localhost\<distro>\usr\include, O-7). Headers only: the system side is data. Without one
// the check is skipped and says so (D-04). Returns 0 when it passed or was skipped, 1 on a mismatch
// (the exe prints each one), 2 when it does not compile.
static char* vulkan_include_dir(void) {
    char* candidates[3] = { env_var("BMF_VULKAN_INCLUDE"), 0, 0 };
    char* sdk = env_var("VULKAN_SDK");
    if (sdk) candidates[1] = cat2(sdk, "\\Include");
    candidates[2] = cat3("\\\\wsl.localhost\\", wsl_distro(), "\\usr\\include");
    for (i32 i = 0; i < 3; i++)
        if (candidates[i] && file_exists(cat2(candidates[i], "\\vulkan\\vulkan_core.h"))) return candidates[i];
    return 0;
}

static i32 host_check_vk_layout(const toolchain* tc) {
    char* include = vulkan_include_dir();
    if (!include) {
        host_check_line("vk_layout", "\"ok\":1,\"skipped\":\"no vulkan_core.h (WSL: sudo apt install libvulkan-dev, O-7; or the Vulkan SDK; or set "
                                     "BMF_VULKAN_INCLUDE): src/gpu/vulkan/vk_api.h is not compared with the system header (optional, A-18)\"");
        return 0;
    }
    char* source = cat2(tc->root, "\\tests\\test_vk_layout.c");
    char* out_dir = cat2(tc->root, "\\out\\test\\win64-debug");
    char* object = cat2(out_dir, "\\vk_layout_system.obj");
    char* exe = cat2(out_dir, "\\vk_layout.exe");
    char* header = cat2(include, "\\vulkan\\vulkan_core.h");

    const char* system_items[32];
    arg_list system_args = { system_items, 0 };
    args_add(&system_args, tc->clang);
    args_add_all(&system_args, FLAGS_WIN64);
    args_add(&system_args, "-std=c11");
    args_add(&system_args, "-ffreestanding");
    args_add(&system_args, "-Wno-ignored-attributes");   // vk_platform.h's __stdcall (32-bit Windows only)
    args_add(&system_args, "-fno-color-diagnostics");
    args_add(&system_args, "-fdiagnostics-absolute-paths");
    args_add(&system_args, "-DVK_LAYOUT_SIDE_SYSTEM=1");
    args_add(&system_args, cat2("-I", include));
    args_add(&system_args, "-c");
    args_add(&system_args, source);
    args_add(&system_args, "-o");
    args_add(&system_args, object);

    const char* bmf_items[64];
    arg_list bmf_args = { bmf_items, 0 };
    args_add(&bmf_args, tc->clang);
    args_add_all(&bmf_args, FLAGS_COMMON);
    args_add_all(&bmf_args, FLAGS_WIN64);
    args_add(&bmf_args, "-O0");
    args_add(&bmf_args, "-DBMF_DEBUG=0");
    args_add(&bmf_args, source);
    args_add(&bmf_args, object);
    args_add(&bmf_args, "-o");
    args_add(&bmf_args, exe);
    args_add(&bmf_args, "-Wl,/entry:vk_layout_check_entry");
    args_add(&bmf_args, "-Wl,/subsystem:console");
    args_add(&bmf_args, "-Wl,/noimplib");
    args_add(&bmf_args, cat2("-L", tc->sdk_lib));
    args_add(&bmf_args, "-lkernel32");
    check_banned(&system_args);
    check_banned(&bmf_args);

    // Rebuild only when an input changed: clang version, both command lines, the sources, the header.
    u64 h = hash_cstr(HASH_SEED, tc->clang_version);
    for (i32 i = 1; i < system_args.count; i++) h = hash_cstr(h, system_args.items[i]);
    for (i32 i = 1; i < bmf_args.count; i++) h = hash_cstr(h, bmf_args.items[i]);
    const char* inputs[5] = { source, cat2(tc->root, "\\src\\gpu\\vulkan\\vk_api.h"), cat2(tc->root, "\\src\\bmf.h"),
                              cat2(tc->root, "\\src\\platform\\win32\\win32_api.h"), header };
    for (i32 i = 0; i < 5; i++) {
        i64 len = 0;
        u8* data = read_file(inputs[i], &len);
        if (!data) fail_json("read_failed", inputs[i]);
        h = hash_bytes(h, &len, sizeof len);
        h = hash_bytes(h, data, len);
    }
    sbuf stamp = sb_make(32);
    sb_put_hex64(&stamp, h);
    char* stamp_path = cat2(exe, ".stamp");
    i64 old_len = 0;
    char* old_stamp = (char*)read_file(stamp_path, &old_len);
    if (!old_stamp || !cstr_eq(old_stamp, stamp.buf) || !file_exists(exe)) {
        make_dirs(out_dir);
        DeleteFileW(wide(stamp_path));
        if (run_process(system_args.items, system_args.count, 0, 0) != 0 || run_process(bmf_args.items, bmf_args.count, 0, 0) != 0) {
            host_check_line("vk_layout", cat3("\"ok\":0,\"detail\":\"tests/test_vk_layout.c does not compile against ", slashes_forward(header),
                                              " (lines above)\""));
            return 1;
        }
        if (!write_file(stamp_path, stamp.buf, stamp.len)) fail_json("write_failed", stamp_path);
    }
    const char* run_args[1] = { exe };
    i32 code = run_process(run_args, 1, 0, 0);   // prints its own JSON lines
    return code == 0 ? 0 : 1;
}

// ================================================================ host check: gpu_backends (3-10, 3-11)
// Vulkan is a test backend (A-15): hello's shipping exe (win64 release) has no trace of it (no
// "vulkan-1" in its bytes, ASCII or UTF-16, so neither an import nor a load, and no
// vkGetInstanceProcAddr) and `--gpu vulkan` stops there at start with gpu_backend_unavailable,
// while the debug and --agent exes have the backend and start with "gpu":"vulkan" where this
// machine has a Vulkan 1.1 device (else the same error, naming the reason). `--gpu null` starts
// on the null backend in the debug and --agent exes (a plain release exe has no --control to end
// the run with, and refuses `--gpu vulkan` before that matters).
static b32 bytes_contain(const u8* data, i64 length, const char* text, b32 utf16) {
    i32 n = cstr_len(text);
    i64 step = utf16 ? 2 : 1;
    for (i64 i = 0; i + n * step <= length; i++) {
        i32 k = 0;
        while (k < n && data[i + k * step] == (u8)text[k] && (!utf16 || data[i + k * step + 1] == 0)) k++;
        if (k == n) return 1;
    }
    return 0;
}

static i32 host_check_gpu_backends(const toolchain* tc) {
    char* hello = cat2(tc->root, "\\games\\hello");
    if (command_win64(tc, "debug", hello, 0) != 0 || command_win64(tc, "release", hello, 0) != 0 || command_win64(tc, "release", hello, 1) != 0) {
        host_check_line("gpu_backends", "\"ok\":0,\"detail\":\"games/hello does not build (build lines above)\"");
        return 1;
    }
    char* dir = cat2(tc->root, "\\out\\test\\gpu_backends");
    make_dirs(dir);
    char* quit_path = cat2(dir, "\\quit.txt");
    if (!write_file(quit_path, "quit\n", 5)) fail_json("write_failed", quit_path);
    static const struct { const char* config; b32 vulkan; } configs[3] = { { "win64-debug", 1 }, { "win64-release", 0 }, { "win64-release-agent", 1 } };
    sbuf problems = sb_make(8192);
    sbuf vulkan_runs = sb_make(1024);
    static char out[64 * 1024];
    for (i32 c = 0; c < 3; c++) {
        char* exe = cat3(tc->root, "\\out\\hello\\", cat2(configs[c].config, "\\game.exe"));
        i64 length = 0;
        u8* bytes = read_file(exe, &length);
        if (!bytes) fail_json("read_failed", exe);
        b32 loader = bytes_contain(bytes, length, "vulkan-1", 0) || bytes_contain(bytes, length, "vulkan-1", 1) ||
                     bytes_contain(bytes, length, "VULKAN-1", 0) || bytes_contain(bytes, length, "vkGetInstanceProcAddr", 0);
        if (loader != configs[c].vulkan) {
            sb_put(&problems, configs[c].config); sb_put(&problems, configs[c].vulkan ? ": no Vulkan loader reference; " : ": references vulkan-1 or vkGetInstanceProcAddr; ");
        }
        const char* vulkan_args[5] = { exe, "--headless", "--gpu", "vulkan", "--control" };   // --control last: release has none
        i32 code = run_process_input(vulkan_args, configs[c].vulkan ? 5 : 4, quit_path, out, (i32)sizeof out);
        b32 started = code == 0 && contains(out, "\"gpu\":\"vulkan\"");
        b32 refused = code == 1 && contains(out, "{\"event\":\"error\",\"error\":\"gpu_backend_unavailable\"");
        if (!configs[c].vulkan && (!refused || !contains(out, "compiled into win64 debug and --agent builds only"))) {
            sb_put(&problems, configs[c].config); sb_put(&problems, ": --gpu vulkan does not stop with gpu_backend_unavailable; ");
        }
        if (configs[c].vulkan && !started && !(refused && contains(out, "--gpu vulkan: Vulkan: "))) {
            sb_put(&problems, configs[c].config); sb_put(&problems, ": --gpu vulkan neither starts nor names why not; ");
        }
        if (configs[c].vulkan) {
            sb_put(&vulkan_runs, vulkan_runs.len ? ", " : ""); sb_put(&vulkan_runs, configs[c].config); sb_put(&vulkan_runs, started ? " started" : " no device");
        }
        if (problems.len && (code != 0 && code != 1)) out_line(cat3("gpu_backends check (", configs[c].config, cat2("), output:\n", out)));
        if (!configs[c].vulkan) continue;
        const char* null_args[5] = { exe, "--headless", "--control", "--gpu", "null" };
        code = run_process_input(null_args, 5, quit_path, out, (i32)sizeof out);
        if (code != 0 || !contains(out, "\"gpu\":\"null\",\"software\":0,")) {
            sb_put(&problems, configs[c].config); sb_put(&problems, ": --gpu null does not start on the null backend; ");
        }
    }
    sbuf result = sb_make(problems.len + 1024);
    sb_put(&result, problems.len ? "\"ok\":0" : "\"ok\":1");
    sb_put(&result, ",\"configs\":3,\"vulkan\":"); sb_put_json(&result, vulkan_runs.buf);
    if (problems.len) { sb_put(&result, ",\"detail\":"); sb_put_json(&result, problems.buf); }
    host_check_line("gpu_backends", result.buf);
    return problems.len ? 1 : 0;
}

// Host check (build test, task 1B-64): `game.exe --help` prints the usage line and one line per
// flag and exits 0, also after a malformed flag; a wrong flag exits 1 and points to --help; the
// web build (`?help`, through serve --test in headless Edge) prints the same text.
static i32 host_check_help(const toolchain* tc) {
    char* hello = cat2(tc->root, "\\games\\hello");
    if (command_win64(tc, "debug", hello, 0) != 0 || command_wasm(tc, "debug", hello, 0) != 0) {
        host_check_line("help", "\"ok\":0,\"detail\":\"games/hello does not build (build lines above)\"");
        return 1;
    }
    static const char* const flags[] = { "--headless", "--control", "--gpu NAME", "--window NAME", "--no-gpu", "--hardware-gpu", "--replay FILE", "--verify", "--profile", "--seed N",
                                         "--tick-rate N", "--scale X", "--size WxH", "--jobs N", "--save FILE", "--utc-day YYYYMMDD", "--simd MODE", "--help" };
    i32 flag_count = (i32)(sizeof flags / sizeof flags[0]);
    char* exe = cat3(tc->root, "\\out\\hello\\", "win64-debug\\game.exe");
    static char help_out[16 * 1024], other_out[16 * 1024];
    const char* help_args[2] = { exe, "--help" };
    i32 help_code = run_process(help_args, 2, help_out, (i32)sizeof help_out);
    sbuf problems = sb_make(4096);
    if (help_code != 0) { sb_put(&problems, "--help exit code "); sb_put_i64(&problems, help_code); sb_put(&problems, "; "); }
    if (!starts_with(help_out, "usage: game.exe [flags]")) sb_put(&problems, "no usage line; ");
    i32 lines = 0;
    for (const char* c = help_out; *c; c++) lines += *c == '\n';
    if (lines != flag_count + 1) { sb_put(&problems, "line count "); sb_put_i64(&problems, lines); sb_put(&problems, "; "); }
    for (i32 f = 0; f < flag_count; f++) {
        // "\n  <flag> " then a description: each flag on its own line.
        char* marker = cat3("\n  ", flags[f], " ");
        b32 found = 0;
        for (const char* c = help_out; *c && !found; c++) found = starts_with(c, marker);
        if (!found) { sb_put(&problems, "missing "); sb_put(&problems, flags[f]); sb_put(&problems, "; "); }
    }
    const char* bad_help_args[4] = { exe, "--seed", "x", "--help" };   // --help wins over a malformed flag
    i32 code = run_process(bad_help_args, 4, other_out, (i32)sizeof other_out);
    if (code != 0 || !cstr_eq(other_out, help_out)) sb_put(&problems, "--seed x --help differs; ");
    const char* bogus_args[2] = { exe, "--bogus" };
    code = run_process(bogus_args, 2, other_out, (i32)sizeof other_out);
    b32 pointer = 0;
    for (const char* c = other_out; *c && !pointer; c++) pointer = starts_with(c, "--help describes them");
    if (code != 1 || !starts_with(other_out, "{\"event\":\"error\",\"error\":\"bad_args\"") || !pointer) sb_put(&problems, "--bogus does not fail with the flag list; ");
    const char* serve_exe = serve_tool(tc);
    if (!serve_exe) sb_put(&problems, "tools/serve does not compile; ");
    else {
        const char* web_args[9] = { serve_exe, cat3(tc->root, "\\out\\hello\\", "wasm-debug"), "--test", "--browser", "edge", "--timeout", "60", "--", "--help" };
        code = run_process(web_args, 9, other_out, (i32)sizeof other_out);
        // The page's output follows the dev server's own {"serve":"listening",...} line.
        i32 web_length = cstr_len(other_out), help_length = cstr_len(help_out);
        if (code != 0 || web_length < help_length || !cstr_eq(other_out + web_length - help_length, help_out) ||
            (web_length > help_length && !starts_with(other_out, "{\"serve\":\"listening\""))) { sb_put(&problems, "web ?help differs (exit "); sb_put_i64(&problems, code); sb_put(&problems, "); "); }
    }
    sbuf result = sb_make(8192);
    sb_put(&result, problems.len ? "\"ok\":0" : "\"ok\":1");
    sb_put(&result, ",\"flags\":"); sb_put_i64(&result, flag_count);
    if (problems.len) { sb_put(&result, ",\"detail\":"); sb_put_json(&result, problems.buf); sb_put(&result, ",\"help\":"); sb_put_json(&result, help_out); }
    host_check_line("help", result.buf);
    return problems.len ? 1 : 0;
}

// The value text of the response to `get PATH` in captured protocol output ("" when missing):
// the bytes after "path":"PATH","value": up to the line's closing brace.
static char* web_check_value(const char* out, const char* path) {
    char* marker = cat3("\"path\":\"", path, "\",\"value\":");
    i32 m = cstr_len(marker);
    for (const char* p = out; *p; p++) {
        if (!starts_with(p, marker)) continue;
        sbuf v = sb_make(256);
        for (const char* q = p + m; *q && *q != '\n' && *q != '\r'; q++) sb_put_char(&v, *q);
        if (v.len > 0 && v.buf[v.len - 1] == '}') v.buf[--v.len] = 0;
        return v.buf;
    }
    return "";
}

// Host check (build test, task 1B-41): browser input reaches the game. games/hello runs windowed
// through serve --control and the page dispatches DOM events (`web` lines): a Space press, a lost
// focus (which must release the held key, so the second press counts), a mouse click and a touch
// tap, each spawn's point compared with the protocol's own `pointer ... screen` at the same place
// (both go through the same input code, so equal points mean the DOM to canvas mapping and the
// resize are right), at device pixel ratio 1 (Edge and Chrome) and 2 (Edge). Task B-21a: two `web motion`
// lines (pointermove with movementX/Y) wait as (9, -2) counts for the next tick (`capture` prints
// them), and `web capture` shows the page not asked for a lock (hello never asks).
static i32 host_check_web_input(const toolchain* tc) {
    const char* serve_exe = serve_tool(tc);
    if (!serve_exe) {
        host_check_line("web_input", "\"ok\":0,\"detail\":\"tools/serve does not compile (see above)\"");
        return 1;
    }
    const char* script =
        "web resize 320 180\nweb focus in\nweb focus in\nweb size\n"
        "web key Space down\nstep 1\nweb focus out\nstep 1\nweb focus in\nweb key Space down\nstep 1\nweb key Space up\nstep 1\nget jumps\n"
        "web pointer down 100 50\nstep 1\nget previous_position[8]\nweb pointer up 100 50\nstep 1\n"
        "pointer 0 100 50 down screen\nstep 1\nget previous_position[9]\npointer 0 100 50 up screen\nstep 1\n"
        "web pointer down 30 120 touch 5\nstep 1\nget previous_position[10]\nweb pointer up 30 120 touch 5\nstep 1\n"
        "pointer 1 30 120 down screen\nstep 1\nget previous_position[11]\npointer 1 30 120 up screen\nstep 1\nget spawns\n"
        "web motion 7 -3\nweb motion 2 1\ncapture\nweb capture\nstep 1\n";   // task B-21a: movementX/Y reach the input; hello never asks for the capture
    char* dir = cat2(tc->root, "\\out\\test\\serve");
    make_dirs(dir);
    char* script_path = cat2(dir, "\\web_input.txt");
    if (!write_file(script_path, script, cstr_len(script))) fail_json("write_failed", slashes_forward(script_path));
    static char out[64 * 1024];
    static const char* const browsers[3] = { "edge", "chrome", "edge" };
    static const char* const scales[3] = { "1", "1", "2" };
    i32 failed = 0, runs = 0;
    sbuf detail = sb_make(4096);
    for (i32 r = 0; r < 3; r++) {
        const char* args[10] = { serve_exe, cat3(tc->root, "\\out\\hello\\", "wasm-debug"), "--control", "--browser", browsers[r], "--scale", scales[r], "--timeout", "60" };
        i32 code = run_process_input(args, 9, script_path, out, (i32)sizeof out);
        if (code == 3 && starts_with(out, "{\"serve\":\"error\",\"error\":\"no_browser\"")) continue;
        runs++;
        const char* expected_size = r == 2 ? "\"canvas\":[640,360],\"css\":[320,180],\"scale\":2}" : "\"canvas\":[320,180],\"css\":[320,180],\"scale\":1}";
        b32 size_ok = 0;
        for (const char* p = out; *p && !size_ok; p++) size_ok = starts_with(p, expected_size);
        char* mouse_dom = web_check_value(out, "previous_position[8]");
        char* mouse_protocol = web_check_value(out, "previous_position[9]");
        char* touch_dom = web_check_value(out, "previous_position[10]");
        char* touch_protocol = web_check_value(out, "previous_position[11]");
        b32 motion_ok = 0, capture_ok = 0;
        for (const char* p = out; *p; p++) {
            motion_ok |= starts_with(p, "\"requested\":0,\"motion\":[9,-2]}");
            capture_ok |= starts_with(p, "{\"ok\":1,\"wanted\":false,\"held\":false,");
        }
        b32 ok = code == 0 && size_ok && motion_ok && capture_ok && cstr_eq(web_check_value(out, "jumps"), "2") && cstr_eq(web_check_value(out, "spawns"), "4") &&
                 mouse_dom[0] && cstr_eq(mouse_dom, mouse_protocol) && touch_dom[0] && cstr_eq(touch_dom, touch_protocol) && !cstr_eq(mouse_dom, touch_dom);
        if (!ok) {
            failed = 1;
            sb_put(&detail, browsers[r]); sb_put(&detail, " at scale "); sb_put(&detail, scales[r]); sb_put(&detail, ": ");
            out_line(cat3("web_input check (", browsers[r], cat3(" scale ", scales[r], cat2("), output:\n", out))));
        }
    }
    if (runs == 0) { failed = 1; sb_put(&detail, "no browser found (Edge or Chrome)"); }
    sbuf result = sb_make(4096);
    sb_put(&result, failed ? "\"ok\":0" : "\"ok\":1");
    sb_put(&result, ",\"runs\":"); sb_put_i64(&result, runs);
    if (detail.len) { sb_put(&result, ",\"detail\":"); sb_put_json(&result, detail.buf); }
    host_check_line("web_input", result.buf);
    return failed;
}

// Scenes of the WebGPU check (task 1B-42): rendered from the same protocol script natively (win64
// debug, WARP) and on the web (wasm debug in headless Edge, SwiftShader), shots into
// out/test/webgpu/<name>.native.png and <name>.web.png; the unit test webgpu.goldens (tests/test_webgpu.c,
// same names) compares them with tests/golden/webgpu/ and with each other.
typedef struct { const char* name; const char* game; const char* flags[4]; const char* steps; } webgpu_scene;
static const webgpu_scene WEBGPU_SCENES[] = {
    { "hello", "games\\hello", { "--seed", "3", "--size", "300x170" }, "step 30" },   // rows of 1 200 bytes: the readback unpads 256-byte rows
    { "physics_falling", "games\\_physics", { "--seed", "0", "--size", "320x180" }, "step 90" },
    { "physics_stack", "games\\_physics", { "--seed", "1", "--size", "320x180" }, "step 90" },
    { "physics_joints", "games\\_physics", { "--seed", "2", "--size", "320x180" }, "step 90" },
    { "sprites10k", "tests\\bench\\sprites10k", { "--seed", "0", "--size", "320x180" }, "step 2" },
    { "clip", "games\\_clip", { "--seed", "0", "--size", "320x180" }, "step 2" },   // scissor rectangles (task 2-02): shapes, text, a sprite
    { "text", "games\\_text", { "--seed", "0", "--size", "320x180" }, "step 2" },   // MSDF text with a baked TTF (tasks 2-20, 2-21)
    // texgen stop gradients (the sky, the glow), arcs and ellipses (the flow ring, the ball) in a run (task B-04)
    { "infinitebounce", "games\\infinitebounce", { "--seed", "0", "--size", "320x180" }, "step 2\npress confirm 1\nstep 2\npress confirm 1\nstep 240" },
    { "target", "games\\_target", { "--seed", "0", "--size", "320x180" }, "step 2" },   // render targets (task B-01): a whole-scene crossfade, a turned map
};

static i32 host_check_webgpu(const toolchain* tc) {
    const char* serve_exe = serve_tool(tc);
    char* dir = cat2(tc->root, "\\out\\test\\webgpu");
    make_dirs(dir);
    i32 scene_count = (i32)(sizeof WEBGPU_SCENES / sizeof WEBGPU_SCENES[0]);
    i32 failed = !serve_exe, made = 0;
    sbuf detail = sb_make(4096);
    static char out[64 * 1024];
    for (i32 i = 0; i < scene_count && !failed; i++) {
        const webgpu_scene* scene = &WEBGPU_SCENES[i];
        char* game_dir = cat3(tc->root, "\\", scene->game);
        if (command_win64(tc, "debug", game_dir, 0) != 0 || command_wasm(tc, "debug", game_dir, 0) != 0) { failed = 1; break; }
        for (i32 run = 0; run < 2; run++) {
            b32 web = run;
            static const char* const kinds[2] = { ".native", ".web" };
            char* png = cat3(dir, "\\", cat3(scene->name, kinds[run], ".png"));
            DeleteFileW(wide(png));
            sbuf script = sb_make(4096);
            sb_put(&script, scene->steps); sb_put(&script, "\nshot "); sb_put(&script, slashes_forward(png)); sb_put(&script, "\n");
            char* script_path = cat3(dir, "\\", cat2(scene->name, ".txt"));
            if (!write_file(script_path, script.buf, script.len)) fail_json("write_failed", slashes_forward(script_path));
            const char* args[16];
            i32 n = 0;
            if (web) {
                args[n++] = serve_exe;
                args[n++] = cat3(tc->root, "\\out\\", cat2(path_name(game_dir), "\\wasm-debug"));
                args[n++] = "--control"; args[n++] = "--browser"; args[n++] = "edge"; args[n++] = "--timeout"; args[n++] = "90"; args[n++] = "--";
            } else {
                args[n++] = cat3(tc->root, "\\out\\", cat2(path_name(game_dir), "\\win64-debug\\game.exe"));
                args[n++] = "--control";
            }
            args[n++] = "--headless";
            for (i32 f = 0; f < 4; f++) args[n++] = scene->flags[f];
            i32 code = run_process_input(args, n, script_path, out, (i32)sizeof out);
            b32 invalid = contains(out, "webgpu_validation");   // a WGSL or pipeline error (bmf_web.js uncapturederror)
            if (code != 0 || !file_exists(png) || invalid) {
                failed = 1;
                sb_put(&detail, scene->name); sb_put(&detail, kinds[run]); sb_put(&detail, invalid ? ": a WebGPU validation error; " : ": made no shot; ");
                out_line(cat3("webgpu check (", scene->name, cat2("), output:\n", out)));
            } else {
                made++;
            }
        }
    }
    sbuf result = sb_make(4096);
    sb_put(&result, failed ? "\"ok\":0" : "\"ok\":1");
    sb_put(&result, ",\"shots\":"); sb_put_i64(&result, made);
    if (detail.len) { sb_put(&result, ",\"detail\":"); sb_put_json(&result, detail.buf); }
    host_check_line("webgpu", result.buf);
    return failed;
}

// Host check `vulkan` (task 3-13): the WEBGPU_SCENES rendered natively on Vulkan (win64 debug,
// `--gpu vulkan --headless --hardware-gpu`: the machine's Vulkan driver, the Intel UHD 770 here)
// from the same protocol script into out/test/webgpu/<name>.vulkan.png; the unit test
// vulkan.goldens (tests/test_webgpu.c) compares each with WARP's <name>.native.png at the
// cross-backend parity tolerance. A machine whose exe cannot start Vulkan (no loader or device:
// the start fails with gpu_backend_unavailable) skips loudly: the line says why and
// out/test/webgpu/vulkan.skipped holds the reason for the unit test. Any other failure (a crash, a
// Vulkan validation error panic, no shot) fails the check.
static i32 host_check_vulkan(const toolchain* tc) {
    char* dir = cat2(tc->root, "\\out\\test\\webgpu");
    make_dirs(dir);
    char* skipped_path = cat2(dir, "\\vulkan.skipped");
    DeleteFileW(wide(skipped_path));
    i32 scene_count = (i32)(sizeof WEBGPU_SCENES / sizeof WEBGPU_SCENES[0]);
    i32 failed = 0, made = 0;
    sbuf detail = sb_make(4096);
    static char out[64 * 1024];
    for (i32 i = 0; i < scene_count && !failed; i++) {
        const webgpu_scene* scene = &WEBGPU_SCENES[i];
        char* game_dir = cat3(tc->root, "\\", scene->game);
        if (command_win64(tc, "debug", game_dir, 0) != 0) { failed = 1; break; }
        char* png = cat3(dir, "\\", cat2(scene->name, ".vulkan.png"));
        DeleteFileW(wide(png));
        sbuf script = sb_make(4096);
        sb_put(&script, scene->steps); sb_put(&script, "\nshot "); sb_put(&script, slashes_forward(png)); sb_put(&script, "\n");
        char* script_path = cat3(dir, "\\", cat2(scene->name, ".vulkan.txt"));
        if (!write_file(script_path, script.buf, script.len)) fail_json("write_failed", slashes_forward(script_path));
        const char* args[16];
        i32 n = 0;
        args[n++] = cat3(tc->root, "\\out\\", cat2(path_name(game_dir), "\\win64-debug\\game.exe"));
        args[n++] = "--control";
        args[n++] = "--headless";
        args[n++] = "--gpu";
        args[n++] = "vulkan";
        args[n++] = "--hardware-gpu";
        for (i32 f = 0; f < 4; f++) args[n++] = scene->flags[f];
        i32 code = run_process_input(args, n, script_path, out, (i32)sizeof out);
        if (i == 0 && code != 0 && contains(out, "gpu_backend_unavailable")) {
            // No Vulkan here (no vulkan-1.dll or no 1.1 device): a loud skip, never a silent one.
            const char* reason = contains(out, "\"detail\":") ? out : "gpu_backend_unavailable";
            if (!write_file(skipped_path, reason, cstr_len(reason))) fail_json("write_failed", slashes_forward(skipped_path));
            sbuf skip = sb_make(4096);
            sb_put(&skip, "\"ok\":1,\"skipped\":"); sb_put_json(&skip, cat2("this machine cannot start Vulkan: ", reason));
            host_check_line("vulkan", skip.buf);
            return 0;
        }
        if (code != 0 || !file_exists(png)) {
            failed = 1;
            sb_put(&detail, scene->name); sb_put(&detail, ": made no shot; ");
            out_line(cat3("vulkan check (", scene->name, cat2("), output:\n", out)));
        } else {
            made++;
        }
    }
    sbuf result = sb_make(4096);
    sb_put(&result, failed ? "\"ok\":0" : "\"ok\":1");
    sb_put(&result, ",\"shots\":"); sb_put_i64(&result, made);
    if (detail.len) { sb_put(&result, ",\"detail\":"); sb_put_json(&result, detail.buf); }
    host_check_line("vulkan", result.buf);
    return failed;
}

static void sh_quote(sbuf* b, const char* s);   // the golden phase's (below)

// Host check `linux_vulkan` (task 3-27, A-19): the WEBGPU_SCENES rendered on Linux in WSL with
// Vulkan on lavapipe (the linux64 release --agent build, `--control --headless --gpu vulkan`, the
// same protocol script) into out/test/webgpu/<name>.lavapipe.png, and hello's scene in a window
// under WSLg on X11 and on Wayland (`--window x11|wayland`): its `shot` reads the frame the
// swapchain presents (bmf_gpu_surface_readable) into <name>.x11.png and <name>.wayland.png. The
// unit test vulkan.goldens (tests/test_webgpu.c) compares the lavapipe images with the stored set
// tests/golden/vulkan/ (--update-golden vulkan records it) and with WARP's at the parity
// tolerance, the windowed ones with the headless lavapipe image at the parity tolerance, and the
// Windows Vulkan images with the stored set. One wsl.exe call runs a generated script
// (out/test/webgpu/linux_vulkan.sh). Without WSL, or when Vulkan cannot start there
// (gpu_backend_unavailable), the check passes loudly and out/test/webgpu/lavapipe.skipped holds the
// reason for the unit test; without a display the windowed shots are skipped the same way
// (out/test/webgpu/window.skipped). Any other failure (a crash, no shot) fails the check.
static i32 host_check_linux_vulkan(const toolchain* tc) {
    char* dir = cat2(tc->root, "\\out\\test\\webgpu");
    make_dirs(dir);
    char* skipped_path = cat2(dir, "\\lavapipe.skipped");
    char* window_skipped_path = cat2(dir, "\\window.skipped");
    DeleteFileW(wide(skipped_path));
    DeleteFileW(wide(window_skipped_path));
    i32 scene_count = (i32)(sizeof WEBGPU_SCENES / sizeof WEBGPU_SCENES[0]);
    sbuf script = sb_make(64 * 1024);
    sb_put(&script, "#!/bin/sh\n# Generated by build.c (host check linux_vulkan, task 3-27): one @@ line per run.\n");
    sb_put(&script, "r() {\n    name=$1; input=$2; shift 2\n    out=$(\"$@\" < \"$input\" 2>&1)\n    code=$?\n    echo \"@@ $name $code\"\n");
    sb_put(&script, "    [ $code -eq 0 ] || printf '%s\\n' \"$out\" | tail -n 12\n}\n");
    char* names[16];
    char* pngs[16];
    i32 runs = 0;
    for (i32 i = 0; i < scene_count; i++) {
        const webgpu_scene* scene = &WEBGPU_SCENES[i];
        char* game_dir = cat3(tc->root, "\\", scene->game);
        if (command_linux64(tc, "release", game_dir, 1) != 0) {
            host_check_line("linux_vulkan", cat3("\"ok\":0,\"detail\":\"", path_name(game_dir), " does not build for linux64 release --agent (build line above)\""));
            return 1;
        }
        char* exe = wsl_path(cat3(tc->root, "\\out\\", cat2(path_name(game_dir), "\\linux64-release-agent\\game")));
        static const char* const kinds[3] = { "lavapipe", "x11", "wayland" };
        i32 kind_count = cstr_eq(scene->name, "hello") ? 3 : 1;   // the windowed shots: hello only
        for (i32 k = 0; k < kind_count; k++) {
            char* name = cat3(scene->name, ".", kinds[k]);
            char* png = cat3(dir, "\\", cat2(name, ".png"));
            DeleteFileW(wide(png));
            sbuf requests = sb_make(4096);
            sb_put(&requests, scene->steps); sb_put(&requests, "\nshot "); sb_put(&requests, wsl_path(png)); sb_put(&requests, "\n");
            char* requests_path = cat3(dir, "\\", cat2(name, ".txt"));
            if (!write_file(requests_path, requests.buf, requests.len)) fail_json("write_failed", slashes_forward(requests_path));
            sb_put(&script, "r "); sh_quote(&script, name); sb_put(&script, " "); sh_quote(&script, wsl_path(requests_path));
            sb_put(&script, " "); sh_quote(&script, exe);
            sb_put(&script, k == 0 ? " --control --headless --gpu vulkan" : k == 1 ? " --control --window x11 --gpu vulkan" : " --control --window wayland --gpu vulkan");
            for (i32 f = 0; f < 4; f++) { sb_put(&script, " "); sh_quote(&script, scene->flags[f]); }
            sb_put(&script, "\n");
            names[runs] = name;
            pngs[runs] = png;
            runs++;
        }
    }
    sb_put(&script, "echo '@@ end'\n");
    char* script_path = cat2(dir, "\\linux_vulkan.sh");
    if (!write_file(script_path, script.buf, script.len)) fail_json("write_failed", slashes_forward(script_path));
    static char output[256 * 1024];
    output[0] = 0;
    const char* args[2] = { "/bin/sh", wsl_path(script_path) };
    sbuf why = sb_make(1024);
    i64 started = elapsed_ms();
    i32 code = wsl_run(args, 2, output, (i32)sizeof output, &why);
    if (code == -2 || (!contains(output, "@@ hello.lavapipe 0\n") && contains(output, "gpu_backend_unavailable"))) {
        // No WSL, or no Vulkan device in it: a loud skip, never a silent one (D-04).
        const char* reason = code == -2 ? why.buf : output;
        if (!write_file(skipped_path, reason, cstr_len(reason))) fail_json("write_failed", slashes_forward(skipped_path));
        sbuf skip = sb_make(4096);
        sb_put(&skip, "\"ok\":1,\"skipped\":"); sb_put_json(&skip, cat2("Vulkan on lavapipe in WSL did not run: ", reason));
        host_check_line("linux_vulkan", skip.buf);
        return 0;
    }
    i32 made = 0, window_made = 0, failed = code != 0 || !contains(output, "@@ end");
    b32 window_skipped = contains(output, "window_failed");
    sbuf detail = sb_make(16 * 1024);
    for (i32 r = 0; r < runs; r++) {
        b32 windowed = !contains(names[r], ".lavapipe");
        char* marker = cat3("@@ ", names[r], " 0\n");
        b32 ok = contains(output, marker) && file_exists(pngs[r]);
        if (ok) { made++; window_made += windowed; continue; }
        if (windowed && window_skipped) continue;
        failed = 1;
        sb_put(&detail, names[r]); sb_put(&detail, ": made no shot; ");
    }
    if (window_skipped) {
        if (!write_file(window_skipped_path, output, cstr_len(output))) fail_json("write_failed", slashes_forward(window_skipped_path));
    }
    if (failed) out_line(cat2("linux_vulkan check, output:\n", output));
    sbuf result = sb_make(4096 + detail.len);
    sb_put(&result, failed ? "\"ok\":0" : "\"ok\":1");
    sb_put(&result, ",\"distro\":"); sb_put_json(&result, wsl_distro());
    sb_put(&result, ",\"shots\":"); sb_put_i64(&result, made - window_made);
    sb_put(&result, ",\"window_shots\":"); sb_put_i64(&result, window_made);
    if (window_skipped) sb_put(&result, ",\"window_skipped\":\"no display (window_failed): out/test/webgpu/window.skipped\"");
    sb_put(&result, ",\"ms\":"); sb_put_i64(&result, elapsed_ms() - started);
    if (detail.len) { sb_put(&result, ",\"detail\":"); sb_put_json(&result, detail.buf); }
    host_check_line("linux_vulkan", result.buf);
    return failed;
}

// Host check `wgsl` (task 3-02): every WGSL file shader.exe generates (out/gen/shaders/wgsl/ and
// out/gen/test_shaders/wgsl/: the runtime's and the test shaders, the coverage and names
// fixtures included) compiles and gets a render pipeline from vs_main and ps_main in headless
// Edge (SwiftShader) without a validation error. serve.exe --control serves out/test/wgsl/:
// tools/shader/wgsl_check.html as index.html, list.txt and the copied files; the page prints one
// line per file and exits with the number of failures. One {"host_check":"wgsl",...} line.
static i32 host_check_wgsl(const toolchain* tc) {
    const char* serve_exe = serve_tool(tc);
    i32 runtime_count = 0, test_count = 0;
    if (!serve_exe || emit_shaders(tc, &EMIT_RUNTIME, &runtime_count) == SHADERS_FAILED || emit_shaders(tc, &EMIT_TESTS, &test_count) == SHADERS_FAILED) {
        host_check_line("wgsl", "\"ok\":0,\"detail\":\"tools/serve or tools/shader does not build, or a .bsl file does not compile (lines above)\"");
        return 1;
    }
    char* dir = cat2(tc->root, "\\out\\test\\wgsl");
    make_dirs(cat2(dir, "\\runtime"));
    make_dirs(cat2(dir, "\\tests"));
    i64 page_len = 0;
    u8* page = read_file(cat2(tc->root, "\\tools\\shader\\wgsl_check.html"), &page_len);
    if (!page || !write_file(cat2(dir, "\\index.html"), page, page_len)) fail_json("write_failed", slashes_forward(cat2(dir, "\\index.html")));
    static const char* const wgsl_ext[] = { ".wgsl", 0 };
    sbuf list = sb_make(4096);
    i32 files = 0;
    for (i32 set = 0; set < 2; set++) {
        char* items[256];
        path_list found = { items, 0, 256 };
        list_files(&found, cat2(tc->root, set == 0 ? "\\out\\gen\\shaders\\wgsl" : "\\out\\gen\\test_shaders\\wgsl"), wgsl_ext);
        sort_paths(&found);
        for (i32 i = 0; i < found.count; i++) {
            const char* sub = set == 0 ? "runtime" : "tests";
            i64 len = 0;
            u8* text = read_file(found.items[i], &len);
            if (!text || !write_file(cat3(dir, "\\", cat3(sub, "\\", path_name(found.items[i]))), text, len)) fail_json("write_failed", slashes_forward(dir));
            sb_put(&list, sub); sb_put_char(&list, '/'); sb_put(&list, path_name(found.items[i])); sb_put_char(&list, '\n');
            files++;
        }
    }
    if (!write_file(cat2(dir, "\\list.txt"), list.buf, list.len)) fail_json("write_failed", slashes_forward(cat2(dir, "\\list.txt")));
    char* input_path = cat2(dir, "\\input.txt");
    if (!write_file(input_path, "", 0)) fail_json("write_failed", slashes_forward(input_path));
    static char out[64 * 1024];
    const char* args[7] = { serve_exe, dir, "--control", "--browser", "edge", "--timeout", "90" };
    i32 code = run_process_input(args, 7, input_path, out, (i32)sizeof out);
    i32 valid = 0;
    for (const char* p = out; *p; p++) if (starts_with(p, "{\"wgsl\":") && contains_before_newline(p, "\"ok\":1")) valid++;
    b32 ok = code == 0 && files > 0 && valid == files;
    if (!ok) out_line(cat2("wgsl check output:\n", out));
    sbuf result = sb_make(512);
    sb_put(&result, ok ? "\"ok\":1" : "\"ok\":0");
    sb_put(&result, ",\"files\":"); sb_put_i64(&result, files);
    sb_put(&result, ",\"valid\":"); sb_put_i64(&result, valid);
    if (!ok) { sb_put(&result, ",\"detail\":"); sb_put_json(&result, files == 0 ? "no generated WGSL files" : "a WGSL file failed in Edge (lines above)"); }
    host_check_line("wgsl", result.buf);
    return ok ? 0 : 1;
}

// Apple's Metal compiler from the Metal Developer Tools for Windows (task 3-05, an optional
// test-only component, A-18): BMF_METAL names metal.exe, else the installer's folders under
// Program Files are tried. 0 when it is not installed.
static char* find_metal_tool(void) {
    char* named = env_var("BMF_METAL");
    if (named) return file_exists(named) ? named : 0;
    const char* program_files_vars[2] = { "ProgramFiles", "ProgramFiles(x86)" };
    static const char* const candidates[3] = { "\\Metal Developer Tools\\bin\\metal.exe", "\\Metal Developer Tools\\macos\\bin\\metal.exe",
                                               "\\Metal Developer Tools\\ios\\bin\\metal.exe" };
    for (i32 r = 0; r < 2; r++) {
        char* program_files = env_var(program_files_vars[r]);
        if (!program_files) continue;
        for (i32 c = 0; c < 3; c++) {
            char* path = cat2(program_files, candidates[c]);
            if (file_exists(path)) return path;
        }
    }
    return 0;
}

// Host check `msl_compile` (task 3-05): every MSL file shader.exe generates (out/gen/shaders/msl/
// and out/gen/test_shaders/msl/: the runtime's and the test shaders, the coverage and names
// fixtures included) compiles with Apple's compiler for macOS, Metal 2.3, warnings as errors
// (`metal -std=macos-metal2.3 -Wall -Werror -c F -o out/test/msl/<set>/<name>.air`). Optional
// (A-18): without the Metal Developer Tools for Windows it passes with "skipped" and says so
// (D-04: loud, never silent). One {"host_check":"msl_compile",...} line.
static i32 host_check_msl_compile(const toolchain* tc) {
    i32 runtime_count = 0, test_count = 0;
    if (emit_shaders(tc, &EMIT_RUNTIME, &runtime_count) == SHADERS_FAILED || emit_shaders(tc, &EMIT_TESTS, &test_count) == SHADERS_FAILED) {
        host_check_line("msl_compile", "\"ok\":0,\"detail\":\"tools/shader does not build, or a .bsl file does not compile (lines above)\"");
        return 1;
    }
    static const char* const metal_ext[] = { ".metal", 0 };
    char* items[2][256];
    path_list found[2] = { { items[0], 0, 256 }, { items[1], 0, 256 } };
    list_files(&found[0], cat2(tc->root, "\\out\\gen\\shaders\\msl"), metal_ext);
    list_files(&found[1], cat2(tc->root, "\\out\\gen\\test_shaders\\msl"), metal_ext);
    sort_paths(&found[0]);
    sort_paths(&found[1]);
    i32 files = found[0].count + found[1].count;
    char* metal = find_metal_tool();
    if (!metal) {
        sbuf skip = sb_make(512);
        sb_put(&skip, "\"ok\":1,\"files\":"); sb_put_i64(&skip, files);
        sb_put(&skip, ",\"skipped\":\"no Apple Metal Developer Tools for Windows (metal.exe; install them or set BMF_METAL): the generated MSL is not compiled here (optional, A-18)\"");
        host_check_line("msl_compile", skip.buf);
        return 0;
    }
    i32 compiled = 0;
    for (i32 set = 0; set < 2; set++) {
        char* out_dir = cat2(tc->root, set == 0 ? "\\out\\test\\msl\\runtime" : "\\out\\test\\msl\\tests");
        make_dirs(out_dir);
        for (i32 i = 0; i < found[set].count; i++) {
            char* air = cat3(out_dir, "\\", cat2(shader_name_of(found[set].items[i], ""), ".air"));
            const char* args[8] = { metal, "-std=macos-metal2.3", "-Wall", "-Werror", "-c", found[set].items[i], "-o", air };
            static char output[64 * 1024];
            i32 code = run_process(args, 8, output, (i32)sizeof output);
            if (code == 0) { compiled++; continue; }
            out_line(cat3("msl_compile: ", slashes_forward(found[set].items[i]), " failed:"));
            out_line(output);
        }
    }
    b32 ok = files > 0 && compiled == files;
    sbuf result = sb_make(512);
    sb_put(&result, ok ? "\"ok\":1" : "\"ok\":0");
    sb_put(&result, ",\"files\":"); sb_put_i64(&result, files);
    sb_put(&result, ",\"compiled\":"); sb_put_i64(&result, compiled);
    if (!ok) { sb_put(&result, ",\"detail\":"); sb_put_json(&result, files == 0 ? "no generated MSL files" : "an MSL file does not compile (lines above)"); }
    host_check_line("msl_compile", result.buf);
    return ok ? 0 : 1;
}

// Host check (build test, task 1B-43): web audio plays. games/_assets (a sound every 30 ticks)
// runs windowed in headless Edge for about 5 s in real time; the protocol's `audio` must show
// the Web Audio stream (mode web, 48 kHz) with frames rendered and the sounds played. Underruns
// are reported, not checked: a headless browser does not hold a steady 60 fps.
static i32 host_check_web_audio(const toolchain* tc) {
    const char* serve_exe = serve_tool(tc);
    char* assets = cat2(tc->root, "\\games\\_assets");
    if (!serve_exe || command_wasm(tc, "debug", assets, 0) != 0) {
        host_check_line("web_audio", "\"ok\":0,\"detail\":\"games/_assets or tools/serve does not build\"");
        return 1;
    }
    sbuf script = sb_make(16 * 1024);
    sb_put(&script, "run\n");
    for (i32 i = 0; i < 300; i++) sb_put(&script, "web size\n");
    sb_put(&script, "audio\n");
    char* dir = cat2(tc->root, "\\out\\test\\serve");
    make_dirs(dir);
    char* script_path = cat2(dir, "\\web_audio.txt");
    if (!write_file(script_path, script.buf, script.len)) fail_json("write_failed", slashes_forward(script_path));
    static char out[256 * 1024];
    const char* args[7] = { serve_exe, cat2(tc->root, "\\out\\_assets\\wasm-debug"), "--control", "--browser", "edge", "--timeout", "90" };
    i32 code = run_process_input(args, 7, script_path, out, (i32)sizeof out);
    const char* line = 0;
    for (const char* p = out; *p; p++) if (starts_with(p, "{\"ok\":1,\"mode\":")) { line = p; break; }
    b32 ok = code == 0 && line && starts_with(line, "{\"ok\":1,\"mode\":\"web\",\"device_rate\":48000,");
    i64 plays = 0, underruns = -1;
    if (line) {
        for (const char* p = line; *p && *p != '\n'; p++) {
            if (starts_with(p, "\"plays\":")) { plays = 0; for (const char* q = p + 8; *q >= '0' && *q <= '9'; q++) plays = plays * 10 + (*q - '0'); }
            if (starts_with(p, "\"underruns\":")) { underruns = 0; for (const char* q = p + 12; *q >= '0' && *q <= '9'; q++) underruns = underruns * 10 + (*q - '0'); }
        }
    }
    ok = ok && plays >= 5;
    if (!ok) out_line(cat2("web_audio check, output:\n", out));
    sbuf result = sb_make(256);
    sb_put(&result, ok ? "\"ok\":1" : "\"ok\":0");
    sb_put(&result, ",\"plays\":"); sb_put_i64(&result, plays);
    sb_put(&result, ",\"underruns\":"); sb_put_i64(&result, underruns);
    host_check_line("web_audio", result.buf);
    return ok ? 0 : 1;
}

// The value of `"key":"` in captured output, up to the closing quote ("" when missing).
static char* music_check_string(const char* out, const char* key) {
    char* marker = cat3("\"", key, "\":\"");
    i32 m = cstr_len(marker);
    for (const char* p = out; *p; p++) {
        if (!starts_with(p, marker)) continue;
        sbuf value = sb_make(64);
        for (const char* q = p + m; *q && *q != '"' && *q != '\n'; q++) { char c[2] = { *q, 0 }; sb_put(&value, c); }
        return value.buf;
    }
    return cat2("", "");
}

// Host check (build test, task 2-30): the music decoder gives the same samples on win64 and wasm.
// games/_assets' music (id 2, music/loop.wav: stored as ADPCM in the pak) is exported with the
// protocol's `audio export` by the native debug exe (headless) and by the debug wasm build in
// headless Edge (serve --control); the decoded samples' hash must be the same on both and equal
// MUSIC_CHECK_HASH, the hash of the integer decoder's output pinned when the codec was written
// (re-pin it only when loop.wav or the encoder changes, and say so). Re-pinned 2026-12-02 from
// f6134f874d353939: that value came from a pak baked before 2-30's final encoder (the baker's
// up-to-date check did not cover the baker itself; it now hashes bake.exe too).
static const char MUSIC_CHECK_HASH[] = "ac20637de4300a6f";
static i32 host_check_music_codec(const toolchain* tc) {
    const char* serve_exe = serve_tool(tc);
    char* assets = cat2(tc->root, "\\games\\_assets");
    if (!serve_exe || command_win64(tc, "debug", assets, 0) != 0 || command_wasm(tc, "debug", assets, 0) != 0) {
        host_check_line("music_codec", "\"ok\":0,\"detail\":\"games/_assets or tools/serve does not build\"");
        return 1;
    }
    char* dir = cat2(tc->root, "\\out\\test\\serve");
    make_dirs(dir);
    static const char native_script[] = "audio export 2 out/test/serve/music_native.wav\nquit\n";
    static const char web_script[] = "audio export 2 out/test/serve/music_web.wav\nquit\n";
    char* native_path = cat2(dir, "\\music_native.txt");
    char* web_path = cat2(dir, "\\music_web.txt");
    if (!write_file(native_path, native_script, cstr_len(native_script))) fail_json("write_failed", slashes_forward(native_path));
    if (!write_file(web_path, web_script, cstr_len(web_script))) fail_json("write_failed", slashes_forward(web_path));
    static char native_out[64 * 1024], web_out[256 * 1024];
    const char* native_args[3] = { cat2(tc->root, "\\out\\_assets\\win64-debug\\game.exe"), "--headless", "--control" };
    i32 native_code = run_process_input(native_args, 3, native_path, native_out, (i32)sizeof native_out);
    const char* web_args[9] = { serve_exe, cat2(tc->root, "\\out\\_assets\\wasm-debug"), "--control", "--browser", "edge", "--timeout", "90", "--", "--headless" };
    i32 web_code = run_process_input(web_args, 9, web_path, web_out, (i32)sizeof web_out);
    char* native_hash = music_check_string(native_out, "pcm_hash");
    char* web_hash = music_check_string(web_out, "pcm_hash");
    char* native_codec = music_check_string(native_out, "codec");
    char* web_codec = music_check_string(web_out, "codec");
    b32 ok = native_code == 0 && web_code == 0 && cstr_eq(native_codec, "adpcm4") && cstr_eq(web_codec, "adpcm4") &&
             cstr_eq(native_hash, MUSIC_CHECK_HASH) && cstr_eq(web_hash, MUSIC_CHECK_HASH);
    if (!ok) out_line(cat3(cat2("music_codec check, native output:\n", native_out), "\nweb output:\n", web_out));
    sbuf result = sb_make(512);
    sb_put(&result, ok ? "\"ok\":1" : "\"ok\":0");
    sb_put(&result, ",\"native\":"); sb_put_json(&result, native_hash);
    sb_put(&result, ",\"wasm\":"); sb_put_json(&result, web_hash);
    sb_put(&result, ",\"expected\":"); sb_put_json(&result, MUSIC_CHECK_HASH);
    host_check_line("music_codec", result.buf);
    return ok ? 0 : 1;
}

// The `"gpu":{...}` object of the `index`-th (0-based) profile report in captured output, up to
// the end of its line ("" when missing).
static char* gpu_check_object(const char* out, i32 index) {
    for (const char* p = out; *p; p++) {
        if (!starts_with(p, "\"gpu\":{")) continue;
        if (index-- > 0) continue;
        sbuf object = sb_make(1024);
        for (const char* q = p; *q && *q != '\n' && *q != '\r'; q++) { char c[2] = { *q, 0 }; sb_put(&object, c); }
        return object.buf;
    }
    return cat2("", "");
}

// The whole number after the first `"key":` at or after `after` in `text`; -1 when missing.
static i64 gpu_check_int(const char* text, const char* after, const char* key) {
    const char* p = text;
    if (after[0]) { while (*p && !starts_with(p, after)) p++; }
    char* marker = cat3("\"", key, "\":");
    for (; *p; p++) {
        if (!starts_with(p, marker)) continue;
        i64 v = 0;
        const char* q = p + cstr_len(marker);
        if (*q < '0' || *q > '9') return -1;
        for (; *q >= '0' && *q <= '9'; q++) v = v * 10 + (*q - '0');
        return v;
    }
    return -1;
}

// Host check (build test, task 2-40): `profile` reports GPU pass times. games/hello natively
// (win64 debug, headless: WARP) and in headless Edge (wasm debug through serve --control: WebGPU
// on SwiftShader): `profile 30` must time all 30 frames' "core.frame" pass (a p50 of at least
// 1 us: WARP and SwiftShader take hundreds), a `shot` then shows
// as one "core.capture" pass, and with --no-gpu the report says "unavailable" with the reason. On
// the web, when the device has no timestamp-query (`web gpu` says), the report must say
// "unavailable" instead; and `profile 100` must time all 100 frames (task 2-06: the protocol
// spreads it over animation frames in chunks of 32, each once no frame is in flight; before, one
// synchronous burst kept at most 64 in flight and timed 46 to 64 of them on SwiftShader). The web
// shot's frame may be dropped (SwiftShader falls behind the page's fast idle frames), which its
// window must then report. Vulkan (task 3-15): the native script again with `--gpu vulkan
// --hardware-gpu` must report the same shape ("backend":"vulkan", all 30 frames timed, the shot's
// core.capture pass); a machine that cannot start Vulkan skips that part loudly ("vulkan":"skipped").
static i32 host_check_gpu_timing(const toolchain* tc) {
    char* hello = cat2(tc->root, "\\games\\hello");
    const char* serve_exe = serve_tool(tc);
    if (!serve_exe || command_win64(tc, "debug", hello, 0) != 0 || command_wasm(tc, "debug", hello, 0) != 0) {
        host_check_line("gpu_timing", "\"ok\":0,\"detail\":\"games/hello or tools/serve does not build\"");
        return 1;
    }
    char* dir = cat2(tc->root, "\\out\\test\\serve");
    make_dirs(dir);
    static const char native_script[] = "step 5\nprofile 30\nshot out/test/serve/gpu_timing_native.png\nprofile 0\nquit\n";
    static const char vulkan_script[] = "step 5\nprofile 30\nshot out/test/serve/gpu_timing_vulkan.png\nprofile 0\nquit\n";
    static const char null_script[] = "profile 3\nquit\n";
    static const char web_script[] = "step 5\nprofile 30\nshot out/test/serve/gpu_timing_web.png\nprofile 0\nprofile 100\nweb gpu\nquit\n";
    char* native_path = cat2(dir, "\\gpu_timing_native.txt");
    char* null_path = cat2(dir, "\\gpu_timing_null.txt");
    char* web_path = cat2(dir, "\\gpu_timing_web.txt");
    char* vulkan_path = cat2(dir, "\\gpu_timing_vulkan.txt");
    if (!write_file(vulkan_path, vulkan_script, cstr_len(vulkan_script))) fail_json("write_failed", slashes_forward(vulkan_path));
    if (!write_file(native_path, native_script, cstr_len(native_script))) fail_json("write_failed", slashes_forward(native_path));
    if (!write_file(null_path, null_script, cstr_len(null_script))) fail_json("write_failed", slashes_forward(null_path));
    if (!write_file(web_path, web_script, cstr_len(web_script))) fail_json("write_failed", slashes_forward(web_path));
    static char native_out[64 * 1024], null_out[16 * 1024], web_out[256 * 1024];
    char* exe = cat2(tc->root, "\\out\\hello\\win64-debug\\game.exe");
    const char* native_args[3] = { exe, "--headless", "--control" };
    i32 native_code = run_process_input(native_args, 3, native_path, native_out, (i32)sizeof native_out);
    const char* null_args[4] = { exe, "--headless", "--control", "--no-gpu" };
    i32 null_code = run_process_input(null_args, 4, null_path, null_out, (i32)sizeof null_out);
    static char vulkan_out[64 * 1024];
    const char* vulkan_args[6] = { exe, "--headless", "--control", "--gpu", "vulkan", "--hardware-gpu" };
    i32 vulkan_code = run_process_input(vulkan_args, 6, vulkan_path, vulkan_out, (i32)sizeof vulkan_out);
    const char* web_args[9] = { serve_exe, cat2(tc->root, "\\out\\hello\\wasm-debug"), "--control", "--browser", "edge", "--timeout", "120", "--", "--headless" };
    i32 web_code = run_process_input(web_args, 9, web_path, web_out, (i32)sizeof web_out);

    sbuf problems = sb_make(1024);
    // Native (WARP): every frame timed, then the shot's pass.
    char* frames = gpu_check_object(native_out, 0);
    char* shot = gpu_check_object(native_out, 1);
    if (native_code != 0 || !starts_with(frames, "\"gpu\":{\"status\":\"ok\",\"backend\":\"d3d11\",") || gpu_check_int(frames, "", "frames") != 30 ||
        gpu_check_int(frames, "\"core.frame\"", "calls") != 30 || gpu_check_int(frames, "\"core.frame\"", "p50_us") <= 0 ||
        gpu_check_int(shot, "\"core.capture\"", "calls") != 1)
        sb_put(&problems, "native: not every frame timed, or no core.capture pass; ");
    if (null_code != 0 || !cstr_eq(gpu_check_object(null_out, 0), "\"gpu\":{\"status\":\"unavailable\",\"backend\":\"null\",\"reason\":\"the null backend has no GPU (--no-gpu, or no device)\"}}"))
        sb_put(&problems, "--no-gpu: not unavailable; ");
    // Vulkan (task 3-15): the same shape from timestamp queries.
    b32 vulkan_skipped = vulkan_code != 0 && contains(vulkan_out, "gpu_backend_unavailable");
    char* vulkan_frames = gpu_check_object(vulkan_out, 0);
    char* vulkan_shot = gpu_check_object(vulkan_out, 1);
    if (!vulkan_skipped && (vulkan_code != 0 || !starts_with(vulkan_frames, "\"gpu\":{\"status\":\"ok\",\"backend\":\"vulkan\",") ||
                            gpu_check_int(vulkan_frames, "", "frames") != 30 || gpu_check_int(vulkan_frames, "\"core.frame\"", "calls") != 30 ||
                            gpu_check_int(vulkan_frames, "\"core.frame\"", "p50_us") <= 0 || gpu_check_int(vulkan_shot, "\"core.capture\"", "calls") != 1))
        sb_put(&problems, "vulkan: not every frame timed, or no core.capture pass; ");
    // Web: what the device has decides what the report must say.
    b32 web_feature = 0;
    for (const char* p = web_out; *p && !web_feature; p++) web_feature = starts_with(p, "\"timestamp_device\":true");
    char* web_frames = gpu_check_object(web_out, 0);
    char* web_shot = gpu_check_object(web_out, 1);
    char* web_burst = gpu_check_object(web_out, 2);
    if (web_code != 0) sb_put(&problems, "web: exit code; ");
    else if (web_feature) {
        if (!starts_with(web_frames, "\"gpu\":{\"status\":\"ok\",\"backend\":\"webgpu\",") || gpu_check_int(web_frames, "", "frames") != 30 ||
            gpu_check_int(web_frames, "\"core.frame\"", "calls") != 30 || gpu_check_int(web_frames, "\"core.frame\"", "p50_us") <= 0 ||
            (gpu_check_int(web_shot, "\"core.capture\"", "calls") != 1 && gpu_check_int(web_shot, "", "dropped") < 1) ||
            gpu_check_int(web_burst, "", "frames") != 100 || gpu_check_int(web_burst, "", "dropped") != 0 ||
            gpu_check_int(web_burst, "\"core.frame\"", "calls") != 100)
            sb_put(&problems, "web: not every frame timed, no core.capture pass, or the 100-frame profile did not time all 100; ");
    } else if (!starts_with(web_frames, "\"gpu\":{\"status\":\"unavailable\",\"backend\":\"webgpu\",\"reason\":\"the WebGPU device has no timestamp-query feature\"}")) {
        sb_put(&problems, "web: no timestamp-query, but the report does not say unavailable; ");
    }
    if (problems.len) out_line(cat3(cat3("gpu_timing check, native output:\n", native_out, "\n--no-gpu output:\n"), null_out,
                                    cat3("\nweb output:\n", web_out, cat2("\nvulkan output:\n", vulkan_out))));
    sbuf result = sb_make(4096);
    sb_put(&result, problems.len ? "\"ok\":0" : "\"ok\":1");
    sb_put(&result, ",\"native\":"); sb_put_json(&result, frames);
    sb_put(&result, ",\"vulkan\":");
    if (vulkan_skipped) sb_put_json(&result, "skipped: this machine cannot start Vulkan");
    else sb_put_json(&result, vulkan_frames);
    sb_put(&result, ",\"web_timestamp_query\":"); sb_put(&result, web_feature ? "true" : "false");
    sb_put(&result, ",\"web\":"); sb_put_json(&result, web_frames);
    sb_put(&result, ",\"web_burst_frames\":"); sb_put_i64(&result, gpu_check_int(web_burst, "", "frames"));
    if (problems.len) { sb_put(&result, ",\"detail\":"); sb_put_json(&result, problems.buf); }
    host_check_line("gpu_timing", result.buf);
    return problems.len ? 1 : 0;
}

// Host check (build test): games/hello builds for wasm in debug and release, importing nothing but
// env.memory and the declared JS functions (the 1B-40 acceptance, kept checked).
static i32 host_check_wasm(const toolchain* tc) {
    char* hello = cat2(tc->root, "\\games\\hello");
    i32 failed = 0;
    if (command_wasm(tc, "debug", hello, 0) != 0) failed = 1;
    if (command_wasm(tc, "release", hello, 0) != 0) failed = 1;
    host_check_line("wasm", failed ? "\"ok\":0,\"detail\":\"games/hello does not build for wasm or imports undeclared functions (build lines above)\""
                                   : "\"ok\":1,\"games\":[\"hello\"],\"configs\":[\"debug\",\"release\"]");
    return failed;
}

// Builds (debug, or release with BMF_AGENT=1) every folder under <root>\games and <root>\tests\bench
// that has a game.c and `marker` (the tests folder or perf.budget); only the folder named `only`
// when it is not 0. Returns 0 when all succeeded.
static i32 build_scene_dirs(const toolchain* tc, const char* marker, b32 release_agent, const char* only) {
    const char* parents[2] = { "\\games", "\\tests\\bench" };
    i32 code = 0;
    for (i32 p = 0; p < 2; p++) {
        char* parent = cat2(tc->root, parents[p]);
        char* names[64];
        i32 count = list_subdirs(parent, names, 64);
        for (i32 i = 0; i < count; i++) {
            if (only && !cstr_eq(names[i], only)) continue;
            char* dir = cat3(parent, "\\", names[i]);
            char* marked = cat3(dir, "\\", marker);
            if (!dir_exists(marked) && !file_exists(marked)) continue;
            if (!file_exists(cat2(dir, "\\game.c"))) continue;
            if (command_win64(tc, release_agent ? "release" : "debug", dir, release_agent) != 0) code = 1;
        }
    }
    return code;
}

// Cross-platform determinism gate (task 1B-46, D-18, D-36): every golden replay recorded natively
// (games/*/tests and tests/bench/*/tests, *.bmfr) must verify on wasm too: `--replay F --verify`
// in headless Edge (release wasm with the agent tools, serve --test), checking every checkpoint
// hash of the native recording. One line per replay, `golden.<game>.<replay>.wasm`, then a
// summary. Runs with the golden phase; `filter` selects by substring like the native goldens.
// golden.<game>.<replay file without .bmfr><suffix> (suffix ".wasm", or ".linux" for task 3-23)
static char* golden_gate_name(const char* game, const char* replay_path, const char* suffix) {
    char* name = cat3("golden.", game, cat2(".", path_name(replay_path)));
    name[cstr_len(name) - 5] = 0;
    return cat2(name, suffix);
}

// The native golden phase's filter rule: no filter, or a substring of the test name. The filter
// `golden.arm64` (task 3-36) selects exactly the arm64 gates' tests (.arm64_emu and
// .arm64_android_emu) and nothing else.
static b32 golden_gate_selected(const char* filter, const char* test_name) {
    if (filter && cstr_eq(filter, "golden.arm64")) return cstr_ends_with(test_name, ".arm64_emu") || cstr_ends_with(test_name, ".arm64_android_emu");
    if (!filter || !filter[0] || cstr_eq(filter, "golden")) return 1;
    for (const char* c = test_name; *c; c++) if (starts_with(c, filter)) return 1;
    return 0;
}

static i32 golden_wasm_gate(const toolchain* tc, const char* filter) {
    const char* serve_exe = serve_tool(tc);
    if (!serve_exe) { out_line("{\"wasm_goldens\":\"failed\",\"reason\":\"tools/serve does not compile\"}"); return 1; }
    const char* parents[2] = { "\\games", "\\tests\\bench" };
    i32 total = 0, passed = 0;
    i64 started = elapsed_ms();
    static char out[64 * 1024];
    for (i32 p = 0; p < 2; p++) {
        char* parent = cat2(tc->root, parents[p]);
        char* names[64];
        i32 count = list_subdirs(parent, names, 64);
        for (i32 g = 0; g < count; g++) {
            char* dir = cat3(parent, "\\", names[g]);
            char* tests = cat2(dir, "\\tests");
            static const char* const bmfr[] = { ".bmfr", 0 };
            char* items[64];
            path_list replays = { items, 0, 64 };
            if (!dir_exists(tests) || !file_exists(cat2(dir, "\\game.c"))) continue;
            list_files(&replays, tests, bmfr);
            sort_paths(&replays);
            b32 wanted = 0;
            for (i32 r = 0; r < replays.count && !wanted; r++) wanted = golden_gate_selected(filter, golden_gate_name(names[g], replays.items[r], ".wasm"));
            if (!wanted) continue;
            if (command_wasm(tc, "release", dir, 1) != 0) { total++; continue; }
            char* web_dir = cat3(tc->root, "\\out\\", cat2(names[g], "\\wasm-release-agent"));
            make_dirs(cat2(web_dir, "\\tests"));
            for (i32 r = 0; r < replays.count; r++) {
                const char* file = path_name(replays.items[r]);
                char* test_name = golden_gate_name(names[g], replays.items[r], ".wasm");
                if (!golden_gate_selected(filter, test_name)) continue;
                i64 len = 0;
                u8* data = read_file(replays.items[r], &len);
                if (!data || !write_file(cat3(web_dir, "\\tests\\", file), data, len)) fail_json("write_failed", slashes_forward(web_dir));
                const char* args[12] = { serve_exe, web_dir, "--test", "--browser", "edge", "--timeout", "600", "--",
                                         "--replay", cat2("tests/", file), "--verify", "--headless" };
                i64 t0 = elapsed_ms();
                i32 code = run_process_input(args, 12, 0, out, (i32)sizeof out);
                total++;
                if (code == 0) passed++;
                sbuf line = sb_make(4096);
                sb_put(&line, "{\"test\":"); sb_put_json(&line, test_name);
                sb_put(&line, code == 0 ? ",\"ok\":1" : ",\"ok\":0"); sb_put(&line, ",\"ms\":"); sb_put_i64(&line, elapsed_ms() - t0);
                if (code != 0) {
                    sb_put(&line, ",\"exit\":"); sb_put_i64(&line, code);
                    sb_put(&line, ",\"output\":");
                    i32 n = cstr_len(out);
                    sb_put_json(&line, n > 3000 ? out + n - 3000 : out);
                }
                sb_put(&line, "}");
                out_line(line.buf);
            }
        }
    }
    sbuf sum = sb_make(256);
    sb_put(&sum, "{\"wasm_goldens\":"); sb_put_i64(&sum, total); sb_put(&sum, ",\"passed\":"); sb_put_i64(&sum, passed);
    sb_put(&sum, ",\"failed\":"); sb_put_i64(&sum, total - passed); sb_put(&sum, ",\"ms\":"); sb_put_i64(&sum, elapsed_ms() - started); sb_put(&sum, "}");
    out_line(sum.buf);
    return total == passed ? 0 : 1;
}

// Appends `s` to b as one single-quoted sh word ('it'\''s').
static void sh_quote(sbuf* b, const char* s) {
    sb_put_char(b, '\'');
    for (; *s; s++) { if (*s == '\'') sb_put(b, "'\\''"); else sb_put_char(b, *s); }
    sb_put_char(b, '\'');
}

// The output of a gate script that verified replays one after another (the .linux, .arm64_emu and
// .arm64_android_emu gates): `@@ <test> <exit> <ms>` per replay in the order of tests[0..queued),
// the run's last output lines after a failing one, `@@ end` last. Prints one {"test":...} line per
// queued test (the ones the script never reached as "not run: <runner> stopped (exit <code>)")
// and returns how many passed. `output` is modified while it is read and restored.
static i32 gate_report(char* output, char** tests, i32 queued, i32 code, const char* runner) {
    i32 reported = 0, passed = 0;
    b32 ended = 0;
    for (char* line = output; *line && !ended;) {
        char* end = line;
        while (*end && *end != '\n') end++;
        char saved = *end;
        *end = 0;
        if (starts_with(line, "@@ end")) ended = 1;
        else if (starts_with(line, "@@ ") && reported < queued) {
            char* name_end = line + 3;
            while (*name_end && *name_end != ' ') name_end++;
            i32 exit_code = 0, ms = 0;
            char* c = *name_end ? name_end + 1 : name_end;
            b32 negative = *c == '-';
            if (negative) c++;
            while (*c >= '0' && *c <= '9') exit_code = exit_code * 10 + (*c++ - '0');
            if (*c == ' ') c++;
            while (*c >= '0' && *c <= '9') ms = ms * 10 + (*c++ - '0');
            b32 ok = exit_code == 0 && !negative && (i64)(name_end - line - 3) == cstr_len(tests[reported]) && starts_with(line + 3, tests[reported]);
            sbuf result = sb_make(8192);
            sb_put(&result, "{\"test\":"); sb_put_json(&result, tests[reported]);
            sb_put(&result, ok ? ",\"ok\":1" : ",\"ok\":0"); sb_put(&result, ",\"ms\":"); sb_put_i64(&result, ms);
            if (!ok) {
                // Its output: the lines up to the next @@ line.
                char* tail = saved ? end + 1 : end;
                char* stop = tail;
                while (*stop && !starts_with(stop, "@@ ")) { while (*stop && *stop != '\n') stop++; if (*stop) stop++; }
                char kept = *stop;
                *stop = 0;
                sb_put(&result, ",\"exit\":"); sb_put_i64(&result, negative ? -exit_code : exit_code);
                sb_put(&result, ",\"output\":"); sb_put_json(&result, tail);
                *stop = kept;
            }
            sb_put(&result, "}");
            out_line(result.buf);
            passed += ok ? 1 : 0;
            reported++;
        }
        *end = saved;
        line = *end ? end + 1 : end;
    }
    for (i32 i = reported; i < queued; i++) {   // the script died before these
        sbuf result = sb_make(8192);
        sb_put(&result, "{\"test\":"); sb_put_json(&result, tests[i]); sb_put(&result, ",\"ok\":0,\"ms\":0,\"detail\":\"not run: ");
        sb_put(&result, runner); sb_put(&result, " stopped (exit "); sb_put_i64(&result, code); sb_put(&result, ")\",\"output\":");
        i32 n = cstr_len(output);
        sb_put_json(&result, n > 3000 ? output + n - 3000 : output);
        sb_put(&result, "}");
        out_line(result.buf);
    }
    return passed;
}

// Linux determinism gate (task 3-23, D-18, D-36): every golden replay recorded natively must verify
// on Linux too, with the native recording's checkpoint hashes: `game --replay F --verify --no-gpu`
// of the linux64 release build with the agent tools (out/<g>/linux64-release-agent, built here),
// in WSL. One wsl.exe call runs a generated script (out/test/linux_golden/run.sh) that verifies
// every selected replay straight from /mnt/c and prints `@@ <test> <exit> <ms>` per replay (then
// the run's last output lines when it failed) and `@@ end`: a wsl.exe start costs about 170 ms,
// and copying the binaries and replays into the Linux file system first saved only about 0.5 s
// of 3 s (measured 2026-12-05: 77 replays from /mnt/c 3.0..3.3 s, copied 0.3..0.5 s plus
// 2.3 s), so 9P access does not dominate and the files are not copied. One line per replay,
// `golden.<game>.<replay>.linux`, then `{"linux_goldens":N,...}`. Without WSL or the distro it
// passes with "skipped" (D-04: loud). `filter` selects like the native goldens.
// `build apple-check` (task 3-42): everything the owner runs on a Mac with one command (O-9; nothing
// here runs a Mach-O). Builds the macOS unit-test runner (out/test/macos-debug/test) and the macOS
// release --agent bundle of every scene with golden replays (games/*, tests/bench/*), then writes
// out/test/apple_check/run.sh. On the Mac, from a copy of the framework folder (out/ included):
// `sh out/test/apple_check/run.sh`. It runs the unit tests and verifies every replay (`--replay F
// --verify --no-gpu`, the D-18 gate) natively, then again under `arch -x86_64` (Rosetta, or an
// Intel Mac's own slice) when that runs; one `@@ <name> <exit code>` line per replay (the .linux
// gate's format, names golden.<g>.<replay>.macos_native / .macos_x86_64), the runner's summary
// lines, then (task 3-43) every game's golden shots rendered on Metal against the d3d11 goldens
// (`test --golden-macos`), and a last line `apple_check replays passed P failed F, unit tests
// native exit E1 x86_64 exit E2, Metal shots exit E3`.
static i32 command_apple_check(const toolchain* tc) {
    sbuf problems = sb_make(4096);
    i64 runner_bytes = 0;
    const char* runner = apple_test_runner(tc, &runner_bytes, &problems);
    const char* parents[2] = { "\\games", "\\tests\\bench" };
    sbuf script = sb_make(64 * 1024);
    sb_put(&script, "#!/bin/sh\n# Generated by build.c (`build apple-check`, task 3-42): run on a Mac from the framework folder:\n"
                    "#   sh out/test/apple_check/run.sh\n# Unit tests and every golden replay, natively and under arch -x86_64.\n"
                    "cd \"$(dirname \"$0\")/../../..\" || exit 2\npassed=0\nfailed=0\n"
                    "v() {\n    out=$($1 \"$3\" --replay \"$4\" --verify --no-gpu 2>&1)\n    code=$?\n    echo \"@@ $2 $code\"\n"
                    "    if [ $code -eq 0 ]; then passed=$((passed + 1)); else failed=$((failed + 1)); printf '%s\\n' \"$out\" | tail -n 12; fi\n}\n"
                    "u() {\n    $1 out/test/macos-debug/test > \"out/test/apple_check/unit_$2.txt\" 2>&1\n    code=$?\n"
                    "    grep '\"ok\":0' \"out/test/apple_check/unit_$2.txt\"\n    tail -n 1 \"out/test/apple_check/unit_$2.txt\"\n    return $code\n}\n"
                    "native=env\nx86=\"arch -x86_64\"\n$x86 /usr/bin/true 2>/dev/null || x86=\"\"\n"
                    "u $native native; unit_native=$?\nunit_x86=skipped\nif [ -n \"$x86\" ]; then u \"$x86\" x86_64; unit_x86=$?; fi\n");
    i32 scenes = 0, replays = 0, build_failed = 0;
    for (i32 p = 0; p < 2; p++) {
        char* parent = cat2(tc->root, parents[p]);
        char* names[64];
        i32 count = list_subdirs(parent, names, 64);
        for (i32 g = 0; g < count; g++) {
            char* dir = cat3(parent, "\\", names[g]);
            char* items[64];
            path_list list = { items, 0, 64 };
            static const char* const bmfr[] = { ".bmfr", 0 };
            if (!dir_exists(cat2(dir, "\\tests")) || !file_exists(cat2(dir, "\\game.c"))) continue;
            list_files(&list, cat2(dir, "\\tests"), bmfr);
            sort_paths(&list);
            if (list.count == 0) continue;
            scenes++;
            if (command_apple(tc, 0, "release", dir, 1) != 0) { build_failed++; sb_put(&problems, cat3(names[g], ": the macOS release --agent build failed (line above)", "; ")); continue; }
            char* exe = cat3("out/", names[g], cat3("/macos-release-agent/", names[g], ".app/Contents/MacOS/game"));
            char* relative_dir = cat2(p == 0 ? "games/" : "tests/bench/", names[g]);
            for (i32 a = 0; a < 2; a++) {
                if (a == 1) sb_put(&script, "if [ -n \"$x86\" ]; then\n");
                for (i32 r = 0; r < list.count; r++) {
                    sb_put(&script, a == 0 ? "v $native " : "    v \"$x86\" ");
                    sh_quote(&script, golden_gate_name(names[g], list.items[r], a == 0 ? ".macos_native" : ".macos_x86_64"));
                    sb_put(&script, " "); sh_quote(&script, exe);
                    sb_put(&script, " "); sh_quote(&script, cat3(relative_dir, "/tests/", path_name(list.items[r]))); sb_put(&script, "\n");
                    if (a == 0) replays++;
                }
                if (a == 1) sb_put(&script, "fi\n");
            }
        }
    }
    // Task 3-43: every game's golden shots rendered on Metal by its bundle, at the parity tolerance
    // against the d3d11 goldens (`test --golden-macos`, golden.c; the actual and diff images of a
    // failure land in out/test/golden/).
    sb_put(&script, "out/test/macos-debug/test --golden-macos > out/test/apple_check/shots.txt 2>&1\nshots=$?\n"
                    "grep '\"ok\":0' out/test/apple_check/shots.txt\ntail -n 1 out/test/apple_check/shots.txt\n");
    sb_put(&script, "echo \"apple_check replays passed $passed failed $failed, unit tests native exit $unit_native x86_64 exit $unit_x86, Metal shots exit $shots\"\n"
                    "[ $failed -eq 0 ] && [ \"$unit_native\" = 0 ] && { [ \"$unit_x86\" = 0 ] || [ \"$unit_x86\" = skipped ]; } && [ $shots -eq 0 ]\n");
    char* dir = cat2(tc->root, "\\out\\test\\apple_check");
    make_dirs(dir);
    if (!write_file(cat2(dir, "\\run.sh"), script.buf, script.len)) fail_json("write_failed", slashes_forward(dir));
    sbuf b = sb_make(4096);
    sb_put(&b, "{\"apple_check\":"); sb_put(&b, problems.len ? "\"fail\"" : "\"ok\"");
    sb_put(&b, ",\"scenes\":"); sb_put_i64(&b, scenes);
    sb_put(&b, ",\"replays\":"); sb_put_i64(&b, replays);
    sb_put(&b, ",\"build_failed\":"); sb_put_i64(&b, build_failed);
    sb_put(&b, ",\"test_runner_bytes\":"); sb_put_i64(&b, runner ? runner_bytes : 0);
    sb_put(&b, ",\"script\":"); sb_put_json(&b, slashes_forward(cat2(dir, "\\run.sh")));
    sb_put(&b, ",\"on_the_mac\":\"sh out/test/apple_check/run.sh\"");
    if (problems.len) { sb_put(&b, ",\"detail\":"); sb_put_json(&b, problems.buf); }
    sb_put(&b, "}");
    out_line(b.buf);
    return problems.len ? 1 : 0;
}

// `build ios-check` (task 3-45): the owner's command for an iPhone (O-9; nothing here runs a
// Mach-O or signs for a device). Builds the iOS release --agent bundle of every scene with golden
// replays, copies its replays into the bundle (`<g>.app/replays/`) and writes
// out/test/ios_check/run.sh. On the Mac, from a copy of the framework folder (out/ included), with
// an iPhone connected and trusted: `DEVICE=<udid> IDENTITY="Apple Development: ..." PROFILE=<a
// development .mobileprovision whose App ID covers the bundle ids, e.g. a wildcard>
// [BUNDLE_PREFIX=<reverse domain>] sh out/test/ios_check/run.sh`. Per scene it copies the bundle,
// sets the bundle id (org.bmf.<g>, or <BUNDLE_PREFIX>.<g>), embeds the profile, signs with the
// identity and the profile's entitlements (application-identifier set to the team and the bundle
// id), installs it (`xcrun devicectl device install app`), then starts it once per bundled replay
// (`xcrun devicectl device process launch --console --terminate-existing <id> --replay
// replays/<file> --verify --no-gpu`: the app verifies the replay, prints the verdict and exits; the
// line also reaches the device log through NSLog) and prints the .linux gate's `@@ <name> <0|1>`
// lines (golden.<g>.<replay>.ios) and one summary line.
// Task 3-45a: it also builds the macOS test runner (out/test/macos-debug/test, whose `--ios-bridge`
// mode is the device control bridge: tools/test/ios_bridge.c) and writes
// out/test/ios_check/control.sh: `DEVICE=<udid> sh out/test/ios_check/control.sh <g> [game flags]`
// starts the installed <g> (signed by run.sh) with `--control socket` through `xcrun devicectl
// device process launch --terminate-existing` and relays the shell's stdin and stdout to it over
// usbmuxd (shots copied back with devicectl); `LOCAL=1 sh out/test/ios_check/control.sh <g>` runs
// the macOS release --agent bundle of `build apple-check` with `--control socket` instead and
// connects to it on 127.0.0.1 (the bridge's check without a phone).
static i32 command_ios_check(const toolchain* tc) {
    sbuf problems = sb_make(4096);
    i64 runner_bytes = 0;
    const char* runner = apple_test_runner(tc, &runner_bytes, &problems);   // the bridge (task 3-45a)
    const char* parents[2] = { "\\games", "\\tests\\bench" };
    sbuf script = sb_make(64 * 1024);
    sb_put(&script, "#!/bin/sh\n# Generated by build.c (`build ios-check`, task 3-45): run on a Mac with an iPhone connected, from the framework folder:\n"
                    "#   DEVICE=<udid> IDENTITY=\"Apple Development: <name> (<team>)\" PROFILE=<file>.mobileprovision [BUNDLE_PREFIX=<reverse domain>] sh out/test/ios_check/run.sh\n"
                    "# Signs every scene's iOS bundle with your identity and profile, installs it and verifies every bundled golden replay on the phone.\n"
                    "cd \"$(dirname \"$0\")/../../..\" || exit 2\n"
                    ": \"${DEVICE:?set DEVICE (xcrun devicectl list devices)}\" \"${IDENTITY:?set IDENTITY (security find-identity -v -p codesigning)}\" \"${PROFILE:?set PROFILE (a development .mobileprovision)}\"\n"
                    "work=out/test/ios_check/signed\nrm -rf \"$work\" && mkdir -p \"$work\" || exit 2\n"
                    "security cms -D -i \"$PROFILE\" > \"$work/profile.plist\" || exit 2\n"
                    "team=$(/usr/libexec/PlistBuddy -c 'Print :TeamIdentifier:0' \"$work/profile.plist\") || exit 2\n"
                    "passed=0\nfailed=0\ninstall_failed=0\n"
                    "s() {\n    app=\"$work/$1.app\"\n    rm -rf \"$app\" && cp -R \"$2\" \"$app\" || return 1\n"
                    "    id=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' \"$app/Info.plist\")\n"
                    "    if [ -n \"$BUNDLE_PREFIX\" ]; then id=\"$BUNDLE_PREFIX.${id#org.bmf.}\"; /usr/libexec/PlistBuddy -c \"Set :CFBundleIdentifier $id\" \"$app/Info.plist\"; fi\n"
                    "    cp \"$PROFILE\" \"$app/embedded.mobileprovision\"\n"
                    "    /usr/libexec/PlistBuddy -x -c 'Print :Entitlements' \"$work/profile.plist\" > \"$work/$1.entitlements.plist\"\n"
                    "    /usr/libexec/PlistBuddy -c \"Set :application-identifier $team.$id\" \"$work/$1.entitlements.plist\"\n"
                    "    codesign --force --sign \"$IDENTITY\" --entitlements \"$work/$1.entitlements.plist\" --generate-entitlement-der --timestamp=none \"$app\" > \"$work/$1.sign.txt\" 2>&1 || { tail -n 5 \"$work/$1.sign.txt\"; return 1; }\n"
                    "    xcrun devicectl device install app --device \"$DEVICE\" \"$app\" > \"$work/$1.install.txt\" 2>&1 || { tail -n 5 \"$work/$1.install.txt\"; return 1; }\n"
                    "    echo \"installed $id\"\n}\n"
                    "v() {\n    out=$(xcrun devicectl device process launch --device \"$DEVICE\" --console --terminate-existing \"$2\" --replay \"$3\" --verify --no-gpu 2>&1)\n"
                    "    if printf '%s\\n' \"$out\" | grep -q '\"verify\":\"ok\"'; then code=0; else code=1; fi\n    echo \"@@ $1 $code\"\n"
                    "    if [ $code -eq 0 ]; then passed=$((passed + 1)); else failed=$((failed + 1)); printf '%s\\n' \"$out\" | tail -n 12; fi\n}\n"
                    "bid() { /usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' \"$work/$1.app/Info.plist\"; }\n");
    i32 scenes = 0, replays = 0, build_failed = 0;
    for (i32 p = 0; p < 2; p++) {
        char* parent = cat2(tc->root, parents[p]);
        char* names[64];
        i32 count = list_subdirs(parent, names, 64);
        for (i32 g = 0; g < count; g++) {
            char* dir = cat3(parent, "\\", names[g]);
            char* items[64];
            path_list list = { items, 0, 64 };
            static const char* const bmfr[] = { ".bmfr", 0 };
            if (!dir_exists(cat2(dir, "\\tests")) || !file_exists(cat2(dir, "\\game.c"))) continue;
            list_files(&list, cat2(dir, "\\tests"), bmfr);
            sort_paths(&list);
            if (list.count == 0) continue;
            scenes++;
            if (command_apple(tc, 1, "release", dir, 1) != 0) { build_failed++; sb_put(&problems, cat3(names[g], ": the iOS release --agent build failed (line above)", "; ")); continue; }
            char* app = cat3(tc->root, "\\out\\", cat3(names[g], "\\ios-arm64-release-agent\\", cat2(names[g], ".app")));
            make_dirs(cat2(app, "\\replays"));
            for (i32 r = 0; r < list.count; r++) {
                i64 len = 0;
                u8* data = read_file(list.items[r], &len);
                char* target = cat3(app, "\\replays\\", path_name(list.items[r]));
                if (data) write_if_changed(target, data, len);
                if (!data || !file_exists(target)) sb_put(&problems, cat3("could not copy ", slashes_forward(list.items[r]), " into the bundle; "));
            }
            sb_put(&script, "if s "); sh_quote(&script, names[g]); sb_put(&script, " ");
            sh_quote(&script, cat3("out/", names[g], cat3("/ios-arm64-release-agent/", names[g], ".app"))); sb_put(&script, "; then\n    id=$(bid ");
            sh_quote(&script, names[g]); sb_put(&script, ")\n");
            for (i32 r = 0; r < list.count; r++) {
                sb_put(&script, "    v ");
                sh_quote(&script, golden_gate_name(names[g], list.items[r], ".ios"));
                sb_put(&script, " \"$id\" ");
                sh_quote(&script, cat2("replays/", path_name(list.items[r]))); sb_put(&script, "\n");
                replays++;
            }
            sb_put(&script, "else\n    install_failed=$((install_failed + 1)); failed=$((failed + ");
            sb_put_i64(&script, list.count); sb_put(&script, "))\n    echo \"@@ "); sb_put(&script, names[g]); sb_put(&script, " not signed or installed\"\nfi\n");
        }
    }
    sb_put(&script, "echo \"ios_check replays passed $passed failed $failed, bundles not installed $install_failed\"\n[ $failed -eq 0 ] && [ $install_failed -eq 0 ]\n");
    char* dir = cat2(tc->root, "\\out\\test\\ios_check");
    make_dirs(dir);
    if (!write_file(cat2(dir, "\\run.sh"), script.buf, script.len)) fail_json("write_failed", slashes_forward(dir));
    // Task 3-45a: the control session (see the comment above this function).
    static const char control[] =
        "#!/bin/sh\n# Generated by build.c (`build ios-check`, task 3-45a): an agent session with a game on the iPhone, on the Mac from the framework folder\n"
        "# (after out/test/ios_check/run.sh signed and installed the bundles):\n"
        "#   DEVICE=<udid> sh out/test/ios_check/control.sh <game> [game flags]\n"
        "# Starts the app with --control socket and relays this shell's stdin and stdout to it over usbmuxd (out/test/macos-debug/test --ios-bridge);\n"
        "# `shot PATH` files are copied back to PATH here. LOCAL=1: the macOS release --agent bundle of `build apple-check` on this Mac instead (127.0.0.1).\n"
        "cd \"$(dirname \"$0\")/../../..\" || exit 2\n"
        "game=\"${1:?usage: DEVICE=<udid> sh out/test/ios_check/control.sh <game> [game flags]}\"\nshift\n"
        "if [ -n \"$LOCAL\" ]; then\n"
        "    exe=\"out/$game/macos-release-agent/$game.app/Contents/MacOS/game\"\n"
        "    [ -x \"$exe\" ] || { echo \"{\\\"bridge\\\":\\\"error\\\",\\\"error\\\":\\\"not_built\\\",\\\"detail\\\":\\\"$exe is missing: run build apple-check on the PC and copy out/ again\\\"}\" >&2; exit 3; }\n"
        "    \"$exe\" --control socket \"$@\" > out/test/ios_check/control_local.txt 2>&1 < /dev/null &\n"
        "    exec out/test/macos-debug/test --ios-bridge \"$game\" --local\nfi\n"
        ": \"${DEVICE:?set DEVICE (xcrun devicectl list devices)}\"\n"
        "app=\"out/test/ios_check/signed/$game.app\"\n"
        "[ -d \"$app\" ] || { echo \"{\\\"bridge\\\":\\\"error\\\",\\\"error\\\":\\\"not_installed\\\",\\\"detail\\\":\\\"$app is missing: run out/test/ios_check/run.sh first\\\"}\" >&2; exit 3; }\n"
        "id=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' \"$app/Info.plist\") || exit 3\n"
        "xcrun devicectl device process launch --device \"$DEVICE\" --terminate-existing \"$id\" --control socket \"$@\" > out/test/ios_check/control_launch.txt 2>&1 < /dev/null ||\n"
        "    { tail -n 5 out/test/ios_check/control_launch.txt >&2; exit 3; }\n"
        "exec out/test/macos-debug/test --ios-bridge \"$game\" --device \"$DEVICE\" --bundle-id \"$id\"\n";
    if (!write_file(cat2(dir, "\\control.sh"), control, (i64)sizeof control - 1)) fail_json("write_failed", slashes_forward(dir));
    sbuf b = sb_make(4096);
    sb_put(&b, "{\"ios_check\":"); sb_put(&b, problems.len ? "\"fail\"" : "\"ok\"");
    sb_put(&b, ",\"scenes\":"); sb_put_i64(&b, scenes);
    sb_put(&b, ",\"replays\":"); sb_put_i64(&b, replays);
    sb_put(&b, ",\"build_failed\":"); sb_put_i64(&b, build_failed);
    sb_put(&b, ",\"test_runner_bytes\":"); sb_put_i64(&b, runner ? runner_bytes : 0);
    sb_put(&b, ",\"script\":"); sb_put_json(&b, slashes_forward(cat2(dir, "\\run.sh")));
    sb_put(&b, ",\"control\":"); sb_put_json(&b, slashes_forward(cat2(dir, "\\control.sh")));
    sb_put(&b, ",\"on_the_mac\":\"DEVICE=<udid> IDENTITY=<identity> PROFILE=<profile> sh out/test/ios_check/run.sh; DEVICE=<udid> sh out/test/ios_check/control.sh <game>\"");
    if (problems.len) { sb_put(&b, ",\"detail\":"); sb_put_json(&b, problems.buf); }
    sb_put(&b, "}");
    out_line(b.buf);
    return problems.len ? 1 : 0;
}

static i32 golden_linux_gate(const toolchain* tc, const char* filter) {
    const char* parents[2] = { "\\games", "\\tests\\bench" };
    i64 started = elapsed_ms();
    sbuf script = sb_make(64 * 1024);
    sb_put(&script, "#!/bin/sh\n# Generated by build.c (golden phase, the .linux gate, task 3-23): verify each replay, one @@ line each.\n");
    sb_put(&script, "v() {\n    t0=$(date +%s%N)\n    out=$(\"$2\" --replay \"$3\" --verify --no-gpu 2>&1)\n    code=$?\n    t1=$(date +%s%N)\n");
    sb_put(&script, "    echo \"@@ $1 $code $(( (t1 - t0) / 1000000 ))\"\n    [ $code -eq 0 ] || printf '%s\\n' \"$out\" | tail -n 12\n}\n");
    char* tests[256];
    i32 total = 0, passed = 0, build_failed = 0;
    for (i32 p = 0; p < 2; p++) {
        char* parent = cat2(tc->root, parents[p]);
        char* names[64];
        i32 count = list_subdirs(parent, names, 64);
        for (i32 g = 0; g < count; g++) {
            char* dir = cat3(parent, "\\", names[g]);
            char* items[64];
            path_list replays = { items, 0, 64 };
            static const char* const bmfr[] = { ".bmfr", 0 };
            if (!dir_exists(cat2(dir, "\\tests")) || !file_exists(cat2(dir, "\\game.c"))) continue;
            list_files(&replays, cat2(dir, "\\tests"), bmfr);
            sort_paths(&replays);
            b32 wanted = 0;
            for (i32 r = 0; r < replays.count && !wanted; r++) wanted = golden_gate_selected(filter, golden_gate_name(names[g], replays.items[r], ".linux"));
            if (!wanted) continue;
            b32 built = command_linux64(tc, "release", dir, 1) == 0;
            char* exe = wsl_path(cat3(tc->root, "\\out\\", cat2(names[g], "\\linux64-release-agent\\game")));
            for (i32 r = 0; r < replays.count; r++) {
                char* test_name = golden_gate_name(names[g], replays.items[r], ".linux");
                if (!golden_gate_selected(filter, test_name)) continue;
                if (!built) {   // reported now, not run
                    total++;
                    build_failed++;
                    out_line(cat3("{\"test\":\"", test_name, "\",\"ok\":0,\"ms\":0,\"detail\":\"the linux64 release --agent build failed (build line above)\"}"));
                    continue;
                }
                if (total - build_failed >= 256) fail_json("too_many_replays", "the .linux gate runs at most 256 replays");
                tests[total - build_failed] = test_name;
                total++;
                sb_put(&script, "v "); sh_quote(&script, test_name); sb_put(&script, " "); sh_quote(&script, exe);
                sb_put(&script, " "); sh_quote(&script, wsl_path(replays.items[r])); sb_put(&script, "\n");
            }
        }
    }
    sb_put(&script, "echo '@@ end'\n");
    i32 queued = total - build_failed;
    char* dir = cat2(tc->root, "\\out\\test\\linux_golden");
    make_dirs(dir);
    if (!write_file(cat2(dir, "\\run.sh"), script.buf, script.len)) fail_json("write_failed", slashes_forward(dir));
    static char output[1 << 20];
    output[0] = 0;
    i32 code = 0;
    if (queued > 0) {
        const char* args[2] = { "/bin/sh", wsl_path(cat2(dir, "\\run.sh")) };
        sbuf why = sb_make(1024);
        code = wsl_run(args, 2, output, (i32)sizeof output, &why);
        if (code == -2) {
            sbuf skip = sb_make(1024);
            sb_put(&skip, "{\"linux_goldens\":\"skipped\",\"reason\":"); sb_put_json(&skip, why.buf);
            sb_put(&skip, ",\"replays\":"); sb_put_i64(&skip, queued); sb_put(&skip, "}");
            out_line(skip.buf);
            return build_failed ? 1 : 0;
        }
    }
    passed += gate_report(output, tests, queued, code, "the WSL script");   // the @@ lines
    // The golden shots on Linux (task 3-29): every selected golden/d3d11/*.shot rendered by the
    // game's linux64 release --agent build on Vulkan in WSL (lavapipe) and compared with its d3d11
    // golden at the parity tolerance by the linux64 runner (`--golden-linux`, golden.c):
    // golden.<g>.<shot>.linux, counted as "images" in the summary.
    i32 image_run = 0, image_passed = 0, image_build_failed = 0;
    b32 images_wanted = 0;
    for (i32 p = 0; p < 2; p++) {
        char* parent = cat2(tc->root, parents[p]);
        char* names[64];
        i32 count = list_subdirs(parent, names, 64);
        for (i32 g = 0; g < count; g++) {
            char* game_dir = cat3(parent, "\\", names[g]);
            char* items[256];
            path_list shots = { items, 0, 256 };
            static const char* const shot_suffix[] = { ".shot", 0 };
            char* golden_dir = cat2(game_dir, "\\tests\\golden\\d3d11");
            if (!dir_exists(golden_dir) || !file_exists(cat2(game_dir, "\\game.c"))) continue;
            list_files(&shots, golden_dir, shot_suffix);
            b32 wanted = 0;
            for (i32 s = 0; s < shots.count && !wanted; s++) {
                char* shot_name = cat3("golden.", names[g], cat2(".", path_name(shots.items[s])));
                shot_name[cstr_len(shot_name) - 5] = 0;   // without ".shot"
                wanted = golden_gate_selected(filter, cat2(shot_name, ".linux"));
            }
            if (!wanted) continue;
            images_wanted = 1;
            if (command_linux64(tc, "release", game_dir, 1) != 0) image_build_failed++;   // the runner reports its shots as not built
        }
    }
    sbuf image_why = sb_make(1024);
    b32 images_skipped = 0;
    if (images_wanted) {
        build_status runner_status;
        const char* runner = linux_test_runner(tc, &runner_status);
        if (!runner) {
            image_run++;
            out_line("{\"test\":\"golden.linux_images\",\"ok\":0,\"ms\":0,\"detail\":\"the linux64 test runner does not build (lines above)\"}");
        } else {
            const char* image_filter = !filter || cstr_eq(filter, "golden") ? "" : filter;
            images_skipped = linux_runner_mode(tc, runner, "--golden-linux", image_filter, &image_run, &image_passed, &image_why) == -2;
            if (images_skipped) {
                sbuf skip = sb_make(1024);
                sb_put(&skip, "{\"linux_golden_images\":\"skipped\",\"reason\":"); sb_put_json(&skip, image_why.buf); sb_put(&skip, "}");
                out_line(skip.buf);
            }
        }
    }
    sbuf sum = sb_make(256);
    sb_put(&sum, "{\"linux_goldens\":"); sb_put_i64(&sum, total); sb_put(&sum, ",\"passed\":"); sb_put_i64(&sum, passed);
    sb_put(&sum, ",\"failed\":"); sb_put_i64(&sum, total - passed);
    sb_put(&sum, ",\"images\":"); sb_put_i64(&sum, image_run); sb_put(&sum, ",\"images_passed\":"); sb_put_i64(&sum, image_passed);
    if (image_build_failed) { sb_put(&sum, ",\"image_builds_failed\":"); sb_put_i64(&sum, image_build_failed); }
    sb_put(&sum, ",\"distro\":"); sb_put_json(&sum, wsl_distro());
    sb_put(&sum, ",\"ms\":"); sb_put_i64(&sum, elapsed_ms() - started); sb_put(&sum, "}");
    out_line(sum.buf);
    return total == passed && image_run == image_passed && !image_build_failed ? 0 : 1;
}

// arm64 determinism pre-gate under emulation (task 3-36, A-18; not the D-18 gate, which is a
// phone and a Mac): every golden replay recorded natively verifies with the native recording's
// checkpoint hashes on the linux-arm64 release --agent build (out/<g>/linux-arm64-release-agent,
// built here) under qemu-aarch64 user mode in WSL: `qemu-aarch64 -L <sysroot> game --replay F
// --verify --no-gpu`, one line per replay `golden.<game>.<replay>.arm64_emu`, then
// {"arm64_emu_goldens":N,...}. qemu executes arm64 instructions with IEEE semantics, FPCR
// included, so FMA contraction, NEON paths and arm64 codegen differences fail here. It needs O-7's
// packages in WSL: qemu-user (qemu-aarch64 on PATH, or BMF_QEMU_AARCH64 = its WSL path) and an
// aarch64 glibc for the loader (libc6-arm64-cross: /usr/aarch64-linux-gnu, or BMF_AARCH64_SYSROOT
// = a WSL folder holding lib/ld-linux-aarch64.so.1). Without them, or without WSL, it passes with
// "skipped" and the reason (D-04: loud), before building anything. `filter` selects like the
// native goldens; `golden.arm64` selects the arm64 gates only.
static i32 golden_arm64_emu_gate(const toolchain* tc, const char* filter) {
    const char* parents[2] = { "\\games", "\\tests\\bench" };
    i64 started = elapsed_ms();
    i32 selected = 0;
    for (i32 p = 0; p < 2; p++) {
        char* parent = cat2(tc->root, parents[p]);
        char* names[64];
        i32 count = list_subdirs(parent, names, 64);
        for (i32 g = 0; g < count; g++) {
            char* dir = cat3(parent, "\\", names[g]);
            char* items[64];
            path_list replays = { items, 0, 64 };
            static const char* const bmfr[] = { ".bmfr", 0 };
            if (!dir_exists(cat2(dir, "\\tests")) || !file_exists(cat2(dir, "\\game.c"))) continue;
            list_files(&replays, cat2(dir, "\\tests"), bmfr);
            for (i32 r = 0; r < replays.count; r++) selected += golden_gate_selected(filter, golden_gate_name(names[g], replays.items[r], ".arm64_emu")) ? 1 : 0;
        }
    }
    if (selected == 0) {
        out_line("{\"arm64_emu_goldens\":0,\"passed\":0,\"failed\":0,\"detail\":\"the filter selects no .arm64_emu replay\"}");
        return 0;
    }
    // The emulator and the aarch64 loader, found in WSL before any build.
    char* dir = cat2(tc->root, "\\out\\test\\arm64_emu");
    make_dirs(dir);
    char* qemu_override = env_var("BMF_QEMU_AARCH64");
    char* sysroot_override = env_var("BMF_AARCH64_SYSROOT");
    sbuf probe = sb_make(4096);
    sb_put(&probe, "#!/bin/sh\n# Generated by build.c (golden phase, the .arm64_emu gate, task 3-36): find qemu-aarch64 and an aarch64 glibc.\nq=");
    sh_quote(&probe, qemu_override ? qemu_override : "");
    sb_put(&probe, "\n[ -n \"$q\" ] || q=$(command -v qemu-aarch64 || command -v qemu-aarch64-static)\n");
    sb_put(&probe, "if [ -z \"$q\" ] || [ ! -x \"$q\" ]; then echo \"@@ skip no executable qemu-aarch64 in WSL${q:+ (BMF_QEMU_AARCH64: $q)} (O-7: sudo apt install qemu-user libc6-arm64-cross)\"; exit 0; fi\nl=");
    sh_quote(&probe, sysroot_override ? sysroot_override : "");
    sb_put(&probe, "\nif [ -z \"$l\" ]; then\n    if [ -e /usr/aarch64-linux-gnu/lib/ld-linux-aarch64.so.1 ]; then l=/usr/aarch64-linux-gnu\n");
    sb_put(&probe, "    elif [ -e /lib/ld-linux-aarch64.so.1 ]; then l=/\n    fi\nfi\n");
    sb_put(&probe, "if [ -z \"$l\" ] || [ ! -e \"$l/lib/ld-linux-aarch64.so.1\" ]; then echo \"@@ skip $q is there, but no aarch64 glibc for its -L (O-7: sudo apt install libc6-arm64-cross; or BMF_AARCH64_SYSROOT)\"; exit 0; fi\n");
    sb_put(&probe, "echo \"@@ qemu $q $l\"\n");
    if (!write_file(cat2(dir, "\\probe.sh"), probe.buf, probe.len)) fail_json("write_failed", slashes_forward(dir));
    static char output[1 << 20];
    output[0] = 0;
    sbuf why = sb_make(1024);
    const char* probe_args[2] = { "/bin/sh", wsl_path(cat2(dir, "\\probe.sh")) };
    i32 probe_code = wsl_run(probe_args, 2, output, (i32)sizeof output, &why);
    char* qemu = 0;
    char* sysroot = 0;
    if (probe_code != -2) {   // -2: WSL itself is missing, and `why` says so
        char* found = 0;
        for (char* c = output; *c; c++) if ((c == output || c[-1] == '\n') && starts_with(c, "@@ ")) { found = c + 3; break; }
        for (char* c = found; c && *c; c++) if (*c == '\n' || *c == '\r') { *c = 0; break; }
        if (found && starts_with(found, "qemu ")) {
            qemu = found + 5;
            char* space = qemu;
            while (*space && *space != ' ') space++;
            if (*space) { *space = 0; sysroot = space + 1; }
        }
        if (!qemu || !sysroot || !sysroot[0]) {
            why.len = 0;
            why.buf[0] = 0;
            sb_put(&why, found && starts_with(found, "skip ") ? found + 5 : cat2("the WSL probe printed no result: ", output));
            qemu = 0;
        }
    }
    if (!qemu) {
        sbuf skip = sb_make(2048);
        sb_put(&skip, "{\"arm64_emu_goldens\":\"skipped\",\"reason\":"); sb_put_json(&skip, why.buf);
        sb_put(&skip, ",\"replays\":"); sb_put_i64(&skip, selected); sb_put(&skip, "}");
        out_line(skip.buf);
        return 0;
    }
    qemu = cat2(qemu, "");
    sysroot = cat2(sysroot, "");
    // Build each scene, then one script verifies every selected replay (as the .linux gate).
    sbuf script = sb_make(64 * 1024);
    sb_put(&script, "#!/bin/sh\n# Generated by build.c (golden phase, the .arm64_emu gate, task 3-36): verify each replay under qemu-aarch64, one @@ line each.\nq=");
    sh_quote(&script, qemu); sb_put(&script, "\nl="); sh_quote(&script, sysroot);
    sb_put(&script, "\nv() {\n    t0=$(date +%s%N)\n    out=$(\"$q\" -L \"$l\" \"$2\" --replay \"$3\" --verify --no-gpu 2>&1)\n    code=$?\n    t1=$(date +%s%N)\n");
    sb_put(&script, "    echo \"@@ $1 $code $(( (t1 - t0) / 1000000 ))\"\n    [ $code -eq 0 ] || printf '%s\\n' \"$out\" | tail -n 12\n}\n");
    char* tests[256];
    i32 total = 0, passed = 0, build_failed = 0;
    for (i32 p = 0; p < 2; p++) {
        char* parent = cat2(tc->root, parents[p]);
        char* names[64];
        i32 count = list_subdirs(parent, names, 64);
        for (i32 g = 0; g < count; g++) {
            char* game_dir = cat3(parent, "\\", names[g]);
            char* items[64];
            path_list replays = { items, 0, 64 };
            static const char* const bmfr[] = { ".bmfr", 0 };
            if (!dir_exists(cat2(game_dir, "\\tests")) || !file_exists(cat2(game_dir, "\\game.c"))) continue;
            list_files(&replays, cat2(game_dir, "\\tests"), bmfr);
            sort_paths(&replays);
            b32 wanted = 0;
            for (i32 r = 0; r < replays.count && !wanted; r++) wanted = golden_gate_selected(filter, golden_gate_name(names[g], replays.items[r], ".arm64_emu"));
            if (!wanted) continue;
            b32 built = command_linux(tc, TARGET_LINUX_ARM64, "release", game_dir, 1) == 0;
            char* exe = wsl_path(cat3(tc->root, "\\out\\", cat2(names[g], "\\linux-arm64-release-agent\\game")));
            for (i32 r = 0; r < replays.count; r++) {
                char* test_name = golden_gate_name(names[g], replays.items[r], ".arm64_emu");
                if (!golden_gate_selected(filter, test_name)) continue;
                if (!built) {
                    total++;
                    build_failed++;
                    out_line(cat3("{\"test\":\"", test_name, "\",\"ok\":0,\"ms\":0,\"detail\":\"the linux-arm64 release --agent build failed (build line above)\"}"));
                    continue;
                }
                if (total - build_failed >= 256) fail_json("too_many_replays", "the .arm64_emu gate runs at most 256 replays");
                tests[total - build_failed] = test_name;
                total++;
                sb_put(&script, "v "); sh_quote(&script, test_name); sb_put(&script, " "); sh_quote(&script, exe);
                sb_put(&script, " "); sh_quote(&script, wsl_path(replays.items[r])); sb_put(&script, "\n");
            }
        }
    }
    sb_put(&script, "echo '@@ end'\n");
    i32 queued = total - build_failed;
    if (!write_file(cat2(dir, "\\run.sh"), script.buf, script.len)) fail_json("write_failed", slashes_forward(dir));
    output[0] = 0;
    i32 code = 0;
    if (queued > 0) {
        const char* args[2] = { "/bin/sh", wsl_path(cat2(dir, "\\run.sh")) };
        code = wsl_run(args, 2, output, (i32)sizeof output, &why);
    }
    passed += gate_report(output, tests, queued, code, "the WSL script");
    sbuf sum = sb_make(1024);
    sb_put(&sum, "{\"arm64_emu_goldens\":"); sb_put_i64(&sum, total); sb_put(&sum, ",\"passed\":"); sb_put_i64(&sum, passed);
    sb_put(&sum, ",\"failed\":"); sb_put_i64(&sum, total - passed);
    sb_put(&sum, ",\"qemu\":"); sb_put_json(&sum, qemu); sb_put(&sum, ",\"sysroot\":"); sb_put_json(&sum, sysroot);
    sb_put(&sum, ",\"ms\":"); sb_put_i64(&sum, elapsed_ms() - started); sb_put(&sum, "}");
    out_line(sum.buf);
    return total == passed ? 0 : 1;
}

// The arm64 gate's second transport (task 3-36; docs/decisions.md 2026-12-06): the same replays on
// an Android device through adb, verified by the android-arm64 release --agent runner `game`
// (`golden.<game>.<replay>.arm64_android_emu`, then {"arm64_android_goldens":N,...}). It is meant
// for the Android emulator's x86_64 system images, which run arm64 code through ndk_translation:
// binary translation on an x86_64 CPU, not an arm64 CPU, so what it proves is limited (measured in
// task 3-36, tools/test/README.md); on a phone the same command is 3-37's determinism gate path.
// Only on request, since an emulator boot takes minutes: the filter must contain "arm64" and
// select the test (`build test golden.arm64`: every arm64 gate test), never a plain `build test`
// or `build test golden`. adb comes from bridge_find_adb (BMF_ADB, the SDK, PATH) and picks the
// device as adb does (ANDROID_SERIAL when several are attached). No adb, no device or a device
// without arm64-v8a: "skipped" with the reason (D-04), before building. Each selected scene's
// runner, pak and replays are staged in out/test/arm64_android/<g>/, pushed with one `adb push`
// to /data/local/tmp/bmf_gate/ and verified by one generated script through `adb shell`.
static i32 golden_arm64_android_gate(const toolchain* tc, const char* filter) {
    if (!filter || !contains(filter, "arm64")) {   // on request only
        out_line("{\"arm64_android_goldens\":\"skipped\",\"reason\":\"on request only: build test golden.arm64 (or a filter naming arm64 that selects .arm64_android_emu tests) with an emulator or phone on adb\"}");
        return 0;
    }
    const char* parents[2] = { "\\games", "\\tests\\bench" };
    i64 started = elapsed_ms();
    i32 selected = 0;
    for (i32 p = 0; p < 2; p++) {
        char* parent = cat2(tc->root, parents[p]);
        char* names[64];
        i32 count = list_subdirs(parent, names, 64);
        for (i32 g = 0; g < count; g++) {
            char* dir = cat3(parent, "\\", names[g]);
            char* items[64];
            path_list replays = { items, 0, 64 };
            static const char* const bmfr[] = { ".bmfr", 0 };
            if (!dir_exists(cat2(dir, "\\tests")) || !file_exists(cat2(dir, "\\game.c"))) continue;
            list_files(&replays, cat2(dir, "\\tests"), bmfr);
            for (i32 r = 0; r < replays.count; r++) selected += golden_gate_selected(filter, golden_gate_name(names[g], replays.items[r], ".arm64_android_emu")) ? 1 : 0;
        }
    }
    if (selected == 0) return 0;
    static char capture[1 << 20];
    const char* adb = bridge_find_adb();
    char* reason = 0;
    char* abi = "";
    char* kind = "device";
    char* bridge_lib = "";
    if (!adb) reason = "no adb.exe (install the Android SDK platform tools, docs/setup.md 7a, or set BMF_ADB)";
    else {
        const char* state_args[2] = { adb, "get-state" };
        capture[0] = 0;
        if (run_process(state_args, 2, capture, (i32)sizeof capture) != 0 || !starts_with(capture, "device")) {
            for (char* c = capture; *c; c++) if (*c == '\r' || *c == '\n') *c = ' ';
            reason = cat2("no adb device (start an emulator or attach a phone, docs/setup.md 7a; ANDROID_SERIAL picks one of several): ", capture);
        } else {
            const char* prop_args[3] = { adb, "shell", "getprop ro.product.cpu.abilist; getprop ro.boot.qemu; getprop ro.kernel.qemu; getprop ro.dalvik.vm.native.bridge" };
            capture[0] = 0;
            run_process(prop_args, 3, capture, (i32)sizeof capture);
            char* lines[4] = { "", "", "", "" };
            i32 line_count = 0;
            for (char* c = capture; *c && line_count < 4;) {
                char* end = c;
                while (*end && *end != '\n') end++;
                char saved = *end;
                *end = 0;
                for (char* r = c; *r; r++) if (*r == '\r') *r = 0;
                lines[line_count++] = cat2(c, "");
                if (!saved) break;
                c = end + 1;
            }
            abi = lines[0];
            if (cstr_eq(lines[1], "1") || cstr_eq(lines[2], "1")) kind = "emulator";
            bridge_lib = lines[3];
            if (!contains(abi, "arm64-v8a")) reason = cat3("the adb device runs no arm64 code (ro.product.cpu.abilist \"", abi, "\")");
        }
    }
    if (reason) {
        sbuf skip = sb_make(2048);
        sb_put(&skip, "{\"arm64_android_goldens\":\"skipped\",\"reason\":"); sb_put_json(&skip, reason);
        sb_put(&skip, ",\"replays\":"); sb_put_i64(&skip, selected); sb_put(&skip, "}");
        out_line(skip.buf);
        return 0;
    }
    // Stage: out/test/arm64_android/<g>/{game, game.pak, tests/*.bmfr} and run.sh.
    char* stage = cat2(tc->root, "\\out\\test\\arm64_android");
    if (dir_exists(stage) && !delete_tree(stage)) fail_json("delete_failed", slashes_forward(stage));
    make_dirs(stage);
    const char* device_dir = "/data/local/tmp/bmf_gate";
    sbuf script = sb_make(64 * 1024);
    sb_put(&script, "# Generated by build.c (golden phase, the .arm64_android_emu gate, task 3-36): verify each replay, one @@ line each.\ncd ");
    sh_quote(&script, device_dir); sb_put(&script, " || exit 3\n");
    // Milliseconds as the last 9 digits of the epoch time in ms: Android's mksh does 32-bit
    // arithmetic, so the nanosecond difference of the Linux script overflows there.
    sb_put(&script, "ms() { t=$(date +%s%N); t=${t%??????}; echo ${t#????}; }\n");
    sb_put(&script, "v() {\n    t0=$(ms)\n    out=$(cd \"$2\" && ./game --replay \"tests/$3\" --verify --no-gpu 2>&1)\n    code=$?\n    t1=$(ms)\n");
    sb_put(&script, "    echo \"@@ $1 $code $(( t1 - t0 ))\"\n    [ $code -eq 0 ] || printf '%s\\n' \"$out\" | tail -n 12\n}\n");
    char* tests[256];
    i32 total = 0, passed = 0, build_failed = 0;
    for (i32 p = 0; p < 2; p++) {
        char* parent = cat2(tc->root, parents[p]);
        char* names[64];
        i32 count = list_subdirs(parent, names, 64);
        for (i32 g = 0; g < count; g++) {
            char* game_dir = cat3(parent, "\\", names[g]);
            char* items[64];
            path_list replays = { items, 0, 64 };
            static const char* const bmfr[] = { ".bmfr", 0 };
            if (!dir_exists(cat2(game_dir, "\\tests")) || !file_exists(cat2(game_dir, "\\game.c"))) continue;
            list_files(&replays, cat2(game_dir, "\\tests"), bmfr);
            sort_paths(&replays);
            b32 wanted = 0;
            for (i32 r = 0; r < replays.count && !wanted; r++) wanted = golden_gate_selected(filter, golden_gate_name(names[g], replays.items[r], ".arm64_android_emu"));
            if (!wanted) continue;
            b32 built = command_android(tc, "release", game_dir, 1) == 0;
            char* out_dir = cat3(tc->root, "\\out\\", cat2(names[g], "\\android-arm64-release-agent"));
            char* game_stage = cat3(stage, "\\", names[g]);
            if (built) {
                make_dirs(cat2(game_stage, "\\tests"));
                const char* copies[2] = { "\\game", "\\game.pak" };
                for (i32 k = 0; k < 2; k++) {
                    i64 len = 0;
                    u8* data = file_exists(cat2(out_dir, copies[k])) ? read_file(cat2(out_dir, copies[k]), &len) : 0;
                    if (data && !write_file(cat2(game_stage, copies[k]), data, len)) fail_json("write_failed", slashes_forward(game_stage));
                }
                sb_put(&script, "chmod 755 "); sh_quote(&script, cat2(names[g], "/game")); sb_put(&script, "\n");
            }
            for (i32 r = 0; r < replays.count; r++) {
                char* test_name = golden_gate_name(names[g], replays.items[r], ".arm64_android_emu");
                if (!golden_gate_selected(filter, test_name)) continue;
                if (!built) {
                    total++;
                    build_failed++;
                    out_line(cat3("{\"test\":\"", test_name, "\",\"ok\":0,\"ms\":0,\"detail\":\"the android-arm64 release --agent build failed (build line above)\"}"));
                    continue;
                }
                if (total - build_failed >= 256) fail_json("too_many_replays", "the .arm64_android_emu gate runs at most 256 replays");
                i64 len = 0;
                u8* data = read_file(replays.items[r], &len);
                const char* file = path_name(replays.items[r]);
                if (!data || !write_file(cat3(game_stage, "\\tests\\", file), data, len)) fail_json("write_failed", slashes_forward(game_stage));
                tests[total - build_failed] = test_name;
                total++;
                sb_put(&script, "v "); sh_quote(&script, test_name); sb_put(&script, " "); sh_quote(&script, names[g]);
                sb_put(&script, " "); sh_quote(&script, file); sb_put(&script, "\n");
            }
        }
    }
    sb_put(&script, "echo '@@ end'\n");
    i32 queued = total - build_failed;
    if (!write_file(cat2(stage, "\\run.sh"), script.buf, script.len)) fail_json("write_failed", slashes_forward(stage));
    capture[0] = 0;
    i32 code = 0;
    if (queued > 0) {
        const char* clear_args[4] = { adb, "shell", "rm", cat2("-rf ", device_dir) };
        run_process(clear_args, 4, capture, (i32)sizeof capture);
        const char* push_args[4] = { adb, "push", stage, device_dir };
        capture[0] = 0;
        code = run_process(push_args, 4, capture, (i32)sizeof capture);
        if (code == 0) {
            const char* run_args[4] = { adb, "shell", "sh", cat2(device_dir, "/run.sh") };
            capture[0] = 0;
            code = run_process(run_args, 4, capture, (i32)sizeof capture);
        }
    }
    passed += gate_report(capture, tests, queued, code, "adb shell (or adb push)");
    sbuf sum = sb_make(1024);
    sb_put(&sum, "{\"arm64_android_goldens\":"); sb_put_i64(&sum, total); sb_put(&sum, ",\"passed\":"); sb_put_i64(&sum, passed);
    sb_put(&sum, ",\"failed\":"); sb_put_i64(&sum, total - passed);
    sb_put(&sum, ",\"device\":"); sb_put_json(&sum, kind); sb_put(&sum, ",\"abi\":"); sb_put_json(&sum, abi);
    sb_put(&sum, ",\"native_bridge\":"); sb_put_json(&sum, bridge_lib);
    sb_put(&sum, ",\"ms\":"); sb_put_i64(&sum, elapsed_ms() - started); sb_put(&sum, "}");
    out_line(sum.buf);
    return total == passed ? 0 : 1;
}

// Perf budgets on Linux (task 3-29): every game and bench scene with a perf.budget, built as
// linux64 release --agent, played by the linux64 runner in WSL (`--perf`, tools/test/perf.c:
// `--headless --no-gpu --replay F --profile --size WxH`, the same budgets and repeats as win64),
// one perf.<g>.<replay>.linux line each, then {"linux_perf":N,...} from the runner. Without WSL it
// passes with "skipped" (D-04: loud).
static i32 linux_perf_gate(const toolchain* tc, const char* filter) {
    const char* parents[2] = { "\\games", "\\tests\\bench" };
    for (i32 p = 0; p < 2; p++) {
        char* parent = cat2(tc->root, parents[p]);
        char* names[64];
        i32 count = list_subdirs(parent, names, 64);
        for (i32 i = 0; i < count; i++) {
            char* dir = cat3(parent, "\\", names[i]);
            if (!file_exists(cat2(dir, "\\perf.budget")) || !file_exists(cat2(dir, "\\game.c"))) continue;
            if (command_linux64(tc, "release", dir, 1) != 0) {
                out_line("{\"linux_perf\":\"failed\",\"reason\":\"a linux64 release --agent build failed (build lines above): budgets not run\"}");
                return 1;
            }
        }
    }
    build_status runner_status;
    const char* runner = linux_test_runner(tc, &runner_status);
    if (!runner) {
        out_line("{\"linux_perf\":\"failed\",\"reason\":\"the linux64 test runner does not build (lines above)\"}");
        return 1;
    }
    i32 run = 0, passed = 0;
    sbuf why = sb_make(1024);
    i32 code = linux_runner_mode(tc, runner, "--perf", filter && !cstr_eq(filter, "perf") ? filter : "", &run, &passed, &why);
    if (code == -2) {
        sbuf skip = sb_make(1024);
        sb_put(&skip, "{\"linux_perf\":\"skipped\",\"reason\":"); sb_put_json(&skip, why.buf); sb_put(&skip, "}");
        out_line(skip.buf);
        return 0;
    }
    return code == 0 && run == passed ? 0 : 1;
}

// Which phases `build test [filter]` runs (AGENTS.md "build test [filter]"):
// - no filter: every phase;
// - `unit` or `unit.<text>` (task 2-06): the unit tests only (all, or those whose name contains
//   <text>), no host checks, goldens or perf: the quick loop every agent asked for;
// - a filter starting with `golden` or `lint`: the unit tests it matches and the golden phase;
//   `lint` also runs the `api` host check (bmf.h contracts, API.md, the desc-initializer rule:
//   static, no browsers; 2-60 open issue); with `perf`: the unit tests it matches and the perf
//   phase; none of these runs the other host checks;
// - `host.<name>` (task 3-21, the 3-02 friction entry): only the host check <name> (HOST_CHECKS
//   below), no unit tests, goldens or perf; the test runner is not even built;
//   `host.<name>.<text>` (task 3-91): the same with a filter for that check; only `linux_unit`
//   takes one (the Linux unit tests whose name contains <text>; others refuse it);
// - any other filter: the host checks and the unit tests it matches.
// --update-golden never runs the perf phase.
typedef struct test_phases {
    b32 host;                  // host checks (browsers, other games' builds, the API scan)
    b32 golden;                // games' goldens, the lint, the .linux gate (3-23) and the wasm gate
    b32 perf;                  // perf budgets
    b32 api;                   // the `api` host check (with every host run, and with `lint`)
    b32 unit;                  // the unit-test runner (everything but host.<name>)
    const char* host_only;     // host.<name>: the one host check to run ("" = all of them when host is set)
    const char* unit_filter;   // the unit runner's filter ("" = every unit test)
    const char* host_filter;   // host.<name>.<text>: <text> ("" = none)
} test_phases;

static test_phases test_phases_for(const char* filter, b32 update_golden) {
    test_phases p = { 1, 1, !update_golden, 1, 1, "", "", "" };
    if (!filter || !filter[0]) return p;
    p.unit_filter = filter;
    if (cstr_eq(filter, "unit") || starts_with(filter, "unit.")) {
        p.host = 0; p.golden = 0; p.perf = 0; p.api = 0;
        p.unit_filter = filter[4] ? filter + 5 : "";
        return p;
    }
    if (starts_with(filter, "host.")) {
        p.golden = 0; p.perf = 0; p.api = 0; p.unit = 0;
        char* name = cat2(filter + 5, "");
        for (char* c = name; *c; c++) if (*c == '.') { *c = 0; p.host_filter = c + 1; break; }
        p.host_only = name;
        p.unit_filter = "";
        return p;
    }
    b32 golden = starts_with(filter, "golden") || starts_with(filter, "lint");
    b32 perf = starts_with(filter, "perf");
    p.host = !golden && !perf;
    p.golden = golden;
    p.perf = perf && !update_golden;
    p.api = p.host || starts_with(filter, "lint");
    return p;
}

// Every host check, in the order `build test` runs them; `build test host.<name>` runs one alone
// (task 3-21). A check returns 0 when it passed (a skip is a pass that says so), 1 when it failed;
// `vtable_slots` returns 2 when its probe does not compile (the command stops).
static i32 host_check_test_filter(const toolchain* tc);
static i32 host_check_build_inputs(const toolchain* tc);
static i32 host_check_linux_elf(const toolchain* tc);
static i32 host_check_linux_help(const toolchain* tc);
static i32 host_check_linux_unit(const toolchain* tc);
static i32 host_check_linux_reload(const toolchain* tc);
static i32 host_check_linux_protocol(const toolchain* tc);
static i32 host_check_gpu_backends(const toolchain* tc);
static i32 host_check_android_build(const toolchain* tc);
static i32 host_check_vk_layout(const toolchain* tc);
typedef i32 (*host_check_fn)(const toolchain* tc);
typedef struct host_check_entry { const char* name; host_check_fn run; } host_check_entry;
static const host_check_entry HOST_CHECKS[] = {
    { "test_filter", host_check_test_filter },
    { "build_inputs", host_check_build_inputs },
    { "build_stale", host_check_build_stale },
    { "shader", host_check_shader },
    { "api", host_check_api },
    { "wasm", host_check_wasm },
    { "serve", host_check_serve },
    { "help", host_check_help },
    { "web_input", host_check_web_input },
    { "webgpu", host_check_webgpu },
    { "vulkan", host_check_vulkan },
    { "linux_vulkan", host_check_linux_vulkan },
    { "wgsl", host_check_wgsl },
    { "msl_compile", host_check_msl_compile },
    { "web_audio", host_check_web_audio },
    { "music_codec", host_check_music_codec },
    { "gpu_timing", host_check_gpu_timing },
    { "gpu_backends", host_check_gpu_backends },
    { "linux_elf", host_check_linux_elf },
    { "linux_help", host_check_linux_help },
    { "linux_unit", host_check_linux_unit },
    { "linux_reload", host_check_linux_reload },
    { "dll_copy", host_check_dll_copy },
    { "linux_protocol", host_check_linux_protocol },
    { "linux_control_socket", host_check_linux_control_socket },
    { "android_build", host_check_android_build },
    { "apple_build", host_check_apple_build },
    { "vtable_slots", host_check_vtable_slots },
    { "vk_layout", host_check_vk_layout },
};
enum { HOST_CHECK_COUNT = (i32)(sizeof HOST_CHECKS / sizeof HOST_CHECKS[0]) };

// The HOST_CHECKS entry named `name`, or -1.
static i32 host_check_find(const char* name) {
    for (i32 i = 0; i < HOST_CHECK_COUNT; i++) if (cstr_eq(HOST_CHECKS[i].name, name)) return i;
    return -1;
}

// Host check `test_filter` (task 2-06): the phase rules above on a table of filters, so a change
// that makes `unit` run the browsers again (or a phase filter lose its phase) fails `build test`.
// Since 3-21 also `host.<name>` (one host check, nothing else) and the HOST_CHECKS table itself:
// unique names, and every `host.<name>` case names a check that exists.
static i32 host_check_test_filter(const toolchain* tc) {
    static const struct { const char* filter; b32 update; b32 host, golden, perf, api, unit; const char* host_only; const char* unit_filter; const char* host_filter; } cases[] = {
        { 0,                    0, 1, 1, 1, 1, 1, "",       "",              "" },
        { "",                   0, 1, 1, 1, 1, 1, "",       "",              "" },
        { "unit",               0, 0, 0, 0, 0, 1, "",       "",              "" },
        { "unit.physics.broad", 0, 0, 0, 0, 0, 1, "",       "physics.broad", "" },
        { "unit.draw2d",        1, 0, 0, 0, 0, 1, "",       "draw2d",        "" },
        { "units",              0, 1, 0, 0, 1, 1, "",       "units",         "" },
        { "physics",            0, 1, 0, 0, 1, 1, "",       "physics",       "" },
        { "golden.hello",       0, 0, 1, 0, 0, 1, "",       "golden.hello",  "" },
        { "lint",               0, 0, 1, 0, 1, 1, "",       "lint",          "" },
        { "perf.sprites10k",    0, 0, 0, 1, 0, 1, "",       "perf.sprites10k", "" },
        { 0,                    1, 1, 1, 0, 1, 1, "",       "",              "" },
        { "golden.hello",       1, 0, 1, 0, 0, 1, "",       "golden.hello",  "" },
        { "host.wgsl",          0, 1, 0, 0, 0, 0, "wgsl",   "",              "" },
        { "host.api",           0, 1, 0, 0, 0, 0, "api",    "",              "" },
        { "host.linux_elf",     0, 1, 0, 0, 0, 0, "linux_elf", "",           "" },
        { "host.linux_unit",    0, 1, 0, 0, 0, 0, "linux_unit", "",          "" },
        { "host.linux_unit.platform.audio", 0, 1, 0, 0, 0, 0, "linux_unit", "", "platform.audio" },   // task 3-91
        { "hosts",              0, 1, 0, 0, 1, 1, "",       "hosts",         "" },
    };
    i32 case_count = (i32)(sizeof cases / sizeof cases[0]);
    i32 failed = 0;
    for (i32 i = 0; i < case_count; i++) {
        test_phases p = test_phases_for(cases[i].filter, cases[i].update);
        b32 known = !cases[i].host_only[0] || host_check_find(cases[i].host_only) >= 0;
        if (known && p.host == cases[i].host && p.golden == cases[i].golden && p.perf == cases[i].perf && p.api == cases[i].api && p.unit == cases[i].unit &&
            cstr_eq(p.host_only, cases[i].host_only) && cstr_eq(p.unit_filter, cases[i].unit_filter) && cstr_eq(p.host_filter, cases[i].host_filter)) continue;
        failed++;
        sbuf b = sb_make(512);
        sb_put(&b, "\"ok\":0,\"filter\":"); sb_put_json(&b, cases[i].filter ? cases[i].filter : "(none)");
        sb_put(&b, cases[i].update ? ",\"update_golden\":1" : "");
        sb_put(&b, ",\"host\":"); sb_put_i64(&b, p.host); sb_put(&b, ",\"golden\":"); sb_put_i64(&b, p.golden);
        sb_put(&b, ",\"perf\":"); sb_put_i64(&b, p.perf); sb_put(&b, ",\"api\":"); sb_put_i64(&b, p.api);
        sb_put(&b, ",\"unit\":"); sb_put_i64(&b, p.unit); sb_put(&b, ",\"host_only\":"); sb_put_json(&b, p.host_only);
        if (!known) sb_put(&b, ",\"detail\":\"no host check of that name\"");
        sb_put(&b, ",\"unit_filter\":"); sb_put_json(&b, p.unit_filter);
        sb_put(&b, ",\"host_filter\":"); sb_put_json(&b, p.host_filter);
        host_check_line("test_filter", b.buf);
    }
    for (i32 i = 0; i < HOST_CHECK_COUNT; i++) {
        if (host_check_find(HOST_CHECKS[i].name) == i) continue;
        failed++;
        sbuf b = sb_make(256);
        sb_put(&b, "\"ok\":0,\"detail\":\"two host checks share the name\",\"name\":"); sb_put_json(&b, HOST_CHECKS[i].name);
        host_check_line("test_filter", b.buf);
    }
    if (!failed) {
        sbuf b = sb_make(128);
        sb_put(&b, "\"ok\":1,\"cases\":"); sb_put_i64(&b, case_count); sb_put(&b, ",\"host_checks\":"); sb_put_i64(&b, HOST_CHECK_COUNT);
        host_check_line("test_filter", b.buf);
    }
    return failed ? 1 : 0;
}

static i32 command_test(const toolchain* tc, const char* filter, const char* update_golden, b32 build_only) {
    if (!file_exists(cat2(tc->root, "\\tools\\test\\test_main.c"))) fail_json("no_test_runner", "tools/test/test_main.c does not exist yet (task 1A-08)");
    test_phases phases = test_phases_for(filter, update_golden != 0);
    if (phases.host_only[0] && host_check_find(phases.host_only) < 0) {
        sbuf names = sb_make(1024);
        for (i32 i = 0; i < HOST_CHECK_COUNT; i++) { if (i) sb_put(&names, " "); sb_put(&names, HOST_CHECKS[i].name); }
        fail_json("unknown_host_check", cat3(phases.host_only, " is not a host check; the names: ", names.buf));
    }
    // host.linux_unit.<text> and --build-only (task 3-91): the Linux runner only.
    if (phases.host_filter[0] && !cstr_eq(phases.host_only, "linux_unit"))
        fail_json("host_check_takes_no_filter", cat3("host.", phases.host_only, " takes no .<text>: only host.linux_unit.<text> does (the Linux unit tests whose name contains <text>)"));
    if (build_only && !cstr_eq(phases.host_only, "linux_unit"))
        fail_json("build_only_needs_linux_unit", "--build-only goes with host.linux_unit[.<text>]: it builds and checks the linux64 test runner and prints the command that runs it");
    linux_unit_filter = phases.host_filter;
    linux_unit_build_only = build_only;
    char* out_dir = cat2(tc->root, "\\out\\test\\win64-debug");
    const char* shaders = shaders_step(tc, "test");
    if (!shaders) return 1;
    binary_desc tests = { BIN_TESTS, "tests", 0, 0, cat2(tc->root, "\\out\\gen\\test\\win64-debug"), cat2(out_dir, "\\test.exe"), 0, 0 };
    if (phases.unit) {   // host.<name> runs one host check: the runner is not needed
        build_status s = build_binary(tc, &tests);
        if (s == BUILD_FAILED) {
            sbuf b = sb_make(1024);
            sb_put(&b, "{\"build\":\"fail\",\"target\":\"test\",\"ms\":"); sb_put_i64(&b, elapsed_ms()); sb_put(&b, "}");
            out_line(b.buf);
            return 1;
        }
        sbuf b = sb_make(1024);
        sb_put(&b, "{\"build\":"); sb_put_json(&b, s == BUILD_BUILT ? "ok" : "up_to_date");
        sb_put(&b, ",\"target\":\"test\",\"shaders\":"); sb_put_json(&b, shaders);
        sb_put(&b, ",\"ms\":"); sb_put_i64(&b, elapsed_ms()); sb_put(&b, "}");
        out_line(b.buf);
    }
    // Host checks first (one JSON line each), then the unit tests. A failed host check fails the
    // command but the unit tests still run. A filter for the golden, lint or perf phase skips them
    // (they open browsers and build other games; 2-05 friction: a one-game re-record ran out of
    // memory), and so does `unit[.<text>]` (task 2-06); `host.<name>` runs that one alone (3-21).
    i32 host_failed = 0;
    if (!phases.host) {
        out_line(phases.api ? "{\"host_checks\":\"skipped\",\"reason\":\"the filter selects the lint phase: only the api host check runs\"}"
                 : phases.golden || phases.perf ? "{\"host_checks\":\"skipped\",\"reason\":\"the filter selects the golden, lint or perf phase\"}"
                                              : "{\"host_checks\":\"skipped\",\"reason\":\"unit[.<text>]: the unit tests only\"}");
        if (phases.api) host_failed |= host_check_api(tc) != 0;
    } else {
        for (i32 i = 0; i < HOST_CHECK_COUNT; i++) {
            if (phases.host_only[0] && !cstr_eq(phases.host_only, HOST_CHECKS[i].name)) continue;
            i32 r = HOST_CHECKS[i].run(tc);
            if (r == 2 && cstr_eq(HOST_CHECKS[i].name, "vtable_slots")) {
                sbuf f = sb_make(1024);
                sb_put(&f, "{\"build\":\"fail\",\"target\":\"test\",\"error\":\"vtable_check_compile_failed\",\"ms\":"); sb_put_i64(&f, elapsed_ms()); sb_put(&f, "}");
                out_line(f.buf);
                return 1;
            }
            host_failed |= r != 0;
        }
    }
    if (!phases.unit) {
        sbuf done = sb_make(512);
        sb_put(&done, "{\"unit\":\"skipped\",\"goldens\":\"skipped\",\"perf\":\"skipped\",\"reason\":\"host.<name>: that host check only\",\"host_check\":");
        sb_put_json(&done, phases.host_only); sb_put(&done, ",\"ok\":"); sb_put_i64(&done, !host_failed);
        sb_put(&done, ",\"ms\":"); sb_put_i64(&done, elapsed_ms()); sb_put(&done, "}");
        out_line(done.buf);
        return host_failed ? 1 : 0;
    }
    // The test runner prints one JSON line per test and a final summary line.
    const char* run_args[5];
    i32 run_count = 0;
    run_args[run_count++] = tests.out_file;
    run_args[run_count++] = phases.unit_filter;
    if (!phases.host) run_args[run_count++] = "--no-host-checks";   // tests of host-check output are skipped
    if (update_golden) { run_args[run_count++] = "--update-golden"; run_args[run_count++] = update_golden; }
    i32 code = run_process(run_args, run_count, 0, 0);
    if (code < 0) fail_json("test_runner_failed_to_start", tests.out_file);

    // Goldens: build each game and bench scene that has tests (debug: the protocol and replays),
    // then the runner's golden mode (one JSON line per golden and lint file, then {"goldens":...}).
    i32 golden_code = 0;
    if (phases.golden) {
        // --update-golden <g>[.<scenario>]: build and record only that game (2-10 friction).
        char* update_game = 0;
        if (update_golden) {
            update_game = cat2(update_golden, "");
            for (char* c = update_game; *c; c++) if (*c == '.') { *c = 0; break; }
        }
        if (build_scene_dirs(tc, "tests", 0, update_game) != 0) golden_code = 1;
        const char* golden_args[5];
        i32 golden_count = 0;
        golden_args[golden_count++] = tests.out_file;
        golden_args[golden_count++] = "--golden";
        golden_args[golden_count++] = filter ? filter : "";
        if (update_golden) { golden_args[golden_count++] = "--update-golden"; golden_args[golden_count++] = update_golden; }
        i32 g = run_process(golden_args, golden_count, 0, 0);
        if (g != 0) golden_code = 1;
        if (!update_golden && golden_linux_gate(tc, filter) != 0) golden_code = 1;   // the same replays on Linux in WSL (3-23)
        if (!update_golden && golden_wasm_gate(tc, filter) != 0) golden_code = 1;   // the same replays on wasm (1B-46)
        if (!update_golden && golden_arm64_emu_gate(tc, filter) != 0) golden_code = 1;   // arm64 under qemu-aarch64 in WSL (3-36; skipped without it)
        if (!update_golden && golden_arm64_android_gate(tc, filter) != 0) golden_code = 1;   // arm64 on an adb device, on request only (3-36)
    } else {
        sbuf skip = sb_make(512);
        sb_put(&skip, phases.host || phases.perf ? "{\"goldens\":\"skipped\",\"reason\":\"the filter does not start with golden or lint (golden test names: golden.<game>.<scenario>.<rate>hz[.<label>])\"}"
                                                 : "{\"goldens\":\"skipped\",\"reason\":\"unit[.<text>]: the unit tests only\"}");
        out_line(skip.buf);
    }
    // Perf budgets (task 1A-42): build each game and bench scene that has a perf.budget in release
    // with BMF_AGENT=1, then the runner's perf mode (one JSON line per budgeted replay with the zone
    // breakdown, appended to out/bench/history.jsonl, then {"perf":...}). Not with --update-golden.
    i32 perf_code = 0;
    if (phases.perf) {
        if (build_scene_dirs(tc, "perf.budget", 1, 0) != 0) {
            // Never measure stale binaries from an earlier build.
            perf_code = 1;
            out_line("{\"perf\":\"failed\",\"reason\":\"a release build failed (build lines above): budgets not run\"}");
        } else {
            const char* perf_args[3] = { tests.out_file, "--perf", filter ? filter : "" };
            if (run_process(perf_args, 3, 0, 0) != 0) perf_code = 1;
            if (linux_perf_gate(tc, filter) != 0) perf_code = 1;   // the same budgets on Linux in WSL (3-29)
        }
    } else {
        sbuf skip = sb_make(512);
        sb_put(&skip, update_golden ? "{\"perf\":\"skipped\",\"reason\":\"not with --update-golden\"}"
                      : phases.host || phases.golden ? "{\"perf\":\"skipped\",\"reason\":\"the filter does not start with perf (perf test names: perf.<game>.<replay>)\"}"
                                                     : "{\"perf\":\"skipped\",\"reason\":\"unit[.<text>]: the unit tests only\"}");
        out_line(skip.buf);
    }
    return code == 0 && golden_code == 0 && perf_code == 0 && !host_failed ? 0 : 1;
}

static i32 command_clean(const char* root) {
    char* out = cat2(root, "\\out");
    if (!cstr_ends_with(out, "\\out")) fail_json("clean_refused", out);
    if (dir_exists(out) && !delete_tree(out)) fail_json("clean_failed", cat2(slashes_forward(out), " (a file may be in use)"));
    sbuf b = sb_make(1024);
    sb_put(&b, "{\"build\":\"ok\",\"target\":\"clean\",\"ms\":"); sb_put_i64(&b, elapsed_ms()); sb_put(&b, "}");
    out_line(b.buf);
    return 0;
}

// ================================================================ entry
void build_entry(void) {
    QueryPerformanceFrequency(&ticks_per_second);
    QueryPerformanceCounter(&build_start_ticks);
    arena_base = (u8*)VirtualAlloc(0, (size_t)ARENA_SIZE, WIN32_MEM_RESERVE, WIN32_PAGE_READWRITE);
    if (!arena_base) ExitProcess(1);

    char* argv[64];
    i32 argc = parse_args(argv, 64);
    build_exe_check_fresh(argv, argc);   // task 3-91: re-bootstraps first when build.c or an include changed
    if (argc < 2) usage();
    const char* command = argv[1];

    if (cstr_eq(command, "clean")) {
        WCHAR exe[2048];
        GetModuleFileNameW(0, exe, 2048);
        ExitProcess((u32)command_clean(path_dir(narrow(exe))));
    }
    if (!cstr_eq(command, "win64") && !cstr_eq(command, "wasm") && !cstr_eq(command, "linux64") && !cstr_eq(command, "linux-arm64") && !cstr_eq(command, "android") && !cstr_eq(command, "android-control") && !cstr_eq(command, "macos") && !cstr_eq(command, "ios") && !cstr_eq(command, "apple-check") && !cstr_eq(command, "ios-check") && !cstr_eq(command, "serve") && !cstr_eq(command, "test") && !cstr_eq(command, "shaders") && !cstr_eq(command, "api") && !cstr_eq(command, "bake")) usage();
    toolchain tc = find_toolchain();
    i32 code = 1;
    if (cstr_eq(command, "win64")) {
        b32 agent = argc == 5 && cstr_eq(argv[4], "--agent");
        if (argc != 4 && !agent) usage();
        code = command_win64(&tc, argv[2], argv[3], agent);
    } else if (cstr_eq(command, "linux64")) {
        b32 agent = argc == 5 && cstr_eq(argv[4], "--agent");
        if (argc != 4 && !agent) usage();
        code = command_linux64(&tc, argv[2], argv[3], agent);
    } else if (cstr_eq(command, "linux-arm64")) {   // task 3-36: for the arm64 pre-gate under qemu-aarch64 (.arm64_emu)
        b32 agent = argc == 5 && cstr_eq(argv[4], "--agent");
        if (argc != 4 && !agent) usage();
        code = command_linux(&tc, TARGET_LINUX_ARM64, argv[2], argv[3], agent);
    } else if (cstr_eq(command, "android")) {
        b32 agent = argc == 5 && cstr_eq(argv[4], "--agent");
        if (argc != 4 && !agent) usage();
        code = command_android(&tc, argv[2], argv[3], agent);
    } else if (cstr_eq(command, "apple-check")) {   // task 3-42: the owner's one command on a Mac
        if (argc != 2) usage();
        code = command_apple_check(&tc);
    } else if (cstr_eq(command, "ios-check")) {   // task 3-45: the owner's command for an iPhone
        if (argc != 2) usage();
        code = command_ios_check(&tc);
    } else if (cstr_eq(command, "macos") || cstr_eq(command, "ios")) {   // task 3-40: Mach-O executables and .app bundles
        b32 agent = argc == 5 && cstr_eq(argv[4], "--agent");
        if (argc != 4 && !agent) usage();
        code = command_apple(&tc, cstr_eq(command, "ios"), argv[2], argv[3], agent);
    } else if (cstr_eq(command, "android-control")) {
        // build android-control <game_dir> [--runner | --wsl] [--agent] [--serial S] [-- <game flags>] (task 3-35)
        if (argc < 3) usage();
        bridge_mode mode = BRIDGE_APK;
        b32 agent = 0;
        const char* serial = 0;
        i32 i = 3;
        for (; i < argc && !cstr_eq(argv[i], "--"); i++) {
            if (cstr_eq(argv[i], "--runner")) mode = BRIDGE_RUNNER;
            else if (cstr_eq(argv[i], "--wsl")) mode = BRIDGE_WSL;
            else if (cstr_eq(argv[i], "--agent")) agent = 1;
            else if (cstr_eq(argv[i], "--serial") && i + 1 < argc) serial = argv[++i];
            else usage();
        }
        if (i < argc) i++;   // past "--"
        code = command_android_control(&tc, argv[2], mode, agent, serial, argv + i, argc - i);
    } else if (cstr_eq(command, "serve")) {
        if (argc < 3) usage();
        code = command_serve(&tc, argv[2], argv + 3, argc - 3);
    } else if (cstr_eq(command, "wasm")) {
        b32 agent = argc == 5 && cstr_eq(argv[4], "--agent");
        if (argc != 4 && !agent) usage();
        code = command_wasm(&tc, argv[2], argv[3], agent);
    } else if (cstr_eq(command, "shaders")) {
        if (argc != 2) usage();
        code = command_shaders(&tc);
    } else if (cstr_eq(command, "bake")) {
        b32 force = argc == 4 && cstr_eq(argv[3], "--force");
        if (argc != 3 && !force) usage();
        code = command_bake(&tc, argv[2], force);
    } else if (cstr_eq(command, "api")) {
        if (argc != 2) usage();
        code = command_api(&tc);
    } else if (cstr_eq(command, "test")) {
        const char* filter = 0;
        const char* update_golden = 0;
        b32 build_only = 0;
        for (i32 i = 2; i < argc; i++) {
            if (cstr_eq(argv[i], "--update-golden") && i + 1 < argc) update_golden = argv[++i];
            else if (cstr_eq(argv[i], "--build-only")) build_only = 1;   // task 3-91: host.linux_unit only
            else if (!filter) filter = argv[i];
            else usage();
        }
        code = command_test(&tc, filter, update_golden, build_only);
    } else {
        usage();
    }
    ExitProcess((u32)code);
}
