// deflate_ref.c: test-only DEFLATE, zlib and PNG encoders (task 1B-30), written from RFC 1950,
// RFC 1951 and the PNG specification. They make the test corpus for src/base/base_inflate.c and
// tools/bake/png.c: every block type (stored, fixed, dynamic, mixed in one stream), LZ77 matches
// up to 258 bytes and 32 768 bytes back, length-limited Huffman codes with the 16/17/18
// run-length codes, every PNG color type at bit depth 8, all five filters, Adam7, palettes with
// tRNS, IDAT split over many chunks. Not fast and not a good compressor: greedy matching over hash
// chains, Huffman lengths limited by halving frequencies until they fit.

enum {
    REF_DEFLATE_STORED = 0,          // stored blocks only
    REF_DEFLATE_FIXED = 1,           // fixed Huffman codes, with matches
    REF_DEFLATE_DYNAMIC = 2,         // dynamic Huffman codes, with matches
    REF_DEFLATE_LITERALS = 3,        // dynamic codes, literals only (no distance codes in use)
    REF_DEFLATE_MIXED = 4,           // block types cycle stored, fixed, dynamic
    REF_DEFLATE_MODE_COUNT = 5,
    REF_MAX_INPUT = 1 << 20,
};

typedef struct ref_bits {
    u8* out;
    i64 capacity;
    i64 pos;
    u64 bits;
    i32 count;
    b32 overflow;
} ref_bits;

static void ref_put(ref_bits* w, u32 value, i32 n) {
    w->bits |= (u64)value << w->count;
    w->count += n;
    while (w->count >= 8) {
        if (w->pos < w->capacity) w->out[w->pos] = (u8)w->bits;
        else w->overflow = 1;
        w->pos++;
        w->bits >>= 8;
        w->count -= 8;
    }
}

static void ref_align(ref_bits* w) {
    if (w->count > 0) ref_put(w, 0, 8 - w->count);
}

// Huffman codes go out most significant bit first.
static void ref_put_code(ref_bits* w, u32 code, i32 length) {
    u32 reversed = 0;
    for (i32 i = 0; i < length; i++) reversed |= ((code >> i) & 1u) << (length - 1 - i);
    ref_put(w, reversed, length);
}

typedef struct ref_symbol {
    u16 length;     // 0: literal
    u16 value;      // the literal byte, or the distance
} ref_symbol;

static i32 ref_head[1 << 15];
static i32 ref_prev[REF_MAX_INPUT];
static ref_symbol ref_symbols[REF_MAX_INPUT];
static i32 ref_symbol_start[REF_MAX_INPUT + 1];   // input offset of each symbol

static u32 ref_hash3(const u8* p) { return ((u32)p[0] * 506832829u ^ (u32)p[1] * 2654435761u ^ (u32)p[2] * 40503u) >> 17; }

// Greedy LZ77 over hash chains (64 steps, window 32 768). Returns the symbol count.
static i32 ref_lz77(const u8* in, i32 n, b32 matches) {
    for (i32 i = 0; i < (1 << 15); i++) ref_head[i] = -1;
    i32 count = 0;
    for (i32 i = 0; i < n;) {
        i32 best_length = 0, best_distance = 0;
        if (matches && i + 3 <= n) {
            i32 candidate = ref_head[ref_hash3(in + i)];
            for (i32 steps = 0; candidate >= 0 && i - candidate <= 32768 && steps < 64; steps++) {
                i32 length = 0;
                while (length < 258 && i + length < n && in[candidate + length] == in[i + length]) length++;
                if (length > best_length) { best_length = length; best_distance = i - candidate; }
                candidate = ref_prev[candidate];
            }
        }
        i32 advance = best_length >= 3 ? best_length : 1;
        ref_symbol_start[count] = i;
        ref_symbols[count].length = (u16)(best_length >= 3 ? best_length : 0);
        ref_symbols[count].value = (u16)(best_length >= 3 ? best_distance : in[i]);
        count++;
        for (i32 k = 0; k < advance; k++, i++) {
            if (i + 3 > n) continue;
            u32 h = ref_hash3(in + i);
            ref_prev[i] = ref_head[h];
            ref_head[h] = i;
        }
    }
    ref_symbol_start[count] = n;
    return count;
}

// Huffman code lengths for freq[0..n) of at most `limit` bits (0 for unused symbols). One used
// symbol gets length 1. Lengths that come out too long halve the frequencies and retry.
static void ref_huffman_lengths(const u32* freq, i32 n, i32 limit, u8* lengths) {
    u32 f[288];
    for (i32 i = 0; i < n; i++) { f[i] = freq[i]; lengths[i] = 0; }
    for (;;) {
        i32 used = 0, last = 0;
        for (i32 i = 0; i < n; i++) if (f[i]) { used++; last = i; }
        if (used == 0) return;
        if (used == 1) { lengths[last] = 1; return; }
        u64 weight[576];
        i32 parent[576], symbol_node[288];
        b32 active[576];
        i32 nodes = 0;
        for (i32 i = 0; i < n; i++) {
            symbol_node[i] = -1;
            if (!f[i]) continue;
            symbol_node[i] = nodes;
            weight[nodes] = f[i];
            parent[nodes] = -1;
            active[nodes] = 1;
            nodes++;
        }
        for (i32 merges = 0; merges < used - 1; merges++) {
            i32 a = -1, b = -1;
            for (i32 k = 0; k < nodes; k++) {
                if (!active[k]) continue;
                if (a < 0 || weight[k] < weight[a]) { b = a; a = k; }
                else if (b < 0 || weight[k] < weight[b]) b = k;
            }
            weight[nodes] = weight[a] + weight[b];
            parent[nodes] = -1;
            active[nodes] = 1;
            parent[a] = parent[b] = nodes;
            active[a] = active[b] = 0;
            nodes++;
        }
        i32 longest = 0;
        for (i32 i = 0; i < n; i++) {
            if (symbol_node[i] < 0) continue;
            i32 depth = 0;
            for (i32 k = symbol_node[i]; parent[k] >= 0; k = parent[k]) depth++;
            lengths[i] = (u8)depth;
            if (depth > longest) longest = depth;
        }
        if (longest <= limit) return;
        for (i32 i = 0; i < n; i++) if (f[i]) f[i] = (f[i] + 1) / 2;
    }
}

// Canonical codes from lengths (RFC 1951 3.2.2).
static void ref_canonical(const u8* lengths, i32 n, u32* codes) {
    i32 count[16] = { 0 };
    u32 next[16];
    for (i32 i = 0; i < n; i++) count[lengths[i]]++;
    count[0] = 0;
    u32 code = 0;
    for (i32 bits = 1; bits < 16; bits++) {
        code = (code + (u32)count[bits - 1]) << 1;
        next[bits] = code;
    }
    for (i32 i = 0; i < n; i++) codes[i] = lengths[i] ? next[lengths[i]]++ : 0;
}

static const u16 REF_LENGTH_BASE[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const u8 REF_LENGTH_EXTRA[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const u16 REF_DISTANCE_BASE[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const u8 REF_DISTANCE_EXTRA[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
static const u8 REF_CODE_LENGTH_ORDER[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };

static i32 ref_length_symbol(i32 length) {
    i32 s = 28;
    while (REF_LENGTH_BASE[s] > length) s--;
    return s;
}
static i32 ref_distance_symbol(i32 distance) {
    i32 s = 29;
    while (REF_DISTANCE_BASE[s] > distance) s--;
    return s;
}

static void ref_stored_block(ref_bits* w, const u8* in, i32 length, b32 final) {
    ref_put(w, final ? 1u : 0u, 1);
    ref_put(w, 0, 2);
    ref_align(w);
    ref_put(w, (u32)length, 16);
    ref_put(w, (u32)length ^ 0xFFFFu, 16);
    for (i32 i = 0; i < length; i++) ref_put(w, in[i], 8);
}

// One Huffman block of symbols [first, last). type 1 fixed, 2 dynamic.
static void ref_huffman_block(ref_bits* w, i32 first, i32 last, i32 type, b32 final) {
    u8 litlen_lengths[288], distance_lengths[32];
    u32 litlen_codes[288], distance_codes[32];
    i32 literal_count = 286, distance_count = 30;
    if (type == 1) {
        for (i32 i = 0; i < 288; i++) litlen_lengths[i] = (u8)(i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8);
        for (i32 i = 0; i < 32; i++) distance_lengths[i] = 5;
        literal_count = 288;
        distance_count = 32;
    } else {
        u32 litlen_freq[288] = { 0 }, distance_freq[32] = { 0 };
        for (i32 s = first; s < last; s++) {
            if (ref_symbols[s].length == 0) {
                litlen_freq[ref_symbols[s].value]++;
            } else {
                litlen_freq[257 + ref_length_symbol(ref_symbols[s].length)]++;
                distance_freq[ref_distance_symbol(ref_symbols[s].value)]++;
            }
        }
        litlen_freq[256] = 1;
        ref_huffman_lengths(litlen_freq, 286, 15, litlen_lengths);
        ref_huffman_lengths(distance_freq, 30, 15, distance_lengths);
        literal_count = 286;
        while (literal_count > 257 && litlen_lengths[literal_count - 1] == 0) literal_count--;
        distance_count = 30;
        while (distance_count > 1 && distance_lengths[distance_count - 1] == 0) distance_count--;
    }
    ref_canonical(litlen_lengths, literal_count, litlen_codes);
    ref_canonical(distance_lengths, distance_count, distance_codes);
    ref_put(w, final ? 1u : 0u, 1);
    ref_put(w, (u32)type, 2);
    if (type == 2) {
        // The code lengths, run-length coded: tokens (symbol, extra bits, extra value).
        u8 all[286 + 30];
        i32 total = literal_count + distance_count;
        for (i32 i = 0; i < literal_count; i++) all[i] = litlen_lengths[i];
        for (i32 i = 0; i < distance_count; i++) all[literal_count + i] = distance_lengths[i];
        u8 token_symbol[316], token_bits[316], token_extra[316];
        i32 tokens = 0;
        for (i32 i = 0; i < total;) {
            i32 run = 1;
            while (i + run < total && all[i + run] == all[i]) run++;
            if (all[i] == 0 && run >= 3) {
                i32 take = run > 138 ? 138 : run;
                if (take >= 11) { token_symbol[tokens] = 18; token_bits[tokens] = 7; token_extra[tokens] = (u8)(take - 11); }
                else { token_symbol[tokens] = 17; token_bits[tokens] = 3; token_extra[tokens] = (u8)(take - 3); }
                tokens++;
                i += take;
            } else if (all[i] != 0 && run >= 4) {
                token_symbol[tokens] = all[i]; token_bits[tokens] = 0; token_extra[tokens] = 0; tokens++;
                i32 rest = run - 1;
                i32 take = rest > 6 ? 6 : rest;
                token_symbol[tokens] = 16; token_bits[tokens] = 2; token_extra[tokens] = (u8)(take - 3); tokens++;
                i += 1 + take;
            } else {
                token_symbol[tokens] = all[i]; token_bits[tokens] = 0; token_extra[tokens] = 0; tokens++;
                i++;
            }
        }
        u32 code_length_freq[19] = { 0 };
        for (i32 t = 0; t < tokens; t++) code_length_freq[token_symbol[t]]++;
        u8 code_length_lengths[19];
        u32 code_length_codes[19];
        ref_huffman_lengths(code_length_freq, 19, 7, code_length_lengths);
        ref_canonical(code_length_lengths, 19, code_length_codes);
        i32 code_length_count = 19;
        while (code_length_count > 4 && code_length_lengths[REF_CODE_LENGTH_ORDER[code_length_count - 1]] == 0) code_length_count--;
        ref_put(w, (u32)(literal_count - 257), 5);
        ref_put(w, (u32)(distance_count - 1), 5);
        ref_put(w, (u32)(code_length_count - 4), 4);
        for (i32 i = 0; i < code_length_count; i++) ref_put(w, code_length_lengths[REF_CODE_LENGTH_ORDER[i]], 3);
        for (i32 t = 0; t < tokens; t++) {
            ref_put_code(w, code_length_codes[token_symbol[t]], code_length_lengths[token_symbol[t]]);
            if (token_bits[t]) ref_put(w, token_extra[t], token_bits[t]);
        }
    }
    for (i32 s = first; s < last; s++) {
        if (ref_symbols[s].length == 0) {
            ref_put_code(w, litlen_codes[ref_symbols[s].value], litlen_lengths[ref_symbols[s].value]);
            continue;
        }
        i32 ls = ref_length_symbol(ref_symbols[s].length);
        ref_put_code(w, litlen_codes[257 + ls], litlen_lengths[257 + ls]);
        ref_put(w, (u32)(ref_symbols[s].length - REF_LENGTH_BASE[ls]), REF_LENGTH_EXTRA[ls]);
        i32 ds = ref_distance_symbol(ref_symbols[s].value);
        ref_put_code(w, distance_codes[ds], distance_lengths[ds]);
        ref_put(w, (u32)(ref_symbols[s].value - REF_DISTANCE_BASE[ds]), REF_DISTANCE_EXTRA[ds]);
    }
    ref_put_code(w, litlen_codes[256], litlen_lengths[256]);
}

// Raw DEFLATE of in[0..n) (n <= REF_MAX_INPUT) in `mode`, a new block every block_size symbols
// (stored: bytes, at most 65535). Returns the size, or -1 when out_capacity is too small.
static i64 ref_deflate(const u8* in, i32 n, i32 mode, i32 block_size, u8* out, i64 out_capacity) {
    BMF_ASSERT(n >= 0 && n <= REF_MAX_INPUT && block_size >= 1);
    ref_bits w = { out, out_capacity, 0, 0, 0, 0 };
    if (mode == REF_DEFLATE_STORED) {
        i32 size = block_size > 65535 ? 65535 : block_size;
        i32 pos = 0;
        do {
            i32 length = n - pos < size ? n - pos : size;
            ref_stored_block(&w, in + pos, length, pos + length == n);
            pos += length;
        } while (pos < n);
    } else {
        i32 count = ref_lz77(in, n, mode != REF_DEFLATE_LITERALS);
        i32 block = 0;
        i32 first = 0;
        do {
            i32 last = count - first < block_size ? count : first + block_size;
            b32 final = last == count;
            i32 type = mode == REF_DEFLATE_FIXED ? 1 : mode == REF_DEFLATE_MIXED ? block % 3 : 2;
            i32 bytes = ref_symbol_start[last] - ref_symbol_start[first];
            if (type == 0 && bytes > 65535) type = 2;
            if (type == 0) ref_stored_block(&w, in + ref_symbol_start[first], bytes, final);
            else ref_huffman_block(&w, first, last, type, final);
            first = last;
            block++;
        } while (first < count);
    }
    ref_align(&w);
    return w.overflow ? -1 : w.pos;
}

// zlib stream (header 0x78 0x01, DEFLATE, Adler-32). Returns the size or -1.
static i64 ref_zlib(const u8* in, i32 n, i32 mode, i32 block_size, u8* out, i64 out_capacity) {
    if (out_capacity < 6) return -1;
    out[0] = 0x78;
    out[1] = 0x01;
    i64 size = ref_deflate(in, n, mode, block_size, out + 2, out_capacity - 6);
    if (size < 0) return -1;
    u32 adler = bmf_adler32(1, in, n);
    u8* tail = out + 2 + size;
    tail[0] = (u8)(adler >> 24); tail[1] = (u8)(adler >> 16); tail[2] = (u8)(adler >> 8); tail[3] = (u8)adler;
    return size + 6;
}

// ---------------------------------------------------------------- PNG
typedef struct ref_png_desc {
    const u8* samples;     // width * height pixels in the color type's layout (1 index for palettes)
    i32 width, height;
    i32 color_type;        // 0, 2, 3, 4, 6
    b32 interlaced;
    i32 filter;            // 0..4, or 5: cycle 0..4 by row number within each pass
    i32 deflate_mode;      // REF_DEFLATE_*
    i32 block_size;
    i32 idat_split;        // bytes per IDAT chunk (0: one chunk)
    const u8* palette;     // RGB triples
    i32 palette_count;
    const u8* transparency;   // tRNS body (0: none)
    i32 transparency_length;
    b32 ancillary;         // add gAMA and tEXt chunks before PLTE
} ref_png_desc;

static u8 ref_png_rows[REF_MAX_INPUT];
static u8 ref_png_zlib[REF_MAX_INPUT + 65536];

static void ref_png_chunk(u8* out, i64* pos, const char* type, const u8* body, u32 length) {
    u8* p = out + *pos;
    p[0] = (u8)(length >> 24); p[1] = (u8)(length >> 16); p[2] = (u8)(length >> 8); p[3] = (u8)length;
    bmf_memcpy(p + 4, type, 4);
    if (length) bmf_memcpy(p + 8, body, length);
    u32 crc = bmf_crc32(0, p + 4, (i64)length + 4);
    p[8 + length] = (u8)(crc >> 24); p[9 + length] = (u8)(crc >> 16); p[10 + length] = (u8)(crc >> 8); p[11 + length] = (u8)crc;
    *pos += 12 + (i64)length;
}

static u8 ref_paeth(i32 a, i32 b, i32 c) {
    i32 p = a + b - c;
    i32 pa = p > a ? p - a : a - p, pb = p > b ? p - b : b - p, pc = p > c ? p - c : c - p;
    return (u8)(pa <= pb && pa <= pc ? a : pb <= pc ? b : c);
}

// Writes the PNG into out (capacity checked by the caller: rows + 64 KiB is always enough).
// Returns its size.
static i64 ref_png_write(const ref_png_desc* d, u8* out) {
    static const i32 channels_of[7] = { 1, 0, 3, 1, 2, 0, 4 };
    static const u8 adam7[7][4] = { { 0, 0, 8, 8 }, { 4, 0, 8, 8 }, { 0, 4, 4, 8 }, { 2, 0, 4, 4 }, { 0, 2, 2, 4 }, { 1, 0, 2, 2 }, { 0, 1, 1, 2 } };
    i32 channels = channels_of[d->color_type];
    i32 rows_size = 0;
    for (i32 p = 0; p < (d->interlaced ? 7 : 1); p++) {
        i32 x0 = d->interlaced ? adam7[p][0] : 0, y0 = d->interlaced ? adam7[p][1] : 0;
        i32 xs = d->interlaced ? adam7[p][2] : 1, ys = d->interlaced ? adam7[p][3] : 1;
        i32 pw = d->width > x0 ? (d->width - x0 + xs - 1) / xs : 0;
        i32 ph = d->height > y0 ? (d->height - y0 + ys - 1) / ys : 0;
        if (pw == 0 || ph == 0) continue;
        i32 stride = pw * channels;
        for (i32 y = 0; y < ph; y++) {
            i32 filter = d->filter == 5 ? y % 5 : d->filter;
            u8* line = ref_png_rows + rows_size;
            line[0] = (u8)filter;
            for (i32 i = 0; i < stride; i++) {
                i32 x = x0 + (i / channels) * xs, c = i % channels;
                i32 row = y0 + y * ys;
                i32 value = d->samples[((i64)row * d->width + x) * channels + c];
                i32 a = i >= channels ? d->samples[((i64)row * d->width + x - xs) * channels + c] : 0;
                i32 b = y > 0 ? d->samples[((i64)(row - ys) * d->width + x) * channels + c] : 0;
                i32 cc = y > 0 && i >= channels ? d->samples[((i64)(row - ys) * d->width + x - xs) * channels + c] : 0;
                i32 predictor = filter == 0 ? 0 : filter == 1 ? a : filter == 2 ? b : filter == 3 ? (a + b) / 2 : ref_paeth(a, b, cc);
                line[1 + i] = (u8)(value - predictor);
            }
            rows_size += 1 + stride;
        }
    }
    i64 compressed = ref_zlib(ref_png_rows, rows_size, d->deflate_mode, d->block_size, ref_png_zlib, (i64)sizeof ref_png_zlib);
    BMF_ASSERT(compressed > 0 && "ref_png_write: zlib buffer too small");
    static const u8 signature[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    bmf_memcpy(out, signature, 8);
    i64 pos = 8;
    u8 header[13] = { (u8)(d->width >> 24), (u8)(d->width >> 16), (u8)(d->width >> 8), (u8)d->width,
                      (u8)(d->height >> 24), (u8)(d->height >> 16), (u8)(d->height >> 8), (u8)d->height,
                      8, (u8)d->color_type, 0, 0, (u8)(d->interlaced ? 1 : 0) };
    ref_png_chunk(out, &pos, "IHDR", header, 13);
    if (d->ancillary) {
        static const u8 gamma[4] = { 0, 0, 0xB1, 0x8F };
        ref_png_chunk(out, &pos, "gAMA", gamma, 4);
        ref_png_chunk(out, &pos, "tEXt", (const u8*)"Software\0bmf", 12);
    }
    if (d->palette) ref_png_chunk(out, &pos, "PLTE", d->palette, (u32)d->palette_count * 3);
    if (d->transparency) ref_png_chunk(out, &pos, "tRNS", d->transparency, (u32)d->transparency_length);
    i64 split = d->idat_split > 0 ? d->idat_split : compressed;
    for (i64 i = 0; i < compressed; i += split)
        ref_png_chunk(out, &pos, "IDAT", ref_png_zlib + i, (u32)(compressed - i < split ? compressed - i : split));
    ref_png_chunk(out, &pos, "IEND", 0, 0);
    return pos;
}
