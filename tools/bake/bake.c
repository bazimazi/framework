// bake.c: the asset baker (task 1B-31). Contract in bake.h; pak format in src/asset/pak.h.
//
// Steps: scan assets/ (paths only) -> sort by (type, name) and reject collisions -> read every
// file and hash the inputs -> stop if the existing pak has that input hash -> decode -> pack the
// atlas pages -> lay out and fill the pak in one zeroed arena buffer -> write game.pak (atomic)
// -> write assets.h when its text changed.

#include "bake.h"
#include "png.h"
#include "wav.h"
#include "../../src/asset/pak.h"
#include "../../src/asset/skyline.h"

static const char BAKE_VERSION[] = "bmf bake v1";   // part of the input hash: change it when the output format or rules change
enum { BAKE_SFX = 0, BAKE_MUSIC = 1, BAKE_TEX = 2, BAKE_TYPE_COUNT = 3 };
static const char* const BAKE_FOLDER[BAKE_TYPE_COUNT] = { "sfx", "music", "img" };
static const char* const BAKE_PREFIX[BAKE_TYPE_COUNT] = { "SFX", "MUSIC", "TEX" };
static const char* const BAKE_EXTENSION[BAKE_TYPE_COUNT] = { ".wav", ".wav", ".png" };

typedef struct bake_asset {
    i32 type;
    char path[512];                       // relative to assets/, '/' separators ("img/ui/button.png")
    char name[BMF_BAKE_NAME_MAX + 1];     // sanitized <NAME>
    bmf_str file;
    bmf_png_image image;
    bmf_wav_sound sound;
    i32 page, x, y;                       // textures: the image's top-left in its page (border excluded)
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
        b32 seen[BAKE_TYPE_COUNT] = { 0, 0, 0 };
        for (i32 e = 0; e < entry_count && err == BMF_OK; e++) {
            if (entries[e].name[0] == '.') continue;
            i32 type = -1;
            for (i32 t = 0; t < BAKE_TYPE_COUNT; t++) if (entries[e].is_dir && bake_strcmp(entries[e].name, BAKE_FOLDER[t]) == 0) type = t;
            if (type < 0) {
                bmf_fmt_buf(error, error_capacity, "assets/%s: not an asset folder (assets/ holds only img/, sfx/ and music/)", entries[e].name);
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
    i32 type_count[BAKE_TYPE_COUNT] = { 0, 0, 0 };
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
    for (i32 i = 0; i < count; i++) {
        bake_asset* a = &assets[i];
        err = a->type == BAKE_TEX ? bmf_png_decode(a->file.ptr, a->file.len, arena, &a->image)
                                  : bmf_wav_decode(a->file.ptr, a->file.len, arena, &a->sound);
        if (err != BMF_OK) {
            bmf_fmt_buf(error, error_capacity, "assets/%s: not a usable %s (%s)", a->path, a->type == BAKE_TEX ? "PNG" : "WAV", bake_error_name(err));
            bmf_arena_pop_to(arena, mark);
            return err == BMF_ERR_RANGE ? BMF_ERR_RANGE : err == BMF_ERR_UNSUPPORTED ? BMF_ERR_UNSUPPORTED : BMF_ERR_INVALID;
        }
    }

    // ---- atlas: tallest first, then by name; skyline pages
    i32 first_texture = type_count[BAKE_SFX] + type_count[BAKE_MUSIC];
    i32 texture_count = type_count[BAKE_TEX];
    i32* order = (i32*)bmf_arena_push(arena, (i64)(texture_count > 0 ? texture_count : 1) * 4);
    i64 widest = 0, area = 0;
    for (i32 t = 0; t < texture_count; t++) {
        bake_asset* a = &assets[first_texture + t];
        i64 cell_w = a->image.width + 2 * BMF_BAKE_BORDER, cell_h = a->image.height + 2 * BMF_BAKE_BORDER;
        if (cell_w > page_size || cell_h > page_size) {
            bmf_fmt_buf(error, error_capacity, "assets/%s: %ix%i is larger than an atlas page (%i x %i with a %i-pixel border)",
                        a->path, a->image.width, a->image.height, page_size, page_size, (i32)BMF_BAKE_BORDER);
            bmf_arena_pop_to(arena, mark);
            return BMF_ERR_INVALID;
        }
        if (cell_w > widest) widest = cell_w;
        area += cell_w * cell_h;
        i32 j = t - 1;   // insertion sort: height descending, then name (assets are already in name order)
        while (j >= 0 && assets[first_texture + order[j]].image.height < a->image.height) { order[j + 1] = order[j]; j--; }
        order[j + 1] = t;
    }
    i64 page_width = 1;
    while (page_width < widest || page_width * page_width < area) page_width *= 2;
    if (page_width > page_size) page_width = page_size;
    i32* page_used_w = (i32*)bmf_arena_push(arena, (i64)(texture_count > 0 ? texture_count : 1) * 4);
    i32* page_used_h = (i32*)bmf_arena_push(arena, (i64)(texture_count > 0 ? texture_count : 1) * 4);
    bmf_skyline* skyline = (bmf_skyline*)bmf_arena_push(arena, (i64)sizeof(bmf_skyline));
    i32 page_count = 0;
    for (i32 placed = 0; placed < texture_count; page_count++) {
        bmf_skyline_init(skyline, (i32)page_width, page_size);
        page_used_w[page_count] = 0;
        for (i32 k = 0; k < texture_count; k++) {
            bake_asset* a = &assets[first_texture + order[k]];
            if (a->page > 0) continue;   // placed on an earlier page
            i32 x = 0, y = 0;
            if (!bmf_skyline_insert(skyline, a->image.width + 2 * BMF_BAKE_BORDER, a->image.height + 2 * BMF_BAKE_BORDER, &x, &y)) continue;
            a->page = page_count + 1;   // 1-based while packing: 0 means "not placed yet"
            a->x = x + BMF_BAKE_BORDER;
            a->y = y + BMF_BAKE_BORDER;
            if (x + a->image.width + 2 * BMF_BAKE_BORDER > page_used_w[page_count]) page_used_w[page_count] = x + a->image.width + 2 * BMF_BAKE_BORDER;
            placed++;
        }
        page_used_h[page_count] = skyline->used_height;
        if (page_used_w[page_count] == 0) {   // cannot happen: every image fits an empty page (checked above)
            bmf_fmt_buf(error, error_capacity, "internal: an empty atlas page took no image");
            bmf_arena_pop_to(arena, mark);
            return BMF_ERR_INVALID;
        }
    }
    for (i32 t = 0; t < texture_count; t++) assets[first_texture + t].page -= 1;

    // ---- pak layout
    i32 entry_count = count + page_count;
    i64 offset = (i64)sizeof(bmf_pak_header) + (i64)entry_count * (i64)sizeof(bmf_pak_entry);
    i64* page_offset = (i64*)bmf_arena_push(arena, (i64)(page_count > 0 ? page_count : 1) * 8);
    for (i32 p = 0; p < page_count; p++) {
        offset = bake_align(offset);
        page_offset[p] = offset;
        offset += (i64)page_used_w[p] * page_used_h[p] * 4;
    }
    i64* sound_offset = (i64*)bmf_arena_push(arena, (i64)(first_texture > 0 ? first_texture : 1) * 8);
    for (i32 i = 0; i < first_texture; i++) {
        offset = bake_align(offset);
        sound_offset[i] = offset;
        offset += (i64)assets[i].sound.frame_count * assets[i].sound.channel_count * 2;
    }
    i64 file_size = bake_align(offset);
    i64 text_capacity = 4096 + (i64)count * 800;   // a line: path (< 512) + name (<= 120) + numbers
    if (arena->reserved - arena->used < file_size + text_capacity + 256) {
        bmf_fmt_buf(error, error_capacity, "the arena is too small for a %li-byte pak", file_size);
        bmf_arena_pop_to(arena, mark);
        return BMF_ERR_RANGE;
    }
    u8* pak = (u8*)bmf_arena_push_zero(arena, file_size, 64);

    // ---- fill: entries, pages (with extrusion), sounds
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
        } else {
            e->type = a->type == BAKE_SFX ? BMF_PAK_TYPE_SOUND : BMF_PAK_TYPE_MUSIC;
            e->offset = (u64)sound_offset[i];
            e->size = (u64)a->sound.frame_count * (u64)a->sound.channel_count * 2;
            e->params.sound.frame_count = (u32)a->sound.frame_count;
            e->params.sound.channel_count = (u32)a->sound.channel_count;
            e->params.sound.sample_rate = (u32)a->sound.sample_rate;
            bmf_memcpy(pak + sound_offset[i], a->sound.samples, (i64)e->size);   // little-endian i16 on every target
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
    result->pak_size = file_size;
    result->content_hash = header->content_hash;
    bmf_arena_pop_to(arena, mark);
    return BMF_OK;
}
