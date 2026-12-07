// golden.c: golden tests (SPEC §15, task 1A-41), part of the test runner (test_main.c).
//
// Game goldens live in games/<g>/tests/ (and the same for the bench scenes, tests/bench/<scene>/tests/):
//   <scenario>.script              protocol requests that play the scenario (see "Scripts")
//   <scenario>.<R>hz.bmfr          its recording at R Hz: the game's own rate and 120 Hz (D-32)
//   golden/d3d11/<scenario>.<R>hz.<label>.png   a WARP shot of the replay at a tick ...
//   golden/d3d11/<scenario>.<R>hz.<label>.shot  ... named by this sidecar: "replay F", "tick T", "size WxH"
// `test.exe --golden [filter]` (run by `build test` after building each such game in debug):
//   - lint: simulation sources must not use bmf_fast_*, rdtsc, __builtin_fma, FMA or rcp/rsqrt
//     intrinsics (_mm*fmadd*, _mm*_rcp*, ...; task 2-50) or raw float-to-int
//     casts (D-37 rules 1, 4, 9, 12); scanned: src/physics2d/*.c, src/ui/*.c and every game or bench scene .c
//     file with a line "// bmf-lint: sim" (the whole file is treated as simulation code); and
//     every .c/.h under src/, tests/, games/ and tools/ must not call with two arguments that each
//     draw from a stream or each pass one pointer to a non-const pointer parameter, nor with one
//     argument reading a variable whose address another passes to one (tasks 3-22c, 3-05 and
//     3-91, lint.arg_order.<root>: argument order differs by ABI); and every .c/.h under
//     src/, tests/ and games/ must not override the build's FP mode with a pragma or attribute
//     (task 3-36a, lint.fp_mode.<root>);
//   - every tests/*.bmfr: `game.exe --replay F --verify` must exit 0 (all checkpoints match);
//   - every tests/*.bmfr again at another window size (task 2-03, golden.<g>.<replay>.resized):
//     `--headless --control --size 517x293 --tick-rate R --simd baseline`, `replay F`, `step <its ticks>`:
//     every checkpoint must match ({"verify":"ok"}), so tick reads no view size but the recorded one
//     (bmf_input.view_width/height; bmf_ctx.view_size is draw-only, D-37 rule 8), and the
//     dispatched kernels' baseline path gives the hashes recorded with AVX2 (task 2-50, D-37 rule 7:
//     the recording and the plain --verify take the AVX2 path where the CPU has it);
//   - every golden/d3d11/*.shot: the replay is played to the tick (`--replay F --control --headless
//     --size WxH`, `step`, `shot`) and compared with the .png: a pixel differs when a channel is
//     off by more than 2, and at most 0.1% of the pixels may differ (SPEC §15). A failure writes
//     the actual image and a diff image to out/test/golden/.
//   - a script without recordings fails (run the update).
//   - on Vulkan (task 3-15, A-19), for the games under games/ that are not test scenes (no '_'
//     prefix: hello and the four ported games): every replay played through the protocol with a
//     rendered frame after each tick (`--replay F --verify --control --headless --gpu vulkan
//     --hardware-gpu`, `profile <its ticks>`: the checkpoints must match, golden.<g>.<replay>.vulkan)
//     and every golden shot rendered there (golden.<g>.<shot>.vulkan) and compared with its d3d11
//     golden at the cross-backend parity tolerance (16 per channel on at most 0.5 % of pixels; the
//     largest difference is reported). Hardware images are never stored (A-19). A machine that cannot
//     start Vulkan passes these loudly: one line per game says why.
// build.c then verifies the same replays on Linux in WSL (golden.<g>.<replay>.linux, task 3-23)
// and on wasm in headless Edge (.wasm, task 1B-46): golden_linux_gate and golden_wasm_gate. The
// Linux gate then starts the linux64 runner in WSL with `--golden-linux` (golden_linux_main, task
// 3-29): every golden shot rendered on lavapipe and compared with its d3d11 golden at the parity
// tolerance (golden.<g>.<shot>.linux).
// Engine goldens (images rendered by unit tests on WARP, e.g. the draw2d sheets) live in
// tests/golden/d3d11/<name>.png and are checked by test_golden_image from the unit test itself.
//
// Updates are explicit: `build test --update-golden NAME` (test.exe ... --update-golden NAME)
// rewrites the goldens whose name is NAME or starts with NAME + "." (game goldens are named
// <game>.<scenario>, engine goldens by their unit test) and prints one line per file:
// {"golden":"updated","file":F,"changed":B} (replays compare without their build id).
//
// Scripts: one request per line, as for --control, with these differences: tick counts (`step N`,
// `press A N`, `axis A X Y N`) are in ticks of the game's own rate and are scaled to each recorded
// rate (they must divide evenly); `golden LABEL` takes a golden shot; `seed N` and `size WxH`
// (default 320x180) set the run's options; `expect PATH VALUE` is passed on as the protocol command
// (task 1B-63: a wrong value fails the recording, and the replay keeps the expectation for --verify).
// The recording covers the whole script from tick 0. Failing-script fixtures: see golden_fixtures.
// Paths must not contain spaces (protocol tokens).
//
// Windows only so far (process spawning, directory listing); the web mode is task 1B-50.

enum {
    GOLDEN_TOLERANCE = 2,                 // per channel
    GOLDEN_MAX_NAMES = 256,
    GOLDEN_OUTPUT = 1 << 20,              // captured output of one game process
};
static const f64 GOLDEN_MAX_FRACTION = 0.001;   // of pixels that may differ
enum { GOLDEN_PARITY_TOLERANCE = 16 };          // the cross-backend parity tolerance (A-19, webgpu.goldens): per channel ...
static const f64 GOLDEN_PARITY_MAX_FRACTION = 0.005;   // ... on at most 0.5 % of pixels

static const char* golden_update_name;    // --update-golden NAME, or 0
static char golden_root_dir[1024];        // the framework root, '/' separators, no trailing '/'
static bmf_arena golden_arena;            // file contents and images (mark/pop per use)
static char golden_output[GOLDEN_OUTPUT];
static char golden_input[64 * 1024];

static void golden_init(void) {
    if (golden_arena.base) return;
    char dir[1024];
    i32 n = bmf_platform_exe_dir(dir, (i32)sizeof dir);   // <root>/out/test/win64-debug/
    for (i32 i = 0; i < n; i++) if (dir[i] == '\\') dir[i] = '/';
    while (n > 0 && dir[n - 1] == '/') n--;
    for (i32 up = 0; up < 3; up++) {                      // up from win64-debug, test, out
        while (n > 0 && dir[n - 1] != '/') n--;
        while (n > 0 && dir[n - 1] == '/') n--;
    }
    dir[n] = 0;
    bmf_fmt_buf(golden_root_dir, (i32)sizeof golden_root_dir, "%s", dir);
    i64 size = 1ll << 30;
    bmf_arena_init(&golden_arena, "golden", (u8*)bmf_platform_reserve(size + BMF_PAGE_GRANULE), size);
}

// 1 when NAME selects `name` for an update: equal, or a prefix that ends at a '.'.
static b32 golden_update_matches(const char* name) {
    if (!golden_update_name) return 0;
    i32 n = bmf_cstr_len(golden_update_name);
    bmf_str s = bmf_str_from_cstr(name);
    if (!bmf_str_starts_with(s, bmf_str_from_cstr(golden_update_name))) return 0;
    return s.len == n || name[n] == '.';
}

static void golden_print_update(const char* file, b32 changed) {
    char line[1400];
    bmf_json_writer w;
    bmf_json_init(&w, line, (i32)sizeof line - 1);
    bmf_json_object_begin(&w);
    bmf_json_key(&w, "golden"); bmf_json_string(&w, "updated");
    bmf_json_key(&w, "file"); bmf_json_string(&w, file + (bmf_str_starts_with(bmf_str_from_cstr(file), bmf_str_from_cstr(golden_root_dir)) ? bmf_cstr_len(golden_root_dir) + 1 : 0));
    bmf_json_key(&w, "changed"); bmf_json_bool(&w, changed);
    bmf_json_object_end(&w);
    line[w.len] = '\n';
    line[w.len + 1] = 0;
    test_out(line);
}

// Reads a whole file into the golden arena; 0 when it cannot be read.
static b32 golden_read(const char* path, bmf_str* out) {
    return bmf_platform_file_read(path, &golden_arena, out) == BMF_OK;
}

// Decodes any PNG (compressed goldens and shots, 2-12; the tools' full decoder) into out_rgba
// (width * height * 4 bytes of out_capacity). Its temporaries are popped from golden_arena again.
static b32 golden_png_read(const u8* data, i64 size, u8* out_rgba, i64 out_capacity, i32* width, i32* height) {
    golden_init();
    i64 mark = bmf_arena_mark(&golden_arena);
    bmf_png_image image;
    b32 ok = bmf_png_decode(data, size, &golden_arena, &image) == BMF_OK && (i64)image.width * image.height * 4 <= out_capacity;
    if (ok) {
        bmf_memcpy(out_rgba, image.rgba, (i64)image.width * image.height * 4);
        *width = image.width;
        *height = image.height;
    }
    bmf_arena_pop_to(&golden_arena, mark);
    return ok;
}

// Writes `data` to `path` and reports it, with "changed" from a byte comparison against the old
// file (ignoring [ignore_offset, ignore_offset + ignore_size), e.g. a replay's build id).
static b32 golden_write(const char* path, const void* data, i64 size, i64 ignore_offset, i64 ignore_size) {
    i64 mark = bmf_arena_mark(&golden_arena);
    bmf_str old;
    b32 changed = 1;
    if (golden_read(path, &old) && old.len == size) {
        changed = 0;
        const u8* a = (const u8*)data;
        for (i64 i = 0; i < size && !changed; i++)
            if ((i < ignore_offset || i >= ignore_offset + ignore_size) && a[i] != old.ptr[i]) changed = 1;
    }
    bmf_arena_pop_to(&golden_arena, mark);
    if (bmf_platform_file_write_atomic(path, data, size) != BMF_OK) return 0;
    golden_print_update(path, changed);
    return 1;
}

// ---------------------------------------------------------------- image comparison
// Compares `actual` with the golden PNG at `golden_path`. On failure writes `<out_stem>.png` (the
// actual image) and `<out_stem>.diff.png`, and a readable message. Returns 1 when within tolerance.
// *max_channel_diff and *pixels_over (each may be 0) get the largest channel difference and the
// pixels over the tolerance, also when it passes (task 2-60: drift within the tolerance is
// reported, so it is seen before a re-record hides it); -1 and 0 when the images were not compared.
// `tolerance` per channel and `max_fraction` of the pixels: the golden tolerance, or the
// cross-backend parity tolerance for hardware Vulkan shots (task 3-15).
static b32 golden_compare_image_within(const char* golden_path, const u8* actual, i32 width, i32 height, const char* out_stem,
                                       char* message, i32 message_capacity, i32* max_channel_diff, i64* pixels_over, i32 tolerance, f64 max_fraction) {
    if (max_channel_diff) *max_channel_diff = -1;
    if (pixels_over) *pixels_over = 0;
    i64 mark = bmf_arena_mark(&golden_arena);
    b32 ok = 0;
    bmf_str file;
    i32 gw = 0, gh = 0;
    if (!golden_read(golden_path, &file)) {
        bmf_fmt_buf(message, message_capacity, "no golden '%s' (create it with build test --update-golden NAME)", golden_path);
    } else if (bmf_png_info(file.ptr, file.len, &gw, &gh) != BMF_OK || gw != width || gh != height) {
        bmf_fmt_buf(message, message_capacity, "golden '%s' is %ix%i, the image is %ix%i", golden_path, gw, gh, width, height);
    } else {
        i64 bytes = (i64)width * height * 4;
        u8* expected = (u8*)bmf_arena_push_aligned(&golden_arena, bytes, 64);
        u8* diff = (u8*)bmf_arena_push_aligned(&golden_arena, bytes, 64);
        if (!golden_png_read(file.ptr, file.len, expected, bytes, &gw, &gh)) {
            bmf_fmt_buf(message, message_capacity, "golden '%s' is not a readable PNG", golden_path);
        } else {
            bmf_image_diff_result r = bmf_image_diff(expected, actual, width, height, tolerance, diff);
            ok = r.differing_fraction <= max_fraction;
            if (max_channel_diff) *max_channel_diff = r.max_channel_diff;
            if (pixels_over) *pixels_over = r.differing;
            if (!ok) {
                char path[1200];
                i64 png_capacity = bmf_png_write_size(width, height);
                u8* png = (u8*)bmf_arena_push_aligned(&golden_arena, png_capacity, 16);
                bmf_fmt_buf(path, (i32)sizeof path, "%s/out/test/golden", golden_root_dir);
                bmf_platform_dir_create(path);
                bmf_fmt_buf(path, (i32)sizeof path, "%s.png", out_stem);
                bmf_platform_file_write_atomic(path, png, bmf_png_write_fast(actual, width, height, png, png_capacity));
                bmf_fmt_buf(path, (i32)sizeof path, "%s.diff.png", out_stem);
                bmf_platform_file_write_atomic(path, png, bmf_png_write_fast(diff, width, height, png, png_capacity));
                bmf_fmt_buf(message, message_capacity,
                            "%li of %li pixels differ by more than %i (%f%%, at most %f%%), largest channel difference %i, first at (%i, %i); actual %s.png, diff %s.diff.png",
                            r.differing, r.pixels, tolerance, r.differing_fraction * 100.0, max_fraction * 100.0,
                            r.max_channel_diff, r.first_x, r.first_y, out_stem, out_stem);
            }
        }
    }
    bmf_arena_pop_to(&golden_arena, mark);
    return ok;
}

// golden_compare_image_within at the golden tolerance (2 per channel, 0.1 % of the pixels).
static b32 golden_compare_image(const char* golden_path, const u8* actual, i32 width, i32 height, const char* out_stem,
                                char* message, i32 message_capacity, i32* max_channel_diff, i64* pixels_over) {
    return golden_compare_image_within(golden_path, actual, width, height, out_stem, message, message_capacity, max_channel_diff, pixels_over,
                                       GOLDEN_TOLERANCE, GOLDEN_MAX_FRACTION);
}

// Compares `rgba` with tests/golden/<backend>/<name>.png (A-08: one golden set per backend), or
// rewrites that file when --update-golden selects `name`. One check on `t`.
static void test_golden_image_backend(bmf_test* t, const char* backend, const char* name, const u8* rgba, i32 width, i32 height) {
    golden_init();
    char golden_path[1200], out_stem[1200], message[1024];
    bmf_fmt_buf(golden_path, (i32)sizeof golden_path, "%s/tests/golden/%s/%s.png", golden_root_dir, backend, name);
    if (golden_update_matches(name)) {
        i64 mark = bmf_arena_mark(&golden_arena);
        i64 capacity = bmf_png_write_size(width, height);
        u8* png = (u8*)bmf_arena_push_aligned(&golden_arena, capacity, 16);
        bmf_fmt_buf(message, (i32)sizeof message, "%s/tests/golden", golden_root_dir);
        bmf_platform_dir_create(message);
        bmf_fmt_buf(message, (i32)sizeof message, "%s/tests/golden/%s", golden_root_dir, backend);
        bmf_platform_dir_create(message);
        b32 written = golden_write(golden_path, png, bmf_png_write(rgba, width, height, png, capacity), 0, 0);
        bmf_arena_pop_to(&golden_arena, mark);
        bmf_check(t, written, __FILE__, __LINE__, golden_path);
        return;
    }
    bmf_fmt_buf(out_stem, (i32)sizeof out_stem, "%s/out/test/golden/%s", golden_root_dir, name);
    b32 ok = golden_compare_image(golden_path, rgba, width, height, out_stem, message, (i32)sizeof message, 0, 0);
    bmf_check(t, ok, __FILE__, __LINE__, message);
}

// For unit tests that render on WARP: tests/golden/d3d11/<name>.png.
static void test_golden_image(bmf_test* t, const char* name, const u8* rgba, i32 width, i32 height) {
    test_golden_image_backend(t, "d3d11", name, rgba, width, height);
}

// ---------------------------------------------------------------- lint (D-37)
// Copies `text` with comments, string and character literals replaced by spaces (newlines kept).
static void golden_lint_strip(const char* text, i32 len, char* out) {
    i32 i = 0;
    while (i < len) {
        char c = text[i];
        if (c == '/' && i + 1 < len && text[i + 1] == '/') {
            while (i < len && text[i] != '\n') out[i++] = ' ';
        } else if (c == '/' && i + 1 < len && text[i + 1] == '*') {
            out[i++] = ' '; out[i++] = ' ';
            while (i < len && !(text[i] == '*' && i + 1 < len && text[i + 1] == '/')) { out[i] = text[i] == '\n' ? '\n' : ' '; i++; }
            if (i < len) { out[i++] = ' '; out[i++] = ' '; }
        } else if (c == '"' || c == '\'') {
            out[i++] = ' ';
            while (i < len && text[i] != c && text[i] != '\n') {
                if (text[i] == '\\' && i + 1 < len) { out[i++] = ' '; }
                out[i] = ' ';
                i++;
            }
            if (i < len && text[i] == c) out[i++] = ' ';
        } else {
            out[i] = c;
            i++;
        }
    }
}

static b32 golden_lint_ident_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

// 1 when s[0..n) holds a float literal: digits with a '.', an exponent or an f suffix.
static b32 golden_lint_has_float_literal(const char* s, i32 n) {
    for (i32 i = 0; i < n; i++) {
        if (!(s[i] >= '0' && s[i] <= '9') || (i > 0 && golden_lint_ident_char(s[i - 1]))) continue;
        i32 j = i;
        b32 is_float = 0;
        while (j < n && ((s[j] >= '0' && s[j] <= '9') || s[j] == '.')) { if (s[j] == '.') is_float = 1; j++; }
        if (j < n && (s[j] == 'e' || s[j] == 'E' || s[j] == 'f' || s[j] == 'F')) is_float = 1;
        if (i > 0 && s[i - 1] == '.') is_float = 1;   // ".5f"
        if (j + 1 < n && s[j] == 'x' ) is_float = 0;
        if (is_float) return 1;
        i = j;
    }
    return 0;
}

// Scans one source (label = its path for messages). Returns the number of findings and writes
// "label:line: what" lines into report (as many as fit). Heuristics, by design: a cast is flagged
// when its operand is a float literal, a parenthesized expression containing one, or a call of a
// function whose name ends in 'f' or "f32" (bmf_floorf, bmf_rng_f32, ...; not sizeof, offsetof,
// typeof); casts of float variables are not seen.
static i32 golden_lint_source(const char* label, const char* text, i32 len, char* report, i32 report_capacity) {
    i64 mark = bmf_arena_mark(&golden_arena);
    char* s = (char*)bmf_arena_push_aligned(&golden_arena, len + 1, 16);
    golden_lint_strip(text, len, s);
    s[len] = 0;
    i32 findings = 0, used = 0, line = 1;
    static const char* const casts[] = { "(i8)", "(i16)", "(i32)", "(i64)", "(u8)", "(u16)", "(u32)", "(u64)", "(int)", "(long)", "(short)", "(unsigned)" };
    for (i32 i = 0; i < len; i++) {
        if (s[i] == '\n') { line++; continue; }
        const char* what = 0;
        b32 starts_word = i == 0 || !golden_lint_ident_char(s[i - 1]);
        bmf_str rest = bmf_str_make(s + i, len - i);
        if (starts_word && bmf_str_starts_with(rest, bmf_str_from_cstr("bmf_fast_"))) what = "bmf_fast_* math is not deterministic across targets (D-37 rule 4)";
        else if (bmf_str_starts_with(rest, bmf_str_from_cstr("rdtsc"))) what = "rdtsc reads the clock (D-37 rule 1)";
        else if (starts_word && bmf_str_starts_with(rest, bmf_str_from_cstr("__builtin_fma"))) what = "FMA differs between CPUs (D-37 rule 9)";
        else if (starts_word && bmf_str_starts_with(rest, bmf_str_from_cstr("_mm"))) {
            // x86 intrinsics (AVX2 kernels, task 2-50): FMA and the approximate reciprocals are banned.
            i32 end = i;
            while (end < len && golden_lint_ident_char(s[end])) end++;
            bmf_str name = bmf_str_make(s + i, end - i);
            if (bmf_str_find(name, bmf_str_from_cstr("fmadd"), 0) >= 0 || bmf_str_find(name, bmf_str_from_cstr("fmsub"), 0) >= 0 ||
                bmf_str_find(name, bmf_str_from_cstr("fnmadd"), 0) >= 0 || bmf_str_find(name, bmf_str_from_cstr("fnmsub"), 0) >= 0)
                what = "FMA differs between CPUs (D-37 rule 9)";
            else if (bmf_str_find(name, bmf_str_from_cstr("_rcp"), 0) >= 0 || bmf_str_find(name, bmf_str_from_cstr("_rsqrt"), 0) >= 0)
                what = "approximate reciprocals differ between CPU vendors (D-37 rule 9)";
            i = end - 1;   // the rest of the name is not a new word
        }
        else if (s[i] == '(') {
            for (i32 c = 0; c < (i32)(sizeof casts / sizeof casts[0]) && !what; c++) {
                if (!bmf_str_starts_with(rest, bmf_str_from_cstr(casts[c]))) continue;
                i32 j = i + bmf_cstr_len(casts[c]);
                while (j < len && (s[j] == ' ' || s[j] == '\t')) j++;
                b32 flagged = 0;
                if (j < len && ((s[j] >= '0' && s[j] <= '9') || s[j] == '.')) {
                    i32 k = j;
                    while (k < len && (golden_lint_ident_char(s[k]) || s[k] == '.')) k++;
                    flagged = golden_lint_has_float_literal(s + j, k - j);
                } else if (j < len && s[j] == '(') {
                    i32 depth = 0, k = j;
                    for (; k < len; k++) {
                        if (s[k] == '(') depth++;
                        if (s[k] == ')' && --depth == 0) break;
                    }
                    flagged = golden_lint_has_float_literal(s + j, k - j);
                } else if (j < len && golden_lint_ident_char(s[j])) {
                    i32 k = j;
                    while (k < len && golden_lint_ident_char(s[k])) k++;
                    i32 m = k;
                    while (m < len && (s[m] == ' ' || s[m] == '\t')) m++;
                    b32 call = m < len && s[m] == '(';
                    bmf_str name = bmf_str_make(s + j, k - j);
                    b32 keyword = bmf_str_eq_cstr(name, "sizeof") || bmf_str_eq_cstr(name, "offsetof") || bmf_str_eq_cstr(name, "typeof");
                    b32 float_name = !keyword && ((name.len > 1 && s[k - 1] == 'f') || bmf_str_ends_with(name, bmf_str_from_cstr("f32")));
                    flagged = call && float_name;
                }
                if (flagged) what = "raw float-to-int cast: use bmf_f32_to_i32 (D-37 rule 12)";
            }
        }
        if (!what) continue;
        findings++;
        if (used < report_capacity - 1) used += bmf_fmt_buf(report + used, report_capacity - used, "%s:%i: %s\n", label, line, what);
    }
    bmf_arena_pop_to(&golden_arena, mark);
    return findings;
}

// ---------------------------------------------------------------- lint: floating-point mode overrides (task 3-36a)
// D-09 sets the floating-point mode once for the whole build (-ffp-contract=off, -fno-fast-math,
// and build.c refuses the contraction and fast-math flags), so a simulation result does not depend
// on the file it is computed in. A pragma or attribute can still change the mode for part of a
// file: 3-36 planted `#pragma clang fp contract(fast)` in phys_solver.c and got 64 fused
// instructions on arm64 and 20 failing replays. The rule refuses, outside comments and strings:
//   - `#pragma clang fp ...` (contract, reassociate, reciprocal, exceptions, eval_method, ...),
//     `#pragma STDC FP_CONTRACT | FENV_ACCESS | FENV_ROUND | CX_LIMITED_RANGE` (any value: the
//     build already says it), `#pragma float_control`, `#pragma fp_contract`, `#pragma fenv_access`,
//     `#pragma clang optimize` and `#pragma GCC optimize`; the same through `_Pragma("...")`;
//   - the attributes `optnone` and `optimize(...)` (and their `__x__` spellings), and a
//     `target("...")` attribute whose string names `fma` (it would let the code generator fuse).
// Scope (golden_lint_fp_mode): every .c and .h under src/, tests/ and games/, not only the files
// the simulation lint scans: the runtime is one unity build (src/bmf.c includes every module), so
// a file-scope pragma in any module reaches every file included after it, physics2d among them.
// tools/ (host code) is not scanned.

// The message for a pragma whose text (after `pragma`, s[0..n)) changes the FP mode, else 0.
static const char* golden_lint_fp_pragma(const char* s, i32 n) {
    char words[2][32] = { { 0 }, { 0 } };
    i32 at = 0;
    for (i32 w = 0; w < 2; w++) {
        while (at < n && (s[at] == ' ' || s[at] == '\t')) at++;
        i32 length = 0;
        while (at < n && golden_lint_ident_char(s[at])) {
            if (length < 31) words[w][length++] = s[at];
            at++;
        }
        words[w][length] = 0;
    }
    bmf_str first = bmf_str_from_cstr(words[0]), second = bmf_str_from_cstr(words[1]);
    if (bmf_str_eq_cstr(first, "clang") && bmf_str_eq_cstr(second, "fp")) return "#pragma clang fp changes the FP mode the build sets (D-09, D-37 rule 9)";
    if (bmf_str_eq_cstr(first, "STDC") && (bmf_str_eq_cstr(second, "FP_CONTRACT") || bmf_str_eq_cstr(second, "FENV_ACCESS") ||
                                           bmf_str_eq_cstr(second, "FENV_ROUND") || bmf_str_eq_cstr(second, "CX_LIMITED_RANGE")))
        return "#pragma STDC FP mode changes the FP mode the build sets (D-09, D-37 rule 9)";
    if (bmf_str_eq_cstr(first, "float_control") || bmf_str_eq_cstr(first, "fp_contract") || bmf_str_eq_cstr(first, "fenv_access"))
        return "an FP-mode pragma changes the FP mode the build sets (D-09, D-37 rule 9)";
    if ((bmf_str_eq_cstr(first, "clang") || bmf_str_eq_cstr(first, "GCC")) && bmf_str_eq_cstr(second, "optimize"))
        return "an optimize pragma changes code generation for part of a file (D-09)";
    return 0;
}

// Scans one source (label = its path for messages); returns the findings, written as
// "label:line: what" lines into report (as many as fit), like golden_lint_source.
static i32 golden_lint_fp_mode_source(const char* label, const char* text, i32 len, char* report, i32 report_capacity) {
    i64 mark = bmf_arena_mark(&golden_arena);
    char* s = (char*)bmf_arena_push_aligned(&golden_arena, len + 1, 16);
    golden_lint_strip(text, len, s);   // same offsets as text: comments and strings blanked
    s[len] = 0;
    i32 findings = 0, used = 0, line = 1;
    b32 line_start = 1;   // only blanks so far on this line
    for (i32 i = 0; i < len; i++) {
        char c = s[i];
        if (c == '\n') { line++; line_start = 1; continue; }
        const char* what = 0;
        if (line_start && c == '#') {
            i32 j = i + 1;
            while (j < len && (s[j] == ' ' || s[j] == '\t')) j++;
            if (j + 6 <= len && bmf_str_starts_with(bmf_str_make(s + j, len - j), bmf_str_from_cstr("pragma")) && (j + 6 == len || !golden_lint_ident_char(s[j + 6]))) {
                i32 end = j + 6;
                while (end < len && s[end] != '\n') end++;
                what = golden_lint_fp_pragma(s + j + 6, end - (j + 6));
                if (what) i = end - 1;   // one finding per pragma line (its words are not scanned again)
            }
        }
        if (c != ' ' && c != '\t' && c != '\r') line_start = 0;
        if (!what && golden_lint_ident_char(c) && (i == 0 || !golden_lint_ident_char(s[i - 1]))) {
            i32 end = i;
            while (end < len && golden_lint_ident_char(s[end])) end++;
            bmf_str word = bmf_str_make(s + i, end - i);
            // The string argument after the word, if one follows `(`: raw text (s has it blanked).
            i32 open = end;
            while (open < len && (s[open] == ' ' || s[open] == '\t')) open++;
            i32 quote = open + 1;
            while (quote < len && (text[quote] == ' ' || text[quote] == '\t')) quote++;
            b32 has_string = open < len && s[open] == '(' && quote < len && text[quote] == '"';
            i32 string_end = quote + 1;
            while (has_string && string_end < len && text[string_end] != '"' && text[string_end] != '\n') string_end++;
            bmf_str argument = has_string ? bmf_str_make(text + quote + 1, string_end - quote - 1) : bmf_str_make(text, 0);
            if (bmf_str_eq_cstr(word, "_Pragma") && has_string) what = golden_lint_fp_pragma((const char*)argument.ptr, argument.len);
            else if (bmf_str_eq_cstr(word, "optnone") || bmf_str_eq_cstr(word, "__optnone__"))
                what = "the optnone attribute changes code generation for part of a file (D-09)";
            else if ((bmf_str_eq_cstr(word, "optimize") || bmf_str_eq_cstr(word, "__optimize__")) && open < len && s[open] == '(' &&
                     (has_string || (quote < len && text[quote] >= '0' && text[quote] <= '9')))
                what = "the optimize attribute changes code generation for part of a file (D-09)";
            else if ((bmf_str_eq_cstr(word, "target") || bmf_str_eq_cstr(word, "__target__")) && has_string &&
                     bmf_str_find(argument, bmf_str_from_cstr("fma"), 0) >= 0)
                what = "a target attribute with fma lets the compiler fuse multiply-adds (D-37 rule 9)";
            i = end - 1;   // the rest of the word is not a new word
        }
        if (!what) continue;
        findings++;
        if (used < report_capacity - 1) used += bmf_fmt_buf(report + used, report_capacity - used, "%s:%i: %s\n", label, line, what);
    }
    bmf_arena_pop_to(&golden_arena, mark);
    return findings;
}

// ---------------------------------------------------------------- lint: argument order (task 3-22c)
// C leaves the order in which a call's arguments are evaluated open, and clang uses two: right to
// left for the Windows x64 ABI, left to right for Linux and wasm32. Two draws from one stream in
// one argument list (`bmf_v2_make(bmf_rng_f32(r), bmf_rng_f32(r))`) therefore give swapped values
// on the other targets. The rule: in a call's argument list, at most one argument may contain a
// call of a stream-drawing function, which is one whose name has an `_`-separated part `rng`,
// `rand`, `random` or `next` (bmf_rng_*, ib_rng_next, math_random_bits, decode_test_next,
// bmf_str_split_next, ...), or one declared or defined in the same file with a `bmf_rng*`
// parameter. Operands of one expression and the elements of an initializer list are not checked:
// clang evaluates those left to right on every target. Scanned: every .c and .h file under src/,
// tests/, games/ and tools/ (golden_lint_arg_order); comments and string literals are skipped.
// Draw into locals one statement at a time instead, in the order wanted.
//
// The same rule for state behind a pointer (follow-ups from 3-04, the shape of 3-04's SPIR-V id
// allocation bug, `emit(w, type_id(w, ...), new_id(w))`): at most one argument may contain a call
// that passes a given pointer expression (the same text, blanks ignored) to a non-const pointer
// parameter. A function's pointer parameters come from its declarations and definitions in every
// scanned file (golden_lint_signatures: `name(params)` after a return type, followed by `{` or
// `;`); a parameter is a non-const pointer when it holds a `*` with no `const` before the first one.
// Passing the pointer itself as an argument (`emit(w, ...)`) is fine: the callee runs after all its
// arguments. Function-like macros are not seen.
//
// The third shape (task 3-91, 3-30's `bmf_check(t, f(&why), __FILE__, __LINE__, why)`, which read
// `why` before `f` wrote it on win64): no argument may read a variable whose address another
// argument passes to a non-const pointer parameter (the same signature table). The address must be
// `&` and a name chain (`&x`, `&s.a`, `&p->a`; `&a[i]` and casts are not checked); a read is that
// chain as written, without blanks inside, in another top-level argument of the same call, not part
// of a longer name or a member (`y_x`, `q.x`, `q->x`), not an address itself (`&x`), not a call
// (`x(`) and not the operand of `sizeof`. A read of only a part (`s.a` while `&s` is passed) counts
// (it matches the chain `s`); a read of the whole while a part is passed (`s` while `&s.a` is) and
// pointer parameters passed without `&` (`f(p->n, g(p))`) are not checked: the callee's writes are
// not known, and those would flag reads it never changes.

// 1 when s[0..n) is a name of a stream-drawing function (the parts above, or one of `local`).
static b32 golden_lint_draw_name(const char* s, i32 n, char (*local)[64], i32 local_count) {
    for (i32 i = 0; i < local_count; i++) if (bmf_str_eq_cstr(bmf_str_make(s, n), local[i])) return 1;
    for (i32 start = 0; start < n;) {
        i32 end = start;
        while (end < n && s[end] != '_') end++;
        bmf_str part = bmf_str_make(s + start, end - start);
        if (bmf_str_eq_cstr(part, "rng") || bmf_str_eq_cstr(part, "rand") || bmf_str_eq_cstr(part, "random") || bmf_str_eq_cstr(part, "next")) return 1;
        start = end + 1;
    }
    return 0;
}

// The index of the ')' matching the '(' at `open` in s[0..len), or len.
static i32 golden_lint_close(const char* s, i32 len, i32 open) {
    i32 depth = 0;
    for (i32 k = open; k < len; k++) {
        if (s[k] == '(') depth++;
        else if (s[k] == ')' && --depth == 0) return k;
    }
    return len;
}

// Function signatures: name -> bit p set when parameter p is a non-const pointer. An
// open-addressing table (FNV-1a) filled from every scanned file; names in several files (static
// functions) get the union of their bits.
enum { GOLDEN_SIGNATURE_SLOTS = 16384 };
typedef struct golden_signature { char name[64]; u32 pointer_params; } golden_signature;
static golden_signature golden_signatures[GOLDEN_SIGNATURE_SLOTS];
static i32 golden_signature_count;

static golden_signature* golden_signature_slot(const char* name, i32 n, b32 insert) {
    if (n <= 0 || n >= 64) return 0;
    u32 h = 2166136261u;
    for (i32 i = 0; i < n; i++) { h ^= (u8)name[i]; h *= 16777619u; }
    for (u32 probe = 0; probe < GOLDEN_SIGNATURE_SLOTS; probe++) {
        golden_signature* g = &golden_signatures[(h + probe) & (GOLDEN_SIGNATURE_SLOTS - 1)];
        if (!g->name[0]) {
            if (!insert || golden_signature_count >= GOLDEN_SIGNATURE_SLOTS / 2) return 0;
            bmf_memcpy(g->name, name, n);
            g->name[n] = 0;
            golden_signature_count++;
            return g;
        }
        if (bmf_str_eq_cstr(bmf_str_make(name, n), g->name)) return g;
    }
    return 0;
}

// Empties the table (unit tests).
static void golden_lint_signatures_reset(void) {
    bmf_memset(golden_signatures, 0, sizeof golden_signatures);
    golden_signature_count = 0;
}

// Adds the declarations and definitions of the stripped source s[0..len) to the table: a name
// whose statement starts with its return type (identifiers and `*` only, back to a `;`, `{`, `}`,
// a preprocessor line or the start of the file, with at least one identifier and no statement
// keyword such as `return`), then its parenthesized parameters, then `{` or `;`. So `x = a * f(p);`
// is a call, `u32 f(T* p);` and `static T* f(T* p) {` are declarations.
static void golden_lint_signatures(const char* s, i32 len) {
    static const char* const statement_words[] = { "return", "else", "case", "do", "goto", "sizeof", "define", "if", "while", "for", "switch", "typedef" };
    for (i32 i = 0; i < len; i++) {
        if (s[i] != '(') continue;
        i32 name_end = i;
        while (name_end > 0 && (s[name_end - 1] == ' ' || s[name_end - 1] == '\t')) name_end--;
        i32 name_start = name_end;
        while (name_start > 0 && golden_lint_ident_char(s[name_start - 1])) name_start--;
        if (name_start == name_end || name_end - name_start >= 64 || (s[name_start] >= '0' && s[name_start] <= '9')) continue;
        // Walk back over the return type to where its statement starts.
        i32 q = name_start, words = 0;
        b32 declaration = 0, statement = 0;
        for (;;) {
            if (q == 0) { declaration = 1; break; }
            char c = s[q - 1];
            if (c == ';' || c == '{' || c == '}') { declaration = 1; break; }
            if (c == '\n') {
                // A preprocessor line ends the walk too (`#include` above a definition).
                i32 line_start = q - 1;
                while (line_start > 0 && s[line_start - 1] != '\n') line_start--;
                i32 first = line_start;
                while (first < q - 1 && (s[first] == ' ' || s[first] == '\t')) first++;
                if (s[first] == '#' && !(q >= 2 && s[q - 2] == '\\')) { declaration = 1; break; }
                q--;
                continue;
            }
            if (c == ' ' || c == '\t' || c == '\r' || c == '*') { q--; continue; }
            if (!golden_lint_ident_char(c)) break;
            i32 word_end = q;
            while (q > 0 && golden_lint_ident_char(s[q - 1])) q--;
            bmf_str word = bmf_str_make(s + q, word_end - q);
            for (i32 k = 0; k < (i32)(sizeof statement_words / sizeof statement_words[0]) && !statement; k++) statement = bmf_str_eq_cstr(word, statement_words[k]);
            words++;
        }
        if (!declaration || statement || words == 0) continue;
        i32 close = golden_lint_close(s, len, i);
        i32 after = close + 1;
        while (after < len && (s[after] == ' ' || s[after] == '\t' || s[after] == '\r' || s[after] == '\n')) after++;
        if (close >= len || after >= len || (s[after] != '{' && s[after] != ';')) continue;
        u32 bits = 0;
        i32 param = 0, start = i + 1, depth = 0;
        for (i32 k = i + 1; k <= close; k++) {
            if (s[k] == '(' || s[k] == '[') depth++;
            else if ((s[k] == ')' || s[k] == ']') && k != close) depth--;
            if (k != close && !(s[k] == ',' && depth == 0)) continue;
            // s[start..k): one parameter.
            i32 star = start;
            while (star < k && s[star] != '*') star++;
            b32 constant = 0;
            for (i32 c = start; c + 5 <= star && !constant; c++)
                constant = bmf_str_starts_with(bmf_str_make(s + c, star - c), bmf_str_from_cstr("const")) && (c == start || !golden_lint_ident_char(s[c - 1])) &&
                           (c + 5 == star || !golden_lint_ident_char(s[c + 5]));
            if (star < k && !constant && param < 32) bits |= 1u << param;
            param++;
            start = k + 1;
        }
        if (!bits) continue;
        golden_signature* g = golden_signature_slot(s + name_start, name_end - name_start, 1);
        if (g) g->pointer_params |= bits;
    }
}

// The rule above on one source (label = its path for messages). Returns the number of findings and
// writes "label:line: what" lines into report (as many as fit). The file's own signatures join the
// table first (golden_lint_arg_order adds every scanned file's before checking any).
static i32 golden_lint_arg_order_source(const char* label, const char* text, i32 len, char* report, i32 report_capacity) {
    i64 mark = bmf_arena_mark(&golden_arena);
    char* s = (char*)bmf_arena_push_aligned(&golden_arena, len + 1, 16);
    golden_lint_strip(text, len, s);
    s[len] = 0;
    golden_lint_signatures(s, len);
    // Pass 1: the file's own functions with a bmf_rng* parameter: a name, its parenthesized list
    // holding `bmf_rng` then `*`, then `{` or `;`.
    static char local[64][64];
    i32 local_count = 0;
    for (i32 i = 0; i < len; i++) {
        if (s[i] != '(') continue;
        i32 name_end = i;
        while (name_end > 0 && (s[name_end - 1] == ' ' || s[name_end - 1] == '\t')) name_end--;
        i32 name_start = name_end;
        while (name_start > 0 && golden_lint_ident_char(s[name_start - 1])) name_start--;
        if (name_start == name_end || name_end - name_start >= 64) continue;
        i32 close = golden_lint_close(s, len, i);
        b32 takes_rng = 0;
        for (i32 k = i + 1; k + 7 <= close && !takes_rng; k++) {
            if (!bmf_str_starts_with(bmf_str_make(s + k, close - k), bmf_str_from_cstr("bmf_rng")) || golden_lint_ident_char(s[k - 1])) continue;
            i32 m = k + 7;
            while (m < close && (s[m] == ' ' || s[m] == '\t')) m++;
            takes_rng = m < close && s[m] == '*';
        }
        i32 after = close + 1;
        while (after < len && (s[after] == ' ' || s[after] == '\t' || s[after] == '\r' || s[after] == '\n')) after++;
        if (!takes_rng || after >= len || (s[after] != '{' && s[after] != ';') || local_count >= 64) continue;
        bmf_memcpy(local[local_count], s + name_start, name_end - name_start);
        local[local_count][name_end - name_start] = 0;
        local_count++;
    }
    // Pass 2: every call (a name that is not a keyword, then '('): its top-level arguments, each
    // checked for a call of a drawing function anywhere inside it, and for the pointers its calls
    // pass to non-const pointer parameters.
    static const char* const keywords[] = { "if", "while", "for", "switch", "return", "sizeof", "_Alignof", "alignof", "defined", "_Static_assert",
                                            "typeof", "offsetof", "__attribute__", "do", "else", "case" };
    typedef struct { i32 argument; bmf_str function; char object[64]; } golden_pointer_use;
    static golden_pointer_use uses[64];
    i32 findings = 0, used = 0, line = 1;
    for (i32 i = 0; i < len; i++) {
        if (s[i] == '\n') { line++; continue; }
        if (s[i] != '(') continue;
        i32 name_end = i;
        while (name_end > 0 && (s[name_end - 1] == ' ' || s[name_end - 1] == '\t')) name_end--;
        i32 name_start = name_end;
        while (name_start > 0 && golden_lint_ident_char(s[name_start - 1])) name_start--;
        if (name_start == name_end || (s[name_start] >= '0' && s[name_start] <= '9')) continue;
        bmf_str name = bmf_str_make(s + name_start, name_end - name_start);
        b32 keyword = 0;
        for (i32 k = 0; k < (i32)(sizeof keywords / sizeof keywords[0]) && !keyword; k++) keyword = bmf_str_eq_cstr(name, keywords[k]);
        if (keyword) continue;
        i32 close = golden_lint_close(s, len, i);
        i32 drawing_arguments = 0, depth = 0, argument = 0, use_count = 0;
        b32 drawn = 0;   // the current argument holds a draw
        bmf_str first = { 0 }, second = { 0 };
        static i32 argument_start[64], argument_end[64];   // top-level arguments: s[start..end)
        argument_start[0] = i + 1;
        for (i32 k = i + 1; k <= close; k++) {
            char c = s[k];
            if (k == close || (c == ',' && depth == 0)) {
                drawing_arguments += drawn ? 1 : 0;
                drawn = 0;
                if (argument < 64) argument_end[argument] = k;
                argument++;
                if (argument < 64) argument_start[argument] = k + 1;
                continue;
            }
            if (c == '(' || c == '[' || c == '{') depth++;
            else if (c == ')' || c == ']' || c == '}') depth--;
            if (c != '(') continue;
            i32 e = k;
            while (e > i + 1 && (s[e - 1] == ' ' || s[e - 1] == '\t')) e--;
            i32 b = e;
            while (b > i + 1 && golden_lint_ident_char(s[b - 1])) b--;
            if (b == e) continue;
            if (!drawn && golden_lint_draw_name(s + b, e - b, local, local_count)) {
                drawn = 1;
                if (drawing_arguments == 0) first = bmf_str_make(s + b, e - b);
                else if (drawing_arguments == 1) second = bmf_str_make(s + b, e - b);
            }
            // The pointers this inner call passes to its non-const pointer parameters.
            golden_signature* g = golden_signature_slot(s + b, e - b, 0);
            if (!g) continue;
            i32 inner_close = golden_lint_close(s, close, k);
            i32 param = 0, start = k + 1, inner_depth = 0;
            for (i32 m = k + 1; m <= inner_close && m < close; m++) {
                if (s[m] == '(' || s[m] == '[' || s[m] == '{') inner_depth++;
                else if ((s[m] == ')' || s[m] == ']' || s[m] == '}') && m != inner_close) inner_depth--;
                if (m != inner_close && !(s[m] == ',' && inner_depth == 0)) continue;
                if (param < 32 && ((g->pointer_params >> param) & 1) && use_count < 64) {
                    golden_pointer_use* u = &uses[use_count];
                    i32 n = 0;
                    for (i32 q = start; q < m && n < 63; q++) if (s[q] != ' ' && s[q] != '\t' && s[q] != '\n' && s[q] != '\r') u->object[n++] = s[q];
                    u->object[n] = 0;
                    u->argument = argument;
                    u->function = bmf_str_make(s + b, e - b);
                    if (n > 0) use_count++;
                }
                param++;
                start = m + 1;
            }
        }
        // Two arguments passing the same pointer to non-const pointer parameters.
        i32 shared = -1, other = -1;
        for (i32 a = 0; a < use_count && shared < 0; a++)
            for (i32 b = a + 1; b < use_count && shared < 0; b++)
                if (uses[a].argument != uses[b].argument && bmf_cstr_eq(uses[a].object, uses[b].object)) { shared = a; other = b; }
        // An argument that reads a variable whose address another argument passes to a non-const
        // pointer parameter (task 3-91, the shape of 3-30's `check(t, f(&why), why)`). The address is
        // `&` and a name chain (`x`, `s.a`, `p->a`); a read is that chain as written (no blanks
        // inside) in another top-level argument, not part of a longer name or member (`y_x`,
        // `q.x`, `q->x`), not an address itself (`&x`), not a call (`x(`) and not under `sizeof`.
        i32 address_use = -1;
        for (i32 a = 0; a < use_count && address_use < 0; a++) {
            const char* object = uses[a].object;
            if (object[0] != '&' || !golden_lint_ident_char(object[1]) || (object[1] >= '0' && object[1] <= '9')) continue;
            const char* variable = object + 1;
            i32 variable_len = bmf_cstr_len(variable);
            b32 chain = 1;
            for (i32 q = 0; q < variable_len && chain; q++)
                chain = golden_lint_ident_char(variable[q]) || variable[q] == '.' || (variable[q] == '-' && variable[q + 1] == '>') || (variable[q] == '>' && q > 0 && variable[q - 1] == '-');
            if (!chain) continue;
            for (i32 r = 0; r < argument && r < 64 && address_use < 0; r++) {
                if (r == uses[a].argument) continue;
                for (i32 q = argument_start[r]; q + variable_len <= argument_end[r] && address_use < 0; q++) {
                    if (!bmf_str_starts_with(bmf_str_make(s + q, argument_end[r] - q), bmf_str_make(variable, variable_len))) continue;
                    if (golden_lint_ident_char(s[q - 1]) || s[q - 1] == '.' || (s[q - 1] == '>' && s[q - 2] == '-')) continue;
                    i32 after = q + variable_len;
                    if (golden_lint_ident_char(s[after])) continue;
                    while (after < argument_end[r] && (s[after] == ' ' || s[after] == '\t' || s[after] == '\r' || s[after] == '\n')) after++;
                    if (after < argument_end[r] && s[after] == '(') continue;   // a call of that name
                    i32 before = q;
                    while (before > argument_start[r] && (s[before - 1] == ' ' || s[before - 1] == '\t' || s[before - 1] == '\r' || s[before - 1] == '\n' || s[before - 1] == '(')) before--;
                    if (s[before - 1] == '&' && s[before - 2] != '&') continue;   // an address, not a read (`&&` is a read)
                    if (before - 6 >= argument_start[r] && bmf_str_starts_with(bmf_str_make(s + before - 6, 6), bmf_str_from_cstr("sizeof")) &&
                        !golden_lint_ident_char(s[before - 7])) continue;
                    address_use = a;
                }
            }
        }
        if (drawing_arguments < 2 && shared < 0 && address_use < 0) continue;
        findings++;
        if (used >= report_capacity - 1) continue;
        if (drawing_arguments >= 2)
            used += bmf_fmt_buf(report + used, report_capacity - used, "%s:%i: %S(...): %i arguments draw (%S, %S): argument order differs by ABI (win64 right to left, Linux and wasm left to right); draw into locals first\n",
                                label, line, name, drawing_arguments, first, second);
        else if (shared >= 0)
            used += bmf_fmt_buf(report + used, report_capacity - used, "%s:%i: %S(...): 2 arguments pass '%s' to a non-const pointer parameter (%S, %S): argument order differs by ABI (win64 right to left, Linux and wasm left to right); call them into locals first\n",
                                label, line, name, uses[shared].object, uses[shared].function, uses[other].function);
        else
            used += bmf_fmt_buf(report + used, report_capacity - used, "%s:%i: %S(...): an argument reads '%s' while another passes '%s' to a non-const pointer parameter (%S): argument order differs by ABI (win64 right to left, Linux and wasm left to right); call it into a local first\n",
                                label, line, name, uses[address_use].object + 1, uses[address_use].object, uses[address_use].function);
    }
    bmf_arena_pop_to(&golden_arena, mark);
    return findings;
}

// ---------------------------------------------------------------- processes and directories
// Runs `"exe" args` with `input` on stdin; stdout and stderr into golden_output. Returns the exit
// code (0xFFFFFFFF when it did not start).
#if BMF_OS_LINUX || BMF_OS_ANDROID   // the Linux core (processes, files) is Android's too (task 3-32)
// Linux (task 3-22b): test_linux_spawn (test_main.c) with `args` split as test_linux_split does;
// 256 + the signal when a signal ended the process.
static u32 golden_spawn(const char* exe, const char* args, const char* stdin_text, i32 stdin_length) {
    static char words[4096];
    const char* argv[64];
    argv[0] = exe;
    i32 count = 1 + test_linux_split(args, words, (i32)sizeof words, argv + 1, 62);
    argv[count] = 0;
    return test_linux_spawn(argv, stdin_text, stdin_length, golden_output, GOLDEN_OUTPUT);
}
#elif BMF_OS_MACOS
// macOS (task 3-42): test_apple_spawn (test_main.c), as Linux.
static u32 golden_spawn(const char* exe, const char* args, const char* stdin_text, i32 stdin_length) {
    static char words[4096];
    const char* argv[64];
    argv[0] = exe;
    i32 count = 1 + test_linux_split(args, words, (i32)sizeof words, argv + 1, 62);
    argv[count] = 0;
    return test_apple_spawn(argv, stdin_text, stdin_length, golden_output, GOLDEN_OUTPUT);
}
#else
static u32 golden_spawn(const char* exe, const char* args, const char* stdin_text, i32 stdin_length) {
    static char command[4096];
    static WCHAR wide_exe[1024], wide_command[4096];
    bmf_fmt_buf(command, (i32)sizeof command, "\"%s\" %s", exe, args);
    i32 n = bmf_utf8_to_utf16(bmf_str_from_cstr(exe), (u16*)wide_exe, 1023);
    wide_exe[n < 0 ? 0 : n] = 0;
    n = bmf_utf8_to_utf16(bmf_str_from_cstr(command), (u16*)wide_command, 4095);
    wide_command[n < 0 ? 0 : n] = 0;
    SECURITY_ATTRIBUTES sa = { sizeof(SECURITY_ATTRIBUTES), 0, 1 };
    HANDLE in_read = 0, in_write = 0, out_read = 0, out_write = 0;
    golden_output[0] = 0;
    if (!CreatePipe(&in_read, &in_write, &sa, 1 << 16) || !CreatePipe(&out_read, &out_write, &sa, 1 << 16)) return 0xFFFFFFFFu;
    SetHandleInformation(in_write, WIN32_HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(out_read, WIN32_HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si;
    bmf_memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = WIN32_STARTF_USESTDHANDLES;
    si.hStdInput = in_read;
    si.hStdOutput = out_write;
    si.hStdError = out_write;
    PROCESS_INFORMATION pi;
    bmf_memset(&pi, 0, sizeof pi);
    b32 started = CreateProcessW(wide_exe, wide_command, 0, 0, 1, 0, 0, 0, &si, &pi) != 0;
    CloseHandle(in_read);
    CloseHandle(out_write);
    if (started) {
        u32 written = 0;
        for (i32 done = 0; done < stdin_length; done += (i32)written)
            if (!WriteFile(in_write, stdin_text + done, (u32)(stdin_length - done), &written, 0) || !written) break;
    }
    CloseHandle(in_write);   // end of stdin
    i32 used = 0;
    if (started) {
        u32 got = 0;
        while (used < GOLDEN_OUTPUT - 1 && ReadFile(out_read, golden_output + used, (u32)(GOLDEN_OUTPUT - 1 - used), &got, 0) && got) used += (i32)got;
    }
    golden_output[used] = 0;
    CloseHandle(out_read);
    if (!started) return 0xFFFFFFFFu;
    WaitForSingleObject(pi.hProcess, (u32)WIN32_INFINITE);
    u32 code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return code;
}
#endif

#if !(BMF_OS_LINUX || BMF_OS_ANDROID || BMF_OS_MACOS)
// Byte order of two NUL-terminated names: < 0, 0, > 0.
static i32 golden_name_compare(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return (i32)(u8)*a - (i32)(u8)*b;
}
#endif

// Names (not paths) in `dir` ending in `suffix` (directories when `dirs`), sorted. Returns the count.
static i32 golden_list(const char* dir, const char* suffix, b32 dirs, char (*names)[128], i32 capacity) {
#if BMF_OS_LINUX || BMF_OS_ANDROID || BMF_OS_MACOS   // the Linux core (processes, files) is Android's too (task 3-32); macOS lists through the platform too (3-42)
    // bmf_platform_dir_list sorts in byte order already (task 3-22a).
    golden_init();
    i64 mark = bmf_arena_mark(&golden_arena);
    bmf_dir_entry* entries = 0;
    i32 entry_count = 0, count = 0;
    if (bmf_platform_dir_list(dir, &golden_arena, &entries, &entry_count) == BMF_OK) {
        for (i32 i = 0; i < entry_count; i++) {
            const char* name = entries[i].name;
            i32 m = bmf_cstr_len(name);
            if (m > 127 || name[0] == '.' || (entries[i].is_dir != 0) != (dirs != 0) || !bmf_str_ends_with(bmf_str_from_cstr(name), bmf_str_from_cstr(suffix)) || count >= capacity) continue;
            bmf_memcpy(names[count], name, (i64)m + 1);
            count++;
        }
    }
    bmf_arena_pop_to(&golden_arena, mark);
    return count;
#else
    char pattern[1200];
    WCHAR wide[1200];
    bmf_fmt_buf(pattern, (i32)sizeof pattern, "%s/*", dir);
    i32 n = bmf_utf8_to_utf16(bmf_str_from_cstr(pattern), (u16*)wide, 1199);
    wide[n < 0 ? 0 : n] = 0;
    WIN32_FIND_DATAW fd;
    HANDLE find = FindFirstFileW(wide, &fd);
    if (find == WIN32_INVALID_HANDLE_VALUE) return 0;
    i32 count = 0;
    do {
        char name[128];
        i32 len = 0;
        while (fd.cFileName[len]) len++;
        i32 m = bmf_utf16_to_utf8((const u16*)fd.cFileName, len, (u8*)name, 127);
        if (m < 0) continue;
        name[m] = 0;
        b32 is_dir = (fd.dwFileAttributes & WIN32_FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (name[0] == '.' || is_dir != dirs || !bmf_str_ends_with(bmf_str_from_cstr(name), bmf_str_from_cstr(suffix)) || count >= capacity) continue;
        bmf_memcpy(names[count], name, (i64)m + 1);
        count++;
    } while (FindNextFileW(find, &fd));
    FindClose(find);
    for (i32 i = 1; i < count; i++)   // insertion sort: listing order is not guaranteed
        for (i32 j = i; j > 0 && golden_name_compare(names[j - 1], names[j]) > 0; j--) {
            char tmp[128];
            bmf_memcpy(tmp, names[j], 128);
            bmf_memcpy(names[j], names[j - 1], 128);
            bmf_memcpy(names[j - 1], tmp, 128);
        }
    return count;
#endif
}

// ---------------------------------------------------------------- results
static i32 golden_run, golden_passed, golden_inexact;

static void golden_result(const char* name, b32 ok, i64 ms, const char* message) {
    char line[8192];
    bmf_json_writer w;
    bmf_json_init(&w, line, (i32)sizeof line - 1);
    bmf_json_object_begin(&w);
    bmf_json_key(&w, "test"); bmf_json_string(&w, name);
    bmf_json_key(&w, "ok"); bmf_json_i64(&w, ok ? 1 : 0);
    bmf_json_key(&w, "ms"); bmf_json_i64(&w, ms);
    if (!ok) { bmf_json_key(&w, "msg"); bmf_json_string(&w, message); }
    bmf_json_object_end(&w);
    line[w.len] = '\n';
    line[w.len + 1] = 0;
    test_out(line);
    golden_run++;
    golden_passed += ok ? 1 : 0;
}

// golden_result for a golden shot: a pass that is not exact (some channel differs, within the
// tolerance) also reports "max_channel_diff" and "pixels_over_tolerance" and counts as inexact in
// the summary (task 2-60).
static void golden_result_image(const char* name, b32 ok, i64 ms, const char* message, i32 max_channel_diff, i64 pixels_over) {
    if (!ok || max_channel_diff <= 0) { golden_result(name, ok, ms, message); return; }
    char line[1024];
    bmf_json_writer w;
    bmf_json_init(&w, line, (i32)sizeof line - 1);
    bmf_json_object_begin(&w);
    bmf_json_key(&w, "test"); bmf_json_string(&w, name);
    bmf_json_key(&w, "ok"); bmf_json_i64(&w, 1);
    bmf_json_key(&w, "ms"); bmf_json_i64(&w, ms);
    bmf_json_key(&w, "max_channel_diff"); bmf_json_i64(&w, max_channel_diff);
    bmf_json_key(&w, "pixels_over_tolerance"); bmf_json_i64(&w, pixels_over);
    bmf_json_object_end(&w);
    line[w.len] = '\n';
    line[w.len + 1] = 0;
    test_out(line);
    golden_run++;
    golden_passed++;
    golden_inexact++;
}

// golden_result for a Vulkan (hardware) check (task 3-15): its largest channel difference from the
// d3d11 golden and the pixels beyond the parity tolerance are always reported (images: -1 for a
// replay), and never counted as inexact: hardware drivers differ from WARP by design (A-19).
static void golden_result_parity(const char* name, b32 ok, i64 ms, const char* message, i32 max_channel_diff, i64 pixels_over) {
    if (!ok || max_channel_diff < 0) { golden_result(name, ok, ms, message); return; }
    char line[1024];
    bmf_json_writer w;
    bmf_json_init(&w, line, (i32)sizeof line - 1);
    bmf_json_object_begin(&w);
    bmf_json_key(&w, "test"); bmf_json_string(&w, name);
    bmf_json_key(&w, "ok"); bmf_json_i64(&w, 1);
    bmf_json_key(&w, "ms"); bmf_json_i64(&w, ms);
    bmf_json_key(&w, "max_channel_diff"); bmf_json_i64(&w, max_channel_diff);
    bmf_json_key(&w, "pixels_over_parity"); bmf_json_i64(&w, pixels_over);
    bmf_json_object_end(&w);
    line[w.len] = '\n';
    line[w.len + 1] = 0;
    test_out(line);
    golden_run++;
    golden_passed++;
}

// Vulkan for the .vulkan checks (task 3-15): 0 not tried yet, 1 starts, -1 cannot start here
// (golden_vulkan_reason says why: the start line's gpu_backend_unavailable detail).
static i32 golden_vulkan_state;
static char golden_vulkan_reason[512];

// 1 when `golden_output` (a run with --gpu vulkan) says Vulkan cannot start here; remembers why.
static b32 golden_vulkan_unavailable(void) {
    i32 at = bmf_str_find(bmf_str_from_cstr(golden_output), bmf_str_from_cstr("gpu_backend_unavailable"), 0);
    if (at < 0) return 0;
    while (at > 0 && golden_output[at - 1] != '\n') at--;
    i32 end = at;
    while (golden_output[end] && golden_output[end] != '\n') end++;
    bmf_fmt_buf(golden_vulkan_reason, (i32)sizeof golden_vulkan_reason, "%S", bmf_str_make(golden_output + at, end - at));
    golden_vulkan_state = -1;
    return 1;
}

// The last `count` lines of golden_output (for failure messages).
static const char* golden_output_tail(i32 count) {
    i32 n = bmf_cstr_len(golden_output);
    while (n > 0 && (golden_output[n - 1] == '\n' || golden_output[n - 1] == '\r')) n--;
    i32 at = n;
    for (i32 lines = 0; at > 0; at--)
        if (golden_output[at - 1] == '\n' && ++lines == count) break;
    return golden_output + at;
}

// ---------------------------------------------------------------- scenarios
// The game's own tick rate (the `hello` response), or 0.
static i32 golden_game_rate(const char* exe) {
    const char* request = "hello\nquit\n";
    if (golden_spawn(exe, "--headless --control --no-gpu", request, bmf_cstr_len(request)) != 0) return 0;
    i32 at = bmf_str_find(bmf_str_from_cstr(golden_output), bmf_str_from_cstr("\"tick_rate\":"), 0);
    if (at < 0) return 0;
    i64 rate = 0;
    const char* p = golden_output + at + 12;
    while (*p >= '0' && *p <= '9') rate = rate * 10 + (*p++ - '0');
    return (i32)rate;
}

// Records scenario `stem` of `game` at `rate` (base = the game's own rate). Returns 1 on success;
// on failure writes the reason.
static b32 golden_record(const char* game, const char* exe, const char* tests_dir, const char* stem, bmf_str script,
                         i32 rate, i32 base, char* error, i32 error_capacity) {
    char replay_path[1200], golden_dir[1200];
    bmf_fmt_buf(replay_path, (i32)sizeof replay_path, "%s/%s.%ihz.bmfr", tests_dir, stem, rate);
    bmf_fmt_buf(golden_dir, (i32)sizeof golden_dir, "%s/golden", tests_dir);
    bmf_platform_dir_create(golden_dir);
    bmf_fmt_buf(golden_dir, (i32)sizeof golden_dir, "%s/golden/d3d11", tests_dir);
    bmf_platform_dir_create(golden_dir);
    char record_path[1200];
    bmf_fmt_buf(record_path, (i32)sizeof record_path, "%s/out/test/golden/%s.%s.%ihz.bmfr", golden_root_dir, game, stem, rate);
    char out_dir[1200];
    bmf_fmt_buf(out_dir, (i32)sizeof out_dir, "%s/out/test/golden", golden_root_dir);
    bmf_platform_dir_create(out_dir);

    // The protocol input: the script with scaled tick counts and golden shots into out/test/golden.
    u64 seed = 0;
    i32 width = 320, height = 180;
    char flags[1400];          // `flags` lines (task 2-04): extra game flags for the recording run
    i32 flags_used = 0;
    flags[0] = 0;
    char labels[64][64];
    i32 label_count = 0;
    i32 used = bmf_fmt_buf(golden_input, (i32)sizeof golden_input, "record start %s\n", record_path);
    for (i32 at = 0; at < script.len;) {
        i32 end = at;
        while (end < script.len && script.ptr[end] != '\n') end++;
        bmf_str line = bmf_str_slice(script, at, end);
        at = end + 1;
        while (line.len > 0 && (line.ptr[line.len - 1] == '\r' || line.ptr[line.len - 1] == ' ')) line.len--;
        bmf_str tokens[8];
        i32 count = 0;
        for (i32 i = 0; i < line.len && count < 8;) {
            while (i < line.len && line.ptr[i] == ' ') i++;
            i32 start = i;
            while (i < line.len && line.ptr[i] != ' ') i++;
            if (i > start) tokens[count++] = bmf_str_slice(line, start, i);
        }
        if (count == 0 || tokens[0].ptr[0] == '#') continue;
        i64 value = 0;
        // `flags --utc-day YYYYMMDD --save FILE --jobs N` (task 2-04): passed to the recording run only;
        // the date and the save enter the state in init, so the replays carry them. A relative --save
        // FILE is in the game's folder and is copied first (the run may write its save: the copy
        // takes that, the file in the folder stays as committed).
        if (bmf_str_eq_cstr(tokens[0], "flags")) {
            if (count < 3 || count % 2 == 0) {
                bmf_fmt_buf(error, error_capacity, "%s.script: '%S': flags takes pairs: --utc-day YYYYMMDD, --save FILE, --jobs N", stem, line);
                return 0;
            }
            for (i32 k = 1; k + 1 < count; k += 2) {
                b32 save = bmf_str_eq_cstr(tokens[k], "--save");
                if (!save && !bmf_str_eq_cstr(tokens[k], "--utc-day") && !bmf_str_eq_cstr(tokens[k], "--jobs")) {
                    bmf_fmt_buf(error, error_capacity, "%s.script: '%S': flag '%S' is not allowed in a script (allowed: --utc-day, --save, --jobs; "
                                "the runner sets --headless --control --tick-rate --seed --size: use the seed and size lines)", stem, line, tokens[k]);
                    return 0;
                }
                bmf_str flag_value = tokens[k + 1];
                char save_copy[1200];
                if (save) {
                    char source[1200];
                    b32 absolute = flag_value.len > 1 && (flag_value.ptr[0] == '/' || flag_value.ptr[1] == ':');
                    i32 tests_len = bmf_cstr_len(tests_dir);   // <game folder>/tests: the game folder is its parent
                    if (absolute) bmf_fmt_buf(source, (i32)sizeof source, "%S", flag_value);
                    else bmf_fmt_buf(source, (i32)sizeof source, "%S/%S", bmf_str_make(tests_dir, tests_len > 6 ? tests_len - 6 : tests_len), flag_value);
                    bmf_fmt_buf(save_copy, (i32)sizeof save_copy, "%s/%s.%s.%ihz.sav", out_dir, game, stem, rate);
                    i64 mark = bmf_arena_mark(&golden_arena);
                    bmf_str save_file;
                    if (golden_read(source, &save_file)) {
                        bmf_platform_file_write_atomic(save_copy, save_file.ptr, save_file.len);
                    } else {
                        bmf_platform_file_delete(save_copy);   // no save yet: the game starts without one
                    }
                    bmf_arena_pop_to(&golden_arena, mark);
                    flag_value = bmf_str_from_cstr(save_copy);
                }
                flags_used += bmf_fmt_buf(flags + flags_used, (i32)sizeof flags - flags_used, " %S %S", tokens[k], flag_value);
            }
            continue;
        }
        if (bmf_str_eq_cstr(tokens[0], "seed") && count == 2 && bmf_parse_i64(tokens[1], &value) == BMF_OK) { seed = (u64)value; continue; }
        if (bmf_str_eq_cstr(tokens[0], "size") && count == 2) {
            i32 x = bmf_str_find(tokens[1], bmf_str_from_cstr("x"), 0);
            i64 w = 0, h = 0;
            if (x < 0 || bmf_parse_i64(bmf_str_slice(tokens[1], 0, x), &w) != BMF_OK || bmf_parse_i64(bmf_str_slice(tokens[1], x + 1, tokens[1].len), &h) != BMF_OK) {
                bmf_fmt_buf(error, error_capacity, "%s.script: bad line '%S'", stem, line);
                return 0;
            }
            width = (i32)w, height = (i32)h;
            continue;
        }
        if (bmf_str_eq_cstr(tokens[0], "golden") && count == 2) {
            if (label_count >= 64) { bmf_fmt_buf(error, error_capacity, "%s.script: more than 64 golden shots", stem); return 0; }
            bmf_fmt_buf(labels[label_count], 64, "%S", tokens[1]);
            used += bmf_fmt_buf(golden_input + used, (i32)sizeof golden_input - used, "shot %s/%s.%s.%ihz.%S.png\n", out_dir, game, stem, rate, tokens[1]);
            label_count++;
            continue;
        }
        // Tick counts: `step N`, `press A N`, `axis A X Y N` (the last token).
        i32 tick_token = bmf_str_eq_cstr(tokens[0], "step") && count == 2 ? 1
                       : bmf_str_eq_cstr(tokens[0], "press") && count == 3 ? 2
                       : bmf_str_eq_cstr(tokens[0], "axis") && count == 5 ? 4 : -1;
        if (tick_token > 0) {
            if (bmf_parse_i64(tokens[tick_token], &value) != BMF_OK || (value * rate) % base != 0) {
                bmf_fmt_buf(error, error_capacity, "%s.script: '%S': the tick count must scale from %i Hz to %i Hz exactly", stem, line, base, rate);
                return 0;
            }
            for (i32 k = 0; k < count; k++) {
                if (k == tick_token) used += bmf_fmt_buf(golden_input + used, (i32)sizeof golden_input - used, "%li", value * rate / base);
                else used += bmf_fmt_buf(golden_input + used, (i32)sizeof golden_input - used, "%S", tokens[k]);
                used += bmf_fmt_buf(golden_input + used, (i32)sizeof golden_input - used, k + 1 < count ? " " : "\n");
            }
            continue;
        }
        used += bmf_fmt_buf(golden_input + used, (i32)sizeof golden_input - used, "%S\n", line);
    }
    used += bmf_fmt_buf(golden_input + used, (i32)sizeof golden_input - used, "record stop\nquit\n");

    char args[1700];
    bmf_fmt_buf(args, (i32)sizeof args, "--headless --control --tick-rate %i --seed %lu --size %ix%i%s", rate, seed, width, height, flags);
    u32 code = golden_spawn(exe, args, golden_input, used);
    if (code != 0 || bmf_str_find(bmf_str_from_cstr(golden_output), bmf_str_from_cstr("{\"ok\":0"), 0) >= 0) {
        i32 at = bmf_str_find(bmf_str_from_cstr(golden_output), bmf_str_from_cstr("{\"ok\":0"), 0);
        bmf_fmt_buf(error, error_capacity, "recording %s at %i Hz failed (exit %u): %s", stem, rate, code, at >= 0 ? golden_output + at : golden_output_tail(3));
        return 0;
    }

    // The replay, then each shot with its sidecar (tick and size from the shot's response).
    i64 mark = bmf_arena_mark(&golden_arena);
    bmf_str file;
    if (!golden_read(record_path, &file)) { bmf_fmt_buf(error, error_capacity, "no recording at '%s'", record_path); return 0; }
    golden_write(replay_path, file.ptr, file.len, (i64)offsetof(bmf_replay_header, build_id), 8);
    bmf_arena_pop_to(&golden_arena, mark);
    i32 search = 0;
    for (i32 l = 0; l < label_count; l++) {
        i32 at = bmf_str_find(bmf_str_from_cstr(golden_output), bmf_str_from_cstr("\"width\":"), search);
        i32 tick_at = at < 0 ? -1 : bmf_str_find(bmf_str_from_cstr(golden_output), bmf_str_from_cstr("\"tick\":"), at);
        if (tick_at < 0) { bmf_fmt_buf(error, error_capacity, "shot %s: no response", labels[l]); return 0; }
        search = tick_at + 1;
        i64 tick = 0;
        for (const char* p = golden_output + tick_at + 7; *p >= '0' && *p <= '9'; p++) tick = tick * 10 + (*p - '0');
        char shot_path[1200], png_path[1200], sidecar[256];
        bmf_fmt_buf(shot_path, (i32)sizeof shot_path, "%s/%s.%s.%ihz.%s.png", out_dir, game, stem, rate, labels[l]);
        bmf_fmt_buf(png_path, (i32)sizeof png_path, "%s/golden/d3d11/%s.%ihz.%s.png", tests_dir, stem, rate, labels[l]);
        if (!golden_read(shot_path, &file)) { bmf_fmt_buf(error, error_capacity, "no shot at '%s'", shot_path); return 0; }
        // The game's shot is fast-compressed (bmf_png_write_fast); goldens keep bmf_png_write's
        // smaller bytes (task 2-06), so the same pixels give the same golden file as before.
        bmf_png_image image;
        if (bmf_png_decode(file.ptr, file.len, &golden_arena, &image) != BMF_OK) { bmf_fmt_buf(error, error_capacity, "the shot '%s' is not a readable PNG", shot_path); return 0; }
        i64 capacity = bmf_png_write_size(image.width, image.height);
        u8* png = (u8*)bmf_arena_push_aligned(&golden_arena, capacity, 16);
        golden_write(png_path, png, bmf_png_write(image.rgba, image.width, image.height, png, capacity), 0, 0);
        bmf_arena_pop_to(&golden_arena, mark);
        i32 length = bmf_fmt_buf(sidecar, (i32)sizeof sidecar, "replay %s.%ihz.bmfr\ntick %li\nsize %ix%i\n", stem, rate, tick, width, height);
        bmf_fmt_buf(png_path, (i32)sizeof png_path, "%s/golden/d3d11/%s.%ihz.%s.shot", tests_dir, stem, rate, labels[l]);
        golden_write(png_path, sidecar, length, 0, 0);
    }
    return 1;
}

// Checks one .shot golden: plays its replay to the tick, shoots and compares with the .png.
// `kind` GOLDEN_SHOT_VULKAN (task 3-15): rendered with --gpu vulkan --hardware-gpu, compared at the
// parity tolerance, named golden.<g>.<shot>.vulkan. GOLDEN_SHOT_LINUX (task 3-29, the Linux runner
// in WSL): `exe` is the linux64 release --agent build, rendered with --gpu vulkan (lavapipe there),
// compared with the d3d11 golden at the parity tolerance, named golden.<g>.<shot>.linux.
typedef enum golden_shot_kind { GOLDEN_SHOT_D3D11 = 0, GOLDEN_SHOT_VULKAN = 1, GOLDEN_SHOT_LINUX = 2 } golden_shot_kind;
static void golden_check_shot(const char* game, const char* exe, const char* tests_dir, const char* shot_name, golden_shot_kind kind) {
    b32 vulkan = kind == GOLDEN_SHOT_VULKAN;
    b32 parity = kind != GOLDEN_SHOT_D3D11;
    i64 start = bmf_platform_time_ns();
    char name[256], path[1200], message[2048];
    i32 stem_length = bmf_cstr_len(shot_name) - 5;   // without ".shot"
    bmf_fmt_buf(name, (i32)sizeof name, "golden.%s.%S%s", game, bmf_str_make(shot_name, stem_length),
                kind == GOLDEN_SHOT_VULKAN ? ".vulkan" : kind == GOLDEN_SHOT_LINUX ? (BMF_OS_ANDROID ? ".android" : BMF_OS_MACOS ? ".macos" : ".linux") : "");
    bmf_fmt_buf(path, (i32)sizeof path, "%s/golden/d3d11/%s", tests_dir, shot_name);
    i64 mark = bmf_arena_mark(&golden_arena);
    bmf_str sidecar;
    char replay[256] = { 0 };
    i64 tick = -1, width = 0, height = 0;
    if (golden_read(path, &sidecar)) {
        for (i32 at = 0; at < sidecar.len;) {
            i32 end = at;
            while (end < sidecar.len && sidecar.ptr[end] != '\n') end++;
            bmf_str line = bmf_str_slice(sidecar, at, end);
            at = end + 1;
            if (bmf_str_starts_with(line, bmf_str_from_cstr("replay "))) bmf_fmt_buf(replay, (i32)sizeof replay, "%S", bmf_str_slice(line, 7, line.len));
            if (bmf_str_starts_with(line, bmf_str_from_cstr("tick "))) bmf_parse_i64(bmf_str_slice(line, 5, line.len), &tick);
            if (bmf_str_starts_with(line, bmf_str_from_cstr("size "))) {
                bmf_str v = bmf_str_slice(line, 5, line.len);
                i32 x = bmf_str_find(v, bmf_str_from_cstr("x"), 0);
                if (x > 0) { bmf_parse_i64(bmf_str_slice(v, 0, x), &width); bmf_parse_i64(bmf_str_slice(v, x + 1, v.len), &height); }
            }
        }
    }
    bmf_arena_pop_to(&golden_arena, mark);
    char replay_path[1200];
    bmf_fmt_buf(replay_path, (i32)sizeof replay_path, "%s/%s", tests_dir, replay);
    bmf_replay_header h;
    char error[512];
    if (!replay[0] || tick < 0 || width <= 0 || height <= 0) {
        bmf_fmt_buf(message, (i32)sizeof message, "%s: needs lines 'replay F', 'tick T', 'size WxH'", path);
        golden_result(name, 0, 0, message);
        return;
    }
    if (bmf_replay_peek(replay_path, &h, error, (i32)sizeof error) != BMF_OK || tick < h.start_tick || tick > h.end_tick) {
        bmf_fmt_buf(message, (i32)sizeof message, "%s: replay '%s': %s", path, replay_path, bmf_replay_peek(replay_path, &h, error, (i32)sizeof error) != BMF_OK ? error : "the tick is outside it");
        golden_result(name, 0, 0, message);
        return;
    }
    char shot_path[1200], args[1400], requests[1400];
    bmf_fmt_buf(shot_path, (i32)sizeof shot_path, "%s/out/test/golden/%s.check.png", golden_root_dir, name);
    bmf_fmt_buf(args, (i32)sizeof args, "--replay \"%s\" --control --headless --size %lix%li%s", replay_path, width, height,
                vulkan ? " --gpu vulkan --hardware-gpu" : kind == GOLDEN_SHOT_LINUX ? (BMF_OS_MACOS ? " --gpu metal" : " --gpu vulkan") : "");
    i32 length = bmf_fmt_buf(requests, (i32)sizeof requests, "step %li\nshot %s\nquit\n", tick - h.start_tick, shot_path);
    u32 code = golden_spawn(exe, args, requests, length);
    bmf_str png;
    i32 w = 0, hgt = 0;
    if (vulkan && code != 0 && golden_vulkan_unavailable()) {
        bmf_arena_pop_to(&golden_arena, mark);
        return;   // reported once per game by golden_game
    }
    if (code != 0 || !golden_read(shot_path, &png)) {
        bmf_fmt_buf(message, (i32)sizeof message, "playing '%s' to tick %li failed (exit %u): %s", replay_path, tick, code, golden_output_tail(3));
        golden_result(name, 0, (bmf_platform_time_ns() - start) / 1000000, message);
        bmf_arena_pop_to(&golden_arena, mark);
        return;
    }
    i64 bytes = width * height * 4;
    u8* actual = (u8*)bmf_arena_push_aligned(&golden_arena, bytes, 64);
    b32 ok = golden_png_read(png.ptr, png.len, actual, bytes, &w, &hgt) && w == width && hgt == height;
    char golden_png[1200], out_stem[1200];
    bmf_fmt_buf(golden_png, (i32)sizeof golden_png, "%s/golden/d3d11/%S.png", tests_dir, bmf_str_make(shot_name, stem_length));
    bmf_fmt_buf(out_stem, (i32)sizeof out_stem, "%s/out/test/golden/%s", golden_root_dir, name);
    i32 max_channel_diff = -1;
    i64 pixels_over = 0;
    if (ok) ok = golden_compare_image_within(golden_png, actual, w, hgt, out_stem, message, (i32)sizeof message, &max_channel_diff, &pixels_over,
                                             parity ? (i32)GOLDEN_PARITY_TOLERANCE : (i32)GOLDEN_TOLERANCE, parity ? GOLDEN_PARITY_MAX_FRACTION : GOLDEN_MAX_FRACTION);
    else bmf_fmt_buf(message, (i32)sizeof message, "the shot '%s' is not a readable %lix%li PNG", shot_path, width, height);
    bmf_platform_file_delete(shot_path);
    bmf_arena_pop_to(&golden_arena, mark);
    if (parity) golden_result_parity(name, ok, (bmf_platform_time_ns() - start) / 1000000, message, max_channel_diff, pixels_over);
    else golden_result_image(name, ok, (bmf_platform_time_ns() - start) / 1000000, message, max_channel_diff, pixels_over);
}

// Updates (when selected) and checks the goldens of one game (`parent` "games") or bench scene
// (`parent` "tests/bench").
static void golden_game(const char* parent, const char* game, const char* filter) {
    char tests_dir[1200], exe[1200], name[256], message[4096];
    bmf_fmt_buf(tests_dir, (i32)sizeof tests_dir, "%s/%s/%s/tests", golden_root_dir, parent, game);
    bmf_fmt_buf(exe, (i32)sizeof exe, "%s/out/%s/win64-debug/game.exe", golden_root_dir, game);
    static char names[GOLDEN_MAX_NAMES][128];
    bmf_file_info info;
    if (bmf_platform_file_info(exe, &info) != BMF_OK) {
        bmf_fmt_buf(name, (i32)sizeof name, "golden.%s", game);
        bmf_fmt_buf(message, (i32)sizeof message, "'%s' is not built (build win64 debug %s/%s)", exe, parent, game);
        golden_result(name, 0, 0, message);
        return;
    }

    // Scripts: update the selected ones; a script without recordings fails.
    i32 script_count = golden_list(tests_dir, ".script", 0, names, GOLDEN_MAX_NAMES);
    i32 base = 0;
    for (i32 i = 0; i < script_count; i++) {
        char stem[128];
        bmf_fmt_buf(stem, (i32)sizeof stem, "%S", bmf_str_make(names[i], bmf_cstr_len(names[i]) - 7));
        bmf_fmt_buf(name, (i32)sizeof name, "%s.%s", game, stem);
        char script_path[1200];
        bmf_fmt_buf(script_path, (i32)sizeof script_path, "%s/%s", tests_dir, names[i]);
        if (golden_update_matches(name)) {
            i64 start = bmf_platform_time_ns();
            if (!base) base = golden_game_rate(exe);
            i64 mark = bmf_arena_mark(&golden_arena);
            bmf_str script;
            b32 ok = base > 0 && golden_read(script_path, &script);
            if (!ok) bmf_fmt_buf(message, (i32)sizeof message, base > 0 ? "cannot read '%s'" : "cannot get the tick rate of '%s'", base > 0 ? script_path : exe);
            i32 rates[2] = { base, 120 };
            for (i32 r = 0; r < (base == 120 ? 1 : 2) && ok; r++)
                ok = golden_record(game, exe, tests_dir, stem, script, rates[r], base, message, (i32)sizeof message);
            bmf_arena_pop_to(&golden_arena, mark);
            char update_name[300];
            bmf_fmt_buf(update_name, (i32)sizeof update_name, "golden.%s.update", name);
            golden_result(update_name, ok, (bmf_platform_time_ns() - start) / 1000000, message);
        }
        static char recorded[GOLDEN_MAX_NAMES][128];
        i32 recorded_count = golden_list(tests_dir, ".bmfr", 0, recorded, GOLDEN_MAX_NAMES);
        char prefix[140];
        bmf_fmt_buf(prefix, (i32)sizeof prefix, "%s.", stem);
        b32 has_recording = 0;
        for (i32 k = 0; k < recorded_count; k++) has_recording |= bmf_str_starts_with(bmf_str_from_cstr(recorded[k]), bmf_str_from_cstr(prefix));
        bmf_fmt_buf(name, (i32)sizeof name, "golden.%s.%s", game, stem);
        if (!has_recording && bmf_str_find(bmf_str_from_cstr(name), bmf_str_from_cstr(filter), 0) >= 0) {
            bmf_fmt_buf(message, (i32)sizeof message, "%s has no recordings (create them with build test --update-golden %s.%s)", script_path, game, stem);
            golden_result(name, 0, 0, message);
        }
    }

    // Replays. Vulkan checks (task 3-15) for the games that are not test scenes.
    b32 vulkan = bmf_cstr_eq(parent, "games") && game[0] != '_';
    i32 replay_count = golden_list(tests_dir, ".bmfr", 0, names, GOLDEN_MAX_NAMES);
    for (i32 i = 0; i < replay_count; i++) {
        bmf_fmt_buf(name, (i32)sizeof name, "golden.%s.%S", game, bmf_str_make(names[i], bmf_cstr_len(names[i]) - 5));
        if (bmf_str_find(bmf_str_from_cstr(name), bmf_str_from_cstr(filter), 0) < 0) continue;
        i64 start = bmf_platform_time_ns();
        char args[1400];
        bmf_fmt_buf(args, (i32)sizeof args, "--replay \"%s/%s\" --verify", tests_dir, names[i]);
        u32 code = golden_spawn(exe, args, "", 0);
        i32 at = bmf_str_find(bmf_str_from_cstr(golden_output), bmf_str_from_cstr("\"verify\":\"mismatch\""), 0);
        while (at > 0 && golden_output[at - 1] != '\n') at--;
        bmf_fmt_buf(message, (i32)sizeof message, "--replay --verify exit %u: %s", code, at >= 0 ? golden_output + at : golden_output_tail(3));
        golden_result(name, code == 0, (bmf_platform_time_ns() - start) / 1000000, message);

        // The same replay played through the protocol with a 517 x 293 view (an odd size no
        // script uses; bmf_ctx.view_size differs from the recording's) and every dispatched kernel
        // on its baseline path (--simd baseline, task 2-50): the checkpoints must match.
        bmf_fmt_buf(name, (i32)sizeof name, "golden.%s.%S.resized", game, bmf_str_make(names[i], bmf_cstr_len(names[i]) - 5));
        start = bmf_platform_time_ns();
        char replay_path[1200];
        bmf_fmt_buf(replay_path, (i32)sizeof replay_path, "%s/%s", tests_dir, names[i]);
        bmf_replay_header header;
        char error[256];
        if (bmf_replay_peek(replay_path, &header, error, (i32)sizeof error) != BMF_OK) {
            golden_result(name, 0, 0, error);
            continue;
        }
        char requests[1400];
        i32 requests_length = bmf_fmt_buf(requests, (i32)sizeof requests, "replay %s\nstep %li\nquit\n", replay_path, header.end_tick - header.start_tick);
        char resized_args[128];
        bmf_fmt_buf(resized_args, (i32)sizeof resized_args, "--headless --control --size 517x293 --tick-rate %i --simd baseline", header.tick_rate);
        code = golden_spawn(exe, resized_args, requests, requests_length);
        b32 verified = bmf_str_find(bmf_str_from_cstr(golden_output), bmf_str_from_cstr("\"verify\":\"ok\""), 0) >= 0;
        at = bmf_str_find(bmf_str_from_cstr(golden_output), bmf_str_from_cstr("\"verify\":\"mismatch\""), 0);
        while (at > 0 && golden_output[at - 1] != '\n') at--;
        bmf_fmt_buf(message, (i32)sizeof message, "replay at 517x293 with --simd baseline, exit %u: %s", code, at >= 0 ? golden_output + at : golden_output_tail(3));
        golden_result(name, code == 0 && verified, (bmf_platform_time_ns() - start) / 1000000, message);

        // On Vulkan (task 3-15): the replay through the protocol with a rendered frame after each
        // tick (`profile`), its checkpoints verified; any Vulkan panic or crash fails it.
        if (!vulkan || golden_vulkan_state < 0) continue;
        bmf_fmt_buf(name, (i32)sizeof name, "golden.%s.%S.vulkan", game, bmf_str_make(names[i], bmf_cstr_len(names[i]) - 5));
        start = bmf_platform_time_ns();
        requests_length = bmf_fmt_buf(requests, (i32)sizeof requests, "profile %li\nquit\n", header.end_tick - header.start_tick);
        char vulkan_args[1400];
        bmf_fmt_buf(vulkan_args, (i32)sizeof vulkan_args, "--replay \"%s\" --verify --control --headless --gpu vulkan --hardware-gpu", replay_path);
        code = golden_spawn(exe, vulkan_args, requests, requests_length);
        if (code != 0 && golden_vulkan_unavailable()) continue;
        golden_vulkan_state = 1;
        verified = bmf_str_find(bmf_str_from_cstr(golden_output), bmf_str_from_cstr("\"verify\":\"ok\""), 0) >= 0 &&
                   bmf_str_find(bmf_str_from_cstr(golden_output), bmf_str_from_cstr("\"gpu\":\"vulkan\""), 0) >= 0;
        at = bmf_str_find(bmf_str_from_cstr(golden_output), bmf_str_from_cstr("\"verify\":\"mismatch\""), 0);
        while (at > 0 && golden_output[at - 1] != '\n') at--;
        bmf_fmt_buf(message, (i32)sizeof message, "replay with a Vulkan frame per tick, exit %u: %s", code, at >= 0 ? golden_output + at : golden_output_tail(3));
        golden_result_parity(name, code == 0 && verified, (bmf_platform_time_ns() - start) / 1000000, message, -1, 0);
    }

    // Images.
    char golden_dir[1200];
    bmf_fmt_buf(golden_dir, (i32)sizeof golden_dir, "%s/golden/d3d11", tests_dir);
    i32 shot_count = golden_list(golden_dir, ".shot", 0, names, GOLDEN_MAX_NAMES);
    for (i32 i = 0; i < shot_count; i++) {
        bmf_fmt_buf(name, (i32)sizeof name, "golden.%s.%S", game, bmf_str_make(names[i], bmf_cstr_len(names[i]) - 5));
        if (bmf_str_find(bmf_str_from_cstr(name), bmf_str_from_cstr(filter), 0) >= 0) golden_check_shot(game, exe, tests_dir, names[i], GOLDEN_SHOT_D3D11);
        if (!vulkan || golden_vulkan_state < 0) continue;
        bmf_fmt_buf(name, (i32)sizeof name, "golden.%s.%S.vulkan", game, bmf_str_make(names[i], bmf_cstr_len(names[i]) - 5));
        if (bmf_str_find(bmf_str_from_cstr(name), bmf_str_from_cstr(filter), 0) >= 0) golden_check_shot(game, exe, tests_dir, names[i], GOLDEN_SHOT_VULKAN);
    }
    if (vulkan && golden_vulkan_state < 0) {   // a loud skip, once per game (not a test: nothing ran)
        char line[1400];
        bmf_json_writer w;
        bmf_json_init(&w, line, (i32)sizeof line - 2);
        bmf_json_object_begin(&w);
        bmf_fmt_buf(name, (i32)sizeof name, "golden.%s.vulkan", game);
        bmf_json_key(&w, "test"); bmf_json_string(&w, name);
        bmf_json_key(&w, "skipped"); bmf_json_string(&w, "this machine cannot start Vulkan: the .vulkan checks did not run (A-19)");
        bmf_json_key(&w, "detail"); bmf_json_string(&w, golden_vulkan_reason);
        bmf_json_object_end(&w);
        line[w.len] = '\n';
        line[w.len + 1] = 0;
        test_out(line);
    }
}

// Lint over the simulation sources (see the top). One result per scanned file.
static void golden_lint(const char* filter) {
    char dir[1200], path[1200], name[256], report[4096];
    static char names[GOLDEN_MAX_NAMES][128], games[GOLDEN_MAX_NAMES][128];
    // Places: src/physics2d and src/ui (every file: both are reached from tick), then games/* and
    // tests/bench/* (marked files only).
    static const char* const engine_dirs[2] = { "src/physics2d", "src/ui" };
    const char* parents[4] = { 0, 0, "games", "tests/bench" };
    for (i32 p = 0; p < 4; p++) {
        i32 dir_count = 1;
        if (p > 1) {
            bmf_fmt_buf(dir, (i32)sizeof dir, "%s/%s", golden_root_dir, parents[p]);
            dir_count = golden_list(dir, "", 1, games, GOLDEN_MAX_NAMES);
        }
        for (i32 d = 0; d < dir_count; d++) {
            if (p <= 1) bmf_fmt_buf(dir, (i32)sizeof dir, "%s/%s", golden_root_dir, engine_dirs[p]);
            else bmf_fmt_buf(dir, (i32)sizeof dir, "%s/%s/%s", golden_root_dir, parents[p], games[d]);
            i32 count = golden_list(dir, ".c", 0, names, GOLDEN_MAX_NAMES);
            for (i32 f = 0; f < count; f++) {
                i64 mark = bmf_arena_mark(&golden_arena);
                bmf_fmt_buf(path, (i32)sizeof path, "%s/%s", dir, names[f]);
                bmf_str text;
                if (!golden_read(path, &text)) continue;
                if (p > 1 && bmf_str_find(text, bmf_str_from_cstr("// bmf-lint: sim"), 0) < 0) { bmf_arena_pop_to(&golden_arena, mark); continue; }
                const char* label = path + bmf_cstr_len(golden_root_dir) + 1;
                bmf_fmt_buf(name, (i32)sizeof name, "lint.%s", label);
                if (bmf_str_find(bmf_str_from_cstr(name), bmf_str_from_cstr(filter), 0) >= 0) {
                    report[0] = 0;
                    i32 findings = golden_lint_source(label, (const char*)text.ptr, text.len, report, (i32)sizeof report);
                    golden_result(name, findings == 0, 0, report);
                }
                bmf_arena_pop_to(&golden_arena, mark);
            }
        }
    }
}

// The argument-order rule (golden_lint_arg_order_source) over every .c and .h file under src/,
// tests/, games/ and (since the follow-ups from 3-04) tools/, subfolders included. A first walk
// over all four roots fills the signature table (golden_lint_signatures), so a call is checked
// against functions declared in any scanned file. One result per root: lint.arg_order.<root>,
// its message the findings; the note-free pass line says nothing when there are none.
static void golden_lint_arg_order(const char* filter) {
    enum { ROOTS = 4 };
    static const char* const roots[ROOTS] = { "src", "tests", "games", "tools" };
    static char stack[256][256];          // folders still to scan, relative to the root
    static char entries[GOLDEN_MAX_NAMES][128];
    static char report[6000];
    b32 any = 0;
    for (i32 r = 0; r < ROOTS; r++) {
        char name[128];
        bmf_fmt_buf(name, (i32)sizeof name, "lint.arg_order.%s", roots[r]);
        any |= bmf_str_find(bmf_str_from_cstr(name), bmf_str_from_cstr(filter), 0) >= 0;
    }
    if (!any) return;
    for (i32 r = 0; r < ROOTS * 2; r++) {
        b32 signatures = r < ROOTS;   // the first walk only fills the signature table
        const char* root = roots[r % ROOTS];
        char name[128];
        bmf_fmt_buf(name, (i32)sizeof name, "lint.arg_order.%s", root);
        if (!signatures && bmf_str_find(bmf_str_from_cstr(name), bmf_str_from_cstr(filter), 0) < 0) continue;
        i64 start = bmf_platform_time_ns();
        i32 stack_count = 0, findings = 0, files = 0, used = 0;
        report[0] = 0;
        bmf_fmt_buf(stack[stack_count++], 256, "%s", root);
        while (stack_count > 0) {
            char relative[256], dir[1200];
            bmf_fmt_buf(relative, (i32)sizeof relative, "%s", stack[--stack_count]);
            bmf_fmt_buf(dir, (i32)sizeof dir, "%s/%s", golden_root_dir, relative);
            i32 sub_count = golden_list(dir, "", 1, entries, GOLDEN_MAX_NAMES);
            for (i32 i = 0; i < sub_count && stack_count < 256; i++) bmf_fmt_buf(stack[stack_count++], 256, "%s/%s", relative, entries[i]);
            for (i32 suffix = 0; suffix < 2; suffix++) {
                i32 count = golden_list(dir, suffix == 0 ? ".c" : ".h", 0, entries, GOLDEN_MAX_NAMES);
                for (i32 f = 0; f < count; f++) {
                    char path[1400], label[400];
                    bmf_fmt_buf(path, (i32)sizeof path, "%s/%s", dir, entries[f]);
                    bmf_fmt_buf(label, (i32)sizeof label, "%s/%s", relative, entries[f]);
                    i64 mark = bmf_arena_mark(&golden_arena);
                    bmf_str text = { 0 };
                    b32 read = golden_read(path, &text);
                    if (read && signatures) {
                        char* stripped = (char*)bmf_arena_push_aligned(&golden_arena, text.len + 1, 16);
                        golden_lint_strip((const char*)text.ptr, text.len, stripped);
                        stripped[text.len] = 0;
                        golden_lint_signatures(stripped, text.len);
                    } else if (read) {
                        files++;
                        findings += golden_lint_arg_order_source(label, (const char*)text.ptr, text.len, report + used, (i32)sizeof report - used);
                        used = bmf_cstr_len(report);
                    }
                    bmf_arena_pop_to(&golden_arena, mark);
                }
            }
        }
        if (signatures) continue;
        if (files == 0) bmf_fmt_buf(report, (i32)sizeof report, "no .c or .h file found under %s", root);
        golden_result(name, findings == 0 && files > 0, (bmf_platform_time_ns() - start) / 1000000, report);
    }
}

// The FP-mode rule (golden_lint_fp_mode_source, task 3-36a) over every .c and .h file under src/,
// tests/ and games/, subfolders included. One result per root: lint.fp_mode.<root>.
static void golden_lint_fp_mode(const char* filter) {
    enum { ROOTS = 3 };
    static const char* const roots[ROOTS] = { "src", "tests", "games" };
    static char stack[256][256];          // folders still to scan, relative to the root
    static char entries[GOLDEN_MAX_NAMES][128];
    static char report[4000];
    for (i32 r = 0; r < ROOTS; r++) {
        char name[128];
        bmf_fmt_buf(name, (i32)sizeof name, "lint.fp_mode.%s", roots[r]);
        if (bmf_str_find(bmf_str_from_cstr(name), bmf_str_from_cstr(filter), 0) < 0) continue;
        i64 start = bmf_platform_time_ns();
        i32 stack_count = 0, findings = 0, files = 0, used = 0;
        report[0] = 0;
        bmf_fmt_buf(stack[stack_count++], 256, "%s", roots[r]);
        while (stack_count > 0) {
            char relative[256], dir[1200];
            bmf_fmt_buf(relative, (i32)sizeof relative, "%s", stack[--stack_count]);
            bmf_fmt_buf(dir, (i32)sizeof dir, "%s/%s", golden_root_dir, relative);
            i32 sub_count = golden_list(dir, "", 1, entries, GOLDEN_MAX_NAMES);
            for (i32 i = 0; i < sub_count && stack_count < 256; i++) bmf_fmt_buf(stack[stack_count++], 256, "%s/%s", relative, entries[i]);
            for (i32 suffix = 0; suffix < 2; suffix++) {
                i32 count = golden_list(dir, suffix == 0 ? ".c" : ".h", 0, entries, GOLDEN_MAX_NAMES);
                for (i32 f = 0; f < count; f++) {
                    char path[1400], label[400];
                    bmf_fmt_buf(path, (i32)sizeof path, "%s/%s", dir, entries[f]);
                    bmf_fmt_buf(label, (i32)sizeof label, "%s/%s", relative, entries[f]);
                    i64 mark = bmf_arena_mark(&golden_arena);
                    bmf_str text = { 0 };
                    if (golden_read(path, &text)) {
                        files++;
                        findings += golden_lint_fp_mode_source(label, (const char*)text.ptr, text.len, report + used, (i32)sizeof report - used);
                        used = bmf_cstr_len(report);
                    }
                    bmf_arena_pop_to(&golden_arena, mark);
                }
            }
        }
        if (files == 0) bmf_fmt_buf(report, (i32)sizeof report, "no .c or .h file found under %s", roots[r]);
        golden_result(name, findings == 0 && files > 0, (bmf_platform_time_ns() - start) / 1000000, report);
    }
}

// `test.exe --golden [filter]`: lint, then every game and bench scene with a tests/ folder. Exit
// 0 if all passed.
// Failing-script fixtures (task 1B-63): tests/fixtures/golden/<game>.<stem>.script is a script for
// games/<game> that must NOT record: a line "# fails: TEXT" names text the failure message must
// contain (e.g. an `expect` with the wrong value: the field, the expected and the actual value).
// Recorded at the game's rate into out/test/golden/fixtures; one result `golden.fixture.<game>.<stem>`.
static void golden_fixtures(const char* filter) {
    static char names[GOLDEN_MAX_NAMES][128];
    char dir[1200], out_dir[1200];
    bmf_fmt_buf(dir, (i32)sizeof dir, "%s/tests/fixtures/golden", golden_root_dir);
    bmf_fmt_buf(out_dir, (i32)sizeof out_dir, "%s/out/test/golden/fixtures", golden_root_dir);
    i32 count = golden_list(dir, ".script", 0, names, GOLDEN_MAX_NAMES);
    for (i32 i = 0; i < count; i++) {
        char name[256], game[128], stem[128], exe[1200], path[1200], message[4096], expected[512];
        bmf_str file_stem = bmf_str_make(names[i], bmf_cstr_len(names[i]) - 7);   // without ".script"
        bmf_fmt_buf(name, (i32)sizeof name, "golden.fixture.%S", file_stem);
        if (bmf_str_find(bmf_str_from_cstr(name), bmf_str_from_cstr(filter), 0) < 0) continue;
        i64 start = bmf_platform_time_ns();
        i32 dot = bmf_str_find(file_stem, bmf_str_from_cstr("."), 0);
        if (dot <= 0) { golden_result(name, 0, 0, "fixture names are <game>.<stem>.script"); continue; }
        bmf_fmt_buf(game, (i32)sizeof game, "%S", bmf_str_slice(file_stem, 0, dot));
        bmf_fmt_buf(stem, (i32)sizeof stem, "%S", bmf_str_slice(file_stem, dot + 1, file_stem.len));
        bmf_fmt_buf(exe, (i32)sizeof exe, "%s/out/%s/win64-debug/game.exe", golden_root_dir, game);
        bmf_fmt_buf(path, (i32)sizeof path, "%s/%s", dir, names[i]);
        i64 mark = bmf_arena_mark(&golden_arena);
        bmf_str script;
        i32 rate = golden_game_rate(exe);
        if (rate <= 0 || !golden_read(path, &script)) {
            bmf_fmt_buf(message, (i32)sizeof message, rate <= 0 ? "'%s' is not built" : "cannot read '%s'", rate <= 0 ? exe : path);
            golden_result(name, 0, 0, message);
            bmf_arena_pop_to(&golden_arena, mark);
            continue;
        }
        i32 marker = bmf_str_find(script, bmf_str_from_cstr("# fails: "), 0);
        expected[0] = 0;
        if (marker >= 0) {
            i32 end = marker + 9;
            while (end < script.len && script.ptr[end] != '\n' && script.ptr[end] != '\r') end++;
            bmf_fmt_buf(expected, (i32)sizeof expected, "%S", bmf_str_slice(script, marker + 9, end));
        }
        bmf_platform_dir_create(out_dir);
        b32 recorded = golden_record(game, exe, out_dir, stem, script, rate, rate, message, (i32)sizeof message);
        bmf_arena_pop_to(&golden_arena, mark);
        b32 ok = expected[0] && !recorded && bmf_str_find(bmf_str_from_cstr(message), bmf_str_from_cstr(expected), 0) >= 0;
        char report[4800];
        if (!expected[0]) bmf_fmt_buf(report, (i32)sizeof report, "%s: no '# fails: TEXT' line", path);
        else if (recorded) bmf_fmt_buf(report, (i32)sizeof report, "%s recorded, but must fail with '%s'", path, expected);
        else bmf_fmt_buf(report, (i32)sizeof report, "the failure lacks '%s': %s", expected, message);
        golden_result(name, ok, (bmf_platform_time_ns() - start) / 1000000, report);
    }
}

// `test.exe --reencode-goldens` (2-12): rewrites every golden PNG (tests/golden/<backend>/,
// games/*/tests/golden/d3d11/, tests/bench/*/tests/golden/d3d11/) with the compressing writer. A
// lossless re-encode, not a golden update: each file is decoded, encoded again, the new bytes are
// decoded and must give exactly the same pixels, and only then is the file replaced. One line per
// file ({"reencoded":F,"before":B,"after":A}, or "failed"), then the totals. Returns 0 when every
// file passed.
static i32 golden_reencode_dir(const char* dir, i64* before, i64* after, i32* files) {
    static char names[GOLDEN_MAX_NAMES][128];
    i32 count = golden_list(dir, ".png", 0, names, GOLDEN_MAX_NAMES);
    i32 failed = 0;
    for (i32 i = 0; i < count; i++) {
        char path[1200], line[1600];
        bmf_fmt_buf(path, (i32)sizeof path, "%s/%s", dir, names[i]);
        i64 mark = bmf_arena_mark(&golden_arena);
        bmf_str file;
        bmf_png_image image, check;
        b32 ok = golden_read(path, &file) && bmf_png_decode(file.ptr, file.len, &golden_arena, &image) == BMF_OK;
        i64 new_size = 0;
        if (ok) {
            i64 capacity = bmf_png_write_size(image.width, image.height);
            u8* png = (u8*)bmf_arena_push_aligned(&golden_arena, capacity, 16);
            new_size = bmf_png_write(image.rgba, image.width, image.height, png, capacity);
            ok = bmf_png_decode(png, new_size, &golden_arena, &check) == BMF_OK && check.width == image.width && check.height == image.height &&
                 bmf_memcmp(check.rgba, image.rgba, (i64)image.width * image.height * 4) == 0;
            if (ok && new_size < file.len) ok = bmf_platform_file_write_atomic(path, png, new_size) == BMF_OK;
            if (ok && new_size >= file.len) new_size = file.len;   // already as small: left as it is
        }
        if (ok) {
            *before += file.len;
            *after += new_size;
            (*files)++;
            bmf_fmt_buf(line, (i32)sizeof line, "{\"reencoded\":\"%s\",\"before\":%li,\"after\":%li}\n", path, file.len, new_size);
        } else {
            failed++;
            bmf_fmt_buf(line, (i32)sizeof line, "{\"reencoded\":\"%s\",\"failed\":1}\n", path);
        }
        test_out(line);
        bmf_arena_pop_to(&golden_arena, mark);
    }
    return failed;
}

static i32 golden_reencode_main(void) {
    golden_init();
    i64 before = 0, after = 0;
    i32 files = 0, failed = 0;
    char dir[1200];
    static char subdirs[GOLDEN_MAX_NAMES][128];
    bmf_fmt_buf(dir, (i32)sizeof dir, "%s/tests/golden", golden_root_dir);
    i32 backends = golden_list(dir, "", 1, subdirs, GOLDEN_MAX_NAMES);
    for (i32 b = 0; b < backends; b++) {
        bmf_fmt_buf(dir, (i32)sizeof dir, "%s/tests/golden/%s", golden_root_dir, subdirs[b]);
        failed += golden_reencode_dir(dir, &before, &after, &files);
    }
    const char* parents[2] = { "games", "tests/bench" };
    for (i32 p = 0; p < 2; p++) {
        bmf_fmt_buf(dir, (i32)sizeof dir, "%s/%s", golden_root_dir, parents[p]);
        i32 game_count = golden_list(dir, "", 1, subdirs, GOLDEN_MAX_NAMES);
        for (i32 g = 0; g < game_count; g++) {
            bmf_fmt_buf(dir, (i32)sizeof dir, "%s/%s/%s/tests/golden/d3d11", golden_root_dir, parents[p], subdirs[g]);
            failed += golden_reencode_dir(dir, &before, &after, &files);
        }
    }
    char summary[256];
    bmf_fmt_buf(summary, (i32)sizeof summary, "{\"reencode\":%i,\"failed\":%i,\"bytes_before\":%li,\"bytes_after\":%li}\n", files, failed, before, after);
    test_out(summary);
    return failed ? 1 : 0;
}

static i32 golden_main(const char* filter) {
    golden_init();
    i64 start = bmf_platform_time_ns();
    // --update-golden <g>[.<scenario>] records only that game (2-10 friction: it re-ran every game's
    // goldens); the lint and the fixtures run without an update name only.
    char update_game[128] = { 0 };
    if (golden_update_name) {
        i32 dot = bmf_str_find_byte(bmf_str_from_cstr(golden_update_name), '.', 0);
        bmf_fmt_buf(update_game, (i32)sizeof update_game, "%S", bmf_str_make(golden_update_name, dot < 0 ? bmf_cstr_len(golden_update_name) : dot));
    }
    if (!golden_update_name) {
        golden_lint(filter);
        golden_lint_arg_order(filter);
        golden_lint_fp_mode(filter);
        golden_fixtures(filter);
    }
    char dir[1200];
    static char games[GOLDEN_MAX_NAMES][128];
    const char* parents[2] = { "games", "tests/bench" };
    for (i32 p = 0; p < 2; p++) {
        bmf_fmt_buf(dir, (i32)sizeof dir, "%s/%s", golden_root_dir, parents[p]);
        i32 game_count = golden_list(dir, "", 1, games, GOLDEN_MAX_NAMES);
        for (i32 g = 0; g < game_count; g++) {
            char tests_dir[1200];
            bmf_fmt_buf(tests_dir, (i32)sizeof tests_dir, "%s/%s/%s/tests", golden_root_dir, parents[p], games[g]);
            bmf_file_info info;
            if (bmf_platform_file_info(tests_dir, &info) != BMF_OK) continue;
            if (golden_update_name && !bmf_cstr_eq(games[g], update_game)) continue;
            golden_game(parents[p], games[g], filter);
        }
    }
    char summary[256];
    bmf_fmt_buf(summary, (i32)sizeof summary, "{\"goldens\":%i,\"passed\":%i,\"failed\":%i,\"inexact\":%i,\"ms\":%li}\n",
                golden_run, golden_passed, golden_run - golden_passed, golden_inexact, (bmf_platform_time_ns() - start) / 1000000);
    test_out(summary);
    return golden_run == golden_passed ? 0 : 1;
}

// `test --golden-linux [filter]` (task 3-29; the linux64 runner in WSL, started by build.c's .linux
// gate after the replays): every golden shot of every game and bench scene (games/*/tests/golden/
// d3d11/*.shot) rendered by the game's linux64 release --agent build with Vulkan (lavapipe in WSL)
// and compared with its d3d11 golden at the cross-backend parity tolerance (golden_check_shot,
// GOLDEN_SHOT_LINUX): golden.<g>.<shot>.linux. A failure writes the actual and diff images to
// out/test/golden/. Then {"linux_golden_images":N,"passed":P,"failed":F,"ms":T}. Exit 0 if all passed.
// Android (task 3-33): the same mode in the Android test runner on a phone (the Owner hardware check
// of 3-33): the games' android-arm64-release-agent runners on the phone's Vulkan driver,
// golden.<g>.<shot>.android, same tolerance.
static i32 golden_linux_main(const char* filter) {
    golden_init();
    i64 start = bmf_platform_time_ns();
    char dir[1200], name[256], message[1400];
    // The shots are written under out/test/golden/ (a fresh tree copied to a phone has no out/test/golden).
    const char* out_dirs[3] = { "out", "out/test", "out/test/golden" };
    for (i32 k = 0; k < 3; k++) {
        bmf_fmt_buf(dir, (i32)sizeof dir, "%s/%s", golden_root_dir, out_dirs[k]);
        bmf_platform_dir_create(dir);
    }
    static char games[GOLDEN_MAX_NAMES][128], shots[GOLDEN_MAX_NAMES][128];
    const char* parents[2] = { "games", "tests/bench" };
    for (i32 p = 0; p < 2; p++) {
        bmf_fmt_buf(dir, (i32)sizeof dir, "%s/%s", golden_root_dir, parents[p]);
        i32 game_count = golden_list(dir, "", 1, games, GOLDEN_MAX_NAMES);
        for (i32 g = 0; g < game_count; g++) {
            char tests_dir[1200], golden_dir[1200], exe[1200];
            bmf_fmt_buf(tests_dir, (i32)sizeof tests_dir, "%s/%s/%s/tests", golden_root_dir, parents[p], games[g]);
            bmf_fmt_buf(golden_dir, (i32)sizeof golden_dir, "%s/golden/d3d11", tests_dir);
            // Android (task 3-33): the same check on a phone through adb shell, with the games' arm64
            // runners (build android release <g> --agent) and the phone's Vulkan driver: .android.
            if (BMF_OS_MACOS) bmf_fmt_buf(exe, (i32)sizeof exe, "%s/out/%s/macos-release-agent/%s.app/Contents/MacOS/game", golden_root_dir, games[g], games[g]);   // task 3-43: Metal
            else bmf_fmt_buf(exe, (i32)sizeof exe, BMF_OS_ANDROID ? "%s/out/%s/android-arm64-release-agent/game" : "%s/out/%s/linux64-release-agent/game", golden_root_dir, games[g]);
            i32 shot_count = golden_list(golden_dir, ".shot", 0, shots, GOLDEN_MAX_NAMES);
            bmf_file_info info;
            b32 built = bmf_platform_file_info(exe, &info) == BMF_OK;
            for (i32 i = 0; i < shot_count; i++) {
                bmf_fmt_buf(name, (i32)sizeof name, BMF_OS_ANDROID ? "golden.%s.%S.android" : BMF_OS_MACOS ? "golden.%s.%S.macos" : "golden.%s.%S.linux", games[g], bmf_str_make(shots[i], bmf_cstr_len(shots[i]) - 5));
                if (bmf_str_find(bmf_str_from_cstr(name), bmf_str_from_cstr(filter), 0) < 0) continue;
                if (!built) {
                    bmf_fmt_buf(message, (i32)sizeof message, BMF_OS_ANDROID ? "'%s' is not built (build android release %s/%s --agent, then adb push it there)" : BMF_OS_MACOS ? "'%s' is not built (build apple-check on Windows, then copy out/)" : "'%s' is not built (build linux64 release %s/%s --agent)", exe, parents[p], games[g]);
                    golden_result(name, 0, 0, message);
                    continue;
                }
                golden_check_shot(games[g], exe, tests_dir, shots[i], GOLDEN_SHOT_LINUX);
            }
        }
    }
    char summary[256];
    bmf_fmt_buf(summary, (i32)sizeof summary, "{\"linux_golden_images\":%i,\"passed\":%i,\"failed\":%i,\"ms\":%li}\n",
                golden_run, golden_passed, golden_run - golden_passed, (bmf_platform_time_ns() - start) / 1000000);
    test_out(summary);
    return golden_run == golden_passed ? 0 : 1;
}
