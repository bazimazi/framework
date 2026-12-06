// test_shader.c: the bmf shader language front end (tools/shader, task 3-01). Uses
// tests/test_inflate.c's guard-page input, arena and mutator and tests/test_bake.c's file helpers
// (included after both).
//   shader.parse   the four .bsl files compile and their AST dumps equal the hand-checked
//                  tests/shaders/expected/*.ast; the command line accepts them
//   shader.emit    the HLSL and WGSL back ends (task 3-02): every source's outputs equal the
//                  hand-checked tests/shaders/expected/*.hlsl and *.wgsl; --emit's files and errors
//   shader.errors  error fixtures with exact messages and positions, every category, the
//                  documentation of every category, no partial output file
//   shader.fuzz    100 000 mutated sources: only documented errors, no crash, bounded time; every
//                  module that compiles also goes through the SPIR-V back end, checker and
//                  disassembler (task 3-04)
//   shader.spirv_module    the SPIR-V of color.bsl equals the hand-written, explained
//                          tests/shaders/expected/color.{vert,frag}.spvasm; header words (task 3-04a)
//   shader.spirv_coverage  every shader passes the checker; coverage.bsl and texture.bsl equal their
//                          expected disassemblies; --emit's .spv files and --dis (task 3-04b)
//   shader.spirv_check     the checker refuses planted defects with the right message; mutated
//                          modules never crash the checker or the disassembler
//   shader.spirv_header    (Windows) out/gen/shaders_vulkan.h and test_shaders_vulkan.h hold exactly
//                          the emitted modules and their bindings (what `build shaders` writes)
//   shader.msl_text        the MSL back end (task 3-05): every source's MSL equals the hand-checked
//                          tests/shaders/expected/*.metal; no [[buffer(N)]] meets a vertex buffer

static const char* const SHADER_TEST_FILES[4][2] = {
    { "shaders/draw2d.bsl", "tests/shaders/expected/draw2d.ast" },
    { "tests/shaders/color.bsl", "tests/shaders/expected/color.ast" },
    { "tests/shaders/texture.bsl", "tests/shaders/expected/texture.ast" },
    { "tests/shaders/coverage.bsl", "tests/shaders/expected/coverage.ast" },
};

static u8 shader_test_sources[4][32768];
static i32 shader_test_source_sizes[4];
static char shader_test_dump[262144];

static b32 shader_test_load(bmf_test* t) {
    for (i32 i = 0; i < 4; i++) {
        bmf_str file = bake_test_read(SHADER_TEST_FILES[i][0]);
        bmf_check(t, file.len > 0 && file.len <= (i32)sizeof shader_test_sources[i], __FILE__, __LINE__, SHADER_TEST_FILES[i][0]);
        if (file.len <= 0 || file.len > (i32)sizeof shader_test_sources[i]) return 0;
        bmf_memcpy(shader_test_sources[i], file.ptr, file.len);
        shader_test_source_sizes[i] = file.len;
    }
    return 1;
}

// Collects bmf_shader_cli output.
typedef struct shader_test_output { char text[4096]; i32 length; } shader_test_output;
static void shader_test_write(const char* text, i32 length, void* user) {
    shader_test_output* out = (shader_test_output*)user;
    for (i32 i = 0; i < length && out->length < (i32)sizeof out->text - 1; i++) out->text[out->length++] = text[i];
    out->text[out->length] = 0;
}

// ---------------------------------------------------------------- shader.parse
static void test_shader_parse(bmf_test* t) {
    if (!shader_test_load(t)) return;
    for (i32 i = 0; i < 4; i++) {
        bmf_arena* arena = decode_test_arena();
        bmf_shader_diag diag;
        bmf_memset(&diag, 0, sizeof diag);
        bmf_shader_module* m = bmf_shader_compile(SHADER_TEST_FILES[i][0], shader_test_sources[i], shader_test_source_sizes[i], arena, &diag);
        bmf_check(t, m != 0, __FILE__, __LINE__, diag.text[0] ? diag.text : "compile");
        if (!m) continue;
        i32 length = bmf_shader_dump(m, shader_test_dump, (i32)sizeof shader_test_dump);
        bmf_check(t, length < (i32)sizeof shader_test_dump, __FILE__, __LINE__, "the dump fits");
        bmf_check(t, bmf_shader_dump(m, 0, 0) == length, __FILE__, __LINE__, "the length without a buffer equals the written length");
        bmf_str expected = bake_test_read(SHADER_TEST_FILES[i][1]);
        bmf_check(t, expected.len > 0, __FILE__, __LINE__, SHADER_TEST_FILES[i][1]);
        if (expected.len <= 0) continue;
        // Compare line by line, ignoring '\r' (a checkout may convert line ends).
        i32 a = 0, b = 0, line = 1;
        b32 same = 1;
        while (same && (a < length || b < expected.len)) {
            if (b < expected.len && expected.ptr[b] == '\r') { b++; continue; }
            u8 ca = a < length ? (u8)shader_test_dump[a] : 0;
            u8 cb = b < expected.len ? expected.ptr[b] : 0;
            if (ca != cb) { same = 0; break; }
            if (ca == '\n') line++;
            a++;
            b++;
        }
        char message[600];
        if (!same) {
            i32 start = a;
            while (start > 0 && shader_test_dump[start - 1] != '\n') start--;
            i32 end = a;
            while (end < length && shader_test_dump[end] != '\n' && end - start < 400) end++;
            bmf_fmt_buf(message, (i32)sizeof message, "%s: the dump differs from %s at line %i: %S", SHADER_TEST_FILES[i][0], SHADER_TEST_FILES[i][1], line,
                        bmf_str_make(shader_test_dump + start, end - start));
        } else {
            bmf_fmt_buf(message, (i32)sizeof message, "%s dump", SHADER_TEST_FILES[i][0]);
        }
        bmf_check(t, same, __FILE__, __LINE__, message);
        bmf_check(t, bmf_str_find(bmf_str_make(shader_test_dump, length), bmf_str_from_cstr("integer literal"), 0) < 0, __FILE__, __LINE__, "no untyped literal in a checked module");
    }
    // Module facts back ends rely on (draw2d).
    {
        bmf_arena* arena = decode_test_arena();
        bmf_shader_diag diag;
        bmf_memset(&diag, 0, sizeof diag);
        bmf_shader_module* m = bmf_shader_compile("draw2d.bsl", shader_test_sources[0], shader_test_source_sizes[0], arena, &diag);
        bmf_check(t, m && m->uniforms[0] && m->uniforms[0]->size == 16 && m->textures[0] && m->samplers[0] && !m->uniforms[1] && !m->textures[1], __FILE__, __LINE__,
                  "draw2d: uniform(0) of 16 bytes, texture2d(0), sampler(0) only");
        bmf_check(t, m && m->uniform_mask[0] == 1 && m->uniform_mask[1] == 0 && m->texture_mask[0] == 0 && m->texture_mask[1] == 1 && m->sampler_mask[1] == 1, __FILE__, __LINE__,
                  "draw2d: the vertex stage reads the uniforms, the fragment stage samples");
        bmf_check(t, m && m->varying_count == 6 && m->vertex && m->fragment && bmf_str_eq_cstr(m->vertex->name, "vs_main") && bmf_str_eq_cstr(m->fragment->name, "ps_main"), __FILE__, __LINE__,
                  "draw2d: 6 varyings, vs_main and ps_main");
    }
    // The command line accepts all four.
    {
        const char* argv[6] = { "shader.exe", "--check", SHADER_TEST_FILES[0][0], SHADER_TEST_FILES[1][0], SHADER_TEST_FILES[2][0], SHADER_TEST_FILES[3][0] };
        shader_test_output out;
        bmf_memset(&out, 0, sizeof out);
        i32 code = bmf_shader_cli(6, argv, decode_test_arena(), shader_test_write, &out);
        bmf_check_eq_i64(t, code, 0, __FILE__, __LINE__, "shader.exe --check exit code");
        bmf_check(t, bmf_str_starts_with(bmf_str_make(out.text, out.length), bmf_str_from_cstr("{\"shader\":\"ok\",\"files\":4,")), __FILE__, __LINE__, out.text);
    }
}

// ---------------------------------------------------------------- shader.emit (task 3-02)
// The HLSL and WGSL back ends: the four sources plus the names fixture (target keywords used as
// identifiers) give exactly tests/shaders/expected/<name>.hlsl and .wgsl, which were read line by
// line against the sources (each a one-to-one image of the source: declarations in order, every
// binary operation parenthesized, the mapping of tools/shader/README.md). `build test` compiles the
// same generated HLSL with d3dcompiler (debug and release, warnings as errors; the RDEF slots must
// equal the `bmf_resources` line), its `wgsl` host check creates every WGSL file's pipeline in
// headless Edge, and the pixel tests and goldens render with them. Also: the output is deterministic and its length
// is right without a buffer; `--emit` writes both files per source, refuses a bad file name and
// leaves no output (old files deleted) after an error.
static const char* const SHADER_EMIT_FILES[5][3] = {
    { "shaders/draw2d.bsl", "tests/shaders/expected/draw2d.hlsl", "tests/shaders/expected/draw2d.wgsl" },
    { "tests/shaders/color.bsl", "tests/shaders/expected/color.hlsl", "tests/shaders/expected/color.wgsl" },
    { "tests/shaders/texture.bsl", "tests/shaders/expected/texture.hlsl", "tests/shaders/expected/texture.wgsl" },
    { "tests/shaders/coverage.bsl", "tests/shaders/expected/coverage.hlsl", "tests/shaders/expected/coverage.wgsl" },
    { "tests/shaders/names.bsl", "tests/shaders/expected/names.hlsl", "tests/shaders/expected/names.wgsl" },
};

// Compares text with the file at `expected_path` line by line, ignoring '\r'. On a difference the
// message names the first differing line of `actual`.
static b32 shader_test_same_text(const char* actual, i32 length, const char* expected_path, char* message, i32 capacity) {
    bmf_str expected = bake_test_read(expected_path);
    if (expected.len < 0) { bmf_fmt_buf(message, capacity, "cannot read %s", expected_path); return 0; }
    i32 a = 0, b = 0, line = 1;
    while (a < length || b < expected.len) {
        if (b < expected.len && expected.ptr[b] == '\r') { b++; continue; }
        u8 ca = a < length ? (u8)actual[a] : 0;
        u8 cb = b < expected.len ? expected.ptr[b] : 0;
        if (ca != cb) {
            i32 start = a;
            while (start > 0 && actual[start - 1] != '\n') start--;
            i32 end = a;
            while (end < length && actual[end] != '\n' && end - start < 300) end++;
            bmf_fmt_buf(message, capacity, "differs from %s at line %i: %S", expected_path, line, bmf_str_make(actual + start, end - start));
            return 0;
        }
        if (ca == '\n') line++;
        a++;
        b++;
    }
    bmf_fmt_buf(message, capacity, "equals %s", expected_path);
    return 1;
}

static void test_shader_emit(bmf_test* t) {
    static u8 source[32768];
    static char text[2][131072];
    char message[600];
    for (i32 i = 0; i < 5; i++) {
        bmf_str file = bake_test_read(SHADER_EMIT_FILES[i][0]);
        bmf_check(t, file.len > 0 && file.len <= (i32)sizeof source, __FILE__, __LINE__, SHADER_EMIT_FILES[i][0]);
        if (file.len <= 0 || file.len > (i32)sizeof source) continue;
        bmf_memcpy(source, file.ptr, file.len);
        i32 source_size = file.len;
        bmf_arena* arena = decode_test_arena();
        bmf_shader_diag diag;
        bmf_memset(&diag, 0, sizeof diag);
        bmf_shader_module* m = bmf_shader_compile(SHADER_EMIT_FILES[i][0], source, source_size, arena, &diag);
        bmf_check(t, m != 0, __FILE__, __LINE__, diag.text[0] ? diag.text : "compile");
        if (!m) continue;
        for (i32 target = 0; target < 2; target++) {
            i32 length = target == 0 ? bmf_shader_hlsl(m, text[target], (i32)sizeof text[target]) : bmf_shader_wgsl(m, text[target], (i32)sizeof text[target]);
            i32 again = target == 0 ? bmf_shader_hlsl(m, 0, 0) : bmf_shader_wgsl(m, 0, 0);
            bmf_check(t, length < (i32)sizeof text[target] && again == length, __FILE__, __LINE__, "the text fits; the length without a buffer equals the written length");
            b32 same = shader_test_same_text(text[target], length, SHADER_EMIT_FILES[i][1 + target], message, (i32)sizeof message);
            bmf_check(t, same, __FILE__, __LINE__, message);
        }
        // The same module emitted again from a fresh compile: the same bytes (no state between runs).
        bmf_arena* arena2 = decode_test_arena();
        bmf_shader_module* m2 = bmf_shader_compile(SHADER_EMIT_FILES[i][0], source, source_size, arena2, &diag);
        static char again_text[131072];
        i32 again_length = m2 ? bmf_shader_wgsl(m2, again_text, (i32)sizeof again_text) : -1;
        i32 first_length = bmf_cstr_len(text[1]);
        bmf_check(t, again_length == first_length && bmf_memcmp(again_text, text[1], first_length) == 0, __FILE__, __LINE__, "deterministic output");
    }

    // --emit through the command line: both files per source, then the error rules.
    char dir[256];
    bmf_fmt_buf(dir, (i32)sizeof dir, "out/test/shader_emit");
    bmf_platform_dir_create("out/test");
    {
        const char* argv[5] = { "shader.exe", "--emit", dir, SHADER_EMIT_FILES[1][0], SHADER_EMIT_FILES[2][0] };
        shader_test_output out;
        bmf_memset(&out, 0, sizeof out);
        i32 code = bmf_shader_cli(5, argv, decode_test_arena(), shader_test_write, &out);
        bmf_check_eq_i64(t, code, 0, __FILE__, __LINE__, "--emit exit code");
        bmf_check(t, bmf_str_starts_with(bmf_str_make(out.text, out.length), bmf_str_from_cstr("{\"shader\":\"ok\",\"files\":2,")), __FILE__, __LINE__, out.text);
        static const char* const outputs[4][2] = {
            { "out/test/shader_emit/hlsl/color.hlsl", "tests/shaders/expected/color.hlsl" },
            { "out/test/shader_emit/wgsl/color.wgsl", "tests/shaders/expected/color.wgsl" },
            { "out/test/shader_emit/hlsl/texture.hlsl", "tests/shaders/expected/texture.hlsl" },
            { "out/test/shader_emit/wgsl/texture.wgsl", "tests/shaders/expected/texture.wgsl" },
        };
        for (i32 o = 0; o < 4; o++) {
            bmf_str written = bake_test_read(outputs[o][0]);
            b32 ok = written.len > 0 && written.len <= (i32)sizeof text[0];
            if (ok) {
                bmf_memcpy(text[0], written.ptr, written.len);
                ok = shader_test_same_text(text[0], written.len, outputs[o][1], message, (i32)sizeof message);
            } else {
                bmf_fmt_buf(message, (i32)sizeof message, "%s was not written", outputs[o][0]);
            }
            bmf_check(t, ok, __FILE__, __LINE__, message);
        }
    }
    {
        // A source with an error: its outputs are deleted (the files from the run above are stale).
        static const char broken[] = "float f(float x) { return y; }\n";
        bmf_platform_file_write_atomic("out/test/shader_emit/color.bsl", broken, (i64)sizeof broken - 1);
        bmf_platform_file_write_atomic("out/test/shader_emit/hlsl/color.hlsl", "stale", 5);
        const char* argv[4] = { "shader.exe", "--emit", dir, "out/test/shader_emit/color.bsl" };
        shader_test_output out;
        bmf_memset(&out, 0, sizeof out);
        i32 code = bmf_shader_cli(4, argv, decode_test_arena(), shader_test_write, &out);
        bmf_file_info info;
        bmf_check(t, code == 1 && bmf_str_starts_with(bmf_str_make(out.text, out.length), bmf_str_from_cstr("out/test/shader_emit/color.bsl:1:27: error: unknown identifier 'y'")),
                  __FILE__, __LINE__, out.text);
        bmf_check(t, bmf_platform_file_info("out/test/shader_emit/hlsl/color.hlsl", &info) != BMF_OK &&
                     bmf_platform_file_info("out/test/shader_emit/wgsl/color.wgsl", &info) != BMF_OK, __FILE__, __LINE__, "an error leaves no output of that source");
        // A file name that cannot be a shader id.
        bmf_platform_file_write_atomic("out/test/shader_emit/Bad-Name.bsl", broken, (i64)sizeof broken - 1);
        const char* argv_name[4] = { "shader.exe", "--emit", dir, "out/test/shader_emit/Bad-Name.bsl" };
        bmf_memset(&out, 0, sizeof out);
        code = bmf_shader_cli(4, argv_name, decode_test_arena(), shader_test_write, &out);
        bmf_check(t, code == 2 && bmf_str_find(bmf_str_make(out.text, out.length), bmf_str_from_cstr("\"error\":\"name\""), 0) >= 0, __FILE__, __LINE__, out.text);
        const char* argv_usage[3] = { "shader.exe", "--emit", dir };
        bmf_memset(&out, 0, sizeof out);
        code = bmf_shader_cli(3, argv_usage, decode_test_arena(), shader_test_write, &out);
        bmf_check(t, code == 2 && bmf_str_find(bmf_str_make(out.text, out.length), bmf_str_from_cstr("\"error\":\"usage\""), 0) >= 0, __FILE__, __LINE__, out.text);
    }
}

// ---------------------------------------------------------------- SPIR-V (task 3-04)
enum { SHADER_SPIRV_WORDS = 65536 };
static u32 shader_spirv_words[2][SHADER_SPIRV_WORDS];
static char shader_spirv_text[2][262144];
static u8 shader_spirv_source[32768];

// Compiles `path` and emits both stages (index 0 vertex, 1 fragment) into shader_spirv_words.
// Returns the module (on decode_test_arena, its names in shader_spirv_source) or 0.
static bmf_shader_module* shader_test_spirv(bmf_test* t, const char* path, i32 counts[2]) {
    bmf_str file = bake_test_read(path);
    bmf_check(t, file.len > 0 && file.len <= (i32)sizeof shader_spirv_source, __FILE__, __LINE__, path);
    if (file.len <= 0 || file.len > (i32)sizeof shader_spirv_source) return 0;
    bmf_memcpy(shader_spirv_source, file.ptr, file.len);
    bmf_arena* arena = decode_test_arena();
    bmf_shader_diag diag;
    bmf_memset(&diag, 0, sizeof diag);
    bmf_shader_module* m = bmf_shader_compile(path, shader_spirv_source, file.len, arena, &diag);
    bmf_check(t, m != 0, __FILE__, __LINE__, diag.text[0] ? diag.text : path);
    if (!m) return 0;
    for (i32 s = 0; s < 2; s++) {
        counts[s] = bmf_shader_spirv(m, s == 0 ? BMF_SHADER_STAGE_VERTEX : BMF_SHADER_STAGE_FRAGMENT, arena, shader_spirv_words[s], SHADER_SPIRV_WORDS);
        bmf_check(t, counts[s] > 5 && counts[s] <= SHADER_SPIRV_WORDS, __FILE__, __LINE__, "the module fits");
    }
    return m;
}

// Copies text without its ';' comments, trailing blanks and empty lines (one '\n' per line).
static i32 shader_test_strip_comments(const char* text, i32 length, char* out, i32 capacity) {
    i32 n = 0, at = 0;
    while (at < length) {
        i32 end = at;
        while (end < length && text[end] != '\n') end++;
        i32 stop = at;
        while (stop < end && text[stop] != ';') stop++;
        while (stop > at && (text[stop - 1] == ' ' || text[stop - 1] == '\r' || text[stop - 1] == '\t')) stop--;
        if (stop > at && n + (stop - at) + 2 < capacity) {
            bmf_memcpy(out + n, text + at, stop - at);
            n += stop - at;
            out[n++] = '\n';
        }
        at = end + 1;
    }
    if (capacity > 0) out[n] = 0;
    return n;
}

// The disassembly of `words` equals the file at `expected_path`, both without comments.
static b32 shader_test_same_spirv(const u32* words, i32 count, const char* expected_path, char* message, i32 capacity) {
    static char stripped[2][262144];
    i32 length = bmf_shader_spirv_dis(words, count, shader_spirv_text[0], (i32)sizeof shader_spirv_text[0]);
    if (length >= (i32)sizeof shader_spirv_text[0]) { bmf_fmt_buf(message, capacity, "the disassembly does not fit"); return 0; }
    bmf_str expected = bake_test_read(expected_path);
    if (expected.len < 0) { bmf_fmt_buf(message, capacity, "cannot read %s", expected_path); return 0; }
    i32 a = shader_test_strip_comments(shader_spirv_text[0], length, stripped[0], (i32)sizeof stripped[0]);
    i32 b = shader_test_strip_comments((const char*)expected.ptr, expected.len, stripped[1], (i32)sizeof stripped[1]);
    i32 at = 0, line = 1;
    while (at < a && at < b && stripped[0][at] == stripped[1][at]) {
        if (stripped[0][at] == '\n') line++;
        at++;
    }
    if (at == a && at == b) {
        bmf_fmt_buf(message, capacity, "equals %s", expected_path);
        return 1;
    }
    i32 start = at;
    while (start > 0 && stripped[0][start - 1] != '\n') start--;
    i32 end = at;
    while (end < a && stripped[0][end] != '\n') end++;
    i32 expected_end = start;
    while (expected_end < b && stripped[1][expected_end] != '\n') expected_end++;
    bmf_fmt_buf(message, capacity, "differs from %s at instruction line %i: got \"%S\", expected \"%S\"", expected_path, line, bmf_str_make(stripped[0] + start, end - start),
                bmf_str_make(stripped[1] + start, expected_end - start));
    return 0;
}

// Collects bmf_shader_cli output too long for shader_test_output (a disassembly).
typedef struct shader_test_big_output { char text[131072]; i32 length; } shader_test_big_output;
static void shader_test_big_write(const char* text, i32 length, void* user) {
    shader_test_big_output* out = (shader_test_big_output*)user;
    for (i32 i = 0; i < length && out->length < (i32)sizeof out->text - 1; i++) out->text[out->length++] = text[i];
    out->text[out->length] = 0;
}

// ---------------------------------------------------------------- shader.spirv_module (3-04a)
// color.bsl's two modules equal the hand-written, explained expected disassemblies (every
// instruction is commented there); the header words; the checker accepts both; the length
// without a buffer; the same words from a second compile.
static void test_shader_spirv_module(bmf_test* t) {
    i32 counts[2];
    bmf_shader_module* m = shader_test_spirv(t, "tests/shaders/color.bsl", counts);
    if (!m) return;
    static const char* const expected[2] = { "tests/shaders/expected/color.vert.spvasm", "tests/shaders/expected/color.frag.spvasm" };
    static const u32 bounds[2] = { 64, 32 };
    char message[800];
    for (i32 s = 0; s < 2; s++) {
        const u32* w = shader_spirv_words[s];
        bmf_fmt_buf(message, (i32)sizeof message, "%s header: magic %x version %x generator %x bound %u schema %u", s == 0 ? "vertex" : "fragment", w[0], w[1], w[2], w[3], w[4]);
        bmf_check(t, w[0] == 0x07230203u && w[1] == 0x00010000u && w[2] == 0x424D0001u && w[3] == bounds[s] && w[4] == 0, __FILE__, __LINE__, message);
        char error[512];
        b32 valid = bmf_shader_spirv_check(w, counts[s], decode_test_arena_storage.base ? &decode_test_arena_storage : decode_test_arena(), error, (i32)sizeof error);
        bmf_check(t, valid, __FILE__, __LINE__, valid ? "the checker accepts the module" : error);
        b32 same = shader_test_same_spirv(w, counts[s], expected[s], message, (i32)sizeof message);
        bmf_check(t, same, __FILE__, __LINE__, message);
        bmf_check(t, bmf_shader_spirv_dis(w, counts[s], 0, 0) == bmf_cstr_len(shader_spirv_text[0]), __FILE__, __LINE__, "the disassembly's length without a buffer");
    }
    // The length without a buffer, and the same words again from a fresh compile.
    static u32 again[SHADER_SPIRV_WORDS];
    i32 vertex_words = counts[0];
    bmf_arena* arena = decode_test_arena();
    bmf_shader_diag diag;
    bmf_memset(&diag, 0, sizeof diag);
    bmf_str file = bake_test_read("tests/shaders/color.bsl");
    static u8 source[8192];
    bmf_memcpy(source, file.ptr, file.len);
    bmf_shader_module* m2 = bmf_shader_compile("color.bsl", source, file.len, arena, &diag);
    i32 needed = m2 ? bmf_shader_spirv(m2, BMF_SHADER_STAGE_VERTEX, arena, 0, 0) : -1;
    i32 written = m2 ? bmf_shader_spirv(m2, BMF_SHADER_STAGE_VERTEX, arena, again, SHADER_SPIRV_WORDS) : -1;
    bmf_check(t, needed == vertex_words && written == vertex_words && bmf_memcmp(again, shader_spirv_words[0], (i64)vertex_words * 4) == 0, __FILE__, __LINE__,
              "the same words again; the count without a buffer");
    i32 truncated = m2 ? bmf_shader_spirv(m2, BMF_SHADER_STAGE_VERTEX, arena, again, 10) : -1;
    bmf_check(t, truncated == vertex_words, __FILE__, __LINE__, "a small buffer gets the first words and the whole count");
    bmf_fmt_buf(message, (i32)sizeof message, "color.bsl: vertex %i words, fragment %i words", counts[0], counts[1]);
    bmf_test_note(t, message);
}

// ---------------------------------------------------------------- shader.spirv_coverage (3-04b)
static const char* const SHADER_SPIRV_FILES[6] = {
    "shaders/draw2d.bsl", "tests/shaders/color.bsl", "tests/shaders/texture.bsl", "tests/shaders/flat.bsl", "tests/shaders/coverage.bsl", "tests/shaders/names.bsl",
};

static b32 shader_test_text_has(const char* text, const char* needle) { return bmf_str_find(bmf_str_from_cstr(text), bmf_str_from_cstr(needle), 0) >= 0; }

static void test_shader_spirv_coverage(bmf_test* t) {
    char message[800];
    char note[600];
    i32 note_length = bmf_fmt_buf(note, (i32)sizeof note, "words (vertex/fragment):");
    for (i32 f = 0; f < 6; f++) {
        i32 counts[2];
        bmf_shader_module* m = shader_test_spirv(t, SHADER_SPIRV_FILES[f], counts);
        if (!m) continue;
        for (i32 s = 0; s < 2; s++) {
            char error[512];
            b32 valid = bmf_shader_spirv_check(shader_spirv_words[s], counts[s], decode_test_arena_storage.base ? &decode_test_arena_storage : decode_test_arena(), error, (i32)sizeof error);
            bmf_fmt_buf(message, (i32)sizeof message, "%s %s: %s", SHADER_SPIRV_FILES[f], s == 0 ? "vertex" : "fragment", valid ? "passes the checker" : error);
            bmf_check(t, valid, __FILE__, __LINE__, message);
            i32 length = bmf_shader_spirv_dis(shader_spirv_words[s], counts[s], shader_spirv_text[s], (i32)sizeof shader_spirv_text[s]);
            bmf_check(t, length < (i32)sizeof shader_spirv_text[s] && !shader_test_text_has(shader_spirv_text[s], "OpUnknown") &&
                         !shader_test_text_has(shader_spirv_text[s], "malformed"), __FILE__, __LINE__, "the disassembly reads every instruction");
        }
        note_length += bmf_fmt_buf(note + note_length, (i32)sizeof note - note_length, " %s %i/%i", SHADER_SPIRV_FILES[f], counts[0], counts[1]);
        if (f == 0) {
            // draw2d: the vertex stage binds the uniform block only, the fragment stage the texture
            // and the sampler; the integer varying `kind` is Flat on both sides.
            bmf_check(t, shader_test_text_has(shader_spirv_text[0], "Binding 0\n") && !shader_test_text_has(shader_spirv_text[0], "Binding 8\n") &&
                         !shader_test_text_has(shader_spirv_text[0], "Binding 16\n"), __FILE__, __LINE__, "draw2d vertex: binding 0 only");
            bmf_check(t, shader_test_text_has(shader_spirv_text[1], "Binding 8\n") && shader_test_text_has(shader_spirv_text[1], "Binding 16\n") &&
                         !shader_test_text_has(shader_spirv_text[1], "Binding 0\n"), __FILE__, __LINE__, "draw2d fragment: bindings 8 and 16");
            bmf_check(t, shader_test_text_has(shader_spirv_text[1], "OpName %5 \"input.position\"") || shader_test_text_has(shader_spirv_text[1], "BuiltIn FragCoord"),
                      __FILE__, __LINE__, "draw2d fragment: FragCoord");
            // Emit time of both stages (the -O0 test build; the tool is -O2).
            i64 best = 1ll << 60;
            for (i32 r = 0; r < 20; r++) {
                i64 begin = bmf_platform_time_ns();
                bmf_shader_spirv(m, BMF_SHADER_STAGE_VERTEX, &decode_test_arena_storage, shader_spirv_words[0], SHADER_SPIRV_WORDS);
                bmf_shader_spirv(m, BMF_SHADER_STAGE_FRAGMENT, &decode_test_arena_storage, shader_spirv_words[1], SHADER_SPIRV_WORDS);
                i64 elapsed = bmf_platform_time_ns() - begin;
                if (elapsed < best) best = elapsed;
            }
            note_length += bmf_fmt_buf(note + note_length, (i32)sizeof note - note_length, " (draw2d emit %li us)", best / 1000);
        }
        if (f == 2 || f == 4) {   // texture and coverage: their expected disassemblies
            static const char* const expected[2][2] = {
                { "tests/shaders/expected/texture.vert.spvasm", "tests/shaders/expected/texture.frag.spvasm" },
                { "tests/shaders/expected/coverage.vert.spvasm", "tests/shaders/expected/coverage.frag.spvasm" },
            };
            for (i32 s = 0; s < 2; s++) {
                b32 same = shader_test_same_spirv(shader_spirv_words[s], counts[s], expected[f == 2 ? 0 : 1][s], message, (i32)sizeof message);
                bmf_check(t, same, __FILE__, __LINE__, message);
            }
        }
    }
    bmf_test_note(t, note);

    // --emit writes both modules next to the HLSL and WGSL; --dis reads them back.
    bmf_platform_dir_create("out/test");
    const char* argv[4] = { "shader.exe", "--emit", "out/test/shader_spirv", "tests/shaders/flat.bsl" };
    shader_test_output out;
    bmf_memset(&out, 0, sizeof out);
    i32 code = bmf_shader_cli(4, argv, decode_test_arena(), shader_test_write, &out);
    bmf_check(t, code == 0, __FILE__, __LINE__, out.text);
    i32 counts[2];
    if (shader_test_spirv(t, "tests/shaders/flat.bsl", counts)) {
        static const char* const written[2] = { "out/test/shader_spirv/spirv/flat.vert.spv", "out/test/shader_spirv/spirv/flat.frag.spv" };
        for (i32 s = 0; s < 2; s++) {
            bmf_str file = bake_test_read(written[s]);
            bmf_check(t, file.len == counts[s] * 4 && bmf_memcmp(file.ptr, shader_spirv_words[s], file.len) == 0, __FILE__, __LINE__, written[s]);
        }
    }
    static shader_test_big_output big;
    bmf_memset(&big, 0, sizeof big);
    const char* argv_dis[3] = { "shader.exe", "--dis", "out/test/shader_spirv/spirv/flat.frag.spv" };
    code = bmf_shader_cli(3, argv_dis, decode_test_arena(), shader_test_big_write, &big);
    bmf_check(t, code == 0 && shader_test_text_has(big.text, "OpEntryPoint Fragment %1 \"main\"") && shader_test_text_has(big.text, " Flat\n") &&
                 shader_test_text_has(big.text, "\"check\":\"ok\""), __FILE__, __LINE__, "--dis of a .spv file: the listing and the checker's verdict");
    bmf_memset(&big, 0, sizeof big);
    const char* argv_source[3] = { "shader.exe", "--dis", "tests/shaders/texture.bsl" };
    code = bmf_shader_cli(3, argv_source, decode_test_arena(), shader_test_big_write, &big);
    bmf_check(t, code == 0 && shader_test_text_has(big.text, "; stage: vertex\n") && shader_test_text_has(big.text, "; stage: fragment\n") &&
                 shader_test_text_has(big.text, "OpImageSampleExplicitLod") && shader_test_text_has(big.text, "\"modules\":2"), __FILE__, __LINE__, "--dis of a .bsl file: both stages");
    // A damaged module: the listing still prints, the verdict names the problem, exit 1.
    shader_spirv_words[1][1] = 0x00010300u;
    bake_test_write("out/test/shader_spirv/damaged.spv", shader_spirv_words[1], (i64)counts[1] * 4);
    bmf_memset(&big, 0, sizeof big);
    const char* argv_damaged[3] = { "shader.exe", "--dis", "out/test/shader_spirv/damaged.spv" };
    code = bmf_shader_cli(3, argv_damaged, decode_test_arena(), shader_test_big_write, &big);
    bmf_check(t, code == 1 && shader_test_text_has(big.text, "; Version: 1.3") && shader_test_text_has(big.text, "\"check\":\"version 0x00010300"), __FILE__, __LINE__, big.text + (big.length > 300 ? big.length - 300 : 0));
}

// ---------------------------------------------------------------- shader.spirv_check
// The instruction at or after word `from` with opcode `op` (and word[k] == value when k > 0), or -1.
static i32 shader_spirv_find(const u32* w, i32 count, u32 op, i32 k, u32 value, i32 nth) {
    for (i32 at = 5; at < count && (w[at] >> 16) > 0; at += (i32)(w[at] >> 16)) {
        if ((w[at] & 0xFFFFu) != op || (k > 0 && w[at + k] != value)) continue;
        if (nth-- == 0) return at;
    }
    return -1;
}

// Removes the instruction at `at`; returns the new count.
static i32 shader_spirv_remove(u32* w, i32 count, i32 at) {
    i32 length = (i32)(w[at] >> 16);
    bmf_memmove(w + at, w + at + length, (i64)(count - at - length) * 4);
    return count - length;
}

static void test_shader_spirv_check(bmf_test* t) {
    // Valid modules to damage: color (0 vertex, 1 fragment), coverage (2, 3).
    static u32 base[4][SHADER_SPIRV_WORDS];
    i32 base_counts[4];
    for (i32 f = 0; f < 2; f++) {
        i32 counts[2];
        if (!shader_test_spirv(t, f == 0 ? "tests/shaders/color.bsl" : "tests/shaders/coverage.bsl", counts)) return;
        for (i32 s = 0; s < 2; s++) {
            bmf_memcpy(base[2 * f + s], shader_spirv_words[s], (i64)counts[s] * 4);
            base_counts[2 * f + s] = counts[s];
        }
    }
    static u32 w[SHADER_SPIRV_WORDS];
    enum { FIXTURES = 19 };
    static const char* const names[FIXTURES] = {
        "magic", "version", "bound below an id", "bound not tight", "Flat removed from an integer fragment input", "unsigned compare as OpFOrdLessThan",
        "second uniform member's Offset 4 bytes off", "merge instruction removed from a nested if", "two headers share a merge block", "a type defined twice",
        "an id used before its definition", "an Input variable left out of the entry point", "an unknown opcode", "OpUndef", "a truncated module",
        "a store into an Input variable", "a uniform block at a texture binding", "a value used where its definition does not dominate", "a call to a function defined below",
    };
    static const char* const expected[FIXTURES] = {
        "magic 0x07230204", "version 0x00010300", "is not below the bound", "is never defined (ours: the bound is tight)", "is not decorated Flat (Vulkan)",
        "OpFOrdLessThan: compares two operands of one float type", "overlaps the member before it", "a conditional branch without OpSelectionMerge",
        "is the merge block of two headers", "(types and constants are emitted once)", "is used before it is defined", "is listed 0 times",
        "opcode 400 is not one shader.exe emits", "OpUndef: a construct shader_spirv.c could not map", "runs past the module",
        "which is not a Function or Output pointer", "its kind uses bindings 0..3", "does not dominate", "which is not defined above its caller",
    };
    char error[512], message[1200];
    for (i32 i = 0; i < FIXTURES; i++) {
        i32 which = (i == 4 || i == 5 || i == 7 || i == 8 || i == 17 || i == 18) ? (i == 4 || i == 17 ? 3 : 2) : 0;
        i32 count = base_counts[which];
        bmf_memcpy(w, base[which], (i64)count * 4);
        i32 at = -1;
        switch (i) {
        case 0: w[0] = 0x07230204u; break;
        case 1: w[1] = 0x00010300u; break;
        case 2: w[3] -= 1; break;
        case 3: w[3] += 1; break;
        case 4: at = shader_spirv_find(w, count, SPV_OP_DECORATE, 2, SPV_DECORATION_FLAT, 0); if (at > 0) count = shader_spirv_remove(w, count, at); break;
        case 5: at = shader_spirv_find(w, count, SPV_OP_U_LESS_THAN, 0, 0, 0); if (at > 0) w[at] = (w[at] & 0xFFFF0000u) | SPV_OP_F_ORD_LESS_THAN; break;
        case 6: at = shader_spirv_find(w, count, SPV_OP_MEMBER_DECORATE, 2, 1, 0); if (at > 0) w[at + 4] += 4; break;
        case 7: at = shader_spirv_find(w, count, SPV_OP_SELECTION_MERGE, 0, 0, 2); if (at > 0) count = shader_spirv_remove(w, count, at); break;
        case 8: {   // the else-if's merge instruction names the outer if's merge block
            i32 outer = shader_spirv_find(w, count, SPV_OP_SELECTION_MERGE, 0, 0, 1);
            at = shader_spirv_find(w, count, SPV_OP_SELECTION_MERGE, 0, 0, 2);
            if (outer > 0 && at > 0) w[at + 1] = w[outer + 1];
            break;
        }
        case 9: {   // a second OpTypeFloat 32 with a new id (the bound grows by one)
            at = shader_spirv_find(w, count, SPV_OP_TYPE_FLOAT, 0, 0, 0);
            if (at > 0) {
                bmf_memmove(w + at + 3, w + at, (i64)(count - at) * 4);
                w[at] = (3u << 16) | SPV_OP_TYPE_FLOAT;
                w[at + 1] = w[3]++;
                w[at + 2] = 32;
                count += 3;
            }
            break;
        }
        case 10: {   // the first division's divisor names a value defined further down
            at = shader_spirv_find(w, count, SPV_OP_F_DIV, 0, 0, 0);
            i32 later = shader_spirv_find(w, count, SPV_OP_F_SUB, 0, 0, 1);
            if (at > 0 && later > 0) w[at + 4] = w[later + 2];
            break;
        }
        case 11: {   // the entry point's last interface id removed
            at = shader_spirv_find(w, count, SPV_OP_ENTRY_POINT, 0, 0, 0);
            if (at > 0) {
                i32 last = at + (i32)(w[at] >> 16) - 1;
                w[at] -= 1u << 16;
                bmf_memmove(w + last, w + last + 1, (i64)(count - last - 1) * 4);
                count -= 1;
            }
            break;
        }
        case 12: at = shader_spirv_find(w, count, SPV_OP_RETURN, 0, 0, 0); if (at > 0) w[at] = (1u << 16) | 400u; break;
        case 13: at = shader_spirv_find(w, count, SPV_OP_CONSTANT_NULL, 0, 0, 0); if (at > 0) w[at] = (3u << 16) | SPV_OP_UNDEF; break;
        case 14: count -= 3; break;   // main's last OpStore cut after two of its three words
        case 15: {   // main's first OpStore writes the Location 0 input instead of the Position output
            i32 input_variable = shader_spirv_find(w, count, SPV_OP_VARIABLE, 3, SPV_STORAGE_INPUT, 0);
            at = shader_spirv_find(w, count, SPV_OP_STORE, 1, w[shader_spirv_find(w, count, SPV_OP_VARIABLE, 3, SPV_STORAGE_OUTPUT, 0) + 2], 0);
            if (input_variable > 0 && at > 0) w[at + 1] = w[input_variable + 2];
            break;
        }
        case 16: at = shader_spirv_find(w, count, SPV_OP_DECORATE, 2, SPV_DECORATION_BINDING, 0); if (at > 0) w[at + 3] = 8; break;
        case 17: {   // ps_main's second return uses the value loaded in the first return's block
            i32 first = shader_spirv_find(w, count, SPV_OP_RETURN_VALUE, 0, 0, 0);
            at = shader_spirv_find(w, count, SPV_OP_RETURN_VALUE, 0, 0, 1);
            if (first > 0 && at > 0) w[at + 1] = w[first + 1];
            break;
        }
        case 18: {   // vs_main calls `shape` (defined above it) through main's id (defined below)
            at = shader_spirv_find(w, count, SPV_OP_FUNCTION_CALL, 0, 0, 0);
            i32 last = shader_spirv_find(w, count, SPV_OP_FUNCTION_CALL, 0, 0, 3);
            if (at > 0 && last > 0) w[at + 3] = w[last + 3];
            break;
        }
        default: break;
        }
        b32 valid = bmf_shader_spirv_check(w, count, decode_test_arena(), error, (i32)sizeof error);
        bmf_fmt_buf(message, (i32)sizeof message, "planted defect %i (%s): expected \"...%s...\", got \"%s\"", i, names[i], expected[i], valid ? "(accepted)" : error);
        bmf_check(t, !valid && shader_test_text_has(error, expected[i]), __FILE__, __LINE__, message);
    }

    // Mutated modules: the checker and the disassembler read only inside the words (they end at a
    // guard page), never crash, and say why they refuse.
    enum { MUTATIONS = 20000 };
    u32 rng = 0x5B12u;
    i32 accepted = 0, refused = 0, unexplained = 0;
    i64 start = bmf_platform_time_ns();
    for (i32 i = 0; i < MUTATIONS; i++) {
        i32 which = (i32)(decode_test_next(&rng) % 4);
        i32 count = base_counts[which];
        bmf_memcpy(w, base[which], (i64)count * 4);
        i32 edits = 1 + (i32)(decode_test_next(&rng) % 3);
        for (i32 e = 0; e < edits && count > 0; e++) {
            u32 kind = decode_test_next(&rng) % 6;
            i32 at = (i32)(decode_test_next(&rng) % (u32)count);
            u32 r = decode_test_next(&rng);
            if (kind == 0) w[at] = r;                                           // any value
            else if (kind == 1) w[at] = r % 400;                                // a small id, opcode or literal
            else if (kind == 2) w[at] ^= 1u << (r % 32);                        // one bit
            else if (kind == 3) w[at] = (w[at] & 0xFFFFu) | ((r % 8) << 16);    // a word count
            else if (kind == 4 && count > 6) { bmf_memmove(w + at, w + at + 1, (i64)(count - at - 1) * 4); count--; }   // a word removed
            else count = 5 + (i32)(r % (u32)(count - 4));                     // truncated
        }
        const u32* words = (const u32*)decode_test_input((const u8*)w, (i64)count * 4);
        b32 valid = bmf_shader_spirv_check(words, count, decode_test_arena(), error, (i32)sizeof error);
        if (valid) accepted++;
        else if (error[0]) refused++;
        else unexplained++;
        i32 length = bmf_shader_spirv_dis(words, count, shader_spirv_text[0], (i32)sizeof shader_spirv_text[0]);
        if (length < 0) unexplained++;
    }
    i64 elapsed = bmf_platform_time_ns() - start;
    bmf_check_eq_i64(t, unexplained, 0, __FILE__, __LINE__, "every refusal has a message");
    char note[200];
    bmf_fmt_buf(note, (i32)sizeof note, "%i planted defects refused; %i mutated modules in %li ms: %i refused, %i accepted (a name, a literal)", (i32)FIXTURES, (i32)MUTATIONS,
                elapsed / 1000000, refused, accepted);
    bmf_test_note(t, note);
}

#if BMF_OS_WINDOWS
// ---------------------------------------------------------------- shader.spirv_header (Windows)
// The headers `build shaders` and `build test` write for the Vulkan backend (M20): every shader's
// modules equal what bmf_shader_spirv makes of its source today, pass the checker, and the
// per-stage binding masks equal the language's.
#include "out/gen/shaders_vulkan.h"
#include "out/gen/test_shaders_vulkan.h"

static void test_shader_spirv_header(bmf_test* t) {
    char message[800];
    struct { const gpu_vulkan_shader_code* table; i32 first, end; const char* dir; } sets[2] = {
        { gpu_vulkan_shader_codes, 0, BMF_SHADER_COUNT, "shaders" },
        { gpu_vulkan_test_shader_codes, GPU_TEST_SHADER_FIRST, GPU_TEST_SHADER_END, "tests/shaders" },
    };
    i32 checked = 0;
    for (i32 set = 0; set < 2; set++) {
        for (i32 id = sets[set].first; id < sets[set].end; id++) {
            const gpu_vulkan_shader_code* code = &sets[set].table[id];
            char path[256];
            bmf_fmt_buf(path, (i32)sizeof path, "%s/%s.bsl", sets[set].dir, code->name);
            i32 counts[2];
            bmf_shader_module* m = shader_test_spirv(t, path, counts);
            if (!m) continue;
            const u32* words[2] = { code->vertex_words, code->fragment_words };
            i32 header_counts[2] = { code->vertex_word_count, code->fragment_word_count };
            for (i32 s = 0; s < 2; s++) {
                bmf_fmt_buf(message, (i32)sizeof message, "%s %s: the header's module is today's", path, s == 0 ? "vertex" : "fragment");
                bmf_check(t, header_counts[s] == counts[s] && bmf_memcmp(words[s], shader_spirv_words[s], (i64)counts[s] * 4) == 0, __FILE__, __LINE__, message);
                char error[512];
                b32 valid = bmf_shader_spirv_check(words[s], header_counts[s], &decode_test_arena_storage, error, (i32)sizeof error);
                bmf_check(t, valid, __FILE__, __LINE__, valid ? message : error);
            }
            bmf_fmt_buf(message, (i32)sizeof message, "%s: binding masks", path);
            bmf_check(t, code->vertex_uniform_mask == m->uniform_mask[0] && code->fragment_uniform_mask == m->uniform_mask[1] &&
                         code->vertex_texture_mask == m->texture_mask[0] && code->fragment_texture_mask == m->texture_mask[1] &&
                         code->vertex_sampler_mask == m->sampler_mask[0] && code->fragment_sampler_mask == m->sampler_mask[1], __FILE__, __LINE__, message);
            checked++;
        }
    }
    bmf_check(t, checked >= 6, __FILE__, __LINE__, "draw2d and the test shaders are in the headers");
}
#endif

// ---------------------------------------------------------------- shader.msl_text (task 3-05)
// The MSL back end: draw2d, the test shaders and the coverage and names fixtures give exactly
// tests/shaders/expected/<name>.metal, read line by line against the sources (the mapping of
// tools/shader/README.md "MSL back end"). Apple's compiler is not on this machine: the optional
// host check `msl_compile` compiles the same files where the Metal Developer Tools are installed.
// Also: one buffer index space. Every [[buffer(N)]] the text declares is a uniform slot below the
// vertex buffer base its `// bmf_resources` line states, and vertex buffer i = base + i stays
// inside Metal's 31 buffer indices, so uniforms and vertex buffers never share an index. The
// output is deterministic, its length right without a buffer, and `--emit` writes msl/<name>.metal.
static const char* const SHADER_MSL_FILES[6][2] = {
    { "shaders/draw2d.bsl", "tests/shaders/expected/draw2d.metal" },
    { "tests/shaders/color.bsl", "tests/shaders/expected/color.metal" },
    { "tests/shaders/texture.bsl", "tests/shaders/expected/texture.metal" },
    { "tests/shaders/coverage.bsl", "tests/shaders/expected/coverage.metal" },
    { "tests/shaders/names.bsl", "tests/shaders/expected/names.metal" },
    { "tests/shaders/flat.bsl", "tests/shaders/expected/flat.metal" },
};

static void test_shader_msl_text(bmf_test* t) {
    static u8 source[32768];
    static char text[131072], again_text[131072];
    char message[800];
    i32 sizes[6];
    for (i32 i = 0; i < 6; i++) {
        sizes[i] = 0;
        bmf_str file = bake_test_read(SHADER_MSL_FILES[i][0]);
        bmf_check(t, file.len > 0 && file.len <= (i32)sizeof source, __FILE__, __LINE__, SHADER_MSL_FILES[i][0]);
        if (file.len <= 0 || file.len > (i32)sizeof source) continue;
        bmf_memcpy(source, file.ptr, file.len);
        i32 source_size = file.len;
        bmf_arena* arena = decode_test_arena();
        bmf_shader_diag diag;
        bmf_memset(&diag, 0, sizeof diag);
        bmf_shader_module* m = bmf_shader_compile(SHADER_MSL_FILES[i][0], source, source_size, arena, &diag);
        bmf_check(t, m != 0, __FILE__, __LINE__, diag.text[0] ? diag.text : "compile");
        if (!m) continue;
        i32 length = bmf_shader_msl(m, text, (i32)sizeof text);
        sizes[i] = length;
        bmf_check(t, length < (i32)sizeof text && bmf_shader_msl(m, 0, 0) == length, __FILE__, __LINE__, "the text fits; the length without a buffer equals the written length");
        b32 same = shader_test_same_text(text, length, SHADER_MSL_FILES[i][1], message, (i32)sizeof message);
        bmf_check(t, same, __FILE__, __LINE__, message);
        bmf_check(t, !shader_test_text_has(text, "<unmapped>"), __FILE__, __LINE__, "nothing unmapped");

        // One buffer index space: the uniforms' [[buffer(N)]] stay below the vertex buffer base.
        bmf_str all = bmf_str_make(text, length);
        i32 base_at = bmf_str_find(all, bmf_str_from_cstr("vertex_buffer_base="), 0);
        i32 base = -1;
        if (base_at >= 0) {
            base = 0;
            for (i32 k = base_at + 19; k < length && text[k] >= '0' && text[k] <= '9'; k++) base = base * 10 + (text[k] - '0');
        }
        bmf_fmt_buf(message, (i32)sizeof message, "%s: vertex_buffer_base=%i on the bmf_resources line: above the %i uniform slots, base + %i vertex buffers within Metal's 31",
                    SHADER_MSL_FILES[i][0], base, (i32)BMF_SHADER_UNIFORM_SLOTS, (i32)BMF_GPU_MAX_VERTEX_BUFFERS);
        bmf_check(t, base >= BMF_SHADER_UNIFORM_SLOTS && base + BMF_GPU_MAX_VERTEX_BUFFERS <= 31, __FILE__, __LINE__, message);
        i32 buffers = 0;
        for (i32 at = bmf_str_find(all, bmf_str_from_cstr("[[buffer("), 0); at >= 0; at = bmf_str_find(all, bmf_str_from_cstr("[[buffer("), at + 1)) {
            i32 index = 0;
            for (i32 k = at + 9; k < length && text[k] >= '0' && text[k] <= '9'; k++) index = index * 10 + (text[k] - '0');
            buffers++;
            bmf_fmt_buf(message, (i32)sizeof message, "%s: [[buffer(%i)]] is a uniform slot (0..%i) and below the vertex buffers at %i..%i", SHADER_MSL_FILES[i][0], index,
                        (i32)BMF_SHADER_UNIFORM_SLOTS - 1, base, base + BMF_GPU_MAX_VERTEX_BUFFERS - 1);
            bmf_check(t, index < BMF_SHADER_UNIFORM_SLOTS && index < base, __FILE__, __LINE__, message);
        }
        // Every uniform block the module reads is declared as an entry point buffer.
        i32 blocks = 0;
        for (i32 n = 0; n < BMF_SHADER_UNIFORM_SLOTS; n++) blocks += ((m->uniform_mask[0] >> n) & 1) + ((m->uniform_mask[1] >> n) & 1);
        bmf_fmt_buf(message, (i32)sizeof message, "%s: %i [[buffer(N)]] parameters for %i stage uses of uniform blocks", SHADER_MSL_FILES[i][0], buffers, blocks);
        bmf_check(t, buffers == blocks, __FILE__, __LINE__, message);

        // A fresh compile emits the same bytes.
        bmf_arena* arena2 = decode_test_arena();
        bmf_shader_module* m2 = bmf_shader_compile(SHADER_MSL_FILES[i][0], source, source_size, arena2, &diag);
        i32 again_length = m2 ? bmf_shader_msl(m2, again_text, (i32)sizeof again_text) : -1;
        bmf_check(t, again_length == length && bmf_memcmp(again_text, text, length) == 0, __FILE__, __LINE__, "deterministic output");
    }
    // draw2d: the vertex stage takes the uniform block, the fragment stage the texture and sampler.
    {
        bmf_str file = bake_test_read(SHADER_MSL_FILES[0][0]);
        if (file.len > 0 && file.len <= (i32)sizeof source) {
            bmf_memcpy(source, file.ptr, file.len);
            bmf_shader_diag diag;
            bmf_memset(&diag, 0, sizeof diag);
            bmf_shader_module* m = bmf_shader_compile(SHADER_MSL_FILES[0][0], source, file.len, decode_test_arena(), &diag);
            i32 length = m ? bmf_shader_msl(m, text, (i32)sizeof text) : 0;
            bmf_str all = bmf_str_make(text, length < (i32)sizeof text ? length : 0);
            i32 vs = bmf_str_find(all, bmf_str_from_cstr("vertex vs_out vs_main("), 0);
            i32 ps = bmf_str_find(all, bmf_str_from_cstr("fragment ps_out ps_main("), 0);
            i32 uniform = bmf_str_find(all, bmf_str_from_cstr("constant draw2d_frame& _bmf_uniform0 [[buffer(0)]]"), 0);
            i32 texture = bmf_str_find(all, bmf_str_from_cstr("texture2d<float> sprite_texture [[texture(0)]]"), ps < 0 ? 0 : ps);   // after the comment where it was declared
            i32 sampler = bmf_str_find(all, bmf_str_from_cstr("sampler sprite_sampler [[sampler(0)]]"), ps < 0 ? 0 : ps);
            bmf_check(t, vs >= 0 && ps > vs && uniform > vs && uniform < ps && texture > ps && sampler > texture, __FILE__, __LINE__,
                      "draw2d: vs_main takes buffer(0), ps_main texture(0) and sampler(0)");
            bmf_check(t, shader_test_text_has(text, "uint kind [[user(locn5), flat]];") && shader_test_text_has(text, "float4 position [[position]];") &&
                         shader_test_text_has(text, "uint _bmf_vertex_id [[vertex_id]]") && shader_test_text_has(text, "uint kind_corner [[attribute(5)]];"),
                      __FILE__, __LINE__, "draw2d: flat integer varying, position, vertex id, attributes");
        }
    }
    bmf_fmt_buf(message, (i32)sizeof message, "MSL bytes: draw2d %i, color %i, texture %i, coverage %i, names %i, flat %i", sizes[0], sizes[1], sizes[2], sizes[3], sizes[4], sizes[5]);
    bmf_test_note(t, message);

    // --emit writes msl/<name>.metal next to the other targets.
    bmf_platform_dir_create("out/test");
    const char* argv[4] = { "shader.exe", "--emit", "out/test/shader_msl", "tests/shaders/texture.bsl" };
    shader_test_output out;
    bmf_memset(&out, 0, sizeof out);
    i32 code = bmf_shader_cli(4, argv, decode_test_arena(), shader_test_write, &out);
    bmf_check(t, code == 0, __FILE__, __LINE__, out.text);
    bmf_str written = bake_test_read("out/test/shader_msl/msl/texture.metal");
    b32 ok = written.len > 0 && written.len <= (i32)sizeof text;
    if (ok) {
        bmf_memcpy(text, written.ptr, written.len);
        ok = shader_test_same_text(text, written.len, "tests/shaders/expected/texture.metal", message, (i32)sizeof message);
    } else {
        bmf_fmt_buf(message, (i32)sizeof message, "out/test/shader_msl/msl/texture.metal was not written");
    }
    bmf_check(t, ok, __FILE__, __LINE__, message);
}

// ---------------------------------------------------------------- shader.errors
#define SHADER_TEST_IO "struct vs_out { float4 position : position; };\nstruct ps_out { float4 color : target(0); };\n"

static const struct { const char* source; const char* expected; } SHADER_ERROR_FIXTURES[] = {
    // unknown identifier with a suggestion
    { "uniform(0) frame { float2 target_size; };\nfloat f(float x) { return target_sise.x * x; }\n",
      "fixture.bsl:2:27: error: unknown identifier 'target_sise'; did you mean 'target_size'? [unknown]" },
    // type mismatch
    { "float2 f(float x) {\n    float2 v = x;\n    return v;\n}\n",
      "fixture.bsl:2:16: error: the value of 'v' is float, expected float2 (no implicit conversions) [type]" },
    // wrong arity
    { "float f(float2 a) { return length(a, a); }\n",
      "fixture.bsl:1:28: error: 'length' takes 1 argument, got 2 [arity]" },
    // missing return
    { "float f(float x) {\n    if (x > 0.0) return x;\n}\n",
      "fixture.bsl:3:1: error: 'f' can reach its end without returning a value [return]" },
    // recursion
    { "float f(float x) { return f(x - 1.0); }\n",
      "fixture.bsl:1:27: error: 'f' calls itself: recursion is not allowed [recursion]" },
    // a non-constant loop bound
    { "float f(int n) {\n    float sum = 0.0;\n    for (int i = 0; i < n; i++) sum += 1.0;\n    return sum;\n}\n",
      "fixture.bsl:3:25: error: the loop bound must be a constant: loops have compile-time bounds [loop]" },
    // a slot out of range
    { "texture2d(8) t;\n",
      "fixture.bsl:1:14: error: texture2d(8) is out of range: slots 0..7 [slot]" },
    // a duplicate attr
    { "struct vs_in { float2 a : attr(0); float2 b : attr(0); };\n" SHADER_TEST_IO
      "vertex vs_out vs(vs_in input) { vs_out o; o.position = float4(input.a, input.b); return o; }\n"
      "fragment ps_out fs(vs_out input) { ps_out o; o.color = float4(input.position.xyz, 1.0); return o; }\n",
      "fixture.bsl:1:47: error: attr(0) is already used by 'a' at 1:23 [slot]" },
    // a ternary with a call in a branch
    { "float g(float x) { return x; }\nfloat f(float x) { return x > 0.0 ? g(x) : 0.0; }\n",
      "fixture.bsl:2:37: error: a branch of '?:' calls 'g': both branches are evaluated (WGSL select), so call it before the '?:' [ternary]" },
    // an integer varying without flat
    { "struct vs_in { uint kind : attr(0); };\nstruct vs_out { float4 position : position; uint kind; };\nstruct ps_out { float4 color : target(0); };\n"
      "vertex vs_out vs(vs_in input) { vs_out o; o.position = float4(0.0, 0.0, 0.0, 1.0); o.kind = input.kind; return o; }\n"
      "fragment ps_out fs(vs_out input) { ps_out o; o.color = float4(float(input.kind), 0.0, 0.0, 1.0); return o; }\n",
      "fixture.bsl:2:50: error: integer varying 'kind' must be 'flat' (integers are not interpolated) [interface]" },
    // sample_level in a vertex function with a bad argument
    { "texture2d(0) t;\nsampler(0) s;\nstruct vs_in { float3 uvw : attr(0); };\n" SHADER_TEST_IO
      "vertex vs_out vs(vs_in input) {\n    vs_out o;\n    o.position = sample_level(t, s, input.uvw, 0.0);\n    return o;\n}\n",
      "fixture.bsl:8:43: error: argument 3 of 'sample_level' (the uv) is float3, expected float2 (no implicit conversions) [type]" },
    // assignment to a const
    { "float f(float x) {\n    const float y = x;\n    y = 2.0;\n    return y;\n}\n",
      "fixture.bsl:3:5: error: cannot assign to const 'y' [assign]" },
    // and others
    { "float f() { return 1.0f; }\n",
      "fixture.bsl:1:20: error: invalid number '1.0f': float literals take no 'f' suffix (they are 32-bit) [lex]" },
    { "static const float X = 1.0;\n",
      "fixture.bsl:1:1: error: 'static' is not part of the language: a global 'const' is already static [reserved]" },
    { "float f(float x) { return x }\n",
      "fixture.bsl:1:29: error: expected ';', found '}' [syntax]" },
    { "float f(float x) {\n    float x = 1.0;\n    return x;\n}\n",
      "fixture.bsl:2:11: error: 'x' is already declared at 1:15 (no redeclaration or shadowing) [redefinition]" },
    { "const int A = 1 / 0;\n",
      "fixture.bsl:1:17: error: division by zero [constant]" },
    { 0, "fixture.bsl:1:83: error: nested more than 128 levels deep [nesting]" },     // generated: 200 nested parentheses
    { 0, "fixture.bsl:1:175: error: more than 16 parameters [limit]" },              // generated: 17 parameters
    { "struct vs_in { float2 a : attr(0); };\n" SHADER_TEST_IO
      "vertex vs_out vs(vs_in input) { vs_out o; o.position = float4(input.a, 0.0, 1.0); return o; }\n",
      "fixture.bsl:5:1: error: no fragment function: a shader file has one 'vertex' and one 'fragment' function [interface]" },
    { "texture2d(1) unused_texture;\nstruct vs_in { float2 a : attr(0); };\n" SHADER_TEST_IO
      "vertex vs_out vs(vs_in input) { vs_out o; o.position = float4(input.a, 0.0, 1.0); return o; }\n"
      "fragment ps_out fs(vs_out input) { ps_out o; o.color = float4(input.position.xyz, 1.0); return o; }\n",
      "fixture.bsl:1:14: error: texture2d 'unused_texture' (slot 1) is never used by the entry points: remove it (bind sets list exactly the used slots) [slot]" },
    { "float2 f(float2 v) {\n    v.xy = float2(1.0, 2.0);\n    return v;\n}\n",
      "fixture.bsl:2:7: error: assign one component or the whole vector, not '.xy' (WGSL has no swizzle assignment) [assign]" },
    { "uniform(0) u {\n    float a;\n    float2 b;\n};\n",
      "fixture.bsl:3:12: error: uniform member 'b' (float2) would start at byte 4, but it aligns to 8: reorder the members or add explicit padding members [type]" },
    { "float f(float x) { return g(x); }\nfloat g(float x) { return x; }\n",
      "fixture.bsl:1:27: error: 'g' is defined below, at 2:7: define functions before their callers (this rules out recursion) [recursion]" },
    { "struct s { float4 p : SV_Position; };\n",
      "fixture.bsl:1:23: error: unknown semantic 'SV_Position'; did you mean 'position'? [unknown]" },
    { "float f(int a, uint b) { return float(a + b); }\n",
      "fixture.bsl:1:41: error: operands of '+' have different types: int and uint [type]" },
    { "uint f(uint x) { return x << 32u; }\n",
      "fixture.bsl:1:27: error: shift by 32: shifts are 0..31 [constant]" },
    { "bool f(float2 a) { return a < a; }\n",
      "fixture.bsl:1:29: error: '<' compares two int, uint or float scalars, got float2 and float2 (compare vectors component by component) [type]" },
    { "float f() {\n    return 1.0;\n    return 2.0;\n}\n",
      "fixture.bsl:3:5: error: code after a return is unreachable [return]" },
    { "float f() { return float2(1.0, 2.0); }\n",
      "fixture.bsl:1:20: error: the return value of 'f' is float2, expected float [return]" },
    { "uniform(0) u { float scale; };\nfloat f(float x) {\n    scale = x;\n    return x;\n}\n",
      "fixture.bsl:3:5: error: cannot assign to uniform member 'scale' [assign]" },
    { "float f() {\n    float s = 0.0;\n    for (int i = 0; i < 4; i++) { i = 2; }\n    return s;\n}\n",
      "fixture.bsl:3:35: error: cannot assign to the loop counter 'i' [assign]" },
    { "float f(float x) { return frac(x); }\n",
      "fixture.bsl:1:27: error: unknown function 'frac'; did you mean 'fract'? [unknown]" },
    { SHADER_TEST_IO "float4 f() { vs_out o = vs_out(float4(0.0, 0.0, 0.0, 1.0)); return o.position; }\n",
      "fixture.bsl:3:25: error: 'vs_out' is a struct: structs have no constructors (declare a variable and assign its members) [type]" },
    { "float f(float x) {\n    if (1) return x;\n    return 0.0;\n}\n",
      "fixture.bsl:2:9: error: the condition of 'if' is integer literal, expected bool (compare with 0) [type]" },
    { "float f(float x) { while (x > 0.0) { x = x - 1.0; } return x; }\n",
      "fixture.bsl:1:20: error: 'while' is not part of the language: loops are 'for' with constant bounds [reserved]" },
    { "#include \"common.bsl\"\n",
      "fixture.bsl:1:1: error: no preprocessor: one file per shader, constants are 'const' [lex]" },
    { "float f() { /* never closed\n return 1.0; }\n",
      "fixture.bsl:1:13: error: unterminated /* comment [lex]" },
    { "float f(float x) { return x @ 2.0; }\n",
      "fixture.bsl:1:29: error: unexpected character '@' [lex]" },
    { "float x;\n",
      "fixture.bsl:1:7: error: no global variables: use 'const' or a uniform block [syntax]" },
    { "float f() {\n    for (int i = 0; i < 10; i--) { }\n    return 1.0;\n}\n",
      "fixture.bsl:2:5: error: the loop runs more than 1024 times (or never ends) [loop]" },
    { "float f(int x) { return float(x % 2.0); }\n",
      "fixture.bsl:1:33: error: '%' needs int or uint operands (no float remainder) [type]" },
    // the fragment position's .w (follow-ups from 3-04): differs by target, so it is not defined
    { "struct vs_in { float2 a : attr(0); };\n" SHADER_TEST_IO
      "vertex vs_out vs(vs_in input) { vs_out o; o.position = float4(input.a, 0.0, 1.0); return o; }\n"
      "fragment ps_out fs(vs_out input) { ps_out o; o.color = float4(input.position.xy, input.position.w, 1.0); return o; }\n",
      "fixture.bsl:5:97: error: '.w' reads the fragment position's w, which differs by target (D3D: clip w; Vulkan and Metal: 1 / w): read '.xy' (the pixel center) and '.z' (the depth) only [interface]" },
    // ... and the whole fragment position (it holds .w), here through a helper below the vertex function
    { "struct vs_in { float2 a : attr(0); };\n" SHADER_TEST_IO
      "vertex vs_out vs(vs_in input) { vs_out o; o.position = float4(input.a, 0.0, 1.0); return o; }\n"
      "float4 pixel(vs_out v) { float4 p = v.position; return p; }\n"
      "fragment ps_out fs(vs_out input) { ps_out o; o.color = pixel(input); return o; }\n",
      "fixture.bsl:5:39: error: the whole fragment position 'position' is read, and its w differs by target (D3D: clip w; Vulkan and Metal: 1 / w): read '.xy' (the pixel center) and '.z' (the depth) only [interface]" },
};

static void test_shader_errors(bmf_test* t) {
    enum { FIXTURES = (i32)(sizeof SHADER_ERROR_FIXTURES / sizeof SHADER_ERROR_FIXTURES[0]) };
    static char generated[4096];
    u32 categories = 0;
    for (i32 i = 0; i < FIXTURES; i++) {
        const char* source = SHADER_ERROR_FIXTURES[i].source;
        if (!source) {
            // 200 nested parentheses, or a function with 17 parameters.
            i32 n = 0;
            if (bmf_str_find(bmf_str_from_cstr(SHADER_ERROR_FIXTURES[i].expected), bmf_str_from_cstr("nested"), 0) >= 0) {
                n += bmf_fmt_buf(generated + n, (i32)sizeof generated - n, "float f() { return ");
                for (i32 k = 0; k < 200; k++) generated[n++] = '(';
                n += bmf_fmt_buf(generated + n, (i32)sizeof generated - n, "1.0");
                for (i32 k = 0; k < 200; k++) generated[n++] = ')';
                n += bmf_fmt_buf(generated + n, (i32)sizeof generated - n, "; }\n");
            } else {
                n += bmf_fmt_buf(generated + n, (i32)sizeof generated - n, "float f(");
                for (i32 k = 0; k < 17; k++) n += bmf_fmt_buf(generated + n, (i32)sizeof generated - n, k ? ", float a%i" : "float a%i", k);
                n += bmf_fmt_buf(generated + n, (i32)sizeof generated - n, ") { return a0; }\n");
            }
            generated[n] = 0;
            source = generated;
        }
        i32 length = bmf_cstr_len(source);
        bmf_shader_diag diag;
        bmf_memset(&diag, 0, sizeof diag);
        bmf_shader_module* m = bmf_shader_compile("fixture.bsl", decode_test_input((const u8*)source, length), length, decode_test_arena(), &diag);
        char message[1200];
        bmf_fmt_buf(message, (i32)sizeof message, "fixture %i: expected \"%s\", got \"%s\"", i, SHADER_ERROR_FIXTURES[i].expected, m ? "(compiled)" : diag.text);
        bmf_check(t, !m && bmf_cstr_eq(diag.text, SHADER_ERROR_FIXTURES[i].expected), __FILE__, __LINE__, message);
        categories |= 1u << diag.error;
    }
    bmf_check(t, FIXTURES >= 15, __FILE__, __LINE__, "at least 15 fixtures");
    // Every category is exercised and documented.
    bmf_str readme = bake_test_read("shaders/README.md");
    bmf_check(t, readme.len > 0, __FILE__, __LINE__, "shaders/README.md");
    for (i32 e = 1; e < BMF_SHADER_ERROR_COUNT; e++) {
        char message[200];
        bmf_fmt_buf(message, (i32)sizeof message, "category [%s] has a fixture", BMF_SHADER_ERROR_NAMES[e]);
        bmf_check(t, (categories >> e) & 1, __FILE__, __LINE__, message);
        char entry[64];
        bmf_fmt_buf(entry, (i32)sizeof entry, "| `[%s]` |", BMF_SHADER_ERROR_NAMES[e]);
        bmf_fmt_buf(message, (i32)sizeof message, "category [%s] is in shaders/README.md's table", BMF_SHADER_ERROR_NAMES[e]);
        bmf_check(t, readme.len > 0 && bmf_str_find(readme, bmf_str_from_cstr(entry), 0) >= 0, __FILE__, __LINE__, message);
    }

    // The command line: an error leaves no output file (a stale one is deleted); success writes it.
    bake_test_mkdirs("out/test/shader");
    static const char broken[] = "float f(float x) { return x }\n";
    bake_test_write("out/test/shader/broken.bsl", broken, (i64)sizeof broken - 1);
    bake_test_write("out/test/shader/broken.ast", "stale", 5);
    const char* argv_broken[4] = { "shader.exe", "--ast", "out/test/shader/broken.bsl", "out/test/shader/broken.ast" };
    shader_test_output out;
    bmf_memset(&out, 0, sizeof out);
    i32 code = bmf_shader_cli(4, argv_broken, decode_test_arena(), shader_test_write, &out);
    bmf_check_eq_i64(t, code, 1, __FILE__, __LINE__, "--ast of a broken file exits 1");
    bmf_check(t, bmf_str_starts_with(bmf_str_make(out.text, out.length), bmf_str_from_cstr("out/test/shader/broken.bsl:1:29: error: expected ';', found '}' [syntax]\n{\"shader\":\"fail\",\"error\":\"syntax\",")),
              __FILE__, __LINE__, out.text);
    bmf_str left = bake_test_read("out/test/shader/broken.ast");
    bmf_check(t, left.len < 0, __FILE__, __LINE__, "no output file after an error (the stale one is deleted)");
    bmf_memset(&out, 0, sizeof out);
    const char* argv_good[4] = { "shader.exe", "--ast", "tests/shaders/color.bsl", "out/test/shader/color.ast" };
    code = bmf_shader_cli(4, argv_good, decode_test_arena(), shader_test_write, &out);
    bmf_check_eq_i64(t, code, 0, __FILE__, __LINE__, "--ast of a good file exits 0");
    bmf_str written = bake_test_read("out/test/shader/color.ast");
    bmf_check(t, written.len > 0 && bmf_str_starts_with(written, bmf_str_from_cstr("uniform(0) params size 16")), __FILE__, __LINE__, "--ast writes the dump");
    bmf_memset(&out, 0, sizeof out);
    const char* argv_usage[2] = { "shader.exe", "--hlsl" };
    bmf_check_eq_i64(t, bmf_shader_cli(2, argv_usage, decode_test_arena(), shader_test_write, &out), 2, __FILE__, __LINE__, "a bad argument exits 2");
    bmf_memset(&out, 0, sizeof out);
    const char* argv_missing[3] = { "shader.exe", "--check", "out/test/shader/missing.bsl" };
    bmf_check_eq_i64(t, bmf_shader_cli(3, argv_missing, decode_test_arena(), shader_test_write, &out), 2, __FILE__, __LINE__, "a missing file exits 2");
    bmf_check(t, bmf_str_find(bmf_str_make(out.text, out.length), bmf_str_from_cstr("\"error\":\"not_found\""), 0) >= 0, __FILE__, __LINE__, out.text);
}

// ---------------------------------------------------------------- shader.fuzz
// Words the token mutation inserts: the language's own tokens and some near misses.
static const char* const SHADER_FUZZ_WORDS[] = {
    "float", "float2", "float4", "uint", "int", "bool", "int2", "struct", "const", "uniform(0)", "texture2d(1)", "sampler(0)", "vertex", "fragment", "flat",
    "if", "else", "for", "return", "true", "false", "(", ")", "{", "}", ";", ",", ".", ".xy", ".wzyx", ".rgb", ":", "?", "+", "-", "*", "/", "%", "&", "|",
    "^", "~", "!", "<", ">", "<=", ">=", "==", "!=", "&&", "||", "<<", ">>", "++", "--", "=", "+=", "<<=", "0", "1", "1u", "0xFFu", "31", "32", "0.5",
    "1e-12", "4294967295", "2147483648", "-", "input", "output", "kind", "x", "p", "length", "lerp", "max", "min", "clamp", "sample_level", "unpack_half2",
    "saturate", "dot", "abs", "sign", "step", "fract", "sprite_texture", "sprite_sampler", "KIND_MSDF", "attr(0)", "attr(16)", "position", "target(0)",
    "vertex_index", "vs_out", "ps_out", "vs_in", "for (int i = 0; i < 4; i++)", "for (uint i = 9u; i > 0u; i -= 3u)", "float2(1.0, 2.0)", "_x", "a__b",
};

static void test_shader_fuzz(bmf_test* t) {
    if (!shader_test_load(t)) return;
    enum { ITERATIONS = 100000, BUFFER = 40000 };
    static u8 buffer[BUFFER];
    // The sources without their // comments (line breaks kept): every mutation lands in code.
    static u8 code[4][32768];
    i32 code_sizes[4];
    for (i32 c = 0; c < 4; c++) {
        i32 n = 0;
        for (i32 k = 0; k < shader_test_source_sizes[c]; k++) {
            if (shader_test_sources[c][k] == '/' && k + 1 < shader_test_source_sizes[c] && shader_test_sources[c][k + 1] == '/')
                while (k < shader_test_source_sizes[c] && shader_test_sources[c][k] != '\n') k++;
            if (k < shader_test_source_sizes[c]) code[c][n++] = shader_test_sources[c][k];
        }
        code_sizes[c] = n;
    }
    u32 rng = 0x5EADu;
    i64 per_category[BMF_SHADER_ERROR_COUNT];
    bmf_memset(per_category, 0, sizeof per_category);
    i64 malformed = 0, bad_position = 0, untyped = 0, spirv_failures = 0, spirv_words = 0;
    i64 slowest = 0;
    char first_problem[600];
    first_problem[0] = 0;
    i64 start = bmf_platform_time_ns();
    for (i32 i = 0; i < ITERATIONS; i++) {
        i32 c = (i32)(decode_test_next(&rng) % 4);
        i64 size = code_sizes[c];
        bmf_memcpy(buffer, code[c], size);
        if (i & 1) {
            size = decode_test_mutate(buffer, size, BUFFER, &rng);
        } else {
            // 1..3 token edits at whitespace boundaries: insert, replace a word, or delete a word.
            i32 edits = 1 + (i32)(decode_test_next(&rng) % 3);
            for (i32 e = 0; e < edits && size > 0; e++) {
                i64 at = (i64)(decode_test_next(&rng) % (u32)size);
                while (at < size && buffer[at] != ' ' && buffer[at] != '\n') at++;
                const char* word = SHADER_FUZZ_WORDS[decode_test_next(&rng) % (u32)(sizeof SHADER_FUZZ_WORDS / sizeof SHADER_FUZZ_WORDS[0])];
                i32 word_length = bmf_cstr_len(word);
                u32 kind = decode_test_next(&rng) % 3;
                i64 remove = 0;
                if (kind != 0) {   // the word after `at`
                    i64 end = at + 1;
                    while (end < size && buffer[end] != ' ' && buffer[end] != '\n') end++;
                    remove = end - (at + 1);
                }
                i64 insert = kind == 2 ? 0 : word_length + 1;
                if (size - remove + insert > BUFFER || at + 1 > size) continue;
                i64 tail = at + 1 + remove;
                bmf_memmove(buffer + at + 1 + insert, buffer + tail, size - tail);
                if (insert) { bmf_memcpy(buffer + at + 1, word, word_length); buffer[at + 1 + word_length] = ' '; }
                size = size - remove + insert;
            }
        }
        const u8* source = decode_test_input(buffer, size);
        bmf_arena* arena = decode_test_arena();
        bmf_shader_diag diag;
        bmf_memset(&diag, 0, sizeof diag);
        i64 compile_start = bmf_platform_time_ns();
        bmf_shader_module* m = bmf_shader_compile("fuzz.bsl", source, (i32)size, arena, &diag);
        i64 compile_ns = bmf_platform_time_ns() - compile_start;
        if (compile_ns > slowest) slowest = compile_ns;
        if (m) {
            i32 length = bmf_shader_dump(m, shader_test_dump, (i32)sizeof shader_test_dump);
            if (length >= (i32)sizeof shader_test_dump || bmf_str_find(bmf_str_make(shader_test_dump, length), bmf_str_from_cstr("integer literal"), 0) >= 0 ||
                bmf_str_find(bmf_str_make(shader_test_dump, length), bmf_str_from_cstr("<error>"), 0) >= 0) {
                untyped++;
                if (!first_problem[0]) bmf_fmt_buf(first_problem, (i32)sizeof first_problem, "iteration %i: a compiled module has an untyped node", i);
            }
            // The text back ends (tasks 3-02, 3-05) take every checked module: text that fits, nothing unmapped.
            for (i32 target = 0; target < 3; target++) {
                length = target == 0 ? bmf_shader_hlsl(m, shader_test_dump, (i32)sizeof shader_test_dump)
                       : target == 1 ? bmf_shader_wgsl(m, shader_test_dump, (i32)sizeof shader_test_dump)
                                     : bmf_shader_msl(m, shader_test_dump, (i32)sizeof shader_test_dump);
                if (length >= (i32)sizeof shader_test_dump || bmf_str_find(bmf_str_make(shader_test_dump, length), bmf_str_from_cstr("<unmapped>"), 0) >= 0) {
                    untyped++;
                    if (!first_problem[0]) bmf_fmt_buf(first_problem, (i32)sizeof first_problem, "iteration %i: the %s back end wrote <unmapped> or overflowed", i, target == 0 ? "HLSL" : target == 1 ? "WGSL" : "MSL");
                }
            }
            // The SPIR-V back end (task 3-04): both stages fit and pass the checker, and the
            // disassembler reads every instruction.
            for (i32 stage = 0; stage < 2; stage++) {
                static u32 fuzz_words[65536];
                i32 count = bmf_shader_spirv(m, stage == 0 ? BMF_SHADER_STAGE_VERTEX : BMF_SHADER_STAGE_FRAGMENT, arena, fuzz_words, 65536);
                char error[512];
                error[0] = 0;
                b32 valid = count <= 65536 && bmf_shader_spirv_check(fuzz_words, count, arena, error, (i32)sizeof error);
                i32 text = valid ? bmf_shader_spirv_dis(fuzz_words, count, shader_test_dump, (i32)sizeof shader_test_dump) : 0;
                if (!valid || text >= (i32)sizeof shader_test_dump || bmf_str_find(bmf_str_make(shader_test_dump, text), bmf_str_from_cstr("OpUnknown"), 0) >= 0) {
                    spirv_failures++;
                    if (!first_problem[0]) bmf_fmt_buf(first_problem, (i32)sizeof first_problem, "iteration %i: the %s SPIR-V module: %s", i, stage == 0 ? "vertex" : "fragment", error[0] ? error : "too large or unreadable");
                }
                spirv_words += count;
            }
            per_category[0]++;
            continue;
        }
        // A documented error: category in range, "fuzz.bsl:L:C: error: ... [name]", L and C inside the source.
        b32 ok = diag.error > BMF_SHADER_OK && diag.error < BMF_SHADER_ERROR_COUNT;
        if (ok) {
            char prefix[64], suffix[64];
            bmf_fmt_buf(prefix, (i32)sizeof prefix, "fuzz.bsl:%i:%i: error: ", diag.line, diag.column);
            bmf_fmt_buf(suffix, (i32)sizeof suffix, " [%s]", BMF_SHADER_ERROR_NAMES[diag.error]);
            bmf_str text = bmf_str_from_cstr(diag.text);
            ok = bmf_str_starts_with(text, bmf_str_from_cstr(prefix)) && bmf_str_ends_with(text, bmf_str_from_cstr(suffix));
            per_category[diag.error]++;
        }
        if (!ok) {
            malformed++;
            if (!first_problem[0]) bmf_fmt_buf(first_problem, (i32)sizeof first_problem, "iteration %i: malformed diagnostic %s", i, diag.text);
            continue;
        }
        i32 lines = 1;
        for (i64 k = 0; k < size; k++) if (source[k] == '\n') lines++;
        if (diag.line < 1 || diag.line > lines || diag.column < 1 || diag.column > (i32)size + 1) {
            bad_position++;
            if (!first_problem[0]) bmf_fmt_buf(first_problem, (i32)sizeof first_problem, "iteration %i: position outside the source: %s", i, diag.text);
        }
    }
    i64 elapsed = bmf_platform_time_ns() - start;
    bmf_check_eq_i64(t, malformed, 0, __FILE__, __LINE__, first_problem[0] ? first_problem : "every error is a documented category in the clang format");
    bmf_check_eq_i64(t, bad_position, 0, __FILE__, __LINE__, first_problem[0] ? first_problem : "every error position is inside the source");
    bmf_check_eq_i64(t, untyped, 0, __FILE__, __LINE__, first_problem[0] ? first_problem : "every compiled module is fully typed");
    bmf_check_eq_i64(t, spirv_failures, 0, __FILE__, __LINE__, first_problem[0] ? first_problem : "every compiled module's SPIR-V passes the checker");
    bmf_check(t, slowest < 200000000ll, __FILE__, __LINE__, "the slowest compile takes under 200 ms");
    char note[700];
    i32 n = bmf_fmt_buf(note, (i32)sizeof note, "%i mutated sources in %li ms (slowest %li us): %li compiled (%li SPIR-V words checked)", (i32)ITERATIONS, elapsed / 1000000,
                        slowest / 1000, per_category[0], spirv_words);
    for (i32 e = 1; e < BMF_SHADER_ERROR_COUNT && n < (i32)sizeof note; e++)
        if (per_category[e]) n += bmf_fmt_buf(note + n, (i32)sizeof note - n, ", %s %li", BMF_SHADER_ERROR_NAMES[e], per_category[e]);
    bmf_test_note(t, note);
}
