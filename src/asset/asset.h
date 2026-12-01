// asset.h: the runtime pak loader (task 1B-32, SPEC §14.3), engine side. Games use asset ids
// through bmf.h: sound ids with bmf_sfx_play, texture ids with bmf_draw_sprite and
// bmf_sprite_size (task 1B-61, implemented in asset.c on top of bmf_asset_sprite).
//
// One pak per process. bmf_core_run opens <exe folder>/game.pak when it exists (memory-mapped;
// the web build will hand over a fetched buffer with bmf_asset_open_memory), creates one GPU
// texture per atlas page and binds every sound to its id (bmf_core_sound_set), so
// bmf_sfx_play(cx, BMF_ASSET_SFX_X, ...) plays the baked sound. Nothing is decoded: blobs are
// used in place. A pak that fails validation is not opened and the run stops with the error.
//
// Validation (bmf_asset_validate), in this order, each failure a one-line message naming the
// entry and the rule: size and header (magic, version, file size, entry and page counts),
// every entry (type; ids 1..n for assets in order, then pages BMF_PAK_PAGE_ID_BASE + i; blob
// offset 64-byte aligned, after the table and inside the file; sizes matching the parameters;
// page sizes 1..BMF_GPU_MAX_TEXTURE_SIZE; texture rects inside their page; sounds mono or stereo
// at 48 kHz with ids below BMF_CORE_MAX_SOUNDS), then the content hash. Never reads outside
// data[0..size).
#ifndef BMF_ASSET_ASSET_H
#define BMF_ASSET_ASSET_H

#include "../bmf.h"
#include "pak.h"
#include "../gpu/gpu.h"
#include "../audio/mixer.h"

enum {
    BMF_ASSET_MAX_PAGES = 256,     // atlas pages (GPU textures) per pak
    BMF_ASSET_ERROR_MAX = 256,     // error messages
};

// Checks a whole pak (see the file comment). Returns BMF_OK, or BMF_ERR_INVALID with the reason
// in error[0..error_capacity) (BMF_ERR_UNSUPPORTED for another format version). Pure: any thread.
// O(entries + size) (the content hash reads every byte).
bmf_err bmf_asset_validate(const u8* data, i64 size, char* error, i32 error_capacity);

// Opens a validated pak that stays at data[0..size) until bmf_asset_close (no copy): creates the
// page textures when `create_textures` (needs the GPU, any backend) and binds every sound and
// music entry to its id. Closes the current pak first. Errors: those of bmf_asset_validate,
// BMF_ERR_RANGE (more than BMF_ASSET_MAX_PAGES pages). Main thread. O(size) plus texture uploads.
bmf_err bmf_asset_open_memory(const u8* data, i64 size, b32 create_textures, char* error, i32 error_capacity);

// bmf_asset_open_memory over a read-only mapping of `path` (kept until bmf_asset_close). Errors:
// BMF_ERR_NOT_FOUND / BMF_ERR_IO from the mapping, then those of bmf_asset_open_memory. The
// message starts with the path. Main thread.
bmf_err bmf_asset_open_file(const char* path, b32 create_textures, char* error, i32 error_capacity);

// Unbinds the sounds, destroys the page textures and releases the mapping. Voices that may still
// play a pak sound must be stopped first (bmf_core_run closes the audio stream before). Safe when
// nothing is open. Main thread. O(entries).
void bmf_asset_close(void);

// Number of asset entries (ids 1..count) of the open pak; 0 when none is open. O(1).
i32 bmf_asset_count(void);

typedef struct bmf_asset_sprite_info {
    bmf_gpu_texture texture;   // the atlas page (0 when the pak was opened without textures)
    bmf_rect uv;               // the image in the page, texture coordinates (y down)
    i32 page;                  // page index
    i32 x, y, width, height;   // the image in the page, pixels
} bmf_asset_sprite_info;

// The sprite of texture asset `id`. Returns 0 (and leaves *out unchanged) when `id` is not a
// texture of the open pak. O(1).
b32 bmf_asset_sprite(u32 id, bmf_asset_sprite_info* out);

// The PCM16 48 kHz samples of sound or music asset `id`, pointing into the pak. Returns 0 when
// `id` is not a sound or music of the open pak. O(1).
b32 bmf_asset_sound(u32 id, bmf_mixer_sound* out);

#endif // BMF_ASSET_ASSET_H
