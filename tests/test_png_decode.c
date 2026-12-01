// test_png_decode.c: tools/bake/png.c (task 1B-30): PNGs from an independent encoder (Python's zlib
// and PNG framing, tests/gen/inflate_vectors.h), a corpus from the test encoder
// (tests/gen/deflate_ref.c) over every color type, filter, interlace and DEFLATE mode plus the
// runtime's own stored-deflate writer, every rejection path, and a fuzz loop of 100 000 mutated
// files (half of them with every chunk CRC repaired, so the mutations reach the zlib data, the
// filters and the pixels). Uses the helpers of tests/test_inflate.c.

static u32 png_test_be32(const u8* p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | (u32)p[3]; }

static u8 png_test_v(i32 x, i32 y, i32 c) { return (u8)((x * 31 + y * 17 + c * 71 + x * y * 3) & 255); }

static b32 png_test_pixels_equal(const bmf_png_image* image, i32 width, i32 height, const u8* expected) {
    return image->rgba && image->width == width && image->height == height && bmf_memcmp(image->rgba, expected, (i64)width * height * 4) == 0;
}

// ---------------------------------------------------------------- png.decode_vectors
static void test_png_decode_vectors(bmf_test* t) {
    static u8 expected[13 * 11 * 4];
    bmf_png_image image;
    // Palette (7 entries, tRNS for the first 4), Adam7, filters cycling 0..4.
    static const u8 palette_alpha[7] = { 0, 64, 128, 200, 255, 255, 255 };
    for (i32 y = 0; y < 5; y++)
        for (i32 x = 0; x < 6; x++) {
            i32 i = (x + 2 * y) % 7;
            u8* d = expected + (y * 6 + x) * 4;
            d[0] = (u8)((i * 40) & 255); d[1] = (u8)((i * 90 + 10) & 255); d[2] = (u8)((255 - i * 30) & 255); d[3] = palette_alpha[i];
        }
    bmf_err err = bmf_png_decode(decode_test_input(INFLATE_PNG_PALETTE_ADAM7, sizeof INFLATE_PNG_PALETTE_ADAM7), sizeof INFLATE_PNG_PALETTE_ADAM7, decode_test_arena(), &image);
    bmf_check(t, err == BMF_OK && png_test_pixels_equal(&image, 6, 5, expected), __FILE__, __LINE__, "palette + tRNS, Adam7");
    // Gray with a tRNS key, Adam7, Paeth.
    for (i32 y = 0; y < 7; y++)
        for (i32 x = 0; x < 9; x++) {
            u8 g = png_test_v(x, y, 0);
            u8* d = expected + (y * 9 + x) * 4;
            d[0] = d[1] = d[2] = g;
            d[3] = g == png_test_v(2, 1, 0) ? 0 : 255;
        }
    err = bmf_png_decode(decode_test_input(INFLATE_PNG_GRAY_KEY_ADAM7, sizeof INFLATE_PNG_GRAY_KEY_ADAM7), sizeof INFLATE_PNG_GRAY_KEY_ADAM7, decode_test_arena(), &image);
    bmf_check(t, err == BMF_OK && png_test_pixels_equal(&image, 9, 7, expected), __FILE__, __LINE__, "gray + tRNS key, Adam7, Paeth");
    // Gray + alpha, filters 1, 2, 3.
    for (i32 y = 0; y < 3; y++)
        for (i32 x = 0; x < 4; x++) {
            u8* d = expected + (y * 4 + x) * 4;
            d[0] = d[1] = d[2] = png_test_v(x, y, 0);
            d[3] = png_test_v(x, y, 1);
        }
    err = bmf_png_decode(decode_test_input(INFLATE_PNG_GRAY_ALPHA, sizeof INFLATE_PNG_GRAY_ALPHA), sizeof INFLATE_PNG_GRAY_ALPHA, decode_test_arena(), &image);
    bmf_check(t, err == BMF_OK && png_test_pixels_equal(&image, 4, 3, expected), __FILE__, __LINE__, "gray + alpha, filters 1..3");
    // RGB with a tRNS key, Adam7, IDAT in 10-byte chunks, gAMA and tEXt.
    for (i32 y = 0; y < 11; y++)
        for (i32 x = 0; x < 13; x++) {
            u8* d = expected + (y * 13 + x) * 4;
            for (i32 c = 0; c < 3; c++) d[c] = png_test_v(x, y, c);
            d[3] = d[0] == png_test_v(0, 0, 0) && d[1] == png_test_v(0, 0, 1) && d[2] == png_test_v(0, 0, 2) ? 0 : 255;
        }
    err = bmf_png_decode(decode_test_input(INFLATE_PNG_RGB_KEY_SPLIT, sizeof INFLATE_PNG_RGB_KEY_SPLIT), sizeof INFLATE_PNG_RGB_KEY_SPLIT, decode_test_arena(), &image);
    bmf_check(t, err == BMF_OK && png_test_pixels_equal(&image, 13, 11, expected) && expected[3] == 0, __FILE__, __LINE__, "RGB + tRNS key, Adam7, split IDAT, ancillary chunks");
    for (i32 c = 0; c < 4; c++) expected[c] = png_test_v(0, 0, c);
    err = bmf_png_decode(decode_test_input(INFLATE_PNG_RGBA_1X1_ADAM7, sizeof INFLATE_PNG_RGBA_1X1_ADAM7), sizeof INFLATE_PNG_RGBA_1X1_ADAM7, decode_test_arena(), &image);
    bmf_check(t, err == BMF_OK && png_test_pixels_equal(&image, 1, 1, expected), __FILE__, __LINE__, "RGBA 1x1, Adam7 (six empty passes)");
}

// ---------------------------------------------------------------- png.decode_corpus
static u8 png_test_samples[256 * 256 * 4];
static u8 png_test_expected_rgba[256 * 256 * 4];
static u8 png_test_png[(1 << 20) + 65536];

static const u8 PNG_TEST_PALETTE[13 * 3] = {
    0, 0, 0, 255, 255, 255, 255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 0, 0, 255, 255,
    255, 0, 255, 128, 128, 128, 64, 32, 16, 16, 32, 64, 200, 100, 50, 50, 100, 200,
};
static const u8 PNG_TEST_PALETTE_ALPHA[5] = { 0, 50, 100, 150, 200 };

// Fills random samples for the color type and the expected RGBA (with the tRNS rules), and the
// tRNS body for gray/RGB keys (the first pixel's color, so at least one pixel is transparent).
static void png_test_make(ref_png_desc* d, i32 width, i32 height, i32 color_type, b32 transparency, u32 seed, u8* key_body) {
    static const i32 channels_of[7] = { 1, 0, 3, 1, 2, 0, 4 };
    i32 channels = channels_of[color_type];
    u32 rng = seed;
    for (i32 i = 0; i < width * height; i++)
        for (i32 c = 0; c < channels; c++) {
            u32 r = decode_test_next(&rng);
            // Smooth-ish data (so filters and matches matter) with some noise.
            u8 value = (u8)(((i % width) * 3 + (i / width) * 5 + c * 50) + (r % 4 == 0 ? (i32)((r >> 8) % 32) : 0));
            png_test_samples[i * channels + c] = color_type == 3 ? (u8)(value % 13) : value;
        }
    bmf_memset(d, 0, sizeof *d);
    d->samples = png_test_samples;
    d->width = width;
    d->height = height;
    d->color_type = color_type;
    if (color_type == 3) {
        d->palette = PNG_TEST_PALETTE;
        d->palette_count = 13;
        if (transparency) { d->transparency = PNG_TEST_PALETTE_ALPHA; d->transparency_length = 5; }
    } else if (transparency && (color_type == 0 || color_type == 2)) {
        for (i32 c = 0; c < channels; c++) { key_body[c * 2] = 0; key_body[c * 2 + 1] = png_test_samples[c]; }
        d->transparency = key_body;
        d->transparency_length = channels * 2;
    }
    for (i32 i = 0; i < width * height; i++) {
        const u8* s = png_test_samples + i * channels;
        u8* e = png_test_expected_rgba + i * 4;
        switch (color_type) {
        case 0: e[0] = e[1] = e[2] = s[0]; e[3] = d->transparency && s[0] == png_test_samples[0] ? 0 : 255; break;
        case 2: e[0] = s[0]; e[1] = s[1]; e[2] = s[2];
                e[3] = d->transparency && s[0] == png_test_samples[0] && s[1] == png_test_samples[1] && s[2] == png_test_samples[2] ? 0 : 255; break;
        case 3: e[0] = PNG_TEST_PALETTE[s[0] * 3]; e[1] = PNG_TEST_PALETTE[s[0] * 3 + 1]; e[2] = PNG_TEST_PALETTE[s[0] * 3 + 2];
                e[3] = d->transparency && s[0] < 5 ? PNG_TEST_PALETTE_ALPHA[s[0]] : 255; break;
        case 4: e[0] = e[1] = e[2] = s[0]; e[3] = s[1]; break;
        default: bmf_memcpy(e, s, 4); break;
        }
    }
}

static void test_png_decode_corpus(bmf_test* t) {
    static const i32 types[5] = { 0, 2, 3, 4, 6 };
    static const i32 sizes[4][2] = { { 1, 1 }, { 5, 3 }, { 17, 9 }, { 64, 33 } };
    static const i32 modes[4] = { REF_DEFLATE_STORED, REF_DEFLATE_FIXED, REF_DEFLATE_DYNAMIC, REF_DEFLATE_MIXED };
    i32 decoded = 0, failed = 0;
    char failure[200] = { 0 };
    u8 key[6];
    for (i32 ti = 0; ti < 5; ti++)
        for (i32 si = 0; si < 4; si++)
            for (i32 interlaced = 0; interlaced < 2; interlaced++)
                for (i32 filter = 0; filter <= 5; filter++)
                    for (i32 mi = 0; mi < 4; mi++) {
                        ref_png_desc d;
                        u32 seed = (u32)(ti * 1000 + si * 100 + interlaced * 10 + filter + 1);
                        png_test_make(&d, sizes[si][0], sizes[si][1], types[ti], (filter + mi) % 2 == 0, seed, key);
                        d.interlaced = interlaced;
                        d.filter = filter;
                        d.deflate_mode = modes[mi];
                        d.block_size = mi == 3 ? 40 : 4000;
                        d.idat_split = filter == 3 ? 7 : 0;
                        d.ancillary = filter == 4;
                        i64 size = ref_png_write(&d, png_test_png);
                        bmf_png_image image;
                        bmf_err err = bmf_png_decode(png_test_png, size, decode_test_arena(), &image);
                        decoded++;
                        if (err != BMF_OK || !png_test_pixels_equal(&image, d.width, d.height, png_test_expected_rgba)) {
                            i32 at = -1;
                            for (i32 k = 0; err == BMF_OK && at < 0 && k < d.width * d.height * 4; k++) if (image.rgba[k] != png_test_expected_rgba[k]) at = k;
                            if (!failed) bmf_fmt_buf(failure, (i32)sizeof failure, "first failure: type %i, %ix%i, interlace %i, filter %i, mode %i: err %i, first differing byte %i: %i, expected %i",
                                                     types[ti], d.width, d.height, interlaced, filter, modes[mi], (i32)err, at,
                                                     at >= 0 ? image.rgba[at] : -1, at >= 0 ? png_test_expected_rgba[at] : -1);
                            failed++;
                        }
                    }
    bmf_check(t, failed == 0, __FILE__, __LINE__, failed ? failure : "corpus");
    // The runtime's stored-deflate writer (base_png_write.c).
    for (i32 i = 0; i < 100 * 37 * 4; i++) png_test_samples[i] = (u8)(i * 7 + i / 400);
    i64 size = bmf_png_write(png_test_samples, 100, 37, png_test_png, (i64)sizeof png_test_png);
    bmf_png_image image;
    bmf_check(t, bmf_png_decode(png_test_png, size, decode_test_arena(), &image) == BMF_OK && png_test_pixels_equal(&image, 100, 37, png_test_samples),
              __FILE__, __LINE__, "bmf_png_write output");
    char note[64];
    bmf_fmt_buf(note, (i32)sizeof note, "%i corpus images decoded", decoded + 1);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- png.decode_errors
typedef struct png_test_builder { u8* p; i64 size; } png_test_builder;

static void png_test_begin(png_test_builder* b) {
    static const u8 signature[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    b->p = png_test_png;
    bmf_memcpy(b->p, signature, 8);
    b->size = 8;
}
static void png_test_chunk(png_test_builder* b, const char* type, const u8* body, u32 length) { ref_png_chunk(b->p, &b->size, type, body, length); }
static void png_test_ihdr(png_test_builder* b, u32 width, u32 height, u8 depth, u8 color, u8 compression, u8 filter, u8 interlace) {
    u8 h[13] = { (u8)(width >> 24), (u8)(width >> 16), (u8)(width >> 8), (u8)width, (u8)(height >> 24), (u8)(height >> 16), (u8)(height >> 8), (u8)height,
                 depth, color, compression, filter, interlace };
    png_test_chunk(b, "IHDR", h, 13);
}

// zlib data of `rows` filtered-row bytes (the caller fills ref_png_rows).
static i64 png_test_idat(i32 rows_size, u8* out, i64 capacity) { return ref_zlib(ref_png_rows, rows_size, REF_DEFLATE_DYNAMIC, 4000, out, capacity); }

static bmf_err png_test_decode_built(const png_test_builder* b, bmf_arena* arena) {
    bmf_png_image image;
    i64 used = arena->used;
    bmf_err err = bmf_png_decode(decode_test_input(b->p, b->size), b->size, arena, &image);
    if (err != BMF_OK && (arena->used != used || image.rgba || image.width)) return (bmf_err)-1000;   // arena or output left dirty
    return err;
}

static void png_test_expect(bmf_test* t, const png_test_builder* b, bmf_arena* arena, const char* name, bmf_err expected, i32 line) {
    bmf_check_eq_i64(t, png_test_decode_built(b, arena), expected, __FILE__, line, name);
}

static void test_png_decode_errors(bmf_test* t) {
    static u8 idat[4096], idat_palette[4096], idat_short[4096], idat_long[4096], idat_filter5[4096], idat_bad_index[4096], idat_two_short[4096];
    // A 4x4 RGB image, filter 0: rows of 1 + 12 bytes.
    for (i32 i = 0; i < 4 * 13; i++) ref_png_rows[i] = (u8)(i % 13 == 0 ? 0 : i * 5);
    i64 idat_size = png_test_idat(4 * 13, idat, sizeof idat);
    i64 idat_short_size = png_test_idat(3 * 13, idat_short, sizeof idat_short);
    i64 idat_two_short_size = png_test_idat(4 * 13 - 2, idat_two_short, sizeof idat_two_short);
    ref_png_rows[4 * 13] = 9;
    i64 idat_long_size = png_test_idat(4 * 13 + 1, idat_long, sizeof idat_long);
    ref_png_rows[13] = 5;
    i64 idat_filter5_size = png_test_idat(4 * 13, idat_filter5, sizeof idat_filter5);
    // A 4x4 palette image (indices 0..2), and one with an index past a 3-entry palette.
    for (i32 i = 0; i < 4 * 5; i++) ref_png_rows[i] = (u8)(i % 5 == 0 ? 0 : i % 3);
    i64 idat_palette_size = png_test_idat(4 * 5, idat_palette, sizeof idat_palette);
    ref_png_rows[7] = 3;
    i64 idat_bad_index_size = png_test_idat(4 * 5, idat_bad_index, sizeof idat_bad_index);
    static const u8 palette3[9] = { 1, 2, 3, 4, 5, 6, 7, 8, 9 };
    static const u8 alpha4[4] = { 1, 2, 3, 4 };
    static const u8 key2[2] = { 0, 7 };
    static const u8 key6[6] = { 0, 1, 0, 2, 0, 3 };
    bmf_arena* arena = decode_test_arena();
    png_test_builder b;

    // Each case builds its file, then decodes it.
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 2, 0, 0, 0); png_test_chunk(&b, "IDAT", idat, (u32)idat_size); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "valid RGB 4x4", BMF_OK, __LINE__);
    i64 valid_size = b.size;
    static u8 valid[4096];
    bmf_memcpy(valid, b.p, valid_size);

    b.p[0] = 0x88; png_test_expect(t, &b, arena, "bad signature", BMF_ERR_INVALID, __LINE__); b.p[0] = 0x89;
    b.size = 7; png_test_expect(t, &b, arena, "shorter than the signature", BMF_ERR_INVALID, __LINE__); b.size = valid_size;
    b.p[8 + 4 + 4 + 13] ^= 1; png_test_expect(t, &b, arena, "IHDR CRC", BMF_ERR_INVALID, __LINE__); b.p[8 + 4 + 4 + 13] ^= 1;
    b.p[valid_size - 17] ^= 0x10; png_test_expect(t, &b, arena, "IDAT data byte with a stale CRC", BMF_ERR_INVALID, __LINE__); b.p[valid_size - 17] ^= 0x10;
    b.size = valid_size - 12; png_test_expect(t, &b, arena, "no IEND", BMF_ERR_INVALID, __LINE__); b.size = valid_size;
    b.size = valid_size - 1; png_test_expect(t, &b, arena, "IEND cut short", BMF_ERR_INVALID, __LINE__); b.size = valid_size;
    b.p[8 + 3] = 14; png_test_expect(t, &b, arena, "IHDR length 14 (and its CRC no longer where expected)", BMF_ERR_INVALID, __LINE__); b.p[8 + 3] = 13;
    b.p[8 + 0] = 0x7F; png_test_expect(t, &b, arena, "a chunk length past the file", BMF_ERR_INVALID, __LINE__); b.p[8 + 0] = 0;

    png_test_begin(&b); png_test_chunk(&b, "IDAT", idat, (u32)idat_size); png_test_ihdr(&b, 4, 4, 8, 2, 0, 0, 0); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "IHDR not first", BMF_ERR_INVALID, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 2, 0, 0, 0); png_test_ihdr(&b, 4, 4, 8, 2, 0, 0, 0); png_test_chunk(&b, "IDAT", idat, (u32)idat_size); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "two IHDR", BMF_ERR_INVALID, __LINE__);

    struct { const char* name; u32 w, h; u8 depth, color, compression, filter, interlace; bmf_err expected; } headers[] = {
        { "width 0", 0, 4, 8, 2, 0, 0, 0, BMF_ERR_INVALID },
        { "height 2^31", 4, 0x80000000u, 8, 2, 0, 0, 0, BMF_ERR_INVALID },
        { "RGB 16-bit: unsupported", 4, 4, 16, 2, 0, 0, 0, BMF_ERR_UNSUPPORTED },
        { "palette 4-bit: unsupported", 4, 4, 4, 3, 0, 0, 0, BMF_ERR_UNSUPPORTED },
        { "gray 1-bit: unsupported", 4, 4, 1, 0, 0, 0, 0, BMF_ERR_UNSUPPORTED },
        { "palette 16-bit: not a PNG combination", 4, 4, 16, 3, 0, 0, 0, BMF_ERR_INVALID },
        { "RGB 4-bit: not a PNG combination", 4, 4, 4, 2, 0, 0, 0, BMF_ERR_INVALID },
        { "color type 5", 4, 4, 8, 5, 0, 0, 0, BMF_ERR_INVALID },
        { "color type 7", 4, 4, 8, 7, 0, 0, 0, BMF_ERR_INVALID },
        { "compression method 1", 4, 4, 8, 2, 1, 0, 0, BMF_ERR_INVALID },
        { "filter method 1", 4, 4, 8, 2, 0, 1, 0, BMF_ERR_INVALID },
        { "interlace method 2", 4, 4, 8, 2, 0, 0, 2, BMF_ERR_INVALID },
        { "width 16385: range", 16385, 4, 8, 2, 0, 0, 0, BMF_ERR_RANGE },
        { "16384 x 16384 with 50 bytes of data: more than DEFLATE can expand", 16384, 16384, 8, 2, 0, 0, 0, BMF_ERR_INVALID },
    };
    for (i32 c = 0; c < (i32)(sizeof headers / sizeof headers[0]); c++) {
        png_test_begin(&b);
        png_test_ihdr(&b, headers[c].w, headers[c].h, headers[c].depth, headers[c].color, headers[c].compression, headers[c].filter, headers[c].interlace);
        png_test_chunk(&b, "IDAT", idat, (u32)idat_size);
        png_test_chunk(&b, "IEND", 0, 0);
        png_test_expect(t, &b, arena, headers[c].name, headers[c].expected, __LINE__);
    }

    // Chunk order and contents. Each row: the chunks between IHDR and IEND.
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 0, 0, 0, 0); png_test_chunk(&b, "PLTE", palette3, 9); png_test_chunk(&b, "IDAT", idat, (u32)idat_size); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "PLTE in a gray image", BMF_ERR_INVALID, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 3, 0, 0, 0); png_test_chunk(&b, "PLTE", palette3, 8); png_test_chunk(&b, "IDAT", idat_palette, (u32)idat_palette_size); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "PLTE length not a multiple of 3", BMF_ERR_INVALID, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 3, 0, 0, 0); png_test_chunk(&b, "IDAT", idat_palette, (u32)idat_palette_size); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "palette image without PLTE", BMF_ERR_INVALID, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 3, 0, 0, 0); png_test_chunk(&b, "PLTE", palette3, 9); png_test_chunk(&b, "IDAT", idat_palette, (u32)idat_palette_size); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "valid palette image", BMF_OK, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 3, 0, 0, 0); png_test_chunk(&b, "PLTE", palette3, 9); png_test_chunk(&b, "PLTE", palette3, 9); png_test_chunk(&b, "IDAT", idat_palette, (u32)idat_palette_size); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "two PLTE", BMF_ERR_INVALID, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 3, 0, 0, 0); png_test_chunk(&b, "IDAT", idat_palette, (u32)idat_palette_size); png_test_chunk(&b, "PLTE", palette3, 9); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "PLTE after IDAT", BMF_ERR_INVALID, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 3, 0, 0, 0); png_test_chunk(&b, "PLTE", palette3, 9); png_test_chunk(&b, "IDAT", idat_bad_index, (u32)idat_bad_index_size); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "palette index past the palette", BMF_ERR_INVALID, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 3, 0, 0, 0); png_test_chunk(&b, "tRNS", alpha4, 3); png_test_chunk(&b, "PLTE", palette3, 9); png_test_chunk(&b, "IDAT", idat_palette, (u32)idat_palette_size); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "tRNS before PLTE", BMF_ERR_INVALID, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 3, 0, 0, 0); png_test_chunk(&b, "PLTE", palette3, 9); png_test_chunk(&b, "tRNS", alpha4, 4); png_test_chunk(&b, "IDAT", idat_palette, (u32)idat_palette_size); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "tRNS longer than the palette", BMF_ERR_INVALID, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 3, 0, 0, 0); png_test_chunk(&b, "PLTE", palette3, 9); png_test_chunk(&b, "IDAT", idat_palette, (u32)idat_palette_size); png_test_chunk(&b, "tRNS", alpha4, 3); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "tRNS after IDAT", BMF_ERR_INVALID, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 6, 0, 0, 0); png_test_chunk(&b, "tRNS", key6, 6); png_test_chunk(&b, "IDAT", idat, (u32)idat_size); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "tRNS in an RGBA image", BMF_ERR_INVALID, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 2, 0, 0, 0); png_test_chunk(&b, "tRNS", key2, 2); png_test_chunk(&b, "IDAT", idat, (u32)idat_size); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "RGB tRNS of 2 bytes", BMF_ERR_INVALID, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 2, 0, 0, 0); png_test_chunk(&b, "tRNS", key6, 6); png_test_chunk(&b, "IDAT", idat, (u32)idat_size); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "RGB tRNS of 6 bytes: valid", BMF_OK, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 2, 0, 0, 0); png_test_chunk(&b, "IDAT", idat, 10); png_test_chunk(&b, "tEXt", (const u8*)"a\0b", 3);
    png_test_chunk(&b, "IDAT", idat + 10, (u32)idat_size - 10); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "IDAT chunks not consecutive", BMF_ERR_INVALID, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 2, 0, 0, 0); png_test_chunk(&b, "IDAT", idat, 10); png_test_chunk(&b, "abCD", 0, 0);
    png_test_chunk(&b, "IDAT", idat + 10, (u32)idat_size - 10); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "IDAT chunks split by an empty ancillary chunk", BMF_ERR_INVALID, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 2, 0, 0, 0); png_test_chunk(&b, "IDAT", idat, 10); png_test_chunk(&b, "IDAT", 0, 0);
    png_test_chunk(&b, "IDAT", idat + 10, (u32)idat_size - 10); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "IDAT in three chunks, one empty: valid", BMF_OK, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 2, 0, 0, 0); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "no IDAT", BMF_ERR_INVALID, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 2, 0, 0, 0); png_test_chunk(&b, "IDAT", idat, (u32)idat_size); png_test_chunk(&b, "IEND", key2, 2);
    png_test_expect(t, &b, arena, "IEND with data", BMF_ERR_INVALID, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 2, 0, 0, 0); png_test_chunk(&b, "ABCD", key2, 2); png_test_chunk(&b, "IDAT", idat, (u32)idat_size); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "unknown critical chunk", BMF_ERR_UNSUPPORTED, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 2, 0, 0, 0); png_test_chunk(&b, "abCD", key2, 2); png_test_chunk(&b, "IDAT", idat, (u32)idat_size); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "unknown ancillary chunk: skipped", BMF_OK, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 2, 0, 0, 0); png_test_chunk(&b, "ab1D", key2, 2); png_test_chunk(&b, "IDAT", idat, (u32)idat_size); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "chunk type with a digit", BMF_ERR_INVALID, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 2, 0, 0, 0); png_test_chunk(&b, "IDAT", idat_short, (u32)idat_short_size); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "one row of image data missing", BMF_ERR_INVALID, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 2, 0, 0, 0); png_test_chunk(&b, "IDAT", idat_two_short, (u32)idat_two_short_size); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "two bytes of image data missing", BMF_ERR_INVALID, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 2, 0, 0, 0); png_test_chunk(&b, "IDAT", idat_long, (u32)idat_long_size); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "one byte of image data too many", BMF_ERR_INVALID, __LINE__);
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 2, 0, 0, 0); png_test_chunk(&b, "IDAT", idat_filter5, (u32)idat_filter5_size); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "filter type 5", BMF_ERR_INVALID, __LINE__);
    idat[idat_size - 1] ^= 1;
    png_test_begin(&b); png_test_ihdr(&b, 4, 4, 8, 2, 0, 0, 0); png_test_chunk(&b, "IDAT", idat, (u32)idat_size); png_test_chunk(&b, "IEND", 0, 0);
    png_test_expect(t, &b, arena, "zlib Adler-32 mismatch (valid chunk CRC)", BMF_ERR_INVALID, __LINE__);
    idat[idat_size - 1] ^= 1;

    // An arena too small for the image: BMF_ERR_RANGE before any push.
    static bmf_arena small;
    if (!small.base) {
        u8* base = (u8*)bmf_platform_reserve(2 * BMF_PAGE_GRANULE);
        bmf_arena_init(&small, "png_small", base, BMF_PAGE_GRANULE);
    }
    bmf_arena_reset(&small);
    ref_png_desc d;
    u8 key[6];
    png_test_make(&d, 200, 200, 6, 0, 5, key);
    d.deflate_mode = REF_DEFLATE_DYNAMIC;
    d.block_size = 4000;
    i64 size = ref_png_write(&d, png_test_png);
    bmf_png_image image;
    bmf_check(t, bmf_png_decode(png_test_png, size, &small, &image) == BMF_ERR_RANGE && small.used == 0 && image.rgba == 0,
              __FILE__, __LINE__, "arena too small: range, nothing pushed");
    // The output stays when temporaries are popped: decode twice into one arena, both intact.
    bmf_arena* shared = decode_test_arena();
    bmf_png_image first, second;
    bmf_err e1 = bmf_png_decode(png_test_png, size, shared, &first);
    bmf_err e2 = bmf_png_decode(png_test_png, size, shared, &second);
    bmf_check(t, e1 == BMF_OK && e2 == BMF_OK && first.rgba != second.rgba && png_test_pixels_equal(&first, 200, 200, png_test_expected_rgba) &&
                 png_test_pixels_equal(&second, 200, 200, png_test_expected_rgba) && shared->used <= 2 * (200 * 200 * 4 + 64),
              __FILE__, __LINE__, "two decodes in one arena: only the two images remain");
    (void)valid;
}

// ---------------------------------------------------------------- png.fuzz
static void png_test_fix_crcs(u8* p, i64 size) {
    for (i64 pos = 8; size - pos >= 12;) {
        u32 length = png_test_be32(p + pos);
        if (length > size - pos - 12) return;
        u32 crc = bmf_crc32(0, p + pos + 4, (i64)length + 4);
        u8* c = p + pos + 8 + length;
        c[0] = (u8)(crc >> 24); c[1] = (u8)(crc >> 16); c[2] = (u8)(crc >> 8); c[3] = (u8)crc;
        pos += 12 + (i64)length;
    }
}

static void test_png_fuzz(bmf_test* t) {
    enum { CORPUS = 10, ITERATIONS = 100000 };
    static u8 corpus[CORPUS][16384];
    static i64 corpus_size[CORPUS];
    static const i32 types[5] = { 0, 2, 3, 4, 6 };
    u8 key[6];
    for (i32 c = 0; c < CORPUS - 2; c++) {
        ref_png_desc d;
        png_test_make(&d, 7 + c, 5 + c % 3, types[c % 5], c % 2 == 0, (u32)(c + 77), key);
        d.interlaced = c % 3 == 0;
        d.filter = 5;
        d.deflate_mode = c % 4 == 0 ? REF_DEFLATE_FIXED : c % 4 == 1 ? REF_DEFLATE_MIXED : REF_DEFLATE_DYNAMIC;
        d.block_size = 30;
        d.idat_split = c % 2 ? 40 : 0;
        corpus_size[c] = ref_png_write(&d, png_test_png);
        bmf_memcpy(corpus[c], png_test_png, corpus_size[c]);
    }
    corpus_size[CORPUS - 2] = (i64)sizeof INFLATE_PNG_PALETTE_ADAM7;
    bmf_memcpy(corpus[CORPUS - 2], INFLATE_PNG_PALETTE_ADAM7, sizeof INFLATE_PNG_PALETTE_ADAM7);
    corpus_size[CORPUS - 1] = (i64)sizeof INFLATE_PNG_RGB_KEY_SPLIT;
    bmf_memcpy(corpus[CORPUS - 1], INFLATE_PNG_RGB_KEY_SPLIT, sizeof INFLATE_PNG_RGB_KEY_SPLIT);
    i32 corpus_ok = 0;
    for (i32 c = 0; c < CORPUS; c++) {
        bmf_png_image image;
        corpus_ok += bmf_png_decode(corpus[c], corpus_size[c], decode_test_arena(), &image) == BMF_OK;
    }
    bmf_check_eq_i64(t, corpus_ok, CORPUS, __FILE__, __LINE__, "the unmutated corpus decodes");

    static u8 buffer[16384 + 64];
    u32 rng = 0x0B30u;
    i64 results[5] = { 0, 0, 0, 0, 0 };   // ok, invalid, unsupported, range, other
    i32 dirty = 0;
    bmf_arena* arena = decode_test_arena();
    for (i32 i = 0; i < ITERATIONS; i++) {
        i32 c = (i32)(decode_test_next(&rng) % CORPUS);
        bmf_memcpy(buffer, corpus[c], corpus_size[c]);
        i64 size = decode_test_mutate(buffer, corpus_size[c], (i64)sizeof buffer, &rng);
        if (decode_test_next(&rng) & 1) png_test_fix_crcs(buffer, size);
        bmf_arena_pop_to(arena, 0);
        bmf_png_image image;
        bmf_err err = bmf_png_decode(decode_test_input(buffer, size), size, arena, &image);
        if (err != BMF_OK && (arena->used != 0 || image.rgba)) dirty++;
        results[err == BMF_OK ? 0 : err == BMF_ERR_INVALID ? 1 : err == BMF_ERR_UNSUPPORTED ? 2 : err == BMF_ERR_RANGE ? 3 : 4]++;
    }
    bmf_check_eq_i64(t, results[4], 0, __FILE__, __LINE__, "only OK, INVALID, UNSUPPORTED or RANGE");
    bmf_check_eq_i64(t, dirty, 0, __FILE__, __LINE__, "every error leaves the arena and the output clean");
    char note[200];
    bmf_fmt_buf(note, (i32)sizeof note, "%i mutated files: %li decoded, %li invalid, %li unsupported, %li range",
                (i32)ITERATIONS, results[0], results[1], results[2], results[3]);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- png.decode_throughput
static void test_png_decode_throughput(bmf_test* t) {
    ref_png_desc d;
    u8 key[6];
    png_test_make(&d, 256, 256, 6, 0, 3, key);
    d.filter = 5;
    d.deflate_mode = REF_DEFLATE_DYNAMIC;
    d.block_size = 16384;
    i64 size = ref_png_write(&d, png_test_png);
    bmf_png_image image;
    i64 start = bmf_platform_time_ns();
    bmf_err err = bmf_png_decode(png_test_png, size, decode_test_arena(), &image);
    i64 elapsed = bmf_platform_time_ns() - start;
    bmf_check(t, err == BMF_OK && png_test_pixels_equal(&image, 256, 256, png_test_expected_rgba), __FILE__, __LINE__, "256x256 RGBA decodes");
    char note[128];
    bmf_fmt_buf(note, (i32)sizeof note, "256x256 RGBA (%li bytes) in %li us: %li Mpixel/s", size, elapsed / 1000,
                elapsed > 0 ? (i64)65536 * 1000 / elapsed : 0);
    bmf_test_note(t, note);
}
