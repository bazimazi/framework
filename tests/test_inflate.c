// test_inflate.c: src/base/base_inflate.c (task 1B-30): streams from an independent encoder
// (Python's zlib, tests/gen/inflate_vectors.h), round trips through the test encoder
// (tests/gen/deflate_ref.c) in every block mode, hand-made broken streams, and a fuzz loop of
// 100 000 mutated streams. Also the helpers the PNG and WAV decoder tests share: buffers that end
// at an uncommitted granule (an out-of-bounds read or write faults instead of passing silently),
// a test arena, and the mutator.

#include "gen/inflate_vectors.h"
#include "gen/deflate_ref.c"

// ---------------------------------------------------------------- shared helpers
enum { DECODE_TEST_GUARD_BYTES = 3 * BMF_PAGE_GRANULE };

// Two committed regions of DECODE_TEST_GUARD_BYTES, each followed by a never-committed granule.
static u8* decode_test_region[2];

static u8* decode_test_region_end(i32 which) {
    if (!decode_test_region[which]) {
        u8* base = (u8*)bmf_platform_reserve(DECODE_TEST_GUARD_BYTES + BMF_PAGE_GRANULE);
        b32 committed = base && bmf_platform_commit(base, DECODE_TEST_GUARD_BYTES);   // not inside BMF_ASSERT: release builds drop it
        if (!committed) bmf_panic("decode_test_region_end: reserve or commit failed");
        decode_test_region[which] = base;
    }
    return decode_test_region[which] + DECODE_TEST_GUARD_BYTES;
}

// Copies data so that its last byte is the last committed byte: reading past it faults.
static const u8* decode_test_input(const u8* data, i64 size) {
    BMF_ASSERT(size >= 0 && size <= DECODE_TEST_GUARD_BYTES);
    u8* p = decode_test_region_end(0) - size;
    if (size) bmf_memcpy(p, data, size);
    return p;
}

// An output buffer of `capacity` bytes whose end is the guard: writing past it faults.
static u8* decode_test_output(i64 capacity) {
    BMF_ASSERT(capacity >= 0 && capacity <= DECODE_TEST_GUARD_BYTES);
    return decode_test_region_end(1) - capacity;
}

// A 512 MiB arena (reserved once, committed on demand), reset for each use.
static bmf_arena decode_test_arena_storage;
static bmf_arena* decode_test_arena(void) {
    if (!decode_test_arena_storage.base) {
        i64 reserved = 512ll << 20;
        u8* base = (u8*)bmf_platform_reserve(reserved + BMF_PAGE_GRANULE);
        BMF_ASSERT(base);
        bmf_arena_init(&decode_test_arena_storage, "decode_test", base, reserved);
    }
    bmf_arena_reset(&decode_test_arena_storage);
    return &decode_test_arena_storage;
}

static u32 decode_test_next(u32* state) {   // xorshift32
    u32 x = *state;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    *state = x;
    return x;
}

// Applies 1..4 random edits to buf[0..size): bit flips, random bytes, 0x00/0xFF bytes, a 16-bit
// little- or big-endian field set to an extreme, a deleted or duplicated range, truncation.
// Returns the new size (<= capacity).
static i64 decode_test_mutate(u8* buf, i64 size, i64 capacity, u32* rng) {
    i32 edits = 1 + (i32)(decode_test_next(rng) % 4);
    for (i32 e = 0; e < edits && size > 0; e++) {
        u32 r = decode_test_next(rng);
        i64 at = (i64)(decode_test_next(rng) % (u32)size);
        switch (r % 8) {
        case 0: case 1: buf[at] ^= (u8)(1u << (r >> 8) % 8); break;
        case 2: buf[at] = (u8)(r >> 8); break;
        case 3: buf[at] = (r >> 8) & 1 ? 0xFF : 0x00; break;
        case 4: if (at + 1 < size) { u16 v = (u16)((r >> 8) & 1 ? 0xFFFF : (r >> 9) & 1 ? 0x8000 : 0x0000); buf[at] = (u8)v; buf[at + 1] = (u8)(v >> 8); } break;
        case 5: {   // delete a range
            i64 length = 1 + (i64)(decode_test_next(rng) % 16);
            if (at + length > size) length = size - at;
            bmf_memmove(buf + at, buf + at + length, size - at - length);
            size -= length;
            break;
        }
        case 6: {   // duplicate a range
            i64 length = 1 + (i64)(decode_test_next(rng) % 16);
            if (at + length > size) length = size - at;
            if (size + length > capacity) break;
            bmf_memmove(buf + at + length, buf + at, size - at);
            size += length;
            break;
        }
        default: size = at; break;   // truncate
        }
    }
    return size;
}

// ---------------------------------------------------------------- inputs (match the Python generator)
static void inflate_test_text(u8* out, i32 n, u32 seed) {
    static const struct { const char* text; i32 length; } words[10] = {
        { "the ", 4 }, { "quick ", 6 }, { "brown ", 6 }, { "fox ", 4 }, { "jumps ", 6 },
        { "over ", 5 }, { "lazy ", 5 }, { "dog ", 4 }, { "bmf ", 4 }, { "\x00\x01\x02", 3 },
    };
    u32 x = seed;
    i32 length = 0;
    while (length < n) {
        x = (x * 1103515245u + 12345u) & 0x7FFFFFFFu;
        u32 r = x >> 16;
        if (r % 7 == 0) {
            out[length++] = (u8)(r & 255);
        } else {
            for (i32 i = 0; i < words[r % 10].length && length < n; i++) out[length++] = (u8)words[r % 10].text[i];
        }
    }
}

// 300 pseudo-random bytes, 32 000 zeros, the same 300 bytes (a match 32 300 back). 32 600 bytes.
static void inflate_test_far(u8* out, u32 seed) {
    u32 x = seed;
    for (i32 i = 0; i < 300; i++) {
        x = (x * 1103515245u + 12345u) & 0x7FFFFFFFu;
        out[i] = (u8)((x >> 16) & 255);
    }
    bmf_memset(out + 300, 0, 32000);
    bmf_memcpy(out + 32300, out, 300);
}

static u8 inflate_test_expected[1 << 20];
static u8 inflate_test_decoded[(1 << 20) + 64];
static u8 inflate_test_stream[(1 << 21)];

// ---------------------------------------------------------------- inflate.zlib_vectors
static void test_inflate_zlib_vectors(bmf_test* t) {
    static const struct { const char* name; const u8* data; i64 size; } raw[] = {
        { "level 0", INFLATE_RAW_LEVEL0, sizeof INFLATE_RAW_LEVEL0 }, { "level 1", INFLATE_RAW_LEVEL1, sizeof INFLATE_RAW_LEVEL1 },
        { "level 6", INFLATE_RAW_LEVEL6, sizeof INFLATE_RAW_LEVEL6 }, { "level 9", INFLATE_RAW_LEVEL9, sizeof INFLATE_RAW_LEVEL9 },
        { "huffman only", INFLATE_RAW_HUFFMAN_ONLY, sizeof INFLATE_RAW_HUFFMAN_ONLY }, { "rle", INFLATE_RAW_RLE, sizeof INFLATE_RAW_RLE },
        { "fixed", INFLATE_RAW_FIXED, sizeof INFLATE_RAW_FIXED },
    };
    inflate_test_text(inflate_test_expected, 6000, 1);
    char message[128];
    for (i32 v = 0; v < (i32)(sizeof raw / sizeof raw[0]); v++) {
        i64 written = -1, used = -1;
        bmf_err err = bmf_inflate(decode_test_input(raw[v].data, raw[v].size), raw[v].size, decode_test_output(6000), 6000, &written, &used);
        bmf_fmt_buf(message, (i32)sizeof message, "zlib %s: decodes exactly, uses the whole stream", raw[v].name);
        bmf_check(t, err == BMF_OK && written == 6000 && used == raw[v].size &&
                     bmf_memcmp(decode_test_output(6000), inflate_test_expected, 6000) == 0, __FILE__, __LINE__, message);
    }
    inflate_test_far(inflate_test_expected, 7);
    i64 written = -1, used = -1;
    bmf_err err = bmf_inflate(decode_test_input(INFLATE_RAW_FAR, sizeof INFLATE_RAW_FAR), sizeof INFLATE_RAW_FAR, decode_test_output(32600), 32600, &written, &used);
    bmf_check(t, err == BMF_OK && written == 32600 && bmf_memcmp(decode_test_output(32600), inflate_test_expected, 32600) == 0,
              __FILE__, __LINE__, "zlib: a match 32 300 bytes back");
    err = bmf_inflate(INFLATE_RAW_EMPTY, sizeof INFLATE_RAW_EMPTY, inflate_test_decoded, 16, &written, &used);
    bmf_check(t, err == BMF_OK && written == 0 && used == (i64)sizeof INFLATE_RAW_EMPTY, __FILE__, __LINE__, "zlib: empty stream");
    inflate_test_text(inflate_test_expected, 3000, 5);
    err = bmf_zlib_inflate(decode_test_input(INFLATE_ZLIB_TEXT3000, sizeof INFLATE_ZLIB_TEXT3000), sizeof INFLATE_ZLIB_TEXT3000,
                           decode_test_output(3000), 3000, &written);
    bmf_check(t, err == BMF_OK && written == 3000 && bmf_memcmp(decode_test_output(3000), inflate_test_expected, 3000) == 0,
              __FILE__, __LINE__, "zlib wrapper: header, data, Adler-32");
}

// ---------------------------------------------------------------- inflate.roundtrip
static void test_inflate_roundtrip(bmf_test* t) {
    static u8 source[1 << 20];   // roundtrip source
    static const char* const mode_names[REF_DEFLATE_MODE_COUNT] = { "stored", "fixed", "dynamic", "literals", "mixed" };
    enum { CASES = 8 };
    static const char* const case_names[CASES] = { "empty", "one byte", "text 2000", "text 200000", "random 70000", "zeros 70000", "far 32300", "far 32768" };
    char message[160];
    i64 total_decoded = 0;
    for (i32 c = 0; c < CASES; c++) {
        i32 n = 0;
        u32 rng = 99u + (u32)c;
        switch (c) {
        case 0: n = 0; break;
        case 1: n = 1; source[0] = 0xA5; break;
        case 2: n = 2000; inflate_test_text(source, n, 3); break;
        case 3: n = 200000; inflate_test_text(source, n, 4); break;
        case 4: n = 70000; for (i32 i = 0; i < n; i++) source[i] = (u8)decode_test_next(&rng); break;
        case 5: n = 70000; bmf_memset(source, 0, n); break;
        case 6: n = 32600; inflate_test_far(source, 11); break;
        default:   // a 200-byte match exactly 32 768 bytes back (the largest distance)
            n = 32968;
            for (i32 i = 0; i < 200; i++) source[i] = (u8)decode_test_next(&rng);
            for (i32 i = 200; i < 32768; i++) source[i] = (u8)(i * 7 + i / 255);
            bmf_memcpy(source + 32768, source, 200);
            break;
        }
        for (i32 mode = 0; mode < REF_DEFLATE_MODE_COUNT; mode++) {
            static const i32 block_sizes[3] = { 1, 97, 16384 };
            for (i32 b = 0; b < 3; b++) {
                if (block_sizes[b] < 97 && n > 2000) continue;   // one block per symbol: small inputs only
                i64 size = ref_deflate(source, n, mode, block_sizes[b], inflate_test_stream, (i64)sizeof inflate_test_stream);
                i64 written = -1, used = -1;
                bmf_err err = size < 0 ? BMF_ERR_RANGE : bmf_inflate(inflate_test_stream, size, inflate_test_decoded, n, &written, &used);
                bmf_fmt_buf(message, (i32)sizeof message, "%s, %s, blocks of %i: round trip (%li bytes compressed)",
                            case_names[c], mode_names[mode], block_sizes[b], size);
                bmf_check(t, err == BMF_OK && written == n && used == size && bmf_memcmp(inflate_test_decoded, source, n) == 0,
                          __FILE__, __LINE__, message);
                total_decoded += n;
            }
        }
    }
    // zlib wrapper and a stream followed by unrelated bytes.
    inflate_test_text(source, 50000, 8);
    i64 size = ref_zlib(source, 50000, REF_DEFLATE_DYNAMIC, 4000, inflate_test_stream, (i64)sizeof inflate_test_stream);
    bmf_memset(inflate_test_stream + size, 0x5A, 32);
    i64 written = -1;
    bmf_check(t, bmf_zlib_inflate(inflate_test_stream, size + 32, inflate_test_decoded, 50000, &written) == BMF_OK && written == 50000 &&
                 bmf_memcmp(inflate_test_decoded, source, 50000) == 0, __FILE__, __LINE__, "zlib wrapper, trailing bytes ignored");
    i64 used = -1;
    i64 raw_size = ref_deflate(source, 50000, REF_DEFLATE_MIXED, 3000, inflate_test_stream, (i64)sizeof inflate_test_stream);
    bmf_memset(inflate_test_stream + raw_size, 0xFF, 32);
    bmf_check(t, bmf_inflate(inflate_test_stream, raw_size + 32, inflate_test_decoded, 50000, &written, &used) == BMF_OK && used == raw_size,
              __FILE__, __LINE__, "src_used stops at the stream's last byte");
    bmf_fmt_buf(message, (i32)sizeof message, "%li bytes decoded over all cases", total_decoded);
    bmf_test_note(t, message);
}

// ---------------------------------------------------------------- inflate.errors
// A dynamic block header for code lengths all[0..literal_count + distance_count) with a code-length
// code that gives every one of the 19 symbols 5 bits (so symbol k is written as the 5-bit code k).
static void inflate_test_dynamic_header(ref_bits* w, const u8* all, i32 literal_count, i32 distance_count, b32 final) {
    ref_put(w, final ? 1u : 0u, 1);
    ref_put(w, 2, 2);
    ref_put(w, (u32)(literal_count - 257), 5);
    ref_put(w, (u32)(distance_count - 1), 5);
    ref_put(w, 19 - 4, 4);
    for (i32 i = 0; i < 19; i++) ref_put(w, 5, 3);
    for (i32 i = 0; i < literal_count + distance_count; i++) ref_put_code(w, all[i], 5);
}

static bmf_err inflate_test_run(const u8* stream, i64 size, i64 capacity) {
    i64 written = 0, used = 0;
    return bmf_inflate(decode_test_input(stream, size), size, decode_test_output(capacity), capacity, &written, &used);
}

static void test_inflate_errors(bmf_test* t) {
    u8 s[4096];
    bmf_memset(s, 0, sizeof s);
    ref_bits w;
    // Block types.
    s[0] = 0x07;   // final, type 3
    bmf_check_eq_i64(t, inflate_test_run(s, 1, 64), BMF_ERR_INVALID, __FILE__, __LINE__, "reserved block type 3");
    static const u8 stored_bad[] = { 0x01, 0x05, 0x00, 0xFB, 0xFF, 'a', 'b', 'c', 'd', 'e' };
    bmf_check_eq_i64(t, inflate_test_run(stored_bad, sizeof stored_bad, 64), BMF_ERR_INVALID, __FILE__, __LINE__, "stored: NLEN is not ~LEN");
    static const u8 stored_short[] = { 0x01, 0x05, 0x00, 0xFA, 0xFF, 'a', 'b' };
    bmf_check_eq_i64(t, inflate_test_run(stored_short, sizeof stored_short, 64), BMF_ERR_INVALID, __FILE__, __LINE__, "stored: data cut short");
    static const u8 stored_ok[] = { 0x01, 0x05, 0x00, 0xFA, 0xFF, 'a', 'b', 'c', 'd', 'e' };
    bmf_check_eq_i64(t, inflate_test_run(stored_ok, sizeof stored_ok, 5), BMF_OK, __FILE__, __LINE__, "stored: exact capacity");
    bmf_check_eq_i64(t, inflate_test_run(stored_ok, sizeof stored_ok, 4), BMF_ERR_RANGE, __FILE__, __LINE__, "stored: output too small");
    static const u8 not_final[] = { 0x00, 0x00, 0x00, 0xFF, 0xFF };
    bmf_check_eq_i64(t, inflate_test_run(not_final, sizeof not_final, 64), BMF_ERR_INVALID, __FILE__, __LINE__, "input ends before the final block");
    bmf_check_eq_i64(t, inflate_test_run(s, 0, 64), BMF_ERR_INVALID, __FILE__, __LINE__, "empty input");

    // Fixed codes: literal 'a' is 8 bits 0x30 + 0x61; length symbols 257.. are 7 bits from 1;
    // 280..287 are 8 bits from 0xC0; distances are 5 bits.
    u8 fixed_lengths[288];
    u32 fixed_codes[288];
    for (i32 i = 0; i < 288; i++) fixed_lengths[i] = (u8)(i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
    ref_canonical(fixed_lengths, 288, fixed_codes);
    struct { const char* name; i32 length_symbol; u32 length_extra; i32 distance_symbol; bmf_err expected; } fixed_cases[] = {
        { "distance 1 after one literal", 257, 0, 0, BMF_OK },
        { "distance 2 after one literal (before the start)", 257, 0, 1, BMF_ERR_INVALID },
        { "length symbol 286", 286, 0, 0, BMF_ERR_INVALID },
        { "length symbol 287", 287, 0, 0, BMF_ERR_INVALID },
        { "distance symbol 30", 257, 0, 30, BMF_ERR_INVALID },
        { "distance symbol 31", 257, 0, 31, BMF_ERR_INVALID },
    };
    for (i32 c = 0; c < (i32)(sizeof fixed_cases / sizeof fixed_cases[0]); c++) {
        w = (ref_bits){ s, (i64)sizeof s, 0, 0, 0, 0 };
        ref_put(&w, 1, 1);
        ref_put(&w, 1, 2);
        ref_put_code(&w, fixed_codes['a'], 8);
        ref_put_code(&w, fixed_codes[fixed_cases[c].length_symbol], fixed_lengths[fixed_cases[c].length_symbol]);
        ref_put_code(&w, (u32)fixed_cases[c].distance_symbol, 5);
        ref_put_code(&w, fixed_codes[256], 7);
        ref_align(&w);
        bmf_check_eq_i64(t, inflate_test_run(s, w.pos, 64), fixed_cases[c].expected, __FILE__, __LINE__, fixed_cases[c].name);
    }
    // A length-258 match with only 257 bytes of room.
    w = (ref_bits){ s, (i64)sizeof s, 0, 0, 0, 0 };
    ref_put(&w, 1, 1); ref_put(&w, 1, 2);
    ref_put_code(&w, fixed_codes['a'], 8);
    ref_put_code(&w, fixed_codes[285], 8);
    ref_put_code(&w, 0, 5);
    ref_put_code(&w, fixed_codes[256], 7);
    ref_align(&w);
    bmf_check_eq_i64(t, inflate_test_run(s, w.pos, 259), BMF_OK, __FILE__, __LINE__, "length 258: fits in 259");
    bmf_check_eq_i64(t, inflate_test_run(s, w.pos, 258), BMF_ERR_RANGE, __FILE__, __LINE__, "length 258: 258 bytes of room is too small");

    // Dynamic headers.
    u8 all[316];
    w = (ref_bits){ s, (i64)sizeof s, 0, 0, 0, 0 };
    ref_put(&w, 1, 1); ref_put(&w, 2, 2); ref_put(&w, 30, 5); ref_put(&w, 0, 5); ref_put(&w, 0, 4);
    ref_align(&w);
    bmf_check_eq_i64(t, inflate_test_run(s, w.pos + 8, 64), BMF_ERR_INVALID, __FILE__, __LINE__, "HLIT 287 (over 286)");
    w = (ref_bits){ s, (i64)sizeof s, 0, 0, 0, 0 };
    ref_put(&w, 1, 1); ref_put(&w, 2, 2); ref_put(&w, 0, 5); ref_put(&w, 30, 5); ref_put(&w, 0, 4);
    ref_align(&w);
    bmf_check_eq_i64(t, inflate_test_run(s, w.pos + 8, 64), BMF_ERR_INVALID, __FILE__, __LINE__, "HDIST 31 (over 30)");
    w = (ref_bits){ s, (i64)sizeof s, 0, 0, 0, 0 };
    ref_put(&w, 1, 1); ref_put(&w, 2, 2); ref_put(&w, 0, 5); ref_put(&w, 0, 5); ref_put(&w, 15, 4);
    for (i32 i = 0; i < 19; i++) ref_put(&w, 1, 3);   // 19 one-bit codes
    ref_align(&w);
    bmf_check_eq_i64(t, inflate_test_run(s, w.pos + 8, 64), BMF_ERR_INVALID, __FILE__, __LINE__, "over-subscribed code-length code");

    // Literal/length lengths: valid (incomplete) set, then broken ones. Data: "hi", end of block.
    for (i32 variant = 0; variant < 5; variant++) {
        i32 literal_count = 286, distance_count = 30;
        for (i32 i = 0; i < 286; i++) all[i] = 9;   // 286 codes of 9 bits: incomplete, valid
        for (i32 i = 0; i < 30; i++) all[286 + i] = 5;
        const char* name = "incomplete 9-bit literal code: valid";
        bmf_err expected = BMF_OK;
        if (variant == 1) { for (i32 i = 0; i < 286; i++) all[i] = 8; name = "286 codes of 8 bits: over-subscribed"; expected = BMF_ERR_INVALID; }
        if (variant == 2) { all[256] = 0; name = "no end-of-block code"; expected = BMF_ERR_INVALID; }
        if (variant == 3) { for (i32 i = 0; i < 30; i++) all[286 + i] = 4; name = "30 distance codes of 4 bits: over-subscribed"; expected = BMF_ERR_INVALID; }
        if (variant == 4) { for (i32 i = 0; i < 30; i++) all[286 + i] = 0; name = "no distance codes, literals only: valid"; }
        w = (ref_bits){ s, (i64)sizeof s, 0, 0, 0, 0 };
        inflate_test_dynamic_header(&w, all, literal_count, distance_count, 1);
        u32 codes[286];
        u8 lengths9[286];
        for (i32 i = 0; i < 286; i++) lengths9[i] = 9;
        ref_canonical(lengths9, 286, codes);
        ref_put_code(&w, codes['h'], 9);
        ref_put_code(&w, codes['i'], 9);
        ref_put_code(&w, codes[256], 9);
        ref_align(&w);
        bmf_err err = inflate_test_run(s, w.pos, 64);
        bmf_check_eq_i64(t, err, expected, __FILE__, __LINE__, name);
        if (variant == 0 || variant == 4) bmf_check(t, decode_test_output(64)[0] == 'h' && decode_test_output(64)[1] == 'i', __FILE__, __LINE__, "decoded \"hi\"");
    }
    // Checks whose absence would let a stream decode: over-subscribed lengths (three 1-bit codes:
    // the end-of-block code would overwrite 'h'), HLIT 287 and HDIST 31 with otherwise usable
    // lengths, and a code without end of block (zeros would decode 'a' until the output is full:
    // RANGE instead of INVALID).
    for (i32 variant = 0; variant < 4; variant++) {
        i32 literal_count = 257, distance_count = 1;
        bmf_memset(all, 0, sizeof all);
        const char* name = "";
        if (variant == 0) { all['h'] = 1; all['i'] = 1; all[256] = 1; name = "three 1-bit codes: over-subscribed"; }
        if (variant == 1) { literal_count = 287; for (i32 i = 0; i < 287; i++) all[i] = 9; name = "HLIT 287 with 287 usable lengths"; }
        if (variant == 2) { distance_count = 31; for (i32 i = 0; i < 257; i++) all[i] = 9; for (i32 i = 0; i < 31; i++) all[257 + i] = 5; name = "HDIST 31 with 31 usable lengths"; }
        if (variant == 3) { all['a'] = 1; name = "a code without end of block"; }
        w = (ref_bits){ s, (i64)sizeof s, 0, 0, 0, 0 };
        inflate_test_dynamic_header(&w, all, literal_count, distance_count, 1);
        if (variant == 0) ref_put(&w, 0, 1);   // 'h' (or, without the check, end of block)
        if (variant == 1 || variant == 2) {
            u32 codes[287];
            ref_canonical(all, literal_count, codes);
            ref_put_code(&w, codes['h'], 9);
            ref_put_code(&w, codes[256], 9);
        }
        ref_align(&w);
        i64 size = variant == 3 ? w.pos + 64 : w.pos;   // variant 3: 64 zero bytes of 'a' codes follow
        bmf_memset(s + w.pos, 0, 64);
        bmf_check_eq_i64(t, inflate_test_run(s, size, variant == 3 ? 4 : 64), BMF_ERR_INVALID, __FILE__, __LINE__, name);
    }

    // Repeat codes: 16 first, and a run past the end of the lengths.
    w = (ref_bits){ s, (i64)sizeof s, 0, 0, 0, 0 };
    ref_put(&w, 1, 1); ref_put(&w, 2, 2); ref_put(&w, 0, 5); ref_put(&w, 0, 5); ref_put(&w, 15, 4);
    for (i32 i = 0; i < 19; i++) ref_put(&w, 5, 3);
    ref_put_code(&w, 16, 5); ref_put(&w, 0, 2);
    ref_align(&w);
    bmf_check_eq_i64(t, inflate_test_run(s, w.pos + 8, 64), BMF_ERR_INVALID, __FILE__, __LINE__, "repeat code 16 with nothing to repeat");
    w = (ref_bits){ s, (i64)sizeof s, 0, 0, 0, 0 };
    ref_put(&w, 1, 1); ref_put(&w, 2, 2); ref_put(&w, 0, 5); ref_put(&w, 0, 5); ref_put(&w, 15, 4);
    for (i32 i = 0; i < 19; i++) ref_put(&w, 5, 3);
    ref_put_code(&w, 18, 5); ref_put(&w, 127, 7);   // 138 zeros
    ref_put_code(&w, 18, 5); ref_put(&w, 127, 7);   // 276 > 258 lengths
    ref_align(&w);
    bmf_check_eq_i64(t, inflate_test_run(s, w.pos + 8, 64), BMF_ERR_INVALID, __FILE__, __LINE__, "zero run past the end of the code lengths");

    // Every proper prefix of real streams is an error, never a success or a crash.
    static u8 text[3000];
    inflate_test_text(text, 3000, 21);
    i32 prefix_failures = 0;
    for (i32 mode = 0; mode < REF_DEFLATE_MODE_COUNT; mode++) {
        i64 size = ref_deflate(text, 3000, mode, 500, inflate_test_stream, (i64)sizeof inflate_test_stream);
        for (i64 cut = 0; cut < size; cut++)
            if (inflate_test_run(inflate_test_stream, cut, 3000) != BMF_ERR_INVALID) prefix_failures++;
    }
    bmf_check_eq_i64(t, prefix_failures, 0, __FILE__, __LINE__, "every truncation is BMF_ERR_INVALID");

    // zlib wrapper.
    i64 size = ref_zlib(text, 3000, REF_DEFLATE_DYNAMIC, 1000, inflate_test_stream, (i64)sizeof inflate_test_stream);
    i64 written = 0;
    bmf_check_eq_i64(t, bmf_zlib_inflate(inflate_test_stream, size, inflate_test_decoded, 3000, &written), BMF_OK, __FILE__, __LINE__, "zlib: valid");
    u8 saved = inflate_test_stream[0];
    inflate_test_stream[0] = 0x79;   // method 9
    bmf_check_eq_i64(t, bmf_zlib_inflate(inflate_test_stream, size, inflate_test_decoded, 3000, &written), BMF_ERR_INVALID, __FILE__, __LINE__, "zlib: method 9");
    inflate_test_stream[0] = 0x88;   // window 64 KiB (and FCHECK broken)
    bmf_check_eq_i64(t, bmf_zlib_inflate(inflate_test_stream, size, inflate_test_decoded, 3000, &written), BMF_ERR_INVALID, __FILE__, __LINE__, "zlib: window over 32 KiB");
    inflate_test_stream[0] = saved;
    inflate_test_stream[1] = 0x02;   // FCHECK wrong
    bmf_check_eq_i64(t, bmf_zlib_inflate(inflate_test_stream, size, inflate_test_decoded, 3000, &written), BMF_ERR_INVALID, __FILE__, __LINE__, "zlib: header check");
    inflate_test_stream[1] = 0x20;   // FDICT set; (0x78 << 8 | 0x20) % 31 == 0
    bmf_check_eq_i64(t, bmf_zlib_inflate(inflate_test_stream, size, inflate_test_decoded, 3000, &written), BMF_ERR_UNSUPPORTED, __FILE__, __LINE__, "zlib: preset dictionary");
    inflate_test_stream[1] = 0x01;
    inflate_test_stream[size - 1] ^= 1;
    bmf_check_eq_i64(t, bmf_zlib_inflate(inflate_test_stream, size, inflate_test_decoded, 3000, &written), BMF_ERR_INVALID, __FILE__, __LINE__, "zlib: Adler-32 mismatch");
    inflate_test_stream[size - 1] ^= 1;
    bmf_check_eq_i64(t, bmf_zlib_inflate(inflate_test_stream, size - 1, inflate_test_decoded, 3000, &written), BMF_ERR_INVALID, __FILE__, __LINE__, "zlib: checksum cut short");
    bmf_check_eq_i64(t, bmf_zlib_inflate(inflate_test_stream, size, inflate_test_decoded, 2999, &written), BMF_ERR_RANGE, __FILE__, __LINE__, "zlib: output too small");
}

// ---------------------------------------------------------------- inflate.fuzz
// 100 000 mutated streams from a corpus of every block type: each decodes with its input ending at
// a guard granule and its output ending at another, so any read or write out of bounds faults.
static void test_inflate_fuzz(bmf_test* t) {
    enum { CORPUS = 9, ITERATIONS = 100000, CAPACITY = 8192 };
    static u8 corpus[CORPUS][8192];
    static i64 corpus_size[CORPUS];
    static u8 text[4000];
    inflate_test_text(text, 4000, 31);
    corpus_size[0] = (i64)sizeof INFLATE_RAW_LEVEL9;
    bmf_memcpy(corpus[0], INFLATE_RAW_LEVEL9, sizeof INFLATE_RAW_LEVEL9);
    corpus_size[1] = (i64)sizeof INFLATE_RAW_FIXED;
    bmf_memcpy(corpus[1], INFLATE_RAW_FIXED, sizeof INFLATE_RAW_FIXED);
    corpus_size[2] = (i64)sizeof INFLATE_RAW_LEVEL1;
    bmf_memcpy(corpus[2], INFLATE_RAW_LEVEL1, sizeof INFLATE_RAW_LEVEL1);
    for (i32 mode = 0; mode < REF_DEFLATE_MODE_COUNT; mode++)
        corpus_size[3 + mode] = ref_deflate(text, 1000 + 600 * mode, mode, 150, corpus[3 + mode], 8192);
    corpus_size[8] = ref_deflate(text, 300, REF_DEFLATE_MIXED, 7, corpus[8], 8192);
    i32 corpus_ok = 0;
    for (i32 c = 0; c < CORPUS; c++) corpus_ok += corpus_size[c] > 0 && inflate_test_run(corpus[c], corpus_size[c], CAPACITY) == BMF_OK;
    bmf_check_eq_i64(t, corpus_ok, CORPUS, __FILE__, __LINE__, "the unmutated corpus decodes");

    static u8 buffer[8192 + 64];
    u32 rng = 0x1B30u;
    i64 results[4] = { 0, 0, 0, 0 };   // ok, invalid, range, other
    for (i32 i = 0; i < ITERATIONS; i++) {
        i32 c = (i32)(decode_test_next(&rng) % CORPUS);
        bmf_memcpy(buffer, corpus[c], corpus_size[c]);
        i64 size = decode_test_mutate(buffer, corpus_size[c], (i64)sizeof buffer, &rng);
        bmf_err err = inflate_test_run(buffer, size, CAPACITY);
        results[err == BMF_OK ? 0 : err == BMF_ERR_INVALID ? 1 : err == BMF_ERR_RANGE ? 2 : 3]++;
    }
    bmf_check_eq_i64(t, results[3], 0, __FILE__, __LINE__, "only OK, INVALID or RANGE");
    char note[160];
    bmf_fmt_buf(note, (i32)sizeof note, "%i mutated streams: %li decoded, %li invalid, %li range", (i32)ITERATIONS, results[0], results[1], results[2]);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- inflate.throughput
static void test_inflate_throughput(bmf_test* t) {
    static u8 source[1 << 20];
    inflate_test_text(source, 1 << 20, 41);
    i64 size = ref_deflate(source, 1 << 20, REF_DEFLATE_DYNAMIC, 16384, inflate_test_stream, (i64)sizeof inflate_test_stream);
    i64 written = 0, used = 0;
    i64 start = bmf_platform_time_ns();
    bmf_err err = bmf_inflate(inflate_test_stream, size, inflate_test_decoded, 1 << 20, &written, &used);
    i64 elapsed = bmf_platform_time_ns() - start;
    bmf_check(t, err == BMF_OK && written == (1 << 20) && bmf_memcmp(inflate_test_decoded, source, 1 << 20) == 0, __FILE__, __LINE__, "1 MiB decodes");
    char note[128];
    bmf_fmt_buf(note, (i32)sizeof note, "1 MiB of text (%li bytes compressed) in %li us: %li MB/s of output",
                size, elapsed / 1000, elapsed > 0 ? (i64)1000 * (1 << 20) / elapsed : 0);
    bmf_test_note(t, note);
}
