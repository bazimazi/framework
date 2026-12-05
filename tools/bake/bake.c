// bake.c: the asset baker (task 1B-31). Contract in bake.h; pak format in src/asset/pak.h.
//
// Steps: scan assets/ (paths only) -> sort by (type, name) and reject collisions -> read every
// file and hash the inputs -> stop if the existing pak has that input hash -> decode (fonts: read
// the TTF, make each glyph's MSDF cell) -> pack the atlas pages (textures, then glyph cells) ->
// lay out and fill the pak in one zeroed arena buffer (music: ADPCM-encoded straight into it,
// task 2-30) -> write game.pak (atomic) -> write assets.h when its text changed.

#include "bake.h"
#include "png.h"
#include "wav.h"
#include "ttf.h"
#include "msdf.h"
#include "adpcm.h"
#include "../../src/asset/pak.h"
#include "../../src/asset/skyline.h"

static const char BAKE_VERSION[] = "bmf bake v3";   // part of the input hash: change it when the output format or rules change
enum { BAKE_SFX = 0, BAKE_MUSIC = 1, BAKE_TEX = 2, BAKE_FONT = 3, BAKE_TYPE_COUNT = 4 };
static const char* const BAKE_FOLDER[BAKE_TYPE_COUNT] = { "sfx", "music", "img", "font" };
static const char* const BAKE_PREFIX[BAKE_TYPE_COUNT] = { "SFX", "MUSIC", "TEX", "FONT" };
static const char* const BAKE_EXTENSION[BAKE_TYPE_COUNT] = { ".wav", ".wav", ".png", ".ttf" };

// A baked glyph (fonts, task 2-20): metrics in em and its MSDF cell (RGBA8 rows top to bottom).
typedef struct bake_glyph {
    u32 codepoint;                        // BMF_PAK_GLYPH_REPLACEMENT for the .notdef
    i32 ttf_glyph;                        // glyph index in the font
    f32 advance, left, bottom, right, top;
    i32 width, height;                    // cell pixels; 0 x 0 without ink
    u8* pixels;
    i32 page, x, y;                       // after packing
} bake_glyph;

typedef struct bake_asset {
    i32 type;
    char path[512];                       // relative to assets/, '/' separators ("img/ui/button.png")
    char name[BMF_BAKE_NAME_MAX + 1];     // sanitized <NAME>
    bmf_str file;
    bmf_png_image image;
    bmf_wav_sound sound;
    i32 page, x, y;                       // textures: the image's top-left in its page (border excluded)
    bake_glyph* glyphs;                   // fonts: sorted by code point, the replacement last
    i32 glyph_count, kerning_count;
    bmf_pak_kerning* kerning;
    f32 ascent, descent, line_gap, cap_height;
} bake_asset;

typedef struct bake_scan {
    bmf_arena* arena;
    const char* assets_dir;
    bake_asset* assets;
    i32 count;
    char* error;
    i32 error_capacity;
} bake_scan;

i32 bmf_bake_sanitize_name(const char* path, i32 length, char* out, i32 capacity) {
    BMF_ASSERT(path && out && capacity >= 1);
    i32 n = 0;
    b32 pending_underscore = 0;
    for (i32 i = 0; i < length; i++) {
        u8 c = (u8)path[i];
        char mapped = c >= 'a' && c <= 'z' ? (char)(c - 32) : (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ? (char)c : '_';
        if (mapped == '_') {   // leading ones are dropped, runs collapse, trailing ones are never written
            if (n > 0) pending_underscore = 1;
            continue;
        }
        if (n + 1 + pending_underscore >= capacity) { out[0] = 0; return 0; }
        if (pending_underscore) { out[n++] = '_'; pending_underscore = 0; }
        out[n++] = mapped;
    }
    out[n] = 0;
    return n;
}

static b32 bake_ends_with_nocase(const char* s, const char* suffix) {
    i32 n = bmf_cstr_len(s), m = bmf_cstr_len(suffix);
    if (n < m) return 0;
    for (i32 i = 0; i < m; i++) {
        u8 a = (u8)s[n - m + i], b = (u8)suffix[i];
        if (a >= 'A' && a <= 'Z') a = (u8)(a + 32);
        if (a != b) return 0;
    }
    return 1;
}

static i32 bake_strcmp(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return (i32)(u8)*a - (i32)(u8)*b;
}

static const char* bake_error_name(bmf_err err) {
    return err == BMF_ERR_INVALID ? "invalid" : err == BMF_ERR_UNSUPPORTED ? "unsupported" : err == BMF_ERR_RANGE ? "too large for the arena"
         : err == BMF_ERR_NOT_FOUND ? "not found" : "I/O error";
}

// Collects the files below assets/<relative> (a type folder or one of its subfolders).
static bmf_err bake_scan_folder(bake_scan* scan, i32 type, const char* relative) {
    char full[BMF_PLATFORM_PATH_MAX];
    if (bmf_fmt_buf(full, (i32)sizeof full, "%s/%s", scan->assets_dir, relative) >= (i32)sizeof full - 1) {
        bmf_fmt_buf(scan->error, scan->error_capacity, "assets/%s: path too long", relative);
        return BMF_ERR_INVALID;
    }
    i64 mark = bmf_arena_mark(scan->arena);
    bmf_dir_entry* entries = 0;
    i32 entry_count = 0;
    bmf_err err = bmf_platform_dir_list(full, scan->arena, &entries, &entry_count);
    if (err != BMF_OK) {
        bmf_fmt_buf(scan->error, scan->error_capacity, "assets/%s: cannot list the folder (%s)", relative, bake_error_name(err));
        return BMF_ERR_IO;
    }
    for (i32 e = 0; e < entry_count && err == BMF_OK; e++) {
        if (entries[e].name[0] == '.') continue;
        char child[512];
        if (bmf_fmt_buf(child, (i32)sizeof child, "%s/%s", relative, entries[e].name) >= (i32)sizeof child - 1) {
            bmf_fmt_buf(scan->error, scan->error_capacity, "assets/%s/%s: path too long", relative, entries[e].name);
            err = BMF_ERR_INVALID;
            break;
        }
        if (entries[e].is_dir) {
            err = bake_scan_folder(scan, type, child);
            continue;
        }
        if (!bake_ends_with_nocase(child, BAKE_EXTENSION[type])) {
            bmf_fmt_buf(scan->error, scan->error_capacity, "assets/%s: unsupported file (assets/%s/ takes %s files)", child, BAKE_FOLDER[type], BAKE_EXTENSION[type]);
            err = BMF_ERR_INVALID;
            break;
        }
        if (scan->count >= BMF_BAKE_MAX_ASSETS) {
            bmf_fmt_buf(scan->error, scan->error_capacity, "assets/%s: more than %i assets", child, (i32)BMF_BAKE_MAX_ASSETS);
            err = BMF_ERR_INVALID;
            break;
        }
        bake_asset* a = &scan->assets[scan->count];
        bmf_memset(a, 0, sizeof *a);
        a->type = type;
        bmf_memcpy(a->path, child, bmf_cstr_len(child) + 1);
        i32 folder_length = bmf_cstr_len(BAKE_FOLDER[type]) + 1;   // "img/"
        i32 stem_length = bmf_cstr_len(child) - folder_length - bmf_cstr_len(BAKE_EXTENSION[type]);
        if (bmf_bake_sanitize_name(child + folder_length, stem_length, a->name, (i32)sizeof a->name) == 0) {
            bmf_fmt_buf(scan->error, scan->error_capacity, "assets/%s: the name has no letters or digits, or is longer than %i characters", child, (i32)BMF_BAKE_NAME_MAX);
            err = BMF_ERR_INVALID;
            break;
        }
        scan->count++;
    }
    bmf_arena_pop_to(scan->arena, mark);
    return err;
}

static i32 bake_compare(const bake_asset* a, const bake_asset* b) {
    if (a->type != b->type) return a->type - b->type;
    return bake_strcmp(a->name, b->name);
}

// Appends formatted text to a growing buffer (the caller sized it).
typedef struct bake_text { char* buffer; i32 length, capacity; } bake_text;

static i64 bake_align(i64 offset) { return (offset + BMF_PAK_ALIGN - 1) & ~(i64)(BMF_PAK_ALIGN - 1); }

// floor and ceil of |x| < 2^31 (checked by the caller).
static i32 bake_floor(f64 x) { i32 i = (i32)x; return (f64)i > x ? i - 1 : i; }
static i32 bake_ceil(f64 x) { i32 i = (i32)x; return (f64)i < x ? i + 1 : i; }

static bmf_err bake_font_error(bmf_err err) {
    return err == BMF_ERR_RANGE ? BMF_ERR_RANGE : err == BMF_ERR_UNSUPPORTED ? BMF_ERR_UNSUPPORTED : BMF_ERR_INVALID;
}

// Fonts (task 2-20): reads the TTF, makes every glyph's MSDF cell and the kerning pairs among the
// baked glyphs (bake.h). Everything stays on the arena (popped with the whole bake); each glyph's
// outline is read twice (once for its box, once after its cell is pushed) so the outline and the
// generator's temporaries can be popped right away.
static bmf_err bake_font(bake_asset* a, i32 page_size, bmf_arena* arena, char* error, i32 error_capacity, i64* msdf_ns) {
    bmf_ttf_font font;
    const char* detail = "";
    bmf_err err = bmf_ttf_open(a->file.ptr, a->file.len, &font, &detail);
    if (err != BMF_OK) {
        bmf_fmt_buf(error, error_capacity, "assets/%s: not a usable TrueType font (%s: %s)", a->path, bake_error_name(err), detail);
        return bake_font_error(err);
    }
    if (arena->reserved - arena->used < (i64)BMF_BAKE_FONT_MAX_GLYPHS * (i64)(sizeof(bake_glyph) + 65536) + (8ll << 20)) {
        bmf_fmt_buf(error, error_capacity, "assets/%s: the arena is too small for the font", a->path);
        return BMF_ERR_RANGE;
    }
    // The glyph set: code points 32..126 and 160..255 that the font maps, then the replacement.
    a->glyphs = (bake_glyph*)bmf_arena_push_zero(arena, (i64)BMF_BAKE_FONT_MAX_GLYPHS * (i64)sizeof(bake_glyph), 16);
    i32 n = 0;
    for (u32 codepoint = 32; codepoint <= 255; codepoint++) {
        if (codepoint > 126 && codepoint < 160) continue;
        i32 glyph = bmf_ttf_glyph_index(&font, codepoint);
        if (glyph == 0) continue;
        a->glyphs[n].codepoint = codepoint;
        a->glyphs[n].ttf_glyph = glyph;
        n++;
    }
    a->glyphs[n].codepoint = BMF_PAK_GLYPH_REPLACEMENT;
    a->glyphs[n].ttf_glyph = 0;
    a->glyph_count = ++n;

    f64 em = (f64)font.units_per_em;
    f64 ppem = (f64)BMF_BAKE_FONT_PIXELS_PER_EM;
    f64 scale = ppem / em;
    f64 margin = (f64)BMF_BAKE_FONT_RANGE * 0.5 + 1.0;
    a->ascent = (f32)((f64)font.ascender / em);
    a->descent = (f32)((f64)font.descender / em);
    a->line_gap = (f32)((f64)font.line_gap / em);
    a->cap_height = a->ascent;   // unless the font has an 'H'
    for (i32 k = 0; k < n; k++) {
        bake_glyph* g = &a->glyphs[k];
        g->advance = (f32)((f64)bmf_ttf_advance(&font, g->ttf_glyph) / em);
        i64 outline_mark = bmf_arena_mark(arena);
        bmf_ttf_outline outline;
        err = bmf_ttf_glyph_outline(&font, g->ttf_glyph, arena, &outline, &detail);
        if (err != BMF_OK) {
            bmf_fmt_buf(error, error_capacity, "assets/%s: glyph %i (U+%04x) is not usable (%s: %s)", a->path, g->ttf_glyph, g->codepoint, bake_error_name(err), detail);
            return bake_font_error(err);
        }
        f64 x0 = outline.x_min * scale - margin, x1 = outline.x_max * scale + margin;
        f64 y0 = outline.y_min * scale - margin, y1 = outline.y_max * scale + margin;
        i32 edge_count = outline.edge_count;
        if (g->codepoint == 'H' && edge_count > 0) a->cap_height = (f32)(outline.y_max / em);
        bmf_arena_pop_to(arena, outline_mark);
        if (edge_count == 0) continue;   // no ink: an advance only
        if (!(x0 > -1e9 && x1 < 1e9 && y0 > -1e9 && y1 < 1e9) || x1 - x0 > (f64)page_size - 2.0 || y1 - y0 > (f64)page_size - 2.0) {
            bmf_fmt_buf(error, error_capacity, "assets/%s: glyph %i (U+%04x) is larger than an atlas page (%i x %i at %i pixels per em)", a->path,
                        g->ttf_glyph, g->codepoint, page_size, page_size, (i32)BMF_BAKE_FONT_PIXELS_PER_EM);
            return BMF_ERR_INVALID;
        }
        i32 xl = bake_floor(x0), xh = bake_ceil(x1), yl = bake_floor(y0), yh = bake_ceil(y1);
        g->width = xh - xl;
        g->height = yh - yl;
        g->left = (f32)(((f64)xl + 0.5) / ppem);
        g->right = (f32)(((f64)xh - 0.5) / ppem);
        g->bottom = (f32)(((f64)yl + 0.5) / ppem);
        g->top = (f32)(((f64)yh - 0.5) / ppem);
        g->pixels = (u8*)bmf_arena_push(arena, (i64)g->width * g->height * 4);
        i64 temporary_mark = bmf_arena_mark(arena);
        err = bmf_ttf_glyph_outline(&font, g->ttf_glyph, arena, &outline, &detail);   // the same outline, after the cell
        if (err == BMF_OK) {
            bmf_msdf_desc desc = { outline.edges, outline.edge_count, scale, -(f64)xl, -(f64)yl, (f64)BMF_BAKE_FONT_RANGE, g->width, g->height };
            bmf_msdf_stats stats;
            i64 start = bmf_platform_time_ns();
            err = bmf_msdf_generate(&desc, arena, g->pixels, (i64)g->width * 4, &stats);
            *msdf_ns += bmf_platform_time_ns() - start;
            if (err != BMF_OK) detail = "the arena cannot hold the distance field's temporaries";
        }
        bmf_arena_pop_to(arena, temporary_mark);
        if (err != BMF_OK) {
            bmf_fmt_buf(error, error_capacity, "assets/%s: glyph %i (U+%04x) is not usable (%s: %s)", a->path, g->ttf_glyph, g->codepoint, bake_error_name(err), detail);
            return bake_font_error(err);
        }
    }

    // Kerning among the baked glyphs (the replacement glyph takes none): counted, then written in
    // (left, right) index order, which is the pak's sort order.
    a->kerning_count = 0;
    a->kerning = 0;
    if (font.kern_count > 0) {
        for (i32 left = 0; left + 1 < n; left++)
            for (i32 right = 0; right + 1 < n; right++)
                a->kerning_count += bmf_ttf_kerning(&font, a->glyphs[left].ttf_glyph, a->glyphs[right].ttf_glyph) != 0;
        a->kerning = (bmf_pak_kerning*)bmf_arena_push(arena, (i64)(a->kerning_count > 0 ? a->kerning_count : 1) * (i64)sizeof(bmf_pak_kerning));
        i32 written = 0;
        for (i32 left = 0; left + 1 < n; left++)
            for (i32 right = 0; right + 1 < n; right++) {
                i32 value = bmf_ttf_kerning(&font, a->glyphs[left].ttf_glyph, a->glyphs[right].ttf_glyph);
                if (value == 0) continue;
                a->kerning[written].pair = (u32)left << 16 | (u32)right;
                a->kerning[written].value = (f32)((f64)value / em);
                written++;
            }
    }
    return BMF_OK;
}

// One rectangle to place in the atlas (its size with any border) and where it went.
typedef struct bake_cell { i32 width, height, page, x, y; } bake_cell;

// Places cells, in the given order, into skyline pages first_page, first_page + 1, ...: each page
// takes every cell that still fits, in order, before the next page opens. The page width is the
// smallest power of two holding the widest cell and the square root of the total area (at most
// page_size); pages are cut to their used size (page_used_w, page_used_h). Every cell fits an
// empty page (checked by the caller). Returns the number of pages made.
static i32 bake_pack(bake_cell* cells, i32 count, i32 page_size, i32 first_page, i32* page_used_w, i32* page_used_h, bmf_skyline* skyline) {
    i64 widest = 0, area = 0;
    for (i32 i = 0; i < count; i++) {
        widest = cells[i].width > widest ? cells[i].width : widest;
        area += (i64)cells[i].width * cells[i].height;
        cells[i].page = -1;
    }
    i64 page_width = 1;
    while (page_width < widest || page_width * page_width < area) page_width *= 2;
    if (page_width > page_size) page_width = page_size;
    i32 page_count = 0;
    for (i32 placed = 0; placed < count; page_count++) {
        i32 page = first_page + page_count;
        bmf_skyline_init(skyline, (i32)page_width, page_size);
        page_used_w[page] = 0;
        for (i32 k = 0; k < count; k++) {
            if (cells[k].page >= 0) continue;   // placed on an earlier page
            i32 x = 0, y = 0;
            if (!bmf_skyline_insert(skyline, cells[k].width, cells[k].height, &x, &y)) continue;
            cells[k].page = page;
            cells[k].x = x;
            cells[k].y = y;
            if (x + cells[k].width > page_used_w[page]) page_used_w[page] = x + cells[k].width;
            placed++;
        }
        page_used_h[page] = skyline->used_height;
        BMF_ASSERT(page_used_w[page] > 0 && "bake_pack: an empty page took no cell");
    }
    return page_count;
}

bmf_err bmf_bake(const bmf_bake_options* options, bmf_arena* arena, bmf_bake_result* result, char* error, i32 error_capacity) {
    BMF_ASSERT(options && options->game_dir && options->out_dir && arena && result && error && error_capacity > 0);
    bmf_memset(result, 0, sizeof *result);
    error[0] = 0;
    i32 page_size = options->page_size ? options->page_size : BMF_BAKE_DEFAULT_PAGE_SIZE;
    BMF_ASSERT(page_size >= 64 && page_size <= 16384);
    i64 mark = bmf_arena_mark(arena);
    if (arena->reserved - arena->used < (i64)BMF_BAKE_MAX_ASSETS * (i64)sizeof(bake_asset) + 65536) {
        bmf_fmt_buf(error, error_capacity, "the arena is too small for the asset table");
        return BMF_ERR_RANGE;
    }
    char assets_dir[BMF_PLATFORM_PATH_MAX];
    bmf_fmt_buf(assets_dir, (i32)sizeof assets_dir, "%s/assets", options->game_dir);
    bake_scan scan = { arena, assets_dir, (bake_asset*)bmf_arena_push(arena, (i64)BMF_BAKE_MAX_ASSETS * (i64)sizeof(bake_asset)), 0, error, error_capacity };
    bmf_err err = BMF_OK;

    // ---- scan: the three type folders; anything else is a mistake
    {
        i64 list_mark = bmf_arena_mark(arena);
        bmf_dir_entry* entries = 0;
        i32 entry_count = 0;
        err = bmf_platform_dir_list(assets_dir, arena, &entries, &entry_count);
        if (err != BMF_OK) {
            bmf_fmt_buf(error, error_capacity, "%s: no assets folder", assets_dir);
            bmf_arena_pop_to(arena, mark);
            return BMF_ERR_NOT_FOUND;
        }
        b32 seen[BAKE_TYPE_COUNT] = { 0, 0, 0, 0 };
        for (i32 e = 0; e < entry_count && err == BMF_OK; e++) {
            if (entries[e].name[0] == '.') continue;
            i32 type = -1;
            for (i32 t = 0; t < BAKE_TYPE_COUNT; t++) if (entries[e].is_dir && bake_strcmp(entries[e].name, BAKE_FOLDER[t]) == 0) type = t;
            if (type < 0) {
                bmf_fmt_buf(error, error_capacity, "assets/%s: not an asset folder (assets/ holds only img/, sfx/, music/ and font/)", entries[e].name);
                err = BMF_ERR_INVALID;
                break;
            }
            seen[type] = 1;
        }
        bmf_arena_pop_to(arena, list_mark);
        for (i32 t = 0; t < BAKE_TYPE_COUNT && err == BMF_OK; t++)
            if (seen[t]) err = bake_scan_folder(&scan, t, BAKE_FOLDER[t]);
        if (err != BMF_OK) { bmf_arena_pop_to(arena, mark); return err; }
    }
    bake_asset* assets = scan.assets;
    i32 count = scan.count;

    // ---- order (type, name) and collisions
    for (i32 i = 1; i < count; i++) {
        bake_asset key = assets[i];
        i32 j = i - 1;
        while (j >= 0 && bake_compare(&assets[j], &key) > 0) { assets[j + 1] = assets[j]; j--; }
        assets[j + 1] = key;
    }
    i32 type_count[BAKE_TYPE_COUNT] = { 0, 0, 0, 0 };
    for (i32 i = 0; i < count; i++) {
        type_count[assets[i].type]++;
        if (i > 0 && bake_compare(&assets[i - 1], &assets[i]) == 0) {
            bmf_fmt_buf(error, error_capacity, "assets/%s and assets/%s: both are BMF_ASSET_%s_%s (rename one)",
                        assets[i - 1].path, assets[i].path, BAKE_PREFIX[assets[i].type], assets[i].name);
            bmf_arena_pop_to(arena, mark);
            return BMF_ERR_INVALID;
        }
    }
    if (type_count[BAKE_SFX] + type_count[BAKE_MUSIC] > BMF_BAKE_MAX_SOUNDS) {
        bmf_fmt_buf(error, error_capacity, "%i sounds: at most %i (sfx and music together)", type_count[BAKE_SFX] + type_count[BAKE_MUSIC], (i32)BMF_BAKE_MAX_SOUNDS);
        bmf_arena_pop_to(arena, mark);
        return BMF_ERR_INVALID;
    }

    // ---- read and hash the inputs
    bmf_hasher hasher;
    bmf_hasher_init(&hasher, 0);
    bmf_hasher_update(&hasher, BAKE_VERSION, (i64)sizeof BAKE_VERSION);
    if (options->tool_hash != 0) bmf_hasher_update(&hasher, &options->tool_hash, (i64)sizeof options->tool_hash);
    bmf_hasher_update(&hasher, &page_size, (i64)sizeof page_size);
    for (i32 i = 0; i < count; i++) {
        char full[BMF_PLATFORM_PATH_MAX];
        bmf_fmt_buf(full, (i32)sizeof full, "%s/%s", assets_dir, assets[i].path);
        err = bmf_platform_file_read(full, arena, &assets[i].file);
        if (err != BMF_OK) {
            bmf_fmt_buf(error, error_capacity, "assets/%s: cannot read the file (%s)", assets[i].path, bake_error_name(err));
            bmf_arena_pop_to(arena, mark);
            return BMF_ERR_IO;
        }
        i64 size = assets[i].file.len;
        bmf_hasher_update(&hasher, &assets[i].type, (i64)sizeof assets[i].type);
        bmf_hasher_update(&hasher, assets[i].path, bmf_cstr_len(assets[i].path) + 1);
        bmf_hasher_update(&hasher, &size, (i64)sizeof size);
        bmf_hasher_update(&hasher, assets[i].file.ptr, size);
    }
    u64 input_hash = bmf_hasher_final(&hasher);
    result->input_hash = input_hash;
    result->texture_count = type_count[BAKE_TEX];
    result->sound_count = type_count[BAKE_SFX];
    result->music_count = type_count[BAKE_MUSIC];
    result->font_count = type_count[BAKE_FONT];
    char pak_path[BMF_PLATFORM_PATH_MAX], header_path[BMF_PLATFORM_PATH_MAX];
    bmf_fmt_buf(pak_path, (i32)sizeof pak_path, "%s/game.pak", options->out_dir);
    bmf_fmt_buf(header_path, (i32)sizeof header_path, "%s/assets.h", options->out_dir);
    if (!options->force) {
        bmf_file_map existing;
        bmf_file_info header_info;
        if (bmf_platform_file_map(pak_path, &existing) == BMF_OK) {
            bmf_pak_header h;
            b32 same = existing.size >= (i64)sizeof h;
            if (same) bmf_memcpy(&h, existing.data, (i64)sizeof h);
            same = same && h.magic == BMF_PAK_MAGIC && h.version == BMF_PAK_VERSION && h.input_hash == input_hash && h.file_size == (u64)existing.size;
            bmf_platform_file_unmap(&existing);
            if (same && bmf_platform_file_info(header_path, &header_info) == BMF_OK) {
                result->skipped = 1;
                result->page_count = (i32)h.page_count;
                result->pak_size = (i64)h.file_size;
                result->content_hash = h.content_hash;
                bmf_arena_pop_to(arena, mark);
                return BMF_OK;
            }
        }
    }

    // ---- decode
    i64 msdf_ns = 0;
    for (i32 i = 0; i < count; i++) {
        bake_asset* a = &assets[i];
        if (a->type == BAKE_FONT) {
            err = bake_font(a, page_size, arena, error, error_capacity, &msdf_ns);
            if (err != BMF_OK) { bmf_arena_pop_to(arena, mark); return err; }
            result->glyph_count += a->glyph_count;
            continue;
        }
        err = a->type == BAKE_TEX ? bmf_png_decode(a->file.ptr, a->file.len, arena, &a->image)
                                  : bmf_wav_decode(a->file.ptr, a->file.len, arena, &a->sound);
        if (err != BMF_OK) {
            bmf_fmt_buf(error, error_capacity, "assets/%s: not a usable %s (%s)", a->path, a->type == BAKE_TEX ? "PNG" : "WAV", bake_error_name(err));
            bmf_arena_pop_to(arena, mark);
            return err == BMF_ERR_RANGE ? BMF_ERR_RANGE : err == BMF_ERR_UNSUPPORTED ? BMF_ERR_UNSUPPORTED : BMF_ERR_INVALID;
        }
    }
    result->msdf_ms = msdf_ns / 1000000;

    // ---- atlas: textures (tallest first, then by name; bordered), then every font's glyph cells
    // (tallest first, then by font and code point) on pages of their own
    i32 first_texture = type_count[BAKE_SFX] + type_count[BAKE_MUSIC];
    i32 texture_count = type_count[BAKE_TEX];
    i32 first_font = first_texture + texture_count;
    i32 font_count = type_count[BAKE_FONT];
    i32 glyph_cell_count = 0;
    for (i32 f = 0; f < font_count; f++)
        for (i32 k = 0; k < assets[first_font + f].glyph_count; k++) glyph_cell_count += assets[first_font + f].glyphs[k].width > 0;
    i32 cell_capacity = texture_count + glyph_cell_count + 1;
    bake_cell* cells = (bake_cell*)bmf_arena_push(arena, (i64)cell_capacity * (i64)sizeof(bake_cell));
    i32* page_used_w = (i32*)bmf_arena_push(arena, (i64)cell_capacity * 4);
    i32* page_used_h = (i32*)bmf_arena_push(arena, (i64)cell_capacity * 4);
    bake_glyph** cell_glyph = (bake_glyph**)bmf_arena_push(arena, (i64)cell_capacity * 8);
    i32* order = (i32*)bmf_arena_push(arena, (i64)cell_capacity * 4);
    bmf_skyline* skyline = (bmf_skyline*)bmf_arena_push(arena, (i64)sizeof(bmf_skyline));
    for (i32 t = 0; t < texture_count; t++) {
        bake_asset* a = &assets[first_texture + t];
        i64 cell_w = a->image.width + 2 * BMF_BAKE_BORDER, cell_h = a->image.height + 2 * BMF_BAKE_BORDER;
        if (cell_w > page_size || cell_h > page_size) {
            bmf_fmt_buf(error, error_capacity, "assets/%s: %ix%i is larger than an atlas page (%i x %i with a %i-pixel border)",
                        a->path, a->image.width, a->image.height, page_size, page_size, (i32)BMF_BAKE_BORDER);
            bmf_arena_pop_to(arena, mark);
            return BMF_ERR_INVALID;
        }
        i32 j = t - 1;   // insertion sort: height descending, then name (assets are already in name order)
        while (j >= 0 && assets[first_texture + order[j]].image.height < a->image.height) { order[j + 1] = order[j]; j--; }
        order[j + 1] = t;
    }
    for (i32 k = 0; k < texture_count; k++) {
        bake_asset* a = &assets[first_texture + order[k]];
        cells[k] = (bake_cell){ a->image.width + 2 * BMF_BAKE_BORDER, a->image.height + 2 * BMF_BAKE_BORDER, -1, 0, 0 };
    }
    i32 page_count = bake_pack(cells, texture_count, page_size, 0, page_used_w, page_used_h, skyline);
    for (i32 k = 0; k < texture_count; k++) {
        bake_asset* a = &assets[first_texture + order[k]];
        a->page = cells[k].page;
        a->x = cells[k].x + BMF_BAKE_BORDER;
        a->y = cells[k].y + BMF_BAKE_BORDER;
    }
    i32 glyph_cells = 0;
    for (i32 f = 0; f < font_count; f++)
        for (i32 k = 0; k < assets[first_font + f].glyph_count; k++) {
            bake_glyph* g = &assets[first_font + f].glyphs[k];
            if (g->width == 0) continue;
            i32 j = glyph_cells - 1;   // height descending, then font and code point (the visiting order)
            while (j >= 0 && cell_glyph[j]->height < g->height) { cell_glyph[j + 1] = cell_glyph[j]; j--; }
            cell_glyph[j + 1] = g;
            glyph_cells++;
        }
    for (i32 k = 0; k < glyph_cells; k++) cells[k] = (bake_cell){ cell_glyph[k]->width, cell_glyph[k]->height, -1, 0, 0 };
    page_count += bake_pack(cells, glyph_cells, page_size, page_count, page_used_w, page_used_h, skyline);
    for (i32 k = 0; k < glyph_cells; k++) {
        cell_glyph[k]->page = cells[k].page;
        cell_glyph[k]->x = cells[k].x;
        cell_glyph[k]->y = cells[k].y;
    }

    // ---- pak layout: header, entries, pages, sounds, font tables
    i32 entry_count = count + page_count;
    i64 offset = (i64)sizeof(bmf_pak_header) + (i64)entry_count * (i64)sizeof(bmf_pak_entry);
    i64* page_offset = (i64*)bmf_arena_push(arena, (i64)(page_count > 0 ? page_count : 1) * 8);
    for (i32 p = 0; p < page_count; p++) {
        offset = bake_align(offset);
        page_offset[p] = offset;
        offset += (i64)page_used_w[p] * page_used_h[p] * 4;
    }
    i64* blob_offset = (i64*)bmf_arena_push(arena, (i64)(count > 0 ? count : 1) * 8);
    for (i32 i = 0; i < count; i++) {
        bake_asset* a = &assets[i];
        if (a->type == BAKE_TEX) continue;
        offset = bake_align(offset);
        blob_offset[i] = offset;
        offset += a->type == BAKE_FONT ? (i64)a->glyph_count * (i64)sizeof(bmf_pak_glyph) + (i64)a->kerning_count * (i64)sizeof(bmf_pak_kerning)
                : a->type == BAKE_MUSIC ? bmf_adpcm_size(a->sound.frame_count, a->sound.channel_count)
                                        : (i64)a->sound.frame_count * a->sound.channel_count * 2;
    }
    i64 file_size = bake_align(offset);
    i64 text_capacity = 4096 + (i64)count * 800;   // a line: path (< 512) + name (<= 120) + numbers
    if (arena->reserved - arena->used < file_size + text_capacity + 256) {
        bmf_fmt_buf(error, error_capacity, "the arena is too small for a %li-byte pak", file_size);
        bmf_arena_pop_to(arena, mark);
        return BMF_ERR_RANGE;
    }
    u8* pak = (u8*)bmf_arena_push_zero(arena, file_size, 64);

    // ---- fill: entries, texture pages (with extrusion), sounds, music, fonts and their pages
    i64 adpcm_ns = 0;
    bmf_pak_entry* entries = (bmf_pak_entry*)(pak + sizeof(bmf_pak_header));
    for (i32 i = 0; i < count; i++) {
        bake_asset* a = &assets[i];
        bmf_pak_entry* e = &entries[i];
        e->id = (u32)(i + 1);
        if (a->type == BAKE_TEX) {
            e->type = BMF_PAK_TYPE_TEXTURE;
            e->params.texture.page = (u32)a->page;
            e->params.texture.x = (u32)a->x;
            e->params.texture.y = (u32)a->y;
            e->params.texture.width = (u32)a->image.width;
            e->params.texture.height = (u32)a->image.height;
            u8* page = pak + page_offset[a->page];
            i64 stride = (i64)page_used_w[a->page] * 4;
            for (i32 r = -1; r <= a->image.height; r++) {
                i32 source_row = r < 0 ? 0 : r >= a->image.height ? a->image.height - 1 : r;
                for (i32 c = -1; c <= a->image.width; c++) {
                    i32 source_column = c < 0 ? 0 : c >= a->image.width ? a->image.width - 1 : c;
                    // Pages hold premultiplied alpha (D-19): bilinear filtering then blends an
                    // edge with transparent padding without a dark fringe.
                    u8* texel = page + (i64)(a->y + r) * stride + (i64)(a->x + c) * 4;
                    const u8* source = a->image.rgba + ((i64)source_row * a->image.width + source_column) * 4;
                    u32 alpha = source[3];
                    texel[0] = (u8)((source[0] * alpha + 127) / 255);
                    texel[1] = (u8)((source[1] * alpha + 127) / 255);
                    texel[2] = (u8)((source[2] * alpha + 127) / 255);
                    texel[3] = (u8)alpha;
                }
            }
        } else if (a->type == BAKE_FONT) {
            e->type = BMF_PAK_TYPE_FONT;
            e->offset = (u64)blob_offset[i];
            e->size = (u64)a->glyph_count * sizeof(bmf_pak_glyph) + (u64)a->kerning_count * sizeof(bmf_pak_kerning);
            e->params.font.glyph_count = (u32)a->glyph_count;
            e->params.font.kerning_count = (u32)a->kerning_count;
            e->params.font.pixels_per_em = (f32)BMF_BAKE_FONT_PIXELS_PER_EM;
            e->params.font.distance_range = (f32)BMF_BAKE_FONT_RANGE;
            e->params.font.ascent = a->ascent;
            e->params.font.descent = a->descent;
            e->params.font.line_gap = a->line_gap;
            e->params.font.cap_height = a->cap_height;
            bmf_pak_glyph* glyphs = (bmf_pak_glyph*)(pak + blob_offset[i]);
            for (i32 k = 0; k < a->glyph_count; k++) {
                const bake_glyph* g = &a->glyphs[k];
                bmf_pak_glyph* out = &glyphs[k];
                out->codepoint = g->codepoint;
                out->advance = g->advance;
                if (g->width == 0) continue;   // no ink: page, cell and quad stay 0
                out->page = (u32)g->page;
                out->x = (u16)g->x;
                out->y = (u16)g->y;
                out->width = (u16)g->width;
                out->height = (u16)g->height;
                out->left = g->left;
                out->bottom = g->bottom;
                out->right = g->right;
                out->top = g->top;
                u8* page = pak + page_offset[g->page];
                i64 stride = (i64)page_used_w[g->page] * 4;
                for (i32 r = 0; r < g->height; r++)
                    bmf_memcpy(page + (i64)(g->y + r) * stride + (i64)g->x * 4, g->pixels + (i64)r * g->width * 4, (i64)g->width * 4);
            }
            if (a->kerning_count > 0)
                bmf_memcpy(glyphs + a->glyph_count, a->kerning, (i64)a->kerning_count * (i64)sizeof(bmf_pak_kerning));
        } else {
            e->type = a->type == BAKE_SFX ? BMF_PAK_TYPE_SOUND : BMF_PAK_TYPE_MUSIC;
            e->offset = (u64)blob_offset[i];
            e->params.sound.frame_count = (u32)a->sound.frame_count;
            e->params.sound.channel_count = (u32)a->sound.channel_count;
            e->params.sound.sample_rate = (u32)a->sound.sample_rate;
            if (a->type == BAKE_MUSIC) {   // 4-bit ADPCM blocks (task 2-30)
                e->size = (u64)bmf_adpcm_size(a->sound.frame_count, a->sound.channel_count);
                i64 start = bmf_platform_time_ns();
                bmf_adpcm_encode(a->sound.samples, a->sound.frame_count, a->sound.channel_count, pak + blob_offset[i]);
                adpcm_ns += bmf_platform_time_ns() - start;
            } else {
                e->size = (u64)a->sound.frame_count * (u64)a->sound.channel_count * 2;
                bmf_memcpy(pak + blob_offset[i], a->sound.samples, (i64)e->size);   // little-endian i16 on every target
            }
        }
    }
    for (i32 p = 0; p < page_count; p++) {
        bmf_pak_entry* e = &entries[count + p];
        e->id = (u32)(BMF_PAK_PAGE_ID_BASE + p);
        e->type = BMF_PAK_TYPE_PAGE;
        e->offset = (u64)page_offset[p];
        e->size = (u64)page_used_w[p] * (u64)page_used_h[p] * 4;
        e->params.page.width = (u32)page_used_w[p];
        e->params.page.height = (u32)page_used_h[p];
    }
    bmf_pak_header* header = (bmf_pak_header*)pak;
    header->magic = BMF_PAK_MAGIC;
    header->version = BMF_PAK_VERSION;
    header->entry_count = (u32)entry_count;
    header->page_count = (u32)page_count;
    header->file_size = (u64)file_size;
    header->input_hash = input_hash;
    header->content_hash = bmf_hash(pak + sizeof(bmf_pak_header), file_size - (i64)sizeof(bmf_pak_header), 0);

    // ---- assets.h
    bake_text text = { (char*)bmf_arena_push(arena, text_capacity), 0, (i32)text_capacity };
    text.length += bmf_fmt_buf(text.buffer + text.length, text.capacity - text.length,
        "// assets.h: the asset ids of this game's assets/ folder, generated by the baker (tools/bake, task 1B-31).\n"
        "// Do not edit: `build win64` and `build bake` rewrite it. Pass an id to bmf_sfx_play (sounds) or to\n"
        "// the asset functions; a misspelled id is a compile error. Ids follow the sorted names, so adding\n"
        "// or removing an asset can renumber others: never store ids in saved data.\n"
        "#ifndef BMF_ASSETS_H\n#define BMF_ASSETS_H\n\ntypedef enum bmf_asset_id {\n    BMF_ASSET_NONE = 0,\n");
    for (i32 i = 0; i < count; i++) {
        bake_asset* a = &assets[i];
        char line[800];
        i32 length = a->type == BAKE_TEX
            ? bmf_fmt_buf(line, (i32)sizeof line, "    BMF_ASSET_%s_%s = %i,   // %s, %ix%i\n", BAKE_PREFIX[a->type], a->name, i + 1, a->path, a->image.width, a->image.height)
            : a->type == BAKE_FONT
            ? bmf_fmt_buf(line, (i32)sizeof line, "    BMF_ASSET_%s_%s = %i,   // %s, %i glyphs, %i kerning pairs\n", BAKE_PREFIX[a->type], a->name, i + 1, a->path,
                          a->glyph_count, a->kerning_count)
            : bmf_fmt_buf(line, (i32)sizeof line, "    BMF_ASSET_%s_%s = %i,   // %s, %i frames, %s\n", BAKE_PREFIX[a->type], a->name, i + 1, a->path,
                          a->sound.frame_count, a->sound.channel_count == 1 ? "mono" : "stereo");
        if (length > (i32)sizeof line - 1) length = (i32)sizeof line - 1;
        bmf_memcpy(text.buffer + text.length, line, length);
        text.length += length;
    }
    text.length += bmf_fmt_buf(text.buffer + text.length, text.capacity - text.length,
                               "    BMF_ASSET_COUNT = %i,\n} bmf_asset_id;\n\n#endif // BMF_ASSETS_H\n", count + 1);

    // ---- write
    err = bmf_platform_file_write_atomic(pak_path, pak, file_size);
    if (err != BMF_OK) {
        bmf_fmt_buf(error, error_capacity, "%s: cannot write the pak (%s)", pak_path, bake_error_name(err));
        bmf_arena_pop_to(arena, mark);
        return BMF_ERR_IO;
    }
    bmf_str old_text;
    b32 header_same = bmf_platform_file_read(header_path, arena, &old_text) == BMF_OK && old_text.len == text.length &&
                      bmf_memcmp(old_text.ptr, text.buffer, text.length) == 0;
    if (!header_same) {
        err = bmf_platform_file_write_atomic(header_path, text.buffer, text.length);
        if (err != BMF_OK) {
            bmf_fmt_buf(error, error_capacity, "%s: cannot write assets.h (%s)", header_path, bake_error_name(err));
            bmf_arena_pop_to(arena, mark);
            return BMF_ERR_IO;
        }
    }
    result->page_count = page_count;
    result->adpcm_ms = adpcm_ns / 1000000;
    result->pak_size = file_size;
    result->content_hash = header->content_hash;
    bmf_arena_pop_to(arena, mark);
    return BMF_OK;
}
