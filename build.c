// build.c: the bmf build program (SPEC §4, D-12). CRT-free (D-04); built by bootstrap.bat.
//
//   build win64 debug|release <game_dir> [--agent]
//                                          runtime exe (+ game.dll in debug) in out/<game>/win64-<config>/;
//                                          --agent: release with BMF_AGENT=1 in win64-release-agent/
//   build shaders                          shaders/d3d11/*.hlsl to out/gen/shaders_d3d11.h (also run
//                                          first by win64 and test when shader files changed)
//   build test [filter] [--update-golden NAME]
//                                          host checks (skipped when the filter starts with golden,
//                                          lint or perf; vtable slots vs SDK headers; the public header:
//                                          contract comments, games compile with bmf.h alone plus their
//                                          baked assets.h, a misspelled asset id does not, no
//                                          positional bmf_*_desc initializer in a game), then
//                                          build and run the unit-test runner (out/test/win64-debug/),
//                                          then build every game that has a tests/ folder (win64 debug)
//                                          and run the golden tests and the lint (test.exe --golden,
//                                          tools/test/golden.c) unless a filter excludes them (a filter
//                                          runs them only when it starts with "golden" or "lint").
//                                          --update-golden NAME rewrites the selected goldens. Bench
//                                          scenes (tests/bench/*) are built and checked like games. Then
//                                          the perf budgets (test.exe --perf, tools/test/perf.c) of every
//                                          folder with a perf.budget, built with --agent (a filter runs
//                                          them only when it starts with "perf").
//                                          `build test unit[.<text>]`: the unit tests only (all, or
//                                          those whose name contains <text>): no host checks,
//                                          goldens or perf (task 2-06; rules in test_phases_for)
//   build bake <game_dir> [--force]        assets/ to out/gen/<game>/game.pak + assets.h with
//                                          out/tools/win64-debug/bake.exe (tools/bake; built first when
//                                          its sources changed); skipped when the inputs are unchanged.
//                                          `build win64` bakes first for a game with an assets/ folder
//                                          and copies game.pak next to game.exe
//   build api                              API.md and the module files (API-physics.md, API-texgen.md, API-audio.md, API-simd.md) from src/bmf.h (contract-comment check, token targets)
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
// The baker (task 2-06): optimized, with the debug build's asserts and UBSan traps kept. Music
// encoding of a 3-minute stereo track: 4.08 s at -O0, 1.39 s here; the same pak bytes.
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
typedef enum { BIN_RUNTIME_EXE, BIN_GAME_DLL, BIN_TESTS, BIN_TOOL_BAKE, BIN_TOOL_SERVE } binary_kind;
typedef enum { BUILD_FAILED, BUILD_BUILT, BUILD_UP_TO_DATE } build_status;

typedef struct {
    binary_kind kind;
    const char* name;       // "runtime", "game_dll", "tests", "bake" (for JSON and generated file names)
    b32 release;
    const char* game_dir;   // full path, or 0
    const char* gen_dir;    // folder for the generated root
    const char* out_file;   // full path of the .exe/.dll
    b32 agent;              // release with BMF_AGENT=1 (agent tools kept: perf budgets, SPEC §15.5)
    b32 wasm;               // wasm32 module (BIN_RUNTIME_EXE only; the game is always linked in)
} binary_desc;

static const char* const SOURCE_EXTS[] = { ".c", ".h", ".hlsl", ".wgsl", ".inc", 0 };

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

static build_status build_binary(const toolchain* tc, const binary_desc* d) {
    b32 includes_game = d->kind == BIN_GAME_DLL || (d->kind == BIN_RUNTIME_EXE && (d->release || d->wasm));
    char* wasm_imports = cat2(tc->root, "\\src\\platform\\web\\imports.txt");
    // 0. Input files: every source the binary is compiled from.
    char* list_items[8192];
    path_list inputs = { list_items, 0, 8192 };
    list_files(&inputs, cat2(tc->root, "\\src"), SOURCE_EXTS);
    list_files(&inputs, cat2(tc->root, "\\shaders"), SOURCE_EXTS);
    char* generated_shaders = cat2(tc->root, d->wasm ? "\\out\\gen\\shaders_web.h" : "\\out\\gen\\shaders_d3d11.h");   // written by generate_shaders (generate_shader_ids_web), which runs first
    if (file_exists(generated_shaders)) inputs.items[inputs.count++] = generated_shaders;
    char* generated_test_shaders = cat2(tc->root, "\\out\\gen\\test_shaders_d3d11.h");
    if (d->kind == BIN_TESTS && file_exists(generated_test_shaders)) inputs.items[inputs.count++] = generated_test_shaders;
    if (includes_game) list_files(&inputs, d->game_dir, SOURCE_EXTS);
    char* generated_assets = d->game_dir ? cat3(tc->root, "\\out\\gen\\", cat2(path_name(d->game_dir), "\\assets.h")) : 0;
    if (includes_game && file_exists(generated_assets)) inputs.items[inputs.count++] = generated_assets;   // written by the bake step, which runs first
    if (d->kind == BIN_TOOL_BAKE) list_files(&inputs, cat2(tc->root, "\\tools\\bake"), SOURCE_EXTS);
    if (d->kind == BIN_TOOL_SERVE) list_files(&inputs, cat2(tc->root, "\\tools\\serve"), SOURCE_EXTS);
    if (d->wasm) inputs.items[inputs.count++] = wasm_imports;
    if (d->kind == BIN_TESTS) {
        list_files(&inputs, cat2(tc->root, "\\tools\\test"), SOURCE_EXTS);
        list_files(&inputs, cat2(tc->root, "\\tools\\bake"), SOURCE_EXTS);   // decoders the runner tests (1B-30)
        list_files(&inputs, cat2(tc->root, "\\tools\\serve"), SOURCE_EXTS);  // the dev server's protocol pieces (1B-45)
        list_files(&inputs, cat2(tc->root, "\\tests"), SOURCE_EXTS);
    }
    sort_paths(&inputs);
    // Build id (replay headers, SPEC §11.4): clang version, config, binary kind and every input
    // file's contents and path relative to the framework or game folder, so it does not depend on
    // where the repository is checked out. The debug exe's id covers the runtime only (a game
    // edit must not rebuild the running exe); the game DLL exports the id of its own build and
    // the runtime combines both.
    u64 source_id = hash_cstr(HASH_SEED, tc->clang_version);
    source_id = hash_cstr(source_id, d->release ? "release" : "debug");
    if (d->agent) source_id = hash_cstr(source_id, "agent");
    if (d->wasm) source_id = hash_cstr(source_id, "wasm");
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
    if (d->kind == BIN_RUNTIME_EXE) {
        sb_put(&root, "#define BMF_BUILD_RUNTIME_EXE 1\n");
        sb_put(&root, d->release || d->wasm ? "#define BMF_GAME_LINK_STATIC 1\n" : "#define BMF_GAME_LINK_DLL 1\n");
    }
    if (d->kind == BIN_GAME_DLL) sb_put(&root, "#define BMF_BUILD_GAME_DLL 1\n");
    if (d->kind == BIN_TESTS) sb_put(&root, "#define BMF_BUILD_TESTS 1\n");
    if (d->kind == BIN_TOOL_BAKE || d->kind == BIN_TOOL_SERVE) sb_put(&root, "#define BMF_BUILD_TOOL 1\n");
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
    if (d->kind == BIN_GAME_DLL) sb_put(&root, "BMF_EXPORT u64 bmf_game_build_id(void);\nBMF_EXPORT u64 bmf_game_build_id(void) { return BMF_BUILD_ID; }\n");
    char* root_path = cat3(d->gen_dir, "\\", cat2(d->name, ".c"));

    // 2. Command line.
    const char* items[256];
    arg_list args = { items, 0 };
    args_add(&args, tc->clang);
    args_add_all(&args, FLAGS_COMMON);
    if (d->wasm) {
        args_add_all(&args, FLAGS_WASM);
        args_add_all(&args, d->release ? FLAGS_WASM_RELEASE : FLAGS_WASM_DEBUG);
    } else {
        args_add_all(&args, FLAGS_WIN64);
        args_add_all(&args, d->release ? FLAGS_WIN64_RELEASE : d->kind == BIN_TOOL_BAKE ? FLAGS_WIN64_BAKE : FLAGS_WIN64_DEBUG);
    }
    args_add(&args, cat2("-I", slashes_forward(tc->root)));
    args_add(&args, cat2("-I", slashes_forward(cat2(tc->root, "\\src"))));   // forward slashes: clean __FILE__ paths
    if (includes_game) args_add(&args, cat2("-I", slashes_forward(cat3(tc->root, "\\out\\gen\\", path_name(d->game_dir)))));   // assets.h
    args_add(&args, root_path);
    args_add(&args, "-o");
    args_add(&args, d->out_file);
    b32 exports = d->kind == BIN_RUNTIME_EXE && !d->release && !d->wasm;
    char* implib_path = cat2(path_dir(d->out_file), "\\game.lib");
    if (d->wasm) {
        args_add_all(&args, LINK_WASM);
        args_add(&args, cat2("-Wl,--allow-undefined-file=", slashes_forward(wasm_imports)));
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
    sbuf b = sb_make(2048);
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

// ================================================================ shaders (1A-15, D-14)
// Every shaders/d3d11/<name>.hlsl (top level; subfolders and other files are #include material)
// has entry points vs_main and ps_main. Each is compiled twice with D3DCompile from System32's
// d3dcompiler_47.dll: debug (DEBUG | SKIP_OPTIMIZATION) and release (OPTIMIZATION_LEVEL3), both
// with ENABLE_STRICTNESS | WARNINGS_ARE_ERRORS, targets vs_5_0/ps_5_0. The output,
// out/gen/shaders_d3d11.h, holds the bmf_shader_id enum (ids in name order), both bytecode sets
// (the binary picks one with BMF_DEBUG) and the gpu_d3d11_shader_codes[] table, including the
// b/t/s register slots each shader declares (read from the bytecode's RDEF chunk, VS and PS
// together). The debug and release slot sets must be equal, so a bind set check cannot depend on
// the configuration. It is regenerated when the hash of the compiler file's size and time and
// of every file under shaders/d3d11 changes; `build win64` and `build test` run this first.
// Compiler messages are reprinted as `file:line:col: error: <code>: <text>`.

static const char* const SHADER_GENERATOR_VERSION = "shaders_d3d11 v1";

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
    const char* source_dir;      // under the root
    const char* out_name;        // under out\gen
    const char* enum_prefix;
    const char* symbol_prefix;   // of the bytecode arrays
    i32 first_id;
    i32 max_count;
} shader_set;
static const shader_set SHADERS_RUNTIME = { "\\shaders\\d3d11", "shaders_d3d11.h", "BMF_SHADER_", "gpu_d3d11_", 0, SHADER_MAX_COUNT };
static const shader_set SHADERS_TESTS = { "\\tests\\shaders\\d3d11", "test_shaders_d3d11.h", "GPU_TEST_SHADER_", "gpu_d3d11_test_", 56, 8 };

// Appends `prefix` and the upper-cased file name without ".hlsl".
static void sb_put_shader_enum(sbuf* b, const char* prefix, const char* file_name) {
    sb_put(b, prefix);
    for (i32 i = 0; i < cstr_len(file_name) - 5; i++) sb_put_char(b, file_name[i] >= 'a' && file_name[i] <= 'z' ? (char)(file_name[i] - 32) : file_name[i]);
}

// Brings out\gen\<set->out_name> up to date. `shader_count` receives the number of shaders.
static shaders_status generate_shaders(const toolchain* tc, const shader_set* set, i32* shader_count) {
    b32 tests = set->first_id != 0;
    char* shader_dir = cat2(tc->root, set->source_dir);
    char* gen_dir = cat2(tc->root, "\\out\\gen");
    char* out_path = cat3(gen_dir, "\\", set->out_name);
    char* stamp_path = cat2(out_path, ".stamp");
    char* system_root = env_var("SystemRoot");
    char* compiler_path = cat2(system_root ? system_root : "C:\\Windows", "\\System32\\d3dcompiler_47.dll");

    // Inputs: every file under shaders/d3d11 (includes too); compiled: the top-level *.hlsl.
    char* all_items[1024];
    path_list all_files = { all_items, 0, 1024 };
    const char* const any_ext[] = { "", 0 };
    list_files(&all_files, shader_dir, any_ext);
    sort_paths(&all_files);
    char* shader_items[SHADER_MAX_COUNT + 1];
    i32 count = 0;
    for (i32 i = 0; i < all_files.count; i++) {
        if (!cstr_ends_with(all_files.items[i], ".hlsl") || !cstr_eq(path_dir(all_files.items[i]), shader_dir)) continue;
        if (count == set->max_count) {
            shader_error(all_files.items[i], 1, 1, tests ? "more than 8 test shaders (ids 56..63)" : "more than 64 shaders (BMF_GPU_MAX_SHADERS)");
            return SHADERS_FAILED;
        }
        shader_items[count++] = all_files.items[i];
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
        const char* name = path_name(shader_items[s]);
        i32 length = cstr_len(name) - 5;   // without ".hlsl"
        b32 valid = length > 0 && name[0] >= 'a' && name[0] <= 'z';
        for (i32 i = 0; i < length; i++) {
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
    char* source_dir_forward = slashes_forward(set->source_dir + 1);
    sb_put(&out, "// Generated by build.c from "); sb_put(&out, source_dir_forward); sb_put(&out, "/*.hlsl (task 1A-15, D-14). Do not edit.\n");
    if (tests) {
        sb_put(&out, "// Included by tests/test_gpu_d3d11.c.\n#ifndef BMF_TEST_SHADERS_D3D11_H\n#define BMF_TEST_SHADERS_D3D11_H\n\n");
        sb_put(&out, "// Test shader ids, in file name order, above the runtime's.\nenum {\n    GPU_TEST_SHADER_FIRST = ");
        sb_put_i64(&out, set->first_id); sb_put(&out, ",\n");
    } else {
        sb_put(&out, "// Included by src/gpu/d3d11/gpu_d3d11.c after its gpu_d3d11_shader_code type.\n#ifndef BMF_SHADERS_D3D11_H\n#define BMF_SHADERS_D3D11_H\n\n");
        sb_put(&out, "// Shader ids, in file name order. Every backend's generated header defines the same enum.\ntypedef enum bmf_shader_id {\n");
    }
    for (i32 s = 0; s < count; s++) {
        const char* name = path_name(shader_items[s]);
        sb_put(&out, "    "); sb_put_shader_enum(&out, set->enum_prefix, name);
        sb_put(&out, " = "); sb_put_i64(&out, set->first_id + s); sb_put(&out, ",   // "); sb_put(&out, source_dir_forward);
        sb_put_char(&out, '/'); sb_put(&out, name); sb_put(&out, "\n");
    }
    if (tests) {
        sb_put(&out, "    GPU_TEST_SHADER_END = "); sb_put_i64(&out, set->first_id + count); sb_put(&out, ",\n};\n\n");
        sb_put(&out, "BMF_STATIC_ASSERT(BMF_SHADER_COUNT <= GPU_TEST_SHADER_FIRST, \"runtime shader ids reach the test shader ids\");\n\n");
    } else {
        sb_put(&out, "    BMF_SHADER_COUNT = "); sb_put_i64(&out, count); sb_put(&out, ",\n} bmf_shader_id;\n\n");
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
            const char* name = path_name(path);
            char* base_name = cstr_copy(name);
            base_name[cstr_len(base_name) - 5] = 0;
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
            if (config == 1) {
                const char* symbol = cat2(set->symbol_prefix, base_name);
                sb_put(&table, "    ["); sb_put_shader_enum(&table, set->enum_prefix, name);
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

// ================================================================ commands
static void usage(void) {
    out_line("usage: build win64 debug|release <game_dir> [--agent] | build wasm debug|release <game_dir> [--agent] | build serve <game_dir> [--control [-- <game flags>]] | build test [unit[.<text>] | filter] [--update-golden NAME] | build bake <game_dir> [--force] | build api | build shaders | build clean (a game's own flags: out/<game>/win64-debug/game.exe --help)");
    fail_json("usage", 0);
}

// Runs generate_shaders. On failure prints the command's summary line (after the compiler
// diagnostics) and returns 0; otherwise returns "built" or "up_to_date".
static const char* shaders_step(const toolchain* tc, const char* target) {
    i32 shader_count = 0;
    shaders_status s = generate_shaders(tc, &SHADERS_RUNTIME, &shader_count);
    if (s != SHADERS_FAILED && cstr_eq(target, "test")) {
        shaders_status test_status = generate_shaders(tc, &SHADERS_TESTS, &shader_count);
        if (test_status != SHADERS_UP_TO_DATE) s = test_status;
    }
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

static i32 command_shaders(const toolchain* tc) {
    i32 shader_count = 0;
    shaders_status s = generate_shaders(tc, &SHADERS_RUNTIME, &shader_count);
    sbuf b = sb_make(1024);
    sb_put(&b, "{\"build\":"); sb_put_json(&b, s == SHADERS_FAILED ? "fail" : s == SHADERS_BUILT ? "ok" : "up_to_date");
    sb_put(&b, ",\"target\":\"shaders\",\"backend\":\"d3d11\",\"shaders\":"); sb_put_i64(&b, shader_count);
    if (s == SHADERS_FAILED) sb_put(&b, ",\"error\":\"shader_compile_failed\"");
    sb_put(&b, ",\"out\":"); sb_put_json(&b, slashes_forward(cat2(tc->root, "\\out\\gen\\shaders_d3d11.h")));
    sb_put(&b, ",\"ms\":"); sb_put_i64(&b, elapsed_ms()); sb_put(&b, "}");
    out_line(b.buf);
    return s == SHADERS_FAILED ? 1 : 0;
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

// The web's shaders (tasks 1B-40, 1B-42): out/gen/shaders_web.h with the same enum bmf_shader_id
// as shaders_d3d11.h and the WGSL source of each shader (shaders/webgpu/<name>.wgsl, compiled by
// the browser). Every shader needs both versions: a name in one folder and not the other is an
// error (`detail` says which). Writes the header only when its text changes. Returns 0 on success.
static i32 generate_shaders_web(const toolchain* tc, sbuf* detail) {
    char* hlsl_items[256];
    char* wgsl_items[256];
    path_list hlsl = { hlsl_items, 0, 256 }, wgsl = { wgsl_items, 0, 256 };
    static const char* const hlsl_ext[] = { ".hlsl", 0 };
    static const char* const wgsl_ext[] = { ".wgsl", 0 };
    list_files(&hlsl, cat2(tc->root, "\\shaders\\d3d11"), hlsl_ext);
    list_files(&wgsl, cat2(tc->root, "\\shaders\\webgpu"), wgsl_ext);
    sort_paths(&hlsl);
    sort_paths(&wgsl);
    b32 same = hlsl.count == wgsl.count;
    for (i32 i = 0; i < hlsl.count && i < wgsl.count && same; i++) {
        const char* a = path_name(hlsl.items[i]);
        const char* b = path_name(wgsl.items[i]);
        i32 n = cstr_len(a) - 5;
        same = n == cstr_len(b) - 5;
        for (i32 k = 0; k < n && same; k++) same = a[k] == b[k];
    }
    if (!same) {
        sb_put(detail, "shaders/d3d11/*.hlsl and shaders/webgpu/*.wgsl must name the same shaders (");
        for (i32 i = 0; i < hlsl.count; i++) { sb_put(detail, path_name(hlsl.items[i])); sb_put(detail, " "); }
        sb_put(detail, "vs ");
        for (i32 i = 0; i < wgsl.count; i++) { sb_put(detail, path_name(wgsl.items[i])); sb_put(detail, " "); }
        sb_put(detail, ")");
        return 2;
    }
    sbuf out = sb_make(256 * 1024);
    sb_put(&out, "// Generated by build.c from shaders/webgpu/*.wgsl (tasks 1B-40, 1B-42). Do not edit.\n");
    sb_put(&out, "// Shader ids in file name order (the same enum as shaders_d3d11.h) and each shader's WGSL source.\n");
    sb_put(&out, "#ifndef BMF_SHADERS_WEB_H\n#define BMF_SHADERS_WEB_H\n\ntypedef enum bmf_shader_id {\n");
    for (i32 i = 0; i < wgsl.count; i++) {
        sb_put(&out, "    "); sb_put_shader_enum(&out, "BMF_SHADER_", path_name(wgsl.items[i]));
        sb_put(&out, " = "); sb_put_i64(&out, i); sb_put(&out, ",\n");
    }
    sb_put(&out, "    BMF_SHADER_COUNT = "); sb_put_i64(&out, wgsl.count); sb_put(&out, ",\n} bmf_shader_id;\n\n");
    sb_put(&out, "static const char* const gpu_webgpu_shader_names[BMF_SHADER_COUNT] = {\n");
    for (i32 i = 0; i < wgsl.count; i++) { sb_put(&out, "    "); sb_put_json(&out, path_name(wgsl.items[i])); sb_put(&out, ",\n"); }
    sb_put(&out, "};\n\nstatic const char* const gpu_webgpu_shader_sources[BMF_SHADER_COUNT] = {\n");
    for (i32 i = 0; i < wgsl.count; i++) {
        i64 len = 0;
        char* text = (char*)read_file(wgsl.items[i], &len);
        if (!text) fail_json("read_failed", wgsl.items[i]);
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
    sbuf shader_detail = sb_make(1024);
    i32 shader_status = generate_shaders_web(tc, &shader_detail);
    if (shader_status == 2) {
        sb_put(&f, ",\"error\":\"shader_mismatch\",\"detail\":"); sb_put_json(&f, shader_detail.buf);
        sb_put(&f, ",\"ms\":"); sb_put_i64(&f, elapsed_ms()); sb_put(&f, "}");
        out_line(f.buf);
        return 1;
    }
    if (shader_status != 0) fail_json("write_failed", slashes_forward(cat2(tc->root, "\\out\\gen\\shaders_web.h")));
    binary_desc module = { BIN_RUNTIME_EXE, "runtime", release, game_dir, gen_dir, cat2(out_dir, "\\game.wasm"), agent, 1 };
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

// Host check (build test, task 1B-64): `game.exe --help` prints the usage line and one line per
// flag and exits 0, also after a malformed flag; a wrong flag exits 1 and points to --help; the
// web build (`?help`, through serve --test in headless Edge) prints the same text.
static i32 host_check_help(const toolchain* tc) {
    char* hello = cat2(tc->root, "\\games\\hello");
    if (command_win64(tc, "debug", hello, 0) != 0 || command_wasm(tc, "debug", hello, 0) != 0) {
        host_check_line("help", "\"ok\":0,\"detail\":\"games/hello does not build (build lines above)\"");
        return 1;
    }
    static const char* const flags[] = { "--headless", "--control", "--no-gpu", "--hardware-gpu", "--replay FILE", "--verify", "--profile", "--seed N",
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
// resize are right), at device pixel ratio 1 (Edge and Chrome) and 2 (Edge).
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
        "pointer 1 30 120 down screen\nstep 1\nget previous_position[11]\npointer 1 30 120 up screen\nstep 1\nget spawns\n";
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
        b32 ok = code == 0 && size_ok && cstr_eq(web_check_value(out, "jumps"), "2") && cstr_eq(web_check_value(out, "spawns"), "4") &&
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
        for (i32 web = 0; web < 2; web++) {
            char* png = cat3(dir, "\\", cat3(scene->name, web ? ".web" : ".native", ".png"));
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
            if (code != 0 || !file_exists(png)) {
                failed = 1;
                sb_put(&detail, scene->name); sb_put(&detail, web ? " (web)" : " (native)"); sb_put(&detail, " made no shot; ");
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
// window must then report.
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
    static const char null_script[] = "profile 3\nquit\n";
    static const char web_script[] = "step 5\nprofile 30\nshot out/test/serve/gpu_timing_web.png\nprofile 0\nprofile 100\nweb gpu\nquit\n";
    char* native_path = cat2(dir, "\\gpu_timing_native.txt");
    char* null_path = cat2(dir, "\\gpu_timing_null.txt");
    char* web_path = cat2(dir, "\\gpu_timing_web.txt");
    if (!write_file(native_path, native_script, cstr_len(native_script))) fail_json("write_failed", slashes_forward(native_path));
    if (!write_file(null_path, null_script, cstr_len(null_script))) fail_json("write_failed", slashes_forward(null_path));
    if (!write_file(web_path, web_script, cstr_len(web_script))) fail_json("write_failed", slashes_forward(web_path));
    static char native_out[64 * 1024], null_out[16 * 1024], web_out[256 * 1024];
    char* exe = cat2(tc->root, "\\out\\hello\\win64-debug\\game.exe");
    const char* native_args[3] = { exe, "--headless", "--control" };
    i32 native_code = run_process_input(native_args, 3, native_path, native_out, (i32)sizeof native_out);
    const char* null_args[4] = { exe, "--headless", "--control", "--no-gpu" };
    i32 null_code = run_process_input(null_args, 4, null_path, null_out, (i32)sizeof null_out);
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
    if (problems.len) out_line(cat3(cat3("gpu_timing check, native output:\n", native_out, "\n--no-gpu output:\n"), null_out, cat2("\nweb output:\n", web_out)));
    sbuf result = sb_make(4096);
    sb_put(&result, problems.len ? "\"ok\":0" : "\"ok\":1");
    sb_put(&result, ",\"native\":"); sb_put_json(&result, frames);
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
// golden.<game>.<replay file without .bmfr>.wasm
static char* golden_wasm_name(const char* game, const char* replay_path) {
    char* name = cat3("golden.", game, cat2(".", path_name(replay_path)));
    name[cstr_len(name) - 5] = 0;
    return cat2(name, ".wasm");
}

// The native golden phase's filter rule: no filter, or a substring of the test name.
static b32 golden_wasm_selected(const char* filter, const char* test_name) {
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
            for (i32 r = 0; r < replays.count && !wanted; r++) wanted = golden_wasm_selected(filter, golden_wasm_name(names[g], replays.items[r]));
            if (!wanted) continue;
            if (command_wasm(tc, "release", dir, 1) != 0) { total++; continue; }
            char* web_dir = cat3(tc->root, "\\out\\", cat2(names[g], "\\wasm-release-agent"));
            make_dirs(cat2(web_dir, "\\tests"));
            for (i32 r = 0; r < replays.count; r++) {
                const char* file = path_name(replays.items[r]);
                char* test_name = golden_wasm_name(names[g], replays.items[r]);
                if (!golden_wasm_selected(filter, test_name)) continue;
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

// Which phases `build test [filter]` runs (AGENTS.md "build test [filter]"):
// - no filter: every phase;
// - `unit` or `unit.<text>` (task 2-06): the unit tests only (all, or those whose name contains
//   <text>), no host checks, goldens or perf: the quick loop every agent asked for;
// - a filter starting with `golden` or `lint`: the unit tests it matches and the golden phase;
//   `lint` also runs the `api` host check (bmf.h contracts, API.md, the desc-initializer rule:
//   static, no browsers; 2-60 open issue); with `perf`: the unit tests it matches and the perf
//   phase; none of these runs the other host checks;
// - any other filter: the host checks and the unit tests it matches.
// --update-golden never runs the perf phase.
typedef struct test_phases {
    b32 host;                  // host checks (browsers, other games' builds, the API scan)
    b32 golden;                // games' goldens, the lint and the wasm gate
    b32 perf;                  // perf budgets
    b32 api;                   // the `api` host check (with every host run, and with `lint`)
    const char* unit_filter;   // the unit runner's filter ("" = every unit test)
} test_phases;

static test_phases test_phases_for(const char* filter, b32 update_golden) {
    test_phases p = { 1, 1, !update_golden, 1, "" };
    if (!filter || !filter[0]) return p;
    p.unit_filter = filter;
    if (cstr_eq(filter, "unit") || starts_with(filter, "unit.")) {
        p.host = 0; p.golden = 0; p.perf = 0; p.api = 0;
        p.unit_filter = filter[4] ? filter + 5 : "";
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

// Host check `test_filter` (task 2-06): the phase rules above on a table of filters, so a change
// that makes `unit` run the browsers again (or a phase filter lose its phase) fails `build test`.
static i32 host_check_test_filter(void) {
    static const struct { const char* filter; b32 update; b32 host, golden, perf, api; const char* unit; } cases[] = {
        { 0,                    0, 1, 1, 1, 1, "" },
        { "",                   0, 1, 1, 1, 1, "" },
        { "unit",               0, 0, 0, 0, 0, "" },
        { "unit.physics.broad", 0, 0, 0, 0, 0, "physics.broad" },
        { "unit.draw2d",        1, 0, 0, 0, 0, "draw2d" },
        { "units",              0, 1, 0, 0, 1, "units" },
        { "physics",            0, 1, 0, 0, 1, "physics" },
        { "golden.hello",       0, 0, 1, 0, 0, "golden.hello" },
        { "lint",               0, 0, 1, 0, 1, "lint" },
        { "perf.sprites10k",    0, 0, 0, 1, 0, "perf.sprites10k" },
        { 0,                    1, 1, 1, 0, 1, "" },
        { "golden.hello",       1, 0, 1, 0, 0, "golden.hello" },
    };
    i32 failed = 0;
    for (i32 i = 0; i < (i32)(sizeof cases / sizeof cases[0]); i++) {
        test_phases p = test_phases_for(cases[i].filter, cases[i].update);
        if (p.host == cases[i].host && p.golden == cases[i].golden && p.perf == cases[i].perf && p.api == cases[i].api && cstr_eq(p.unit_filter, cases[i].unit)) continue;
        failed++;
        sbuf b = sb_make(512);
        sb_put(&b, "\"ok\":0,\"filter\":"); sb_put_json(&b, cases[i].filter ? cases[i].filter : "(none)");
        sb_put(&b, cases[i].update ? ",\"update_golden\":1" : "");
        sb_put(&b, ",\"host\":"); sb_put_i64(&b, p.host); sb_put(&b, ",\"golden\":"); sb_put_i64(&b, p.golden);
        sb_put(&b, ",\"perf\":"); sb_put_i64(&b, p.perf); sb_put(&b, ",\"api\":"); sb_put_i64(&b, p.api); sb_put(&b, ",\"unit_filter\":"); sb_put_json(&b, p.unit_filter);
        host_check_line("test_filter", b.buf);
    }
    if (!failed) host_check_line("test_filter", "\"ok\":1,\"cases\":12");
    return failed ? 1 : 0;
}

static i32 command_test(const toolchain* tc, const char* filter, const char* update_golden) {
    if (!file_exists(cat2(tc->root, "\\tools\\test\\test_main.c"))) fail_json("no_test_runner", "tools/test/test_main.c does not exist yet (task 1A-08)");
    test_phases phases = test_phases_for(filter, update_golden != 0);
    char* out_dir = cat2(tc->root, "\\out\\test\\win64-debug");
    const char* shaders = shaders_step(tc, "test");
    if (!shaders) return 1;
    binary_desc tests = { BIN_TESTS, "tests", 0, 0, cat2(tc->root, "\\out\\gen\\test\\win64-debug"), cat2(out_dir, "\\test.exe"), 0, 0 };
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
    // Host checks first (one JSON line each), then the unit tests. A failed host check fails the
    // command but the unit tests still run. A filter for the golden, lint or perf phase skips them
    // (they open browsers and build other games; 2-05 friction: a one-game re-record ran out of
    // memory), and so does `unit[.<text>]` (task 2-06).
    i32 host_api = 0, host_wasm = 0, host_serve = 0, host_help = 0, host_web_input = 0, host_webgpu = 0, host_web_audio = 0, host_music = 0, host_gpu_timing = 0, host = 0, host_filter = 0;
    if (!phases.host) {
        out_line(phases.api ? "{\"host_checks\":\"skipped\",\"reason\":\"the filter selects the lint phase: only the api host check runs\"}"
                 : phases.golden || phases.perf ? "{\"host_checks\":\"skipped\",\"reason\":\"the filter selects the golden, lint or perf phase\"}"
                                              : "{\"host_checks\":\"skipped\",\"reason\":\"unit[.<text>]: the unit tests only\"}");
        if (phases.api) host_api = host_check_api(tc);
    } else {
        host_filter = host_check_test_filter();
        host_api = host_check_api(tc);
        host_wasm = host_check_wasm(tc);
        host_serve = host_check_serve(tc);
        host_help = host_check_help(tc);
        host_web_input = host_check_web_input(tc);
        host_webgpu = host_check_webgpu(tc);
        host_web_audio = host_check_web_audio(tc);
        host_music = host_check_music_codec(tc);
        host_gpu_timing = host_check_gpu_timing(tc);
        host = host_check_vtable_slots(tc);
    }
    if (host == 2) {
        sbuf f = sb_make(1024);
        sb_put(&f, "{\"build\":\"fail\",\"target\":\"test\",\"error\":\"vtable_check_compile_failed\",\"ms\":"); sb_put_i64(&f, elapsed_ms()); sb_put(&f, "}");
        out_line(f.buf);
        return 1;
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
        if (!update_golden && golden_wasm_gate(tc, filter) != 0) golden_code = 1;   // the same replays on wasm (1B-46)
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
        }
    } else {
        sbuf skip = sb_make(512);
        sb_put(&skip, update_golden ? "{\"perf\":\"skipped\",\"reason\":\"not with --update-golden\"}"
                      : phases.host || phases.golden ? "{\"perf\":\"skipped\",\"reason\":\"the filter does not start with perf (perf test names: perf.<game>.<replay>)\"}"
                                                     : "{\"perf\":\"skipped\",\"reason\":\"unit[.<text>]: the unit tests only\"}");
        out_line(skip.buf);
    }
    return code == 0 && golden_code == 0 && perf_code == 0 && host == 0 && host_filter == 0 && host_api == 0 && host_wasm == 0 && host_serve == 0 && host_help == 0 && host_web_input == 0 && host_webgpu == 0 && host_web_audio == 0 && host_music == 0 && host_gpu_timing == 0 ? 0 : 1;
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
    if (argc < 2) usage();
    const char* command = argv[1];

    if (cstr_eq(command, "clean")) {
        WCHAR exe[2048];
        GetModuleFileNameW(0, exe, 2048);
        ExitProcess((u32)command_clean(path_dir(narrow(exe))));
    }
    if (!cstr_eq(command, "win64") && !cstr_eq(command, "wasm") && !cstr_eq(command, "serve") && !cstr_eq(command, "test") && !cstr_eq(command, "shaders") && !cstr_eq(command, "api") && !cstr_eq(command, "bake")) usage();
    toolchain tc = find_toolchain();
    i32 code = 1;
    if (cstr_eq(command, "win64")) {
        b32 agent = argc == 5 && cstr_eq(argv[4], "--agent");
        if (argc != 4 && !agent) usage();
        code = command_win64(&tc, argv[2], argv[3], agent);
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
        for (i32 i = 2; i < argc; i++) {
            if (cstr_eq(argv[i], "--update-golden") && i + 1 < argc) update_golden = argv[++i];
            else if (!filter) filter = argv[i];
            else usage();
        }
        code = command_test(&tc, filter, update_golden);
    } else {
        usage();
    }
    ExitProcess((u32)code);
}
