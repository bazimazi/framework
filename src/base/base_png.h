// base_png.h: PNG encoding and decoding of stored-deflate PNGs (task 1A-32; compressed writing 2-12).
//
// The writers make 8-bit RGBA, non-interlaced PNGs. bmf_png_write compresses (per-row filter by
// the minimum sum of absolute differences, greedy LZ77 with hash chains, one fixed-Huffman
// deflate block; deterministic: the same pixels give the same bytes on every target; falls back
// to stored when that is smaller): golden images. bmf_png_write_fast (task 2-06) trades size for
// speed (fixed row filters, one match candidate, the same block format; also deterministic): the
// protocol's `shot`. bmf_png_write_stored uses only stored (raw) deflate blocks with filter 0, the
// format bmf_png_read_stored reads. CRC-32 per chunk, Adler-32 over the filtered data.
// Compressed PNGs are read with the tools' full decoder (tools/bake/png.h, base_inflate.h).
// The reader accepts exactly the PNGs whose IDAT data is stored deflate: 8-bit RGBA or RGB,
// non-interlaced, any row filter (0..4). Compressed PNGs are BMF_ERR_UNSUPPORTED until the full
// inflate of task 1B-30. Golden-image comparisons (1A-41) read what the writer wrote.
//
// Pixels are RGBA, 4 bytes each, rows top to bottom, no padding. Both directions are pure functions
// (no allocation, no platform calls): any thread.
#ifndef BMF_BASE_PNG_H
#define BMF_BASE_PNG_H

#include "../bmf.h"

enum { BMF_PNG_MAX_DIMENSION = 16384 };   // width and height limit of both directions

// The buffer bmf_png_write needs for width x height (1..BMF_PNG_MAX_DIMENSION each): room for the
// result (at most the stored size) plus the filtered rows it compresses from. O(1).
i64 bmf_png_write_size(i32 width, i32 height);

// Encodes `rgba` (width * height * 4 bytes) as a compressed PNG at the start of `out`, using the
// rest of it as scratch; `out_capacity` >= bmf_png_write_size (asserted). Returns the PNG's size
// (<= bmf_png_write_stored_size). Main thread (static hash chains). O(pixels x 48) at most.
i64 bmf_png_write(const u8* rgba, i32 width, i32 height, u8* out, i64 out_capacity);

// Like bmf_png_write (same buffer size, result <= bmf_png_write_stored_size), faster and larger:
// Up row filters (Sub on the first row), one candidate per 4-byte hash, greedy matches. A
// 1280x720 game shot (four games): 6..18 ms instead of 85..233 ms in a debug build (-O0 + UBSan),
// 1.2..5.3 ms instead of 14..51 ms in release, 1.05x..1.54x the size (stored: 11 and 6 ms, 3.7 MB).
// Main thread (static hash table). O(pixels).
i64 bmf_png_write_fast(const u8* rgba, i32 width, i32 height, u8* out, i64 out_capacity);

// Exact size of the stored-deflate PNG bmf_png_write_stored makes. O(1).
i64 bmf_png_write_stored_size(i32 width, i32 height);

// Encodes `rgba` with stored deflate blocks into out[0..bmf_png_write_stored_size) (asserted
// capacity). Returns that size. Any thread. O(pixels).
i64 bmf_png_write_stored(const u8* rgba, i32 width, i32 height, u8* out, i64 out_capacity);

// Reads width and height from a PNG's IHDR (signature and IHDR CRC checked). BMF_ERR_INVALID when
// it is not a PNG. O(1).
bmf_err bmf_png_info(const u8* data, i64 size, i32* width, i32* height);

// Decodes a stored-deflate PNG into out_rgba (width * height * 4 bytes; RGB gets alpha 255).
// Checks every chunk CRC, the zlib header, every stored block's LEN/NLEN, the Adler-32 and the
// filter types. Errors: BMF_ERR_INVALID (corrupt or truncated), BMF_ERR_UNSUPPORTED (compressed
// deflate blocks, interlace, a bit depth or color type other than 8-bit RGBA/RGB), BMF_ERR_RANGE
// (out_capacity too small). O(pixels).
bmf_err bmf_png_read_stored(const u8* data, i64 size, u8* out_rgba, i64 out_capacity, i32* width, i32* height);

#endif // BMF_BASE_PNG_H
