// bake_main.c: bake.exe, the baker's command line (task 1B-31). build.c builds it
// (out/tools/win64-debug/bake.exe, from a generated root that defines BMF_BUILD_TOOL and includes
// src/bmf.c and this file) and runs it for `build bake <game_dir>` and before `build win64` of a
// game with an assets/ folder.
//
//   bake.exe <game_dir> <out_dir> [--force] [--page-size N]
//
// Prints one JSON line and exits 0 on success, 1 on a bake error, 2 on bad arguments:
//   {"bake":"ok"|"up_to_date","textures":N,"sounds":N,"music":N,"fonts":N,"glyphs":N,"pages":N,
//    "pak_bytes":N,"input_hash":"...","content_hash":"...","msdf_ms":T,"adpcm_ms":T,"ms":T}   (glyphs, msdf_ms and adpcm_ms: 0 when up to date)
//   {"bake":"fail","error":"invalid"|"unsupported"|"not_found"|"io"|"range","detail":TEXT,"ms":T}

#include "bake.c"
#include "png.c"
#include "wav.c"
#include "ttf.c"
#include "msdf.c"
#include "adpcm.c"
#include "../../src/base/base_inflate.c"

void bmf_win32_entry(void);
void bmf_win32_entry(void) {
    bmf_platform_init();
    i64 start = bmf_platform_time_ns();
    bmf_platform_args args = bmf_platform_get_args();
    bmf_bake_options options;
    bmf_memset(&options, 0, sizeof options);
    i32 positional = 0;
    b32 bad = 0;
    for (i32 i = 1; i < args.count; i++) {
        if (bmf_cstr_eq(args.values[i], "--force")) { options.force = 1; continue; }
        if (bmf_cstr_eq(args.values[i], "--page-size") && i + 1 < args.count) {
            i32 size = 0;
            if (bmf_parse_i32(bmf_str_from_cstr(args.values[++i]), &size) != BMF_OK || size < 64 || size > 16384) bad = 1;
            options.page_size = size;
            continue;
        }
        if (positional == 0) options.game_dir = args.values[i];
        else if (positional == 1) options.out_dir = args.values[i];
        else bad = 1;
        positional++;
    }
    if (bad || positional != 2) {
        static const char usage[] = "{\"bake\":\"fail\",\"error\":\"usage\",\"detail\":\"bake.exe <game_dir> <out_dir> [--force] [--page-size 64..16384]\"}\n";
        bmf_platform_write(BMF_STREAM_STDOUT, usage, (i32)sizeof usage - 1);
        bmf_platform_exit(2);
    }
    // Address space only; pages are committed as the bake uses them.
    static bmf_arena arena;
    i64 reserve = 8ll << 30;
    u8* base = (u8*)bmf_platform_reserve(reserve + BMF_PAGE_GRANULE);
    if (!base) bmf_panic("bake: cannot reserve the arena");
    bmf_arena_init(&arena, "bake", base, reserve);

    // The baker's own bytes join the input hash: a rebuilt baker (a changed encoder or format)
    // makes every pak out of date, so no stale pak survives a baker change (2-06, 2026-12-02).
    char exe_path[BMF_PLATFORM_PATH_MAX];
    i32 exe_dir_len = bmf_platform_exe_dir(exe_path, (i32)sizeof exe_path);
    if (exe_dir_len > 0 && exe_dir_len + 9 < (i32)sizeof exe_path) {
        bmf_fmt_buf(exe_path + exe_dir_len, (i32)sizeof exe_path - exe_dir_len, "bake.exe");
        i64 mark = bmf_arena_mark(&arena);
        bmf_str exe_bytes;
        if (bmf_platform_file_read(exe_path, &arena, &exe_bytes) == BMF_OK) options.tool_hash = bmf_hash(exe_bytes.ptr, exe_bytes.len, 0) | 1u;
        bmf_arena_pop_to(&arena, mark);
    }
    if (options.tool_hash == 0) bmf_panic("bake: cannot read its own executable for the input hash");

    bmf_bake_result result;
    char error[1024];
    bmf_err err = bmf_bake(&options, &arena, &result, error, (i32)sizeof error);
    char line[2048];
    bmf_json_writer w;
    bmf_json_init(&w, line, (i32)sizeof line - 1);
    bmf_json_object_begin(&w);
    if (err == BMF_OK) {
        char hash[20];
        bmf_json_key(&w, "bake"); bmf_json_string(&w, result.skipped ? "up_to_date" : "ok");
        bmf_json_key(&w, "textures"); bmf_json_i64(&w, result.texture_count);
        bmf_json_key(&w, "sounds"); bmf_json_i64(&w, result.sound_count);
        bmf_json_key(&w, "music"); bmf_json_i64(&w, result.music_count);
        bmf_json_key(&w, "fonts"); bmf_json_i64(&w, result.font_count);
        bmf_json_key(&w, "glyphs"); bmf_json_i64(&w, result.glyph_count);
        bmf_json_key(&w, "pages"); bmf_json_i64(&w, result.page_count);
        bmf_json_key(&w, "pak_bytes"); bmf_json_i64(&w, result.pak_size);
        bmf_fmt_buf(hash, (i32)sizeof hash, "%016lx", result.input_hash);
        bmf_json_key(&w, "input_hash"); bmf_json_string(&w, hash);
        bmf_fmt_buf(hash, (i32)sizeof hash, "%016lx", result.content_hash);
        bmf_json_key(&w, "content_hash"); bmf_json_string(&w, hash);
        bmf_json_key(&w, "msdf_ms"); bmf_json_i64(&w, result.msdf_ms);
        bmf_json_key(&w, "adpcm_ms"); bmf_json_i64(&w, result.adpcm_ms);
    } else {
        bmf_json_key(&w, "bake"); bmf_json_string(&w, "fail");
        bmf_json_key(&w, "error");
        bmf_json_string(&w, err == BMF_ERR_INVALID ? "invalid" : err == BMF_ERR_UNSUPPORTED ? "unsupported" : err == BMF_ERR_NOT_FOUND ? "not_found"
                          : err == BMF_ERR_RANGE ? "range" : "io");
        bmf_json_key(&w, "detail"); bmf_json_string(&w, error);
    }
    bmf_json_key(&w, "ms"); bmf_json_i64(&w, (bmf_platform_time_ns() - start) / 1000000);
    bmf_json_object_end(&w);
    line[w.len] = '\n';
    bmf_platform_write(BMF_STREAM_STDOUT, line, w.len + 1);
    bmf_platform_exit(err == BMF_OK ? 0 : 1);
}
