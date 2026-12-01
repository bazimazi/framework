#include "base_inflate.h"
// base_inflate.c: DEFLATE (RFC 1951) and zlib (RFC 1950) decompression, task 1B-30. Contract in
// base_inflate.h. Tools only: the test runner includes this file (tools/test/test_main.c), the
// baker will too; the runtime unity build does not.
//
// Bits are read least significant first from a 64-bit buffer that is refilled to at least 57
// bits before each symbol, enough for the longest symbol (15-bit length code + 5 extra bits +
// 15-bit distance code + 13 extra bits = 48 bits). Bytes past the end of the input load as
// zeros; after every symbol the consumed bit count is compared with the input size, so a
// truncated stream is an error as soon as it uses a missing bit.
//
// Huffman tables: canonical codes from the code lengths (RFC 1951 3.2.2). Codes of up to 10 bits
// decode with one lookup in `fast` (indexed by the next 10 input bits, so it holds each code
// bit-reversed); longer codes, and codes missing from an incomplete set, take the canonical
// bit-by-bit decode over `count` and `symbol`, which also rejects a code that is not in the set.

enum {
    INFLATE_FAST_BITS = 10,
    INFLATE_MAX_BITS = 15,
    INFLATE_MAX_SYMBOLS = 288,   // literal/length alphabet incl. the two reserved codes 286, 287
};

typedef struct inflate_bits {
    const u8* src;
    i64 size;
    i64 pos;      // next byte to load into `bits` (may pass size: those bytes load as zeros)
    u64 bits;     // unread bits, least significant first
    i32 count;    // valid bits in `bits`
} inflate_bits;

typedef struct inflate_huffman {
    u16 fast[1 << INFLATE_FAST_BITS];   // (symbol << 4) | length for codes of <= 10 bits; 0: take the slow path
    u16 count[INFLATE_MAX_BITS + 1];    // number of codes of each length (count[0] unused)
    u16 symbol[INFLATE_MAX_SYMBOLS];    // symbols in canonical order: by length, then by symbol
} inflate_huffman;

static const u16 INFLATE_LENGTH_BASE[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31,
                                             35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const u8 INFLATE_LENGTH_EXTRA[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const u16 INFLATE_DISTANCE_BASE[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769,
                                               1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const u8 INFLATE_DISTANCE_EXTRA[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
static const u8 INFLATE_CODE_LENGTH_ORDER[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };

static inline void inflate_refill(inflate_bits* b) {
    while (b->count <= 56) {
        u64 byte = b->pos < b->size ? b->src[b->pos] : 0;
        b->pos++;
        b->bits |= byte << b->count;
        b->count += 8;
    }
}

// Takes n (0..32) bits; the caller refilled enough.
static inline u32 inflate_take(inflate_bits* b, i32 n) {
    u32 value = (u32)(b->bits & (((u64)1 << n) - 1));
    b->bits >>= n;
    b->count -= n;
    return value;
}

// 1 when the bits consumed so far go past the end of the input.
static inline b32 inflate_overrun(const inflate_bits* b) {
    return b->pos * 8 - b->count > b->size * 8;
}

// Builds the tables for code lengths lengths[0..n) (0 = symbol unused, else 1..15). Returns 0
// when the lengths are over-subscribed (more codes than the bit space allows). An incomplete set
// is accepted; its unused codes are rejected when decoded.
static b32 inflate_build(inflate_huffman* h, const u8* lengths, i32 n) {
    bmf_memset(h->count, 0, sizeof h->count);
    for (i32 i = 0; i < n; i++) h->count[lengths[i]]++;
    h->count[0] = 0;
    i32 left = 1;   // codes still available at the current length
    for (i32 length = 1; length <= INFLATE_MAX_BITS; length++) {
        left = 2 * left - h->count[length];
        if (left < 0) return 0;
    }
    u16 offset[INFLATE_MAX_BITS + 2];
    offset[1] = 0;
    for (i32 length = 1; length <= INFLATE_MAX_BITS; length++) offset[length + 1] = (u16)(offset[length] + h->count[length]);
    for (i32 i = 0; i < n; i++)
        if (lengths[i]) h->symbol[offset[lengths[i]]++] = (u16)i;
    bmf_memset(h->fast, 0, sizeof h->fast);
    u32 code = 0;
    i32 index = 0;
    for (i32 length = 1; length <= INFLATE_MAX_BITS; length++) {
        for (i32 k = 0; k < h->count[length]; k++, index++, code++) {
            if (length > INFLATE_FAST_BITS) continue;
            u32 reversed = 0;
            for (i32 bit = 0; bit < length; bit++) reversed |= ((code >> bit) & 1u) << (length - 1 - bit);
            u16 entry = (u16)((h->symbol[index] << 4) | length);
            for (u32 fill = reversed; fill < (1u << INFLATE_FAST_BITS); fill += 1u << length) h->fast[fill] = entry;
        }
        code <<= 1;
    }
    return 1;
}

// Decodes one symbol (the caller refilled at least 15 bits). Returns -1 for a code not in the set.
static inline i32 inflate_decode(inflate_bits* b, const inflate_huffman* h) {
    u16 entry = h->fast[b->bits & ((1u << INFLATE_FAST_BITS) - 1)];
    if (entry) {
        inflate_take(b, entry & 15);
        return entry >> 4;
    }
    i32 code = 0, first = 0, index = 0;   // canonical decode, one bit at a time (first bit = most significant)
    for (i32 length = 1; length <= INFLATE_MAX_BITS; length++) {
        code |= (i32)((b->bits >> (length - 1)) & 1u);
        i32 count = h->count[length];
        if (code - first < count) {
            inflate_take(b, length);
            return h->symbol[index + code - first];
        }
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    return -1;
}

bmf_err bmf_inflate(const u8* src, i64 src_size, u8* dst, i64 dst_capacity, i64* out_size, i64* src_used) {
    BMF_ASSERT((src || src_size == 0) && src_size >= 0 && (dst || dst_capacity == 0) && dst_capacity >= 0 && out_size && src_used);
    *out_size = 0;
    *src_used = 0;
    inflate_bits b = { src, src_size, 0, 0, 0 };
    inflate_huffman litlen, distance, lengths_code;
    i64 out = 0;
    b32 final = 0;
    while (!final) {
        inflate_refill(&b);
        final = (b32)inflate_take(&b, 1);
        u32 type = inflate_take(&b, 2);
        if (inflate_overrun(&b)) return BMF_ERR_INVALID;
        if (type == 3) return BMF_ERR_INVALID;
        if (type == 0) {
            // Stored: skip to the byte boundary; LEN, NLEN and the bytes follow in the input.
            inflate_take(&b, b.count & 7);
            i64 next = b.pos - b.count / 8;   // first unconsumed byte
            b.bits = 0;
            b.count = 0;
            if (next > src_size || src_size - next < 4) return BMF_ERR_INVALID;
            u32 length = (u32)src[next] | (u32)src[next + 1] << 8;
            u32 length_complement = (u32)src[next + 2] | (u32)src[next + 3] << 8;
            if ((length ^ 0xFFFFu) != length_complement) return BMF_ERR_INVALID;
            next += 4;
            if (src_size - next < length) return BMF_ERR_INVALID;
            if (dst_capacity - out < length) return BMF_ERR_RANGE;
            bmf_memcpy(dst + out, src + next, length);
            out += length;
            b.pos = next + length;
            continue;
        }
        if (type == 1) {
            // Fixed Huffman codes (RFC 1951 3.2.6).
            u8 fixed[INFLATE_MAX_SYMBOLS];
            for (i32 i = 0; i < INFLATE_MAX_SYMBOLS; i++) fixed[i] = (u8)(i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
            inflate_build(&litlen, fixed, INFLATE_MAX_SYMBOLS);
            for (i32 i = 0; i < 32; i++) fixed[i] = 5;
            inflate_build(&distance, fixed, 32);
        } else {
            // Dynamic Huffman codes (RFC 1951 3.2.7).
            i32 literal_count = (i32)inflate_take(&b, 5) + 257;
            i32 distance_count = (i32)inflate_take(&b, 5) + 1;
            i32 code_length_count = (i32)inflate_take(&b, 4) + 4;
            if (literal_count > 286 || distance_count > 30) return BMF_ERR_INVALID;
            u8 code_lengths[19];
            bmf_memset(code_lengths, 0, sizeof code_lengths);
            for (i32 i = 0; i < code_length_count; i++) {
                inflate_refill(&b);
                code_lengths[INFLATE_CODE_LENGTH_ORDER[i]] = (u8)inflate_take(&b, 3);
            }
            if (inflate_overrun(&b) || !inflate_build(&lengths_code, code_lengths, 19)) return BMF_ERR_INVALID;
            u8 lengths[286 + 30];
            i32 total = literal_count + distance_count;
            for (i32 n = 0; n < total;) {
                inflate_refill(&b);
                i32 symbol = inflate_decode(&b, &lengths_code);
                if (symbol < 0) return BMF_ERR_INVALID;
                if (symbol < 16) {
                    lengths[n++] = (u8)symbol;
                } else {
                    u8 value = 0;
                    i32 repeat;
                    if (symbol == 16) {
                        if (n == 0) return BMF_ERR_INVALID;   // nothing to repeat
                        value = lengths[n - 1];
                        repeat = 3 + (i32)inflate_take(&b, 2);
                    } else if (symbol == 17) {
                        repeat = 3 + (i32)inflate_take(&b, 3);
                    } else {
                        repeat = 11 + (i32)inflate_take(&b, 7);
                    }
                    if (repeat > total - n) return BMF_ERR_INVALID;
                    for (i32 r = 0; r < repeat; r++) lengths[n++] = value;
                }
                if (inflate_overrun(&b)) return BMF_ERR_INVALID;
            }
            if (lengths[256] == 0) return BMF_ERR_INVALID;   // no end-of-block code
            if (!inflate_build(&litlen, lengths, literal_count) || !inflate_build(&distance, lengths + literal_count, distance_count))
                return BMF_ERR_INVALID;
        }
        // Compressed data: literals, end of block, <length, distance> pairs.
        for (;;) {
            inflate_refill(&b);
            i32 symbol = inflate_decode(&b, &litlen);
            if (symbol < 0) return BMF_ERR_INVALID;
            if (symbol < 256) {
                if (inflate_overrun(&b)) return BMF_ERR_INVALID;
                if (out >= dst_capacity) return BMF_ERR_RANGE;
                dst[out++] = (u8)symbol;
                continue;
            }
            if (symbol == 256) {
                if (inflate_overrun(&b)) return BMF_ERR_INVALID;
                break;
            }
            symbol -= 257;
            if (symbol >= 29) return BMF_ERR_INVALID;   // 286, 287
            i64 length = INFLATE_LENGTH_BASE[symbol] + inflate_take(&b, INFLATE_LENGTH_EXTRA[symbol]);
            i32 distance_symbol = inflate_decode(&b, &distance);
            if (distance_symbol < 0 || distance_symbol >= 30) return BMF_ERR_INVALID;
            i64 back = INFLATE_DISTANCE_BASE[distance_symbol] + inflate_take(&b, INFLATE_DISTANCE_EXTRA[distance_symbol]);
            if (inflate_overrun(&b)) return BMF_ERR_INVALID;
            if (back > out) return BMF_ERR_INVALID;
            if (dst_capacity - out < length) return BMF_ERR_RANGE;
            const u8* from = dst + out - back;   // may overlap the bytes being written: copy forward
            for (i64 i = 0; i < length; i++) dst[out + i] = from[i];
            out += length;
        }
    }
    *out_size = out;
    *src_used = (b.pos * 8 - b.count + 7) / 8;
    return BMF_OK;
}

bmf_err bmf_zlib_inflate(const u8* src, i64 src_size, u8* dst, i64 dst_capacity, i64* out_size) {
    BMF_ASSERT((src || src_size == 0) && src_size >= 0 && out_size);
    *out_size = 0;
    if (src_size < 2 + 4) return BMF_ERR_INVALID;
    u32 method_info = src[0], flags = src[1];
    if ((method_info & 15) != 8 || (method_info >> 4) > 7 || ((method_info << 8) | flags) % 31 != 0) return BMF_ERR_INVALID;
    if (flags & 0x20) return BMF_ERR_UNSUPPORTED;   // preset dictionary
    i64 written = 0, used = 0;
    bmf_err err = bmf_inflate(src + 2, src_size - 2, dst, dst_capacity, &written, &used);
    if (err != BMF_OK) return err;
    if (src_size - 2 - used < 4) return BMF_ERR_INVALID;   // no room for the checksum
    const u8* check = src + 2 + used;
    u32 expected = (u32)check[0] << 24 | (u32)check[1] << 16 | (u32)check[2] << 8 | (u32)check[3];
    if (bmf_adler32(1, dst, written) != expected) return BMF_ERR_INVALID;
    *out_size = written;
    return BMF_OK;
}
