// pak.h: the pak file format (SPEC §14.3, task 1B-31). Written by the baker (tools/bake/bake.c),
// read by the runtime loader (1B-32), which does no decoding or parsing beyond this table.
// Engine side, not in bmf.h: games use the generated assets.h ids.
//
// Layout (little-endian):
//   bmf_pak_header (64 bytes)
//   entry_count x bmf_pak_entry (64 bytes each): the assets in id order (1, 2, ...), then the
//     atlas pages (ids BMF_PAK_PAGE_ID_BASE + page index)
//   blobs, each at a 64-byte-aligned offset, zero padding in between: atlas pages as RGBA8
//     (rows top to bottom, straight alpha), sounds as interleaved PCM16 at 48 kHz
// content_hash = bmf_hash(file bytes [sizeof(bmf_pak_header), file_size), seed 0); the same
// inputs give the same bytes (no timestamps, no paths, no build ids).
#ifndef BMF_ASSET_PAK_H
#define BMF_ASSET_PAK_H

#include "../bmf.h"

enum {
    BMF_PAK_MAGIC = 0x50464D42,          // "BMFP" in file byte order
    BMF_PAK_VERSION = 2,   // 2: atlas pages hold premultiplied alpha (1B-61)
    BMF_PAK_ALIGN = 64,                  // blob alignment
    BMF_PAK_PAGE_ID_BASE = 0x00010000,   // atlas page ids (never asset ids: assets.h ids are < 65536)
};

typedef enum bmf_pak_type {
    BMF_PAK_TYPE_PAGE = 1,      // atlas page: params.page
    BMF_PAK_TYPE_TEXTURE = 2,   // an image packed into a page: params.texture (no blob of its own)
    BMF_PAK_TYPE_SOUND = 3,     // assets/sfx: params.sound
    BMF_PAK_TYPE_MUSIC = 4,     // assets/music: params.sound (streaming is Phase 2; stored like sounds)
} bmf_pak_type;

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
        struct { u32 frame_count, channel_count, sample_rate; } sound;   // channel_count 1 or 2, sample_rate 48000
        u32 words[10];
    } params;
} bmf_pak_entry;

BMF_STATIC_ASSERT(sizeof(bmf_pak_header) == 64 && sizeof(bmf_pak_entry) == 64, "pak layout");

#endif // BMF_ASSET_PAK_H
