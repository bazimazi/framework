// png.h: the baker's PNG decoder (task 1B-30), written from the PNG specification (ISO/IEC 15948,
// W3C PNG 2nd edition). Tools only (the baker, the test runner), like base_inflate.c, which
// it uses. The runtime's own PNG code (src/base/base_png.h) only writes and reads back its
// stored-deflate shots.
//
// Accepted: bit depth 8 in every color type (gray, RGB, palette, gray + alpha, RGBA), PLTE,
// tRNS (palette alpha, gray and RGB color keys), Adam7 interlace, all five row filters, IDAT
// split over any number of chunks, any DEFLATE block types. Every chunk CRC, the zlib header and
// Adler-32, the chunk order rules and the exact amount of image data are checked. Ancillary
// chunks other than tRNS are skipped (gAMA, sRGB, iCCP, text, ...: no color management).
#ifndef BMF_TOOLS_PNG_H
#define BMF_TOOLS_PNG_H

#include "../../src/bmf.h"
#include "../../src/base/base_png.h"
#include "../../src/base/base_inflate.h"

typedef struct bmf_png_image {
    u8* rgba;          // width * height * 4 bytes, rows top to bottom, straight (not premultiplied) alpha
    i32 width, height;
} bmf_png_image;

// Decodes the PNG at data[0..size) into RGBA8 pushed on `arena` (gray becomes R = G = B; color
// types without alpha get alpha 255 except pixels matching the tRNS color key, which get 0).
// Temporary buffers (the joined IDAT data, the filtered rows) are pushed on `arena` too and
// popped before returning; on an error the arena is back where it was and *out is zeroed.
// Errors: BMF_ERR_INVALID (not a PNG, bad CRC, broken chunk order or sizes, corrupt zlib data,
// too much or too little image data, an unknown filter type), BMF_ERR_UNSUPPORTED (a bit depth
// other than 8, an unknown critical chunk), BMF_ERR_RANGE (width or height over
// BMF_PNG_MAX_DIMENSION, or the arena cannot hold the buffers: checked before pushing, so a
// hostile header never exhausts the arena). Never reads outside data[0..size). Pure apart from
// the arena: any thread that owns it. O(size + pixels).
bmf_err bmf_png_decode(const u8* data, i64 size, bmf_arena* arena, bmf_png_image* out);

#endif // BMF_TOOLS_PNG_H
