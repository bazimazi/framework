// png.c: the baker's PNG decoder (task 1B-30). Contract in png.h.
//
// Two passes over the chunk list: the first checks every CRC and the order rules and reads IHDR,
// PLTE and tRNS; the second joins the IDAT bodies. Then one zlib inflate into the filtered rows
// (their exact size is known from the header, so the output buffer is that size), unfiltering in
// place pass by pass (Adam7: 7 reduced images, each with its own first row), and expansion of
// each pixel to RGBA at its place in the image.

#include "png.h"

static u32 png_be32(const u8* p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | (u32)p[3]; }
static u32 png_be16(const u8* p) { return (u32)p[0] << 8 | (u32)p[1]; }

static b32 png_chunk_is(const u8* type, const char* name) { return bmf_memcmp(type, name, 4) == 0; }

// Adam7 passes: first column, first row, column step, row step. A non-interlaced image is one
// pass {0, 0, 1, 1}.
static const u8 PNG_ADAM7[7][4] = { { 0, 0, 8, 8 }, { 4, 0, 8, 8 }, { 0, 4, 4, 8 }, { 2, 0, 4, 4 },
                                    { 0, 2, 2, 4 }, { 1, 0, 2, 2 }, { 0, 1, 1, 2 } };

static u8 png_decode_paeth(i32 a, i32 b, i32 c) {
    i32 p = a + b - c;
    i32 pa = p > a ? p - a : a - p;
    i32 pb = p > b ? p - b : b - p;
    i32 pc = p > c ? p - c : c - p;
    if (pa <= pb && pa <= pc) return (u8)a;
    if (pb <= pc) return (u8)b;
    return (u8)c;
}

bmf_err bmf_png_decode(const u8* data, i64 size, bmf_arena* arena, bmf_png_image* out) {
    BMF_ASSERT((data || size == 0) && size >= 0 && arena && out);
    bmf_memset(out, 0, sizeof *out);
    static const u8 signature[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    if (size < 8 || bmf_memcmp(data, signature, 8) != 0) return BMF_ERR_INVALID;

    // ---- pass 1: chunks, CRCs, order; IHDR, PLTE, tRNS; total IDAT size
    i32 width = 0, height = 0, color_type = -1;
    b32 interlaced = 0;
    u8 palette[256 * 4];
    i32 palette_count = 0;
    b32 have_palette = 0, have_transparency = 0;
    u32 key[3] = { 0, 0, 0 };   // tRNS color key of gray (key[0]) or RGB images; values over 255 match nothing
    i64 idat_total = 0, first_idat = -1;
    b32 idat_ended = 0, have_end = 0;
    for (i64 pos = 8, index = 0; !have_end; index++) {
        if (size - pos < 12) return BMF_ERR_INVALID;   // truncated, or no IEND
        u32 length = png_be32(data + pos);
        if (length > 0x7FFFFFFFu || size - pos - 12 < (i64)length) return BMF_ERR_INVALID;
        const u8* type = data + pos + 4;
        const u8* body = data + pos + 8;
        for (i32 i = 0; i < 4; i++) {
            u8 c = (u8)(type[i] | 0x20);
            if (c < 'a' || c > 'z') return BMF_ERR_INVALID;
        }
        if (bmf_crc32(0, type, (i64)length + 4) != png_be32(body + length)) return BMF_ERR_INVALID;
        b32 is_idat = png_chunk_is(type, "IDAT");
        if (first_idat >= 0 && !is_idat) idat_ended = 1;
        if (index == 0 && !png_chunk_is(type, "IHDR")) return BMF_ERR_INVALID;
        if (png_chunk_is(type, "IHDR")) {
            if (index != 0 || length != 13) return BMF_ERR_INVALID;
            u32 w = png_be32(body), h = png_be32(body + 4);
            u32 depth = body[8], color = body[9];
            if (w == 0 || h == 0 || w > 0x7FFFFFFFu || h > 0x7FFFFFFFu) return BMF_ERR_INVALID;
            b32 depth_allowed = color == 0 ? (depth == 1 || depth == 2 || depth == 4 || depth == 8 || depth == 16)
                              : color == 3 ? (depth == 1 || depth == 2 || depth == 4 || depth == 8)
                              : (color == 2 || color == 4 || color == 6) ? (depth == 8 || depth == 16) : 0;
            if (!depth_allowed) return BMF_ERR_INVALID;
            if (body[10] != 0 || body[11] != 0 || body[12] > 1) return BMF_ERR_INVALID;   // compression, filter method, interlace
            if (depth != 8) return BMF_ERR_UNSUPPORTED;
            if (w > BMF_PNG_MAX_DIMENSION || h > BMF_PNG_MAX_DIMENSION) return BMF_ERR_RANGE;
            width = (i32)w;
            height = (i32)h;
            color_type = (i32)color;
            interlaced = body[12];
        } else if (png_chunk_is(type, "PLTE")) {
            if (have_palette || first_idat >= 0 || have_transparency) return BMF_ERR_INVALID;
            if (length == 0 || length % 3 != 0 || length > 768 || color_type == 0 || color_type == 4) return BMF_ERR_INVALID;
            palette_count = (i32)(length / 3);
            for (i32 i = 0; i < palette_count; i++) {
                palette[i * 4 + 0] = body[i * 3 + 0];
                palette[i * 4 + 1] = body[i * 3 + 1];
                palette[i * 4 + 2] = body[i * 3 + 2];
                palette[i * 4 + 3] = 255;
            }
            have_palette = 1;
        } else if (png_chunk_is(type, "tRNS")) {
            if (have_transparency || first_idat >= 0) return BMF_ERR_INVALID;
            if (color_type == 3) {
                if (!have_palette || (i32)length > palette_count) return BMF_ERR_INVALID;
                for (u32 i = 0; i < length; i++) palette[i * 4 + 3] = body[i];
            } else if (color_type == 0) {
                if (length != 2) return BMF_ERR_INVALID;
                key[0] = png_be16(body);
            } else if (color_type == 2) {
                if (length != 6) return BMF_ERR_INVALID;
                key[0] = png_be16(body);
                key[1] = png_be16(body + 2);
                key[2] = png_be16(body + 4);
            } else {
                return BMF_ERR_INVALID;   // gray + alpha and RGBA have alpha already
            }
            have_transparency = 1;
        } else if (is_idat) {
            if (idat_ended) return BMF_ERR_INVALID;   // IDAT chunks must be consecutive
            if (first_idat < 0) first_idat = pos;
            idat_total += length;
        } else if (png_chunk_is(type, "IEND")) {
            if (length != 0) return BMF_ERR_INVALID;
            have_end = 1;
        } else if (!(type[0] & 0x20)) {
            return BMF_ERR_UNSUPPORTED;   // unknown critical chunk
        }
        pos += 12 + (i64)length;
    }
    if (first_idat < 0 || (color_type == 3 && !have_palette)) return BMF_ERR_INVALID;

    // ---- sizes: filtered rows of every pass, then the arena check
    static const i32 channels_of_type[7] = { 1, 0, 3, 1, 2, 0, 4 };
    i32 channels = channels_of_type[color_type];
    i32 pass_count = interlaced ? 7 : 1;
    i64 pass_width[7], pass_height[7];
    i64 filtered_size = 0;
    for (i32 p = 0; p < pass_count; p++) {
        i64 x0 = interlaced ? PNG_ADAM7[p][0] : 0, y0 = interlaced ? PNG_ADAM7[p][1] : 0;
        i64 xs = interlaced ? PNG_ADAM7[p][2] : 1, ys = interlaced ? PNG_ADAM7[p][3] : 1;
        pass_width[p] = width > x0 ? (width - x0 + xs - 1) / xs : 0;
        pass_height[p] = height > y0 ? (height - y0 + ys - 1) / ys : 0;
        if (pass_width[p] > 0 && pass_height[p] > 0) filtered_size += pass_height[p] * (1 + pass_width[p] * channels);
    }
    if (filtered_size > idat_total * 1032 + 1024) return BMF_ERR_INVALID;   // more than DEFLATE can expand to
    i64 rgba_size = (i64)width * height * 4;
    if (arena->reserved - arena->used < rgba_size + idat_total + filtered_size + 3 * 64) return BMF_ERR_RANGE;
    i64 mark = bmf_arena_mark(arena);
    u8* rgba = (u8*)bmf_arena_push(arena, rgba_size);
    i64 temporary_mark = bmf_arena_mark(arena);
    u8* joined = (u8*)bmf_arena_push(arena, idat_total > 0 ? idat_total : 1);
    u8* rows = (u8*)bmf_arena_push(arena, filtered_size);

    // ---- pass 2: join the IDAT bodies, inflate
    i64 joined_size = 0;
    for (i64 pos = first_idat; joined_size < idat_total;) {   // pass 1 checked these chunks
        u32 length = png_be32(data + pos);
        bmf_memcpy(joined + joined_size, data + pos + 8, length);
        joined_size += length;
        pos += 12 + (i64)length;
    }
    i64 inflated = 0;
    bmf_err err = bmf_zlib_inflate(joined, idat_total, rows, filtered_size, &inflated);
    if (err == BMF_ERR_RANGE || (err == BMF_OK && inflated != filtered_size)) err = BMF_ERR_INVALID;   // more or less data than the image
    if (err != BMF_OK) {
        bmf_arena_pop_to(arena, mark);
        return err;
    }

    // ---- unfilter each pass in place and place its pixels
    u8* row = rows;
    for (i32 p = 0; p < pass_count; p++) {
        if (pass_width[p] == 0 || pass_height[p] == 0) continue;
        i64 x0 = interlaced ? PNG_ADAM7[p][0] : 0, y0 = interlaced ? PNG_ADAM7[p][1] : 0;
        i64 xs = interlaced ? PNG_ADAM7[p][2] : 1, ys = interlaced ? PNG_ADAM7[p][3] : 1;
        i64 stride = pass_width[p] * channels;
        const u8* previous = 0;   // the unfiltered row above in this pass (0: the first row, all zeros)
        for (i64 y = 0; y < pass_height[p]; y++) {
            u8 filter = row[0];
            u8* line = row + 1;
            if (filter > 4) {
                bmf_arena_pop_to(arena, mark);
                return BMF_ERR_INVALID;
            }
            for (i64 i = 0; i < stride && filter != 0; i++) {
                i32 a = i >= channels ? line[i - channels] : 0;
                i32 b = previous ? previous[i] : 0;
                i32 c = previous && i >= channels ? previous[i - channels] : 0;
                i32 predictor = filter == 1 ? a : filter == 2 ? b : filter == 3 ? (a + b) / 2 : png_decode_paeth(a, b, c);
                line[i] = (u8)(line[i] + predictor);
            }
            for (i64 x = 0; x < pass_width[p]; x++) {
                const u8* s = line + x * channels;
                u8* d = rgba + ((y0 + y * ys) * width + x0 + x * xs) * 4;
                switch (color_type) {
                case 0:
                    d[0] = d[1] = d[2] = s[0];
                    d[3] = have_transparency && key[0] == s[0] ? 0 : 255;
                    break;
                case 2:
                    d[0] = s[0];
                    d[1] = s[1];
                    d[2] = s[2];
                    d[3] = have_transparency && key[0] == s[0] && key[1] == s[1] && key[2] == s[2] ? 0 : 255;
                    break;
                case 3:
                    if (s[0] >= palette_count) {   // index outside the palette
                        bmf_arena_pop_to(arena, mark);
                        return BMF_ERR_INVALID;
                    }
                    bmf_memcpy(d, palette + s[0] * 4, 4);
                    break;
                case 4:
                    d[0] = d[1] = d[2] = s[0];
                    d[3] = s[1];
                    break;
                default:
                    bmf_memcpy(d, s, 4);
                    break;
                }
            }
            previous = line;
            row += 1 + stride;
        }
    }
    bmf_arena_pop_to(arena, temporary_mark);
    out->rgba = rgba;
    out->width = width;
    out->height = height;
    return BMF_OK;
}
