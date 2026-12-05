// base_png_write.c: PNG encoder (task 1A-32; compressed since 2-12, fast since 2-06). Contract in
// base_png.h.
//
// bmf_png_write: per row the filter (0..4) with the smallest sum of |filtered byte| (as signed),
// the filtered rows in the caller's scratch (the tail of `out`), then one fixed-Huffman deflate
// block: greedy LZ77 over a 32 KiB window with 3-byte hash chains (at most PNG_CHAIN_MAX links
// followed, the longest match wins, the nearest on a tie; inside a match longer than 16 bytes only
// its first 8 and last 2 positions enter the chains). Every choice is a pure function of
// the pixels, so the bytes are the same on every target. When the result would not be smaller
// than the stored encoding, the stored encoding is written instead. Golden PNGs are these bytes:
// any change here changes the bytes of every golden re-recorded afterwards (`png.compressed` pins
// them).
// bmf_png_write_fast (task 2-06, debug shots): filter Up on every row (Sub on the first), computed
// 8 bytes at a time; LZ77 with one candidate per 4-byte hash (no chains), matches compared 8 bytes
// at a time, only a match's last position hashed; codes from tables; the same fixed-Huffman block.
// 10x..14x faster than bmf_png_write in a debug build (-O0) and 9x..11x in release, 1.05x..1.54x its
// size (four 1280x720 game shots; numbers in base_png.h).
// bmf_png_write_stored: the stored-deflate encoding (no compression; the stored reader's format).

enum {
    PNG_STORED_BLOCK_MAX = 65535,   // deflate stored block payload limit
    PNG_WINDOW = 32768,             // deflate distance limit
    PNG_HASH_BITS = 15,
    PNG_CHAIN_MAX = 48,             // hash chain links followed per position
    PNG_MATCH_MIN = 3,
    PNG_MATCH_MAX = 258,
};

static const u8 PNG_SIGNATURE[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };

static void png_put_u32_be(u8* p, u32 v) {
    p[0] = (u8)(v >> 24);
    p[1] = (u8)(v >> 16);
    p[2] = (u8)(v >> 8);
    p[3] = (u8)v;
}

// Bytes of the filtered image data (one filter byte per row) and of its stored zlib stream.
static i64 png_raw_size(i32 width, i32 height) { return (i64)height * (1 + (i64)width * 4); }

static i64 png_zlib_size(i64 raw) {
    i64 blocks = raw == 0 ? 1 : (raw + PNG_STORED_BLOCK_MAX - 1) / PNG_STORED_BLOCK_MAX;
    return 2 + raw + 5 * blocks + 4;   // header, data, per-block headers, Adler-32
}

i64 bmf_png_write_stored_size(i32 width, i32 height) {
    BMF_ASSERT(width >= 1 && height >= 1 && width <= BMF_PNG_MAX_DIMENSION && height <= BMF_PNG_MAX_DIMENSION);
    return 8 + (12 + 13) + (12 + png_zlib_size(png_raw_size(width, height))) + 12;
}

i64 bmf_png_write_size(i32 width, i32 height) {
    return bmf_png_write_stored_size(width, height) + png_raw_size(width, height);   // the result, then the filtered rows
}

// Signature and IHDR (width, height, bit depth 8, color type 6 RGBA, no interlace); returns the
// bytes written (33).
static i64 png_put_header(u8* p, i32 width, i32 height) {
    bmf_memcpy(p, PNG_SIGNATURE, 8);
    p += 8;
    png_put_u32_be(p, 13);
    bmf_memcpy(p + 4, "IHDR", 4);
    png_put_u32_be(p + 8, (u32)width);
    png_put_u32_be(p + 12, (u32)height);
    p[16] = 8; p[17] = 6; p[18] = 0; p[19] = 0; p[20] = 0;
    png_put_u32_be(p + 21, bmf_crc32(0, p + 4, 17));
    return 33;
}

static void png_put_iend(u8* p) {
    png_put_u32_be(p, 0);
    bmf_memcpy(p + 4, "IEND", 4);
    png_put_u32_be(p + 8, bmf_crc32(0, p + 4, 4));
}

i64 bmf_png_write_stored(const u8* rgba, i32 width, i32 height, u8* out, i64 out_capacity) {
    i64 total = bmf_png_write_stored_size(width, height);
    BMF_ASSERT(rgba && out && out_capacity >= total);
    u8* p = out + png_put_header(out, width, height);

    // IDAT: one chunk holding the whole zlib stream.
    i64 raw = png_raw_size(width, height);
    i64 zlib = png_zlib_size(raw);
    BMF_ASSERT(zlib <= 0x7FFFFFFF);   // PNG chunk length limit (2^31 - 1)
    png_put_u32_be(p, (u32)zlib);
    bmf_memcpy(p + 4, "IDAT", 4);
    u8* chunk_type = p + 4;
    u8* z = p + 8;
    z[0] = 0x78;   // CMF: deflate, 32 KiB window
    z[1] = 0x01;   // FLG: no dictionary, level 0; (0x78 * 256 + 0x01) % 31 == 0
    z += 2;
    // Stored blocks over the filtered rows, written row by row as the block boundaries fall.
    i64 row_bytes = 1 + (i64)width * 4;
    i64 block_left = 0;   // payload bytes still to come in the current block
    i64 remaining = raw;
    u32 adler = 1;
    for (i32 y = 0; y < height; y++) {
        const u8* row = rgba + (i64)y * width * 4;
        for (i64 i = 0; i < row_bytes;) {
            if (block_left == 0) {
                i64 length = remaining < PNG_STORED_BLOCK_MAX ? remaining : PNG_STORED_BLOCK_MAX;
                z[0] = remaining <= PNG_STORED_BLOCK_MAX ? 1 : 0;   // BFINAL, BTYPE 00 (stored)
                z[1] = (u8)length; z[2] = (u8)(length >> 8);
                z[3] = (u8)~length; z[4] = (u8)(~length >> 8);
                z += 5;
                block_left = length;
            }
            i64 take = row_bytes - i < block_left ? row_bytes - i : block_left;
            if (i == 0) {   // the filter byte (0 = none) leads the row
                z[0] = 0;
                adler = bmf_adler32(adler, z, 1);
                z++; i++; take--; block_left--; remaining--;
                if (take == 0) continue;
            }
            const u8* src = row + (i - 1);
            bmf_memcpy(z, src, take);
            adler = bmf_adler32(adler, z, take);
            z += take; i += take; block_left -= take; remaining -= take;
        }
    }
    png_put_u32_be(z, adler);
    z += 4;
    BMF_ASSERT(z - (p + 8) == zlib);
    png_put_u32_be(z, bmf_crc32(0, chunk_type, 4 + zlib));
    p = z + 4;
    png_put_iend(p);
    p += 12;
    BMF_ASSERT(p - out == total);
    return total;
}

// ---------------------------------------------------------------- compressed
// LSB-first bit writer (deflate bit order) that stops writing at `end` and reports overflow.
typedef struct png_bits {
    u8* at;
    u8* end;
    u64 buffer;
    i32 count;
    b32 overflow;
} png_bits;

static inline void png_bits_put(png_bits* b, u32 value, i32 bits) {
    b->buffer |= (u64)value << b->count;
    b->count += bits;
    while (b->count >= 8) {
        if (b->at < b->end) *b->at++ = (u8)b->buffer;
        else b->overflow = 1;
        b->buffer >>= 8;
        b->count -= 8;
    }
}

// A Huffman code of `length` bits, reversed: codes go most significant bit first into the stream.
static u32 png_reverse(u32 code, i32 length) {
    u32 reversed = 0;
    for (i32 i = 0; i < length; i++) reversed |= ((code >> i) & 1u) << (length - 1 - i);
    return reversed;
}

static const u16 PNG_LENGTH_BASE[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const u8 PNG_LENGTH_EXTRA[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const u16 PNG_DISTANCE_BASE[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073,
                                           4097, 6145, 8193, 12289, 16385, 24577 };
static const u8 PNG_DISTANCE_EXTRA[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

// Fixed Huffman codes (RFC 1951 3.2.6), reversed once: literal/length symbols 0..287 and the
// 5-bit distance codes 0..29. Plus lookups from a match length (3..258) to its length code (0..28)
// and from a distance to its distance code: distances 1..256 at [d - 1], 257..32768 at
// [256 + ((d - 1) >> 7)] (every code above 15 covers whole multiples of 128).
static u16 png_literal_code[288];
static u8 png_literal_bits[288];
static u8 png_distance_code[30];
static u8 png_length_to_code[259];
static u8 png_distance_to_code[512];

static void png_codes_make(void) {
    if (png_literal_bits[0]) return;
    for (u32 symbol = 0; symbol < 288; symbol++) {
        u32 code = symbol < 144 ? 0x30 + symbol : symbol < 256 ? 0x190 + (symbol - 144) : symbol < 280 ? symbol - 256 : 0xC0 + (symbol - 280);
        i32 bits = symbol < 144 ? 8 : symbol < 256 ? 9 : symbol < 280 ? 7 : 8;
        png_literal_code[symbol] = (u16)png_reverse(code, bits);
        png_literal_bits[symbol] = (u8)bits;
    }
    for (u32 d = 0; d < 30; d++) png_distance_code[d] = (u8)png_reverse(d, 5);
    for (i32 l = 0; l < 29; l++) {   // length 258 has its own code (28), not code 27's last extra value
        i32 last = l == 28 ? 258 : l == 27 ? 257 : PNG_LENGTH_BASE[l + 1] - 1;
        for (i32 length = PNG_LENGTH_BASE[l]; length <= last; length++) png_length_to_code[length] = (u8)l;
    }
    for (i32 d = 0; d < 30; d++) {
        i32 last = d == 29 ? PNG_WINDOW : PNG_DISTANCE_BASE[d + 1] - 1;
        for (i32 distance = PNG_DISTANCE_BASE[d]; distance <= last; distance++)
            png_distance_to_code[distance <= 256 ? distance - 1 : 256 + ((distance - 1) >> 7)] = (u8)d;
    }
}

static inline void png_put_literal(png_bits* b, u32 symbol) { png_bits_put(b, png_literal_code[symbol], png_literal_bits[symbol]); }

static void png_put_match(png_bits* b, i32 length, i32 distance) {
    i32 l = png_length_to_code[length];
    png_put_literal(b, 257u + (u32)l);
    if (PNG_LENGTH_EXTRA[l]) png_bits_put(b, (u32)(length - PNG_LENGTH_BASE[l]), PNG_LENGTH_EXTRA[l]);
    i32 d = png_distance_to_code[distance <= 256 ? distance - 1 : 256 + ((distance - 1) >> 7)];
    png_bits_put(b, png_distance_code[d], 5);
    if (PNG_DISTANCE_EXTRA[d]) png_bits_put(b, (u32)(distance - PNG_DISTANCE_BASE[d]), PNG_DISTANCE_EXTRA[d]);
}

// Hash chains (static: no allocation in the runtime, R4; main thread). head: last position + 1 of
// each 3-byte hash; prev: the previous position + 1 with the same hash, per window slot.
static u32 png_head[1 << PNG_HASH_BITS];
static u32 png_prev[PNG_WINDOW];

static inline u32 png_hash3(const u8* p) { return (((u32)p[0] << 16 | (u32)p[1] << 8 | p[2]) * 2654435761u) >> (32 - PNG_HASH_BITS); }

static inline u8 png_paeth_predict(u8 a, u8 b, u8 c) {
    i32 p = (i32)a + (i32)b - (i32)c;
    i32 pa = p > a ? p - a : a - p, pb = p > b ? p - b : b - p, pc = p > c ? p - c : c - p;
    if (pa <= pb && pa <= pc) return a;
    return pb <= pc ? b : c;
}

i64 bmf_png_write(const u8* rgba, i32 width, i32 height, u8* out, i64 out_capacity) {
    i64 stored = bmf_png_write_stored_size(width, height);
    i64 raw = png_raw_size(width, height);
    BMF_ASSERT(rgba && out && out_capacity >= stored + raw);
    BMF_ASSERT(stored <= 0x7FFFFFFF);

    // Filtered rows in the scratch after the result's space.
    u8* filtered = out + stored;
    i64 stride = (i64)width * 4;
    static const u8 zero_row[4 * BMF_PNG_MAX_DIMENSION];
    for (i32 y = 0; y < height; y++) {
        const u8* row = rgba + y * stride;
        const u8* up = y > 0 ? row - stride : zero_row;
        u8* dst = filtered + y * (1 + stride);
        // One pass scores the five filters by the sum of |filtered byte as signed|; the best
        // (ties: the lowest type) is then written.
        u64 sums[5] = { 0, 0, 0, 0, 0 };
        for (i64 i = 0; i < stride; i++) {
            u8 x = row[i], a = i >= 4 ? row[i - 4] : 0, b = up[i], c = i >= 4 ? up[i - 4] : 0;
            u8 v0 = x, v1 = (u8)(x - a), v2 = (u8)(x - b), v3 = (u8)(x - (u8)(((u32)a + b) >> 1)), v4 = (u8)(x - png_paeth_predict(a, b, c));
            sums[0] += v0 < 128 ? v0 : 256u - v0;
            sums[1] += v1 < 128 ? v1 : 256u - v1;
            sums[2] += v2 < 128 ? v2 : 256u - v2;
            sums[3] += v3 < 128 ? v3 : 256u - v3;
            sums[4] += v4 < 128 ? v4 : 256u - v4;
        }
        u8 best = 0;
        for (u8 f = 1; f <= 4; f++) if (sums[f] < sums[best]) best = f;
        dst[0] = best;
        u8* v = dst + 1;
        for (i64 i = 0; i < 4; i++) v[i] = best <= 1 ? row[i] : best == 3 ? (u8)(row[i] - (up[i] >> 1)) : (u8)(row[i] - up[i]);
        if (best == 0) for (i64 i = 4; i < stride; i++) v[i] = row[i];
        else if (best == 1) for (i64 i = 4; i < stride; i++) v[i] = (u8)(row[i] - row[i - 4]);
        else if (best == 2) for (i64 i = 4; i < stride; i++) v[i] = (u8)(row[i] - up[i]);
        else if (best == 3) for (i64 i = 4; i < stride; i++) v[i] = (u8)(row[i] - (u8)(((u32)row[i - 4] + up[i]) >> 1));
        else for (i64 i = 4; i < stride; i++) v[i] = (u8)(row[i] - png_paeth_predict(row[i - 4], up[i], up[i - 4]));
    }

    // The zlib stream: header, one final fixed-Huffman block, Adler-32.
    u8* p = out + png_put_header(out, width, height);
    u8* idat = p;
    png_codes_make();
    png_bits bits = { p + 8, out + stored - 4 - 12 - 4, 0, 0, 0 };   // room for Adler-32, IDAT CRC and IEND
    png_bits_put(&bits, 0x78, 8);
    png_bits_put(&bits, 0x01, 8);
    png_bits_put(&bits, 1, 1);   // BFINAL
    png_bits_put(&bits, 1, 2);   // BTYPE 01: fixed Huffman
    bmf_memset(png_head, 0, sizeof png_head);
    for (i64 i = 0; i < raw && !bits.overflow;) {
        i32 best_length = 0, best_distance = 0;
        if (i + PNG_MATCH_MIN <= raw) {
            u32 h = png_hash3(filtered + i);
            i64 limit = raw - i < PNG_MATCH_MAX ? raw - i : PNG_MATCH_MAX;
            u32 candidate = png_head[h];
            for (i32 chain = 0; candidate && chain < PNG_CHAIN_MAX; chain++) {
                i64 at = (i64)candidate - 1;
                if (i - at > PNG_WINDOW) break;
                if (filtered[at + best_length] == filtered[i + best_length]) {
                    i32 length = 0;
                    while (length < limit && filtered[at + length] == filtered[i + length]) length++;
                    if (length > best_length) { best_length = length; best_distance = (i32)(i - at); }
                    if (length == limit) break;
                }
                u32 next = png_prev[at & (PNG_WINDOW - 1)];
                if (next == 0 || (i64)next - 1 >= at) break;   // the slot was reused by a newer position
                candidate = next;
            }
        }
        i32 step = best_length >= PNG_MATCH_MIN ? best_length : 1;
        if (step > 1) png_put_match(&bits, best_length, best_distance);
        else png_put_literal(&bits, filtered[i]);
        for (i32 k = 0; k < step; k++, i++) {   // positions join their chain; inside a long match only its
            if (i + PNG_MATCH_MIN > raw) continue;   // first 8 and last 2 (flat images: most bytes are in long matches)
            if (step > 16 && k >= 8 && k < step - 2) continue;
            u32 h = png_hash3(filtered + i);
            png_prev[i & (PNG_WINDOW - 1)] = png_head[h];
            png_head[h] = (u32)(i + 1);
        }
    }
    png_put_literal(&bits, 256);   // end of block
    if (bits.count > 0) png_bits_put(&bits, 0, 8 - bits.count);
    if (bits.overflow) return bmf_png_write_stored(rgba, width, height, out, stored);   // incompressible: stored is smaller
    u8* z = bits.at;
    png_put_u32_be(z, bmf_adler32(1, filtered, raw));
    z += 4;
    i64 zlib = z - (idat + 8);
    png_put_u32_be(idat, (u32)zlib);
    bmf_memcpy(idat + 4, "IDAT", 4);
    png_put_u32_be(z, bmf_crc32(0, idat + 4, 4 + zlib));
    z += 4;
    png_put_iend(z);
    return (z + 12) - out;
}

// ---------------------------------------------------------------- fast (task 2-06)
// One candidate per 4-byte hash: the last position + 1 with that hash (static, main thread).
static u32 png_fast_head[1 << 16];

i64 bmf_png_write_fast(const u8* rgba, i32 width, i32 height, u8* out, i64 out_capacity) {
    i64 stored = bmf_png_write_stored_size(width, height);
    i64 raw = png_raw_size(width, height);
    BMF_ASSERT(rgba && out && out_capacity >= stored + raw);
    BMF_ASSERT(stored <= 0x7FFFFFFF);

    // Filtered rows in the scratch after the result's space: Up (x - above), Sub (x - left) on the
    // first row. 8 bytes at a time with a byte-wise subtraction that keeps borrows inside each
    // byte: ((x | H) - (y & ~H)) ^ ((x ^ ~y) & H), H = 0x80 in every byte.
    u8* filtered = out + stored;
    i64 stride = (i64)width * 4;
    const u64 high = 0x8080808080808080ull;
    for (i32 y = 0; y < height; y++) {
        const u8* row = rgba + y * stride;
        u8* dst = filtered + y * (1 + stride);
        const u8* predictor = y > 0 ? row - stride : row - 4;   // Sub reads predictor[i] = row[i - 4] for i >= 4
        dst[0] = y > 0 ? 2 : 1;
        u8* v = dst + 1;
        i64 i = 0;
        if (y == 0) for (; i < 4; i++) v[i] = row[i];
        for (; i + 8 <= stride; i += 8) {
            u64 x, p;
            __builtin_memcpy(&x, row + i, 8);
            __builtin_memcpy(&p, predictor + i, 8);
            u64 d = ((x | high) - (p & ~high)) ^ ((x ^ ~p) & high);
            __builtin_memcpy(v + i, &d, 8);
        }
        for (; i < stride; i++) v[i] = (u8)(row[i] - predictor[i]);
    }

    // The zlib stream: header, one final fixed-Huffman block, Adler-32. Bits gather in a 64-bit
    // buffer and leave 32 at a time; `end` keeps room for one more step (at most 8 bytes), the
    // last flush (8), the Adler-32, the IDAT CRC and IEND, so the result always ends inside
    // out[0..stored) and passing `end` means the stored encoding is about as small.
    u8* p = out + png_put_header(out, width, height);
    u8* idat = p;
    png_codes_make();
    u8* at = p + 8;
    u8* end = out + stored - 8 - 8 - 4 - 4 - 12;
    u64 buffer = 0x78u | 0x01u << 8 | 1u << 16 | 1u << 17;   // CMF, FLG, BFINAL, BTYPE 01 (fixed Huffman)
    i32 count = 19;
    bmf_memset(png_fast_head, 0, sizeof png_fast_head);
    for (i64 i = 0; i < raw;) {
        if (at >= end) return bmf_png_write_stored(rgba, width, height, out, stored);   // incompressible
        i64 length = 0, distance = 0;
        if (i + 4 <= raw) {
            u32 v;
            __builtin_memcpy(&v, filtered + i, 4);
            u32 h = (v * 2654435761u) >> 16;
            u32 candidate = png_fast_head[h];
            png_fast_head[h] = (u32)(i + 1);
            i64 from = (i64)candidate - 1;
            u32 w = ~v;
            if (candidate && i - from <= PNG_WINDOW) __builtin_memcpy(&w, filtered + from, 4);
            if (w == v) {   // a match of at least 4 bytes
                i64 limit = raw - i < PNG_MATCH_MAX ? raw - i : PNG_MATCH_MAX;
                length = 4;
                b32 differs = 0;
                while (!differs && length + 8 <= limit) {
                    u64 a, b;
                    __builtin_memcpy(&a, filtered + from + length, 8);
                    __builtin_memcpy(&b, filtered + i + length, 8);
                    if (a != b) { length += __builtin_ctzll(a ^ b) >> 3; differs = 1; }
                    else length += 8;
                }
                while (!differs && length < limit && filtered[from + length] == filtered[i + length]) length++;
                distance = i - from;
            }
        }
        // A literal (8 or 9 bits), or a match: length code (7 or 8) + extra (0..5), a flush, distance
        // code (5) + extra (0..13). The buffer holds at most 31 + 18 bits before the flush below.
        if (length) {
            i32 l = png_length_to_code[length];
            i32 d = png_distance_to_code[distance <= 256 ? distance - 1 : 256 + ((distance - 1) >> 7)];
            buffer |= (u64)png_literal_code[257 + l] << count;
            count += png_literal_bits[257 + l];
            buffer |= (u64)(length - PNG_LENGTH_BASE[l]) << count;
            count += PNG_LENGTH_EXTRA[l];
            if (count >= 32) { u32 word = (u32)buffer; __builtin_memcpy(at, &word, 4); at += 4; buffer >>= 32; count -= 32; }
            buffer |= (u64)png_distance_code[d] << count;
            count += 5;
            buffer |= (u64)(distance - PNG_DISTANCE_BASE[d]) << count;
            count += PNG_DISTANCE_EXTRA[d];
            // The match's last position joins the table (the others are skipped: speed over size).
            if (i + length + 3 <= raw) {
                u32 x;
                __builtin_memcpy(&x, filtered + i + length - 1, 4);
                png_fast_head[(x * 2654435761u) >> 16] = (u32)(i + length);
            }
            i += length;
        } else {
            buffer |= (u64)png_literal_code[filtered[i]] << count;
            count += png_literal_bits[filtered[i]];
            i++;
        }
        if (count >= 32) { u32 word = (u32)buffer; __builtin_memcpy(at, &word, 4); at += 4; buffer >>= 32; count -= 32; }
    }
    buffer |= (u64)png_literal_code[256] << count;   // end of block
    count += png_literal_bits[256];
    while (count > 0) { *at++ = (u8)buffer; buffer >>= 8; count -= 8; }
    u8* z = at;
    png_put_u32_be(z, bmf_adler32(1, filtered, raw));
    z += 4;
    i64 zlib = z - (idat + 8);
    png_put_u32_be(idat, (u32)zlib);
    bmf_memcpy(idat + 4, "IDAT", 4);
    png_put_u32_be(z, bmf_crc32(0, idat + 4, 4 + zlib));
    z += 4;
    png_put_iend(z);
    return (z + 12) - out;
}
