// texgen.h: procedural textures (SPEC §14.3, task 1B-33): the engine side. The image operations
// and bmf_tex_gen_atlas_add are public in bmf.h (task 1B-61); the core opens a batch around the
// game's init (bmf_core_start), ends it after, uploads its pages when the display opens and
// releases it before the next init.
//
// A texture is made at load time on the CPU: an RGBA8 image (straight alpha, rows top to bottom,
// like a decoded PNG) on an arena, painted by operations that each composite "over" what is
// there (an opaque operation replaces): value or gradient noise with fBm, linear and radial
// gradients, and anti-aliased SDF shapes (circle, rounded rectangle, star, regular polygon).
// The atlas then packs images into pages with the skyline packer the baker uses (same 1-pixel
// extrusion and 1-pixel transparent padding), uploads each page as one GPU texture, and gives
// each image a sprite under an id the caller chooses from BMF_TEX_GEN_ID_BASE (never an asset id).
//
// Determinism: only basic f32 operations, floor, sqrt and the exact bmf_sinf/bmf_cosf, so the
// same calls give the same bytes on every run and every target (goldens compare them). Textures
// are presentation data, never simulation state. Main thread (arenas, GPU).
#ifndef BMF_TEXGEN_H
#define BMF_TEXGEN_H

#include "../bmf.h"
#include "asset.h"

enum {
    BMF_TEX_GEN_MAX_PAGES = 16,
    BMF_TEX_GEN_BORDER = 2,             // per side: 1 extrusion + 1 transparent padding (as the baker)
    BMF_TEX_GEN_MAX_VERTICES = 64,      // star tips * 2, polygon sides
};

// bmf_tex_image, bmf_tex_gen_image, the noise, gradient and shape operations, bmf_tex_gen_atlas_add
// and the id constants are public: bmf.h (task 1B-61), where games make textures in init.


// ---------------------------------------------------------------- atlas
// Starts a batch: CPU pages of page_size x page_size pixels (64..BMF_GPU_MAX_TEXTURE_SIZE)
// are pushed on `arena` as needed (4 * page_size^2 bytes each) and must stay until
// bmf_tex_gen_atlas_end (and until the caller is done with bmf_tex_gen_atlas_page). Clears any
// earlier batch (its textures must be released first). Main thread. O(1).
void bmf_tex_gen_atlas_begin(bmf_arena* arena, i32 page_size);


// Ends the batch: pages are cut to their used height and, when `create_textures`, each becomes
// one sampled RGBA8 GPU texture (needs the GPU, any backend). Sprites are valid from here until
// bmf_tex_gen_atlas_release. O(page pixels) plus the uploads.
void bmf_tex_gen_atlas_end(b32 create_textures);

// After an end without textures: creates them now (the core ends the batch of init before the
// display opens). No-op when they exist or there is no ended batch. Needs the GPU. O(uploads).
void bmf_tex_gen_atlas_upload(void);

// Destroys the page textures but keeps the batch (sprites answer texture 0 until the next
// upload): before the GPU shuts down. Safe without textures. O(pages).
void bmf_tex_gen_atlas_unload(void);

// 1 while a batch is open (between begin and end). O(1).
b32 bmf_tex_gen_atlas_open(void);

// Destroys the page textures and forgets every sprite. Safe without a batch. O(pages).
void bmf_tex_gen_atlas_release(void);

// The sprite of generated id `id` after bmf_tex_gen_atlas_end: page texture (0 when ended without
// textures), page index, pixel rect (border excluded) and uv rect in its page. Returns 0 (and
// leaves *out unchanged) for an id that is not a sprite of the ended batch. O(1).
b32 bmf_tex_gen_sprite(u32 id, bmf_asset_sprite_info* out);

// Pages of the ended batch (0 before the first end). O(1).
i32 bmf_tex_gen_atlas_page_count(void);

// CPU pixels of page `page` (0..count-1) after bmf_tex_gen_atlas_end: width, height (the cut
// height) and RGBA8 rows, valid while the arena keeps them. For tests and tools. O(1).
const u8* bmf_tex_gen_atlas_page(i32 page, i32* out_width, i32* out_height);

#endif // BMF_TEXGEN_H
