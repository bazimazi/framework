// base_inflate.h: DEFLATE decompression (RFC 1951) and the zlib wrapper (RFC 1950), task 1B-30.
// Tools only (the baker, the test runner): the runtime never decompresses; pak blobs are stored
// ready to use (SPEC §14.3). Implemented from the RFCs: stored, fixed-Huffman and
// dynamic-Huffman blocks, a 10-bit first-level lookup per Huffman table with a canonical
// bit-by-bit decode for longer codes.
//
// Both functions are pure (no allocation, no platform calls): any thread. They never read
// before `src` or past src + src_size and never write past dst + dst_capacity, whatever the
// input: corrupt data is an error, never a crash.
#ifndef BMF_BASE_INFLATE_H
#define BMF_BASE_INFLATE_H

#include "../bmf.h"

// Decompresses the raw DEFLATE stream at src[0..src_size) into dst[0..dst_capacity).
// On BMF_OK: *out_size = bytes written, *src_used = bytes of src the stream occupied (up to the
// byte holding its last bit). Errors: BMF_ERR_INVALID (corrupt or truncated stream: a reserved
// block type, LEN/NLEN mismatch, an over-subscribed or unusable Huffman code, a code that is
// not in the table, a length or distance symbol out of range, a distance before the start of
// the output, input ending before the final block), BMF_ERR_RANGE (the output does not fit).
// On an error the output contents are undefined. O(src_size + output).
bmf_err bmf_inflate(const u8* src, i64 src_size, u8* dst, i64 dst_capacity, i64* out_size, i64* src_used);

// Decompresses a zlib stream (2-byte header, DEFLATE data, big-endian Adler-32 of the output)
// that fills src[0..src_size) exactly, apart from trailing bytes after the checksum, which are
// ignored. Errors as bmf_inflate, plus BMF_ERR_INVALID for a bad header (method other than 8,
// window over 32 KiB, failing header check) or checksum, and BMF_ERR_UNSUPPORTED for a preset
// dictionary. O(src_size + output).
bmf_err bmf_zlib_inflate(const u8* src, i64 src_size, u8* dst, i64 dst_capacity, i64* out_size);

#endif // BMF_BASE_INFLATE_H
