// bake.h: the asset baker (task 1B-31, SPEC §14.3). Tools only: tools/bake/bake_main.c makes
// bake.exe (`build bake <game_dir>`, and `build win64` bakes first when the game has assets/);
// the test runner calls bmf_bake directly.
//
// Input: <game_dir>/assets/
//   img/**.png    -> textures, packed into RGBA8 atlas pages      ids BMF_ASSET_TEX_<NAME>
//   sfx/**.wav    -> sounds, PCM16 48 kHz                         ids BMF_ASSET_SFX_<NAME>
//   music/**.wav  -> music, 4-bit ADPCM 48 kHz (adpcm.h)          ids BMF_ASSET_MUSIC_<NAME>
//   font/**.ttf   -> fonts: MSDF glyphs in atlas pages + metrics   ids BMF_ASSET_FONT_<NAME>
// Files and folders whose names start with '.' are ignored; anything else (another top-level
// folder, a top-level file, another extension) is an error, so a misplaced asset never goes
// missing silently.
// <NAME> is the path below the type folder without the extension: ASCII letters uppercased,
// digits kept, every other byte ('/', '-', ' ', '.', non-ASCII) becomes '_', runs of '_'
// collapse, leading and trailing '_' are dropped ("ui/Button-Big.png" -> UI_BUTTON_BIG). Two
// files of one type with the same <NAME> are an error naming both.
// Ids: 1, 2, ... in the order sfx, music, textures, fonts, each sorted by <NAME> (byte order), so
// sound ids stay small (bmf_core_sound_set takes ids < 1024). 0 is BMF_ASSET_NONE.
//
// Output in out_dir: game.pak (src/asset/pak.h) and assets.h (an enum of the ids, each with the
// source path and size in a comment, plus BMF_ASSET_COUNT). Both are byte-identical for the same
// inputs. assets.h is rewritten only when its text changes (so game builds stay up to date).
//
// Atlas: images sorted by height (tallest first), then <NAME>, go into skyline pages
// (src/asset/skyline.h) of at most page_size x page_size. Each image gets a 2-pixel border: 1
// pixel of extrusion (its edge pixels repeated, so bilinear sampling at the edge never reads a
// neighbor) and 1 pixel of transparent padding. The page width is the smallest power of two that
// holds the widest bordered image and the square root of the total bordered area (at most
// page_size); then each page is cut to its used width and height.
//
// Fonts (task 2-20; tools/bake/ttf.h reads them, msdf.h makes the fields): the glyphs of code
// points 32..126 and 160..255 that the font maps, plus its .notdef as the replacement glyph, each
// a multi-channel signed distance field at BMF_BAKE_FONT_PIXELS_PER_EM with a distance range of
// BMF_BAKE_FONT_RANGE pixels, in a cell of the glyph's outline box plus range / 2 + 1 pixels per
// side (rows top to bottom). Cells are packed like images (tallest first, then by code point,
// no border: each quad samples only its cell's texel centers) into pages after the texture
// pages, all fonts together. The pak entry keeps the glyphs' advances, quads and cells, the
// kerning pairs among the baked glyphs (kern table) and the vertical metrics, all in em.
#ifndef BMF_TOOLS_BAKE_H
#define BMF_TOOLS_BAKE_H

#include "../../src/bmf.h"

enum {
    BMF_BAKE_MAX_ASSETS = 4096,
    BMF_BAKE_MAX_SOUNDS = 1023,       // sfx + music: ids must stay below BMF_CORE_MAX_SOUNDS
    BMF_BAKE_BORDER = 2,              // per side: 1 extrusion + 1 padding
    BMF_BAKE_DEFAULT_PAGE_SIZE = 2048,
    BMF_BAKE_NAME_MAX = 120,
    BMF_BAKE_FONT_PIXELS_PER_EM = 48,   // MSDF atlas scale
    BMF_BAKE_FONT_RANGE = 6,            // MSDF distance range, atlas pixels (+-3 around the outline)
    BMF_BAKE_FONT_MAX_GLYPHS = 192,     // 95 + 96 code points + the replacement glyph
};

typedef struct bmf_bake_options {
    const char* game_dir;   // the folder holding assets/
    const char* out_dir;    // existing folder for game.pak and assets.h
    i32 page_size;          // largest atlas page side, 64..16384 (0: 2048)
    b32 force;              // bake even when the inputs are unchanged
    u64 tool_hash;          // hash of the baker's own executable (bake.exe), part of the input hash when
                            // nonzero, so a rebuilt baker (e.g. a changed encoder) rebakes every game; 0 in tests
} bmf_bake_options;

typedef struct bmf_bake_result {
    b32 skipped;            // the inputs hash to the existing pak's input_hash and assets.h exists: nothing written
    i32 texture_count, sound_count, music_count, font_count, page_count;
    i32 glyph_count;        // all fonts' glyphs
    i64 msdf_ms;            // time spent making distance fields
    i64 adpcm_ms;           // time spent encoding music (task 2-30)
    i64 pak_size;
    u64 input_hash;         // over the baker version, the tool hash, page size and every input file's type, path and bytes
    u64 content_hash;       // the pak header's
} bmf_bake_result;

// Bakes options->game_dir/assets into options->out_dir. Uses `arena` for everything and pops it
// back before returning. Errors (one line in error[0..error_capacity) naming the file):
// BMF_ERR_NOT_FOUND (no assets folder), BMF_ERR_INVALID (a misplaced or unsupported file, a name
// collision, an empty name, a file that does not decode, an image or glyph larger than a page, too
// many assets or sounds), BMF_ERR_UNSUPPORTED (a PNG, WAV or TTF variant the decoders refuse,
// e.g. CFF outlines), BMF_ERR_IO
// (reading or writing failed), BMF_ERR_RANGE (the arena is too small). On an error nothing is
// written. O(input bytes + output bytes + images^2 + glyph texels x glyph edges).
bmf_err bmf_bake(const bmf_bake_options* options, bmf_arena* arena, bmf_bake_result* result, char* error, i32 error_capacity);

// Writes the <NAME> of `path` (below the type folder, extension removed by the caller) into
// out[0..capacity) with a NUL. Returns its length, 0 when nothing is left (no letters or digits)
// or it does not fit. O(path).
i32 bmf_bake_sanitize_name(const char* path, i32 length, char* out, i32 capacity);

#endif // BMF_TOOLS_BAKE_H
