// pak.h: the pak file format (SPEC §14.3, task 1B-31). Written by the baker (tools/bake/bake.c),
// read by the runtime loader (1B-32), which does no decoding or parsing beyond this table.
// Engine side, not in bmf.h: games use the generated assets.h ids.
//
// Layout (little-endian):
//   bmf_pak_header (64 bytes)
//   entry_count x bmf_pak_entry (64 bytes each): the assets in id order (1, 2, ...), then the
//     atlas pages (ids BMF_PAK_PAGE_ID_BASE + page index)
//   blobs, each at a 64-byte-aligned offset, zero padding in between: atlas pages as RGBA8
//     (rows top to bottom; texture pages premultiplied, font pages a multi-channel signed
//     distance field in RGB with alpha 255), sounds as interleaved PCM16 at 48 kHz, music as
//     4-bit ADPCM blocks at 48 kHz (src/audio/adpcm.h, task 2-30), fonts as glyph_count x
//     bmf_pak_glyph then kerning_count x bmf_pak_kerning (task 2-20)
// content_hash = bmf_hash(file bytes [sizeof(bmf_pak_header), file_size), seed 0); the same
// inputs give the same bytes (no timestamps, no paths, no build ids).
#ifndef BMF_ASSET_PAK_H
#define BMF_ASSET_PAK_H

#include "../bmf.h"

enum {
    BMF_PAK_MAGIC = 0x50464D42,          // "BMFP" in file byte order
    BMF_PAK_VERSION = 4,   // 2: atlas pages hold premultiplied alpha (1B-61); 3: fonts (2-20); 4: music as ADPCM (2-30)
    BMF_PAK_ALIGN = 64,                  // blob alignment
    BMF_PAK_PAGE_ID_BASE = 0x00010000,   // atlas page ids (never asset ids: assets.h ids are < 65536)
};

typedef enum bmf_pak_type {
    BMF_PAK_TYPE_PAGE = 1,      // atlas page: params.page
    BMF_PAK_TYPE_TEXTURE = 2,   // an image packed into a page: params.texture (no blob of its own)
    BMF_PAK_TYPE_SOUND = 3,     // assets/sfx: params.sound
    BMF_PAK_TYPE_MUSIC = 4,     // assets/music: params.sound; blob = ADPCM blocks (bmf_adpcm_size bytes, audio/adpcm.h)
    BMF_PAK_TYPE_FONT = 5,      // assets/font: params.font; blob = glyphs, then kerning pairs
} bmf_pak_type;

// A font's glyph (task 2-20). Sorted by codepoint; the last one is the replacement glyph
// (codepoint BMF_PAK_GLYPH_REPLACEMENT: the font's .notdef), drawn for code points the font lacks.
// Lengths are in em (multiply by the font size), relative to the pen on the baseline, y up.
static const u32 BMF_PAK_GLYPH_REPLACEMENT = 0xFFFFFFFFu;
typedef struct bmf_pak_glyph {
    u32 codepoint;
    u32 page;                   // atlas page index (pages of type PAGE), when width > 0
    u16 x, y, width, height;    // the glyph's cell in the page, pixels; width 0 = no ink (a space)
    f32 advance;                // pen advance, em
    f32 left, bottom, right, top;   // the quad drawn for the cell: its outer texel centers
                                    // (the cell inset by half a texel), em from the pen
} bmf_pak_glyph;

// A kerning pair: pair = left glyph index << 16 | right glyph index (indices into the font's
// glyph array), sorted ascending; value = advance adjustment in em (negative: closer).
typedef struct bmf_pak_kerning {
    u32 pair;
    f32 value;
} bmf_pak_kerning;
BMF_STATIC_ASSERT(sizeof(bmf_pak_glyph) == 36 && sizeof(bmf_pak_kerning) == 8, "pak font layout");

typedef struct bmf_pak_header {
    u32 magic;
    u32 version;
    u32 entry_count;
    u32 page_count;
    u64 file_size;
    u64 content_hash;           // see the file comment
    u64 input_hash;             // the baker's hash of its inputs (incremental bakes; not checked at run time)
    u8 reserved[24];            // zero
} bmf_pak_header;

typedef struct bmf_pak_entry {
    u32 id;
    u32 type;                   // bmf_pak_type
    u64 offset;                 // blob offset from the start of the file (64-byte aligned), 0 without a blob
    u64 size;                   // blob bytes, 0 without a blob
    union {
        struct { u32 width, height; } page;                          // RGBA8, width * height * 4 bytes
        struct { u32 page, x, y, width, height; } texture;           // pixel rect in page `page` (index), without the border
        struct { u32 frame_count, channel_count, sample_rate; } sound;   // channel_count 1 or 2, sample_rate 48000 (sounds and music)
        // Fonts: the atlas scale (pixels per em of the font's pages) and the distance range in
        // atlas pixels (a channel stores 0.5 + distance / range); vertical metrics in em (hhea:
        // ascent above the baseline, descent below it (negative), the gap between lines; the cap
        // height from 'H'). Blob size = glyph_count * 36 + kerning_count * 8.
        struct { u32 glyph_count, kerning_count; f32 pixels_per_em, distance_range, ascent, descent, line_gap, cap_height; } font;
        u32 words[10];
    } params;
} bmf_pak_entry;

BMF_STATIC_ASSERT(sizeof(bmf_pak_header) == 64 && sizeof(bmf_pak_entry) == 64, "pak layout");

#endif // BMF_ASSET_PAK_H
