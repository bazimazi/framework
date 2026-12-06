// shader_main.c: shader.exe, the bmf shader compiler's command line (task 3-01). build.c builds
// it (out/tools/win64-debug/shader.exe, -O2 with the debug asserts and UBSan traps, like
// bake.exe) from a generated root that defines BMF_BUILD_TOOL and includes src/bmf.c and this file.
// The test runner includes this file too (BMF_BUILD_TESTS: no entry point) and calls
// bmf_shader_cli directly.
//
//   shader.exe --check FILE...        parse and check every file
//   shader.exe --ast FILE OUT         write the checked AST of FILE to OUT
//   shader.exe --emit DIR FILE...     write DIR/hlsl/<name>.hlsl, DIR/wgsl/<name>.wgsl (task 3-02),
//                                     DIR/spirv/<name>.vert.spv and .frag.spv (task 3-04) and
//                                     DIR/msl/<name>.metal (task 3-05) for every FILE <name>.bsl
//                                     (what `build shaders` runs)
//   shader.exe --dis FILE             disassemble FILE: a .spv module, or both stages of a .bsl
//                                     file; the checker's verdict is in the JSON line (task 3-04)
//
// Output: the first error of a file as one clang-format line (shader.h), then one JSON line:
//   {"shader":"ok","files":N,"ms":T}
//   {"shader":"fail","error":"<category>","file":PATH,"line":L,"column":C,"ms":T}
//   {"shader":"fail","error":"usage"|"io","detail":TEXT,"ms":T}
// Exit code 0 ok, 1 an error in a source, 2 bad arguments or an unreadable file. --check stops at
// the first file with an error. --ast writes OUT only after the whole compile succeeded, and
// deletes an existing OUT on any error, so no partial or stale output is left. --emit does the same
// per file (an error deletes that file's outputs and stops); file names must be
// [a-z][a-z0-9_]*.bsl (they become shader ids), else error "name" (exit 2). Every SPIR-V module
// goes through the structural checker before it is written: a module it refuses is a back-end
// bug, error "spirv_invalid" (exit 1, the checker's message in "detail", no output left).
// --dis prints the disassembly, then {"shader":"ok"|"fail","modules":N,"words":W,"check":TEXT,"ms":T}
// (exit 0 when every module passes the checker, 1 when one does not, 2 unreadable).

#include "shader.h"
#include "shader_lex.c"
#include "shader_parse.c"
#include "shader_check.c"
#include "shader_hlsl.c"
#include "shader_wgsl.c"
#include "shader_msl.c"
#include "shader_spirv.c"
#include "shader_spirv_check.c"
#include "shader_spirv_dis.c"

static void shader_cli_line(bmf_shader_write_fn write, void* user, const char* text) {
    write(text, bmf_cstr_len(text), user);
    write("\n", 1, user);
}

static i32 shader_cli_fail(bmf_shader_write_fn write, void* user, const char* error, const char* detail, i64 start) {
    char line[1024];
    bmf_json_writer w;
    bmf_json_init(&w, line, (i32)sizeof line);
    bmf_json_object_begin(&w);
    bmf_json_key(&w, "shader"); bmf_json_string(&w, "fail");
    bmf_json_key(&w, "error"); bmf_json_string(&w, error);
    bmf_json_key(&w, "detail"); bmf_json_string(&w, detail);
    bmf_json_key(&w, "ms"); bmf_json_i64(&w, (bmf_platform_time_ns() - start) / 1000000);
    bmf_json_object_end(&w);
    shader_cli_line(write, user, line);
    return 2;
}

// Reads and compiles one file onto the arena. Returns 0 (module in *out), 1 (a source error,
// printed with its JSON line) or 2 (unreadable, printed).
static i32 shader_cli_compile(const char* path, bmf_arena* arena, bmf_shader_write_fn write, void* user, i64 start, bmf_shader_module** out) {
    bmf_str source;
    bmf_err err = bmf_platform_file_read(path, arena, &source);
    if (err != BMF_OK) {
        char detail[600];
        bmf_fmt_buf(detail, (i32)sizeof detail, "cannot read %s", path);
        return shader_cli_fail(write, user, err == BMF_ERR_NOT_FOUND ? "not_found" : "io", detail, start);
    }
    bmf_shader_diag* diag = (bmf_shader_diag*)bmf_arena_push_zero(arena, (i64)sizeof(bmf_shader_diag), 8);
    *out = bmf_shader_compile(path, source.ptr, source.len, arena, diag);
    if (*out) return 0;
    shader_cli_line(write, user, diag->text);
    char line[1024];
    bmf_json_writer w;
    bmf_json_init(&w, line, (i32)sizeof line);
    bmf_json_object_begin(&w);
    bmf_json_key(&w, "shader"); bmf_json_string(&w, "fail");
    bmf_json_key(&w, "error"); bmf_json_string(&w, BMF_SHADER_ERROR_NAMES[diag->error]);
    bmf_json_key(&w, "file"); bmf_json_string(&w, path);
    bmf_json_key(&w, "line"); bmf_json_i64(&w, diag->line);
    bmf_json_key(&w, "column"); bmf_json_i64(&w, diag->column);
    bmf_json_key(&w, "ms"); bmf_json_i64(&w, (bmf_platform_time_ns() - start) / 1000000);
    bmf_json_object_end(&w);
    shader_cli_line(write, user, line);
    return 1;
}

i32 bmf_shader_cli(i32 argc, const char* const* argv, bmf_arena* arena, bmf_shader_write_fn write, void* user) {
    i64 start = bmf_platform_time_ns();
    static const char usage[] = "shader.exe --check FILE... | shader.exe --ast FILE OUT | shader.exe --emit DIR FILE... | shader.exe --dis FILE.spv|FILE.bsl";
    if (argc >= 3 && bmf_cstr_eq(argv[1], "--check")) {
        for (i32 i = 2; i < argc; i++) {
            i64 mark = bmf_arena_mark(arena);
            bmf_shader_module* module = 0;
            i32 code = shader_cli_compile(argv[i], arena, write, user, start, &module);
            bmf_arena_pop_to(arena, mark);
            if (code != 0) return code;
        }
        char line[128];
        bmf_fmt_buf(line, (i32)sizeof line, "{\"shader\":\"ok\",\"files\":%i,\"ms\":%li}", argc - 2, (bmf_platform_time_ns() - start) / 1000000);
        shader_cli_line(write, user, line);
        return 0;
    }
    if (argc == 4 && bmf_cstr_eq(argv[1], "--ast")) {
        const char* out_path = argv[3];
        i64 mark = bmf_arena_mark(arena);
        bmf_shader_module* module = 0;
        i32 code = shader_cli_compile(argv[2], arena, write, user, start, &module);
        if (code == 0) {
            i32 length = bmf_shader_dump(module, 0, 0);
            char* text = (char*)bmf_arena_push(arena, (i64)length + 1);
            bmf_shader_dump(module, text, length + 1);
            if (bmf_platform_file_write_atomic(out_path, text, length) != BMF_OK) {
                char detail[600];
                bmf_fmt_buf(detail, (i32)sizeof detail, "cannot write %s", out_path);
                code = shader_cli_fail(write, user, "io", detail, start);
            }
        }
        bmf_arena_pop_to(arena, mark);
        if (code != 0) {
            bmf_platform_file_delete(out_path);   // no stale output (a missing file is fine)
            return code;
        }
        char line[128];
        bmf_fmt_buf(line, (i32)sizeof line, "{\"shader\":\"ok\",\"files\":1,\"ms\":%li}", (bmf_platform_time_ns() - start) / 1000000);
        shader_cli_line(write, user, line);
        return 0;
    }
    if (argc >= 4 && bmf_cstr_eq(argv[1], "--emit")) {
        const char* out_dir = argv[2];
        char hlsl_dir[600], wgsl_dir[600], spirv_dir[600], msl_dir[600];
        bmf_fmt_buf(hlsl_dir, (i32)sizeof hlsl_dir, "%s/hlsl", out_dir);
        bmf_fmt_buf(msl_dir, (i32)sizeof msl_dir, "%s/msl", out_dir);
        bmf_fmt_buf(wgsl_dir, (i32)sizeof wgsl_dir, "%s/wgsl", out_dir);
        bmf_fmt_buf(spirv_dir, (i32)sizeof spirv_dir, "%s/spirv", out_dir);
        bmf_platform_dir_create(out_dir);
        bmf_platform_dir_create(hlsl_dir);
        bmf_platform_dir_create(wgsl_dir);
        bmf_platform_dir_create(spirv_dir);
        bmf_platform_dir_create(msl_dir);
        for (i32 i = 3; i < argc; i++) {
            // <name>.bsl, name [a-z][a-z0-9_]*: the shader id (BMF_SHADER_<NAME>).
            const char* path = argv[i];
            const char* name = path;
            for (const char* p = path; *p; p++) if (*p == '/' || *p == '\\') name = p + 1;
            i32 length = bmf_cstr_len(name) - 4;
            b32 valid = length > 0 && length <= 64 && bmf_str_ends_with(bmf_str_from_cstr(name), bmf_str_from_cstr(".bsl")) && name[0] >= 'a' && name[0] <= 'z';
            for (i32 k = 0; valid && k < length; k++) valid = (name[k] >= 'a' && name[k] <= 'z') || (name[k] >= '0' && name[k] <= '9') || name[k] == '_';
            if (!valid) {
                char detail[700];
                bmf_fmt_buf(detail, (i32)sizeof detail, "%s: shader file names are [a-z][a-z0-9_]*.bsl (the name becomes the shader id)", path);
                return shader_cli_fail(write, user, "name", detail, start);
            }
            char hlsl_path[700], wgsl_path[700], msl_path[700], spirv_paths[2][700];
            bmf_fmt_buf(hlsl_path, (i32)sizeof hlsl_path, "%s/%S.hlsl", hlsl_dir, bmf_str_make(name, length));
            bmf_fmt_buf(wgsl_path, (i32)sizeof wgsl_path, "%s/%S.wgsl", wgsl_dir, bmf_str_make(name, length));
            bmf_fmt_buf(msl_path, (i32)sizeof msl_path, "%s/%S.metal", msl_dir, bmf_str_make(name, length));
            bmf_fmt_buf(spirv_paths[0], (i32)sizeof spirv_paths[0], "%s/%S.vert.spv", spirv_dir, bmf_str_make(name, length));
            bmf_fmt_buf(spirv_paths[1], (i32)sizeof spirv_paths[1], "%s/%S.frag.spv", spirv_dir, bmf_str_make(name, length));
            i64 mark = bmf_arena_mark(arena);
            bmf_shader_module* module = 0;
            i32 code = shader_cli_compile(path, arena, write, user, start, &module);
            for (i32 stage = 0; stage < 2 && code == 0; stage++) {   // SPIR-V: checked, then written
                i32 stage_id = stage == 0 ? BMF_SHADER_STAGE_VERTEX : BMF_SHADER_STAGE_FRAGMENT;
                i32 count = bmf_shader_spirv(module, stage_id, arena, 0, 0);
                u32* words = (u32*)bmf_arena_push_aligned(arena, (i64)count * 4, 16);
                bmf_shader_spirv(module, stage_id, arena, words, count);
                char error[512];
                if (!bmf_shader_spirv_check(words, count, arena, error, (i32)sizeof error)) {
                    char line[1400];
                    bmf_json_writer w;
                    bmf_json_init(&w, line, (i32)sizeof line);
                    bmf_json_object_begin(&w);
                    bmf_json_key(&w, "shader"); bmf_json_string(&w, "fail");
                    bmf_json_key(&w, "error"); bmf_json_string(&w, "spirv_invalid");
                    bmf_json_key(&w, "file"); bmf_json_string(&w, path);
                    bmf_json_key(&w, "stage"); bmf_json_string(&w, stage == 0 ? "vertex" : "fragment");
                    bmf_json_key(&w, "detail"); bmf_json_string(&w, error);
                    bmf_json_key(&w, "ms"); bmf_json_i64(&w, (bmf_platform_time_ns() - start) / 1000000);
                    bmf_json_object_end(&w);
                    shader_cli_line(write, user, line);
                    code = 1;
                } else if (bmf_platform_file_write_atomic(spirv_paths[stage], words, (i64)count * 4) != BMF_OK) {
                    char detail[800];
                    bmf_fmt_buf(detail, (i32)sizeof detail, "cannot write %s", spirv_paths[stage]);
                    code = shader_cli_fail(write, user, "io", detail, start);
                }
            }
            for (i32 target = 0; target < 3 && code == 0; target++) {   // HLSL, WGSL, MSL
                i32 text_length = target == 0 ? bmf_shader_hlsl(module, 0, 0) : target == 1 ? bmf_shader_wgsl(module, 0, 0) : bmf_shader_msl(module, 0, 0);
                char* text = (char*)bmf_arena_push(arena, (i64)text_length + 1);
                if (target == 0) bmf_shader_hlsl(module, text, text_length + 1);
                else if (target == 1) bmf_shader_wgsl(module, text, text_length + 1);
                else bmf_shader_msl(module, text, text_length + 1);
                const char* out_path = target == 0 ? hlsl_path : target == 1 ? wgsl_path : msl_path;
                if (bmf_platform_file_write_atomic(out_path, text, text_length) != BMF_OK) {
                    char detail[800];
                    bmf_fmt_buf(detail, (i32)sizeof detail, "cannot write %s", out_path);
                    code = shader_cli_fail(write, user, "io", detail, start);
                }
            }
            bmf_arena_pop_to(arena, mark);
            if (code != 0) {
                bmf_platform_file_delete(hlsl_path);   // no stale output (a missing file is fine)
                bmf_platform_file_delete(wgsl_path);
                bmf_platform_file_delete(msl_path);
                bmf_platform_file_delete(spirv_paths[0]);
                bmf_platform_file_delete(spirv_paths[1]);
                return code;
            }
        }
        char line[128];
        bmf_fmt_buf(line, (i32)sizeof line, "{\"shader\":\"ok\",\"files\":%i,\"ms\":%li}", argc - 3, (bmf_platform_time_ns() - start) / 1000000);
        shader_cli_line(write, user, line);
        return 0;
    }
    if (argc == 3 && bmf_cstr_eq(argv[1], "--dis")) {
        const char* path = argv[2];
        b32 spv = bmf_str_ends_with(bmf_str_from_cstr(path), bmf_str_from_cstr(".spv"));
        if (!spv && !bmf_str_ends_with(bmf_str_from_cstr(path), bmf_str_from_cstr(".bsl")))
            return shader_cli_fail(write, user, "usage", "--dis takes a .spv module or a .bsl source", start);
        // The modules to print: the file itself, or both stages of a source.
        const u32* modules[2] = { 0, 0 };
        i32 counts[2] = { 0, 0 };
        i32 module_count = 0;
        i64 mark = bmf_arena_mark(arena);
        if (spv) {
            bmf_str file;
            bmf_err err = bmf_platform_file_read(path, arena, &file);
            if (err != BMF_OK) {
                char detail[600];
                bmf_fmt_buf(detail, (i32)sizeof detail, "cannot read %s", path);
                bmf_arena_pop_to(arena, mark);
                return shader_cli_fail(write, user, err == BMF_ERR_NOT_FOUND ? "not_found" : "io", detail, start);
            }
            u32* words = (u32*)bmf_arena_push_aligned(arena, (i64)file.len + 4, 16);
            bmf_memcpy(words, file.ptr, file.len);
            modules[0] = words;
            counts[0] = file.len / 4;
            module_count = 1;
        } else {
            bmf_shader_module* module = 0;
            i32 code = shader_cli_compile(path, arena, write, user, start, &module);
            if (code != 0) {
                bmf_arena_pop_to(arena, mark);
                return code;
            }
            for (i32 stage = 0; stage < 2; stage++) {
                i32 stage_id = stage == 0 ? BMF_SHADER_STAGE_VERTEX : BMF_SHADER_STAGE_FRAGMENT;
                counts[stage] = bmf_shader_spirv(module, stage_id, arena, 0, 0);
                u32* words = (u32*)bmf_arena_push_aligned(arena, (i64)counts[stage] * 4, 16);
                bmf_shader_spirv(module, stage_id, arena, words, counts[stage]);
                modules[stage] = words;
            }
            module_count = 2;
        }
        char verdict[512];
        bmf_fmt_buf(verdict, (i32)sizeof verdict, "ok");
        i32 total_words = 0;
        for (i32 i = 0; i < module_count; i++) {
            if (module_count == 2) {
                const char* stage_line = i == 0 ? "; stage: vertex\n" : "; stage: fragment\n";
                write(stage_line, bmf_cstr_len(stage_line), user);
            }
            i32 length = bmf_shader_spirv_dis(modules[i], counts[i], 0, 0);
            char* text = (char*)bmf_arena_push(arena, (i64)length + 1);
            bmf_shader_spirv_dis(modules[i], counts[i], text, length + 1);
            write(text, length, user);
            total_words += counts[i];
            char error[512];
            if (bmf_cstr_eq(verdict, "ok") && !bmf_shader_spirv_check(modules[i], counts[i], arena, error, (i32)sizeof error))
                bmf_fmt_buf(verdict, (i32)sizeof verdict, "%s%s", module_count == 2 ? (i == 0 ? "vertex: " : "fragment: ") : "", error);
        }
        bmf_arena_pop_to(arena, mark);
        b32 ok = bmf_cstr_eq(verdict, "ok");
        char line[1400];
        bmf_json_writer w;
        bmf_json_init(&w, line, (i32)sizeof line);
        bmf_json_object_begin(&w);
        bmf_json_key(&w, "shader"); bmf_json_string(&w, ok ? "ok" : "fail");
        bmf_json_key(&w, "modules"); bmf_json_i64(&w, module_count);
        bmf_json_key(&w, "words"); bmf_json_i64(&w, total_words);
        bmf_json_key(&w, "check"); bmf_json_string(&w, verdict);
        bmf_json_key(&w, "ms"); bmf_json_i64(&w, (bmf_platform_time_ns() - start) / 1000000);
        bmf_json_object_end(&w);
        shader_cli_line(write, user, line);
        return ok ? 0 : 1;
    }
    return shader_cli_fail(write, user, "usage", usage, start);
}

#ifndef BMF_BUILD_TESTS
static void shader_stdout(const char* text, i32 length, void* user) {
    (void)user;
    bmf_platform_write(BMF_STREAM_STDOUT, text, length);
}

void bmf_win32_entry(void);
void bmf_win32_entry(void) {
    bmf_platform_init();
    bmf_platform_args args = bmf_platform_get_args();
    static bmf_arena arena;
    i64 reserve = 1ll << 30;
    u8* base = (u8*)bmf_platform_reserve(reserve + BMF_PAGE_GRANULE);
    if (!base) bmf_panic("shader: cannot reserve the arena");
    bmf_arena_init(&arena, "shader", base, reserve);
    i32 code = bmf_shader_cli(args.count, (const char* const*)args.values, &arena, shader_stdout, 0);
    bmf_platform_exit(code);
}
#endif
