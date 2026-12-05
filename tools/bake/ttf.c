// ttf.c: the baker's TrueType reader (task 2-20). Contract in ttf.h.

#include "ttf.h"

static inline u32 ttf_u16(const u8* p) { return (u32)p[0] << 8 | (u32)p[1]; }
static inline i32 ttf_i16(const u8* p) { return (i32)(i16)(u16)ttf_u16(p); }
static inline u32 ttf_u32(const u8* p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | (u32)p[3]; }

static bmf_err ttf_fail(bmf_err err, const char* why, const char** detail) {
    *detail = why;
    return err;
}

bmf_err bmf_ttf_open(const u8* data, i64 size, bmf_ttf_font* out, const char** detail) {
    BMF_ASSERT((data || size == 0) && size >= 0 && out && detail);
    bmf_memset(out, 0, sizeof *out);
    *detail = "";
    if (size < 12) return ttf_fail(BMF_ERR_INVALID, "shorter than the 12-byte font header", detail);
    u32 version = ttf_u32(data);
    if (version == 0x4F54544Fu) return ttf_fail(BMF_ERR_UNSUPPORTED, "CFF outlines ('OTTO'): only TrueType (glyf) outlines are read", detail);
    if (version == 0x74746366u) return ttf_fail(BMF_ERR_UNSUPPORTED, "a font collection ('ttcf'): bake one font per file", detail);
    if (version != 0x00010000u && version != 0x74727565u) return ttf_fail(BMF_ERR_INVALID, "not a TrueType font (sfnt version)", detail);
    i32 table_count = (i32)ttf_u16(data + 4);
    if ((i64)12 + (i64)table_count * 16 > size) return ttf_fail(BMF_ERR_INVALID, "the table directory runs past the file", detail);

    // ---- directory: each table inside the file
    static const char* const names[8] = { "head", "maxp", "hhea", "hmtx", "cmap", "loca", "glyf", "kern" };
    i64 offset[8] = { 0 }, length[8] = { 0 };
    b32 found[8] = { 0 };
    for (i32 t = 0; t < table_count; t++) {
        const u8* record = data + 12 + (i64)t * 16;
        u32 table_offset = ttf_u32(record + 8), table_length = ttf_u32(record + 12);
        if ((u64)table_offset + table_length > (u64)size) return ttf_fail(BMF_ERR_INVALID, "a table lies outside the file", detail);
        for (i32 k = 0; k < 8; k++) {
            if (found[k] || bmf_memcmp(record, names[k], 4) != 0) continue;
            found[k] = 1;
            offset[k] = table_offset;
            length[k] = table_length;
        }
    }
    static const char* const missing[7] = { "no head table", "no maxp table", "no hhea table", "no hmtx table", "no cmap table",
                                            "no loca table", "no glyf table (CFF or bitmap-only fonts are not read)" };
    for (i32 k = 0; k < 7; k++)
        if (!found[k]) return ttf_fail(BMF_ERR_INVALID, missing[k], detail);

    // ---- head, maxp, hhea
    const u8* head = data + offset[0];
    if (length[0] < 54) return ttf_fail(BMF_ERR_INVALID, "head: shorter than 54 bytes", detail);
    if (ttf_u32(head + 12) != 0x5F0F3CF5u) return ttf_fail(BMF_ERR_INVALID, "head: wrong magic number", detail);
    i32 units_per_em = (i32)ttf_u16(head + 18);
    if (units_per_em < 16 || units_per_em > 16384) return ttf_fail(BMF_ERR_INVALID, "head: unitsPerEm outside 16..16384", detail);
    i32 loca_format = ttf_i16(head + 50);
    if (loca_format != 0 && loca_format != 1) return ttf_fail(BMF_ERR_INVALID, "head: indexToLocFormat is not 0 or 1", detail);
    if (length[1] < 6) return ttf_fail(BMF_ERR_INVALID, "maxp: shorter than 6 bytes", detail);
    i32 glyph_count = (i32)ttf_u16(data + offset[1] + 4);
    if (glyph_count < 1) return ttf_fail(BMF_ERR_INVALID, "maxp: no glyphs", detail);
    const u8* hhea = data + offset[2];
    if (length[2] < 36) return ttf_fail(BMF_ERR_INVALID, "hhea: shorter than 36 bytes", detail);
    i32 hmetric_count = (i32)ttf_u16(hhea + 34);
    if (hmetric_count < 1 || hmetric_count > glyph_count) return ttf_fail(BMF_ERR_INVALID, "hhea: numberOfHMetrics outside 1..numGlyphs", detail);
    if (length[3] < (i64)hmetric_count * 4 + (i64)(glyph_count - hmetric_count) * 2) return ttf_fail(BMF_ERR_INVALID, "hmtx: shorter than its metrics", detail);
    if (length[5] < (i64)(glyph_count + 1) * (loca_format ? 4 : 2)) return ttf_fail(BMF_ERR_INVALID, "loca: shorter than numGlyphs + 1 offsets", detail);

    // ---- cmap: format 12 from (3, 10) or platform 0 first, then format 4 from (3, 1) or platform 0
    const u8* cmap = data + offset[4];
    i64 cmap_length = length[4];
    if (cmap_length < 4) return ttf_fail(BMF_ERR_INVALID, "cmap: shorter than its header", detail);
    i32 subtable_count = (i32)ttf_u16(cmap + 2);
    if (4 + (i64)subtable_count * 8 > cmap_length) return ttf_fail(BMF_ERR_INVALID, "cmap: encoding records run past the table", detail);
    i32 best_score = 0;
    i64 best_offset = 0;
    for (i32 s = 0; s < subtable_count; s++) {
        const u8* record = cmap + 4 + (i64)s * 8;
        u32 platform = ttf_u16(record), encoding = ttf_u16(record + 2), sub_offset = ttf_u32(record + 4);
        if ((i64)sub_offset + 4 > cmap_length) return ttf_fail(BMF_ERR_INVALID, "cmap: a subtable starts outside the table", detail);
        u32 format = ttf_u16(cmap + sub_offset);
        b32 unicode = platform == 0 || (platform == 3 && (encoding == 1 || encoding == 10));
        i32 score = !unicode ? 0 : format == 12 ? 2 : format == 4 ? 1 : 0;
        if (score > best_score) { best_score = score; best_offset = sub_offset; }
    }
    if (best_score == 0) return ttf_fail(BMF_ERR_UNSUPPORTED, "cmap: no Unicode subtable of format 4 or 12", detail);
    const u8* sub = cmap + best_offset;
    i64 sub_room = cmap_length - best_offset;
    i64 sub_size = 0;
    i32 format = (i32)ttf_u16(sub);
    if (format == 12) {
        if (sub_room < 16) return ttf_fail(BMF_ERR_INVALID, "cmap format 12: shorter than its header", detail);
        sub_size = ttf_u32(sub + 4);
        u32 group_count = ttf_u32(sub + 12);
        if (sub_size > sub_room || sub_size < 16 || (u64)group_count * 12 > (u64)(sub_size - 16))
            return ttf_fail(BMF_ERR_INVALID, "cmap format 12: groups run past the subtable", detail);
        for (u32 g = 0; g < group_count; g++) {   // sorted and non-overlapping, for the binary search
            const u8* group = sub + 16 + (i64)g * 12;
            u32 start = ttf_u32(group), end = ttf_u32(group + 4);
            if (start > end || (g > 0 && start <= ttf_u32(group - 8))) return ttf_fail(BMF_ERR_INVALID, "cmap format 12: groups not sorted", detail);
        }
    } else {
        if (sub_room < 14) return ttf_fail(BMF_ERR_INVALID, "cmap format 4: shorter than its header", detail);
        sub_size = ttf_u16(sub + 2);
        i32 segment_count = (i32)ttf_u16(sub + 6) / 2;
        if (sub_size > sub_room || segment_count < 1 || (ttf_u16(sub + 6) & 1) || 16 + (i64)segment_count * 8 > sub_size)
            return ttf_fail(BMF_ERR_INVALID, "cmap format 4: segment arrays run past the subtable", detail);
    }

    // ---- kern (optional): version 0, the first horizontal format 0 subtable; other kinds give no kerning
    i64 kern_offset = 0;
    i32 kern_count = 0;
    if (found[7] && length[7] >= 4 && ttf_u16(data + offset[7]) == 0) {
        const u8* kern = data + offset[7];
        i64 at = 4;
        i32 kern_tables = (i32)ttf_u16(kern + 2);
        for (i32 k = 0; k < kern_tables && kern_count == 0; k++) {
            if (at + 6 > length[7]) return ttf_fail(BMF_ERR_INVALID, "kern: a subtable header runs past the table", detail);
            i64 sub_length = ttf_u16(kern + at + 2);
            u32 coverage = ttf_u16(kern + at + 4);
            if (sub_length < 6 || at + sub_length > length[7]) return ttf_fail(BMF_ERR_INVALID, "kern: a subtable runs past the table", detail);
            if ((coverage >> 8) == 0 && (coverage & 0x7u) == 1u) {   // format 0, horizontal, not minimum, not cross-stream
                if (sub_length < 14) return ttf_fail(BMF_ERR_INVALID, "kern format 0: shorter than its header", detail);
                i32 pairs = (i32)ttf_u16(kern + at + 6);
                if (14 + (i64)pairs * 6 > sub_length) return ttf_fail(BMF_ERR_INVALID, "kern format 0: pairs run past the subtable", detail);
                for (i32 p = 1; p < pairs; p++) {
                    const u8* pair = kern + at + 14 + (i64)p * 6;
                    if (ttf_u32(pair) <= ttf_u32(pair - 6)) return ttf_fail(BMF_ERR_INVALID, "kern format 0: pairs not sorted", detail);
                }
                kern_offset = offset[7] + at + 14;
                kern_count = pairs;
            }
            at += sub_length;
        }
    }

    out->data = data;
    out->size = size;
    out->glyph_count = glyph_count;
    out->units_per_em = units_per_em;
    out->ascender = ttf_i16(hhea + 4);
    out->descender = ttf_i16(hhea + 6);
    out->line_gap = ttf_i16(hhea + 8);
    out->hmetric_count = hmetric_count;
    out->loca_long = loca_format == 1;
    out->loca_offset = offset[5];
    out->hmtx_offset = offset[3];
    out->glyf_offset = offset[6];
    out->glyf_size = length[6];
    out->cmap_format = format;
    out->cmap_offset = offset[4] + best_offset;
    out->cmap_size = sub_size;
    out->kern_offset = kern_offset;
    out->kern_count = kern_count;
    return BMF_OK;
}

i32 bmf_ttf_glyph_index(const bmf_ttf_font* font, u32 codepoint) {
    const u8* sub = font->data + font->cmap_offset;
    u32 glyph = 0;
    if (font->cmap_format == 12) {
        i32 low = 0, high = (i32)ttf_u32(sub + 12) - 1;
        while (low <= high) {
            i32 mid = low + (high - low) / 2;
            const u8* group = sub + 16 + (i64)mid * 12;
            u32 start = ttf_u32(group), end = ttf_u32(group + 4);
            if (codepoint < start) high = mid - 1;
            else if (codepoint > end) low = mid + 1;
            else { glyph = ttf_u32(group + 8) + (codepoint - start); break; }
        }
    } else {
        if (codepoint > 0xFFFFu) return 0;
        i32 segment_count = (i32)ttf_u16(sub + 6) / 2;
        const u8* ends = sub + 14;
        const u8* starts = ends + (i64)segment_count * 2 + 2;
        const u8* deltas = starts + (i64)segment_count * 2;
        const u8* range_offsets = deltas + (i64)segment_count * 2;
        for (i32 s = 0; s < segment_count; s++) {
            if (codepoint > ttf_u16(ends + (i64)s * 2)) continue;
            u32 start = ttf_u16(starts + (i64)s * 2);
            if (codepoint < start) return 0;
            u32 delta = ttf_u16(deltas + (i64)s * 2), range_offset = ttf_u16(range_offsets + (i64)s * 2);
            if (range_offset == 0) {
                glyph = (codepoint + delta) & 0xFFFFu;
            } else {
                // idRangeOffset counts bytes from its own position to the glyph id array entry.
                i64 at = (range_offsets - sub) + (i64)s * 2 + range_offset + (i64)(codepoint - start) * 2;
                if (at + 2 > font->cmap_size) return 0;
                glyph = ttf_u16(sub + at);
                if (glyph != 0) glyph = (glyph + delta) & 0xFFFFu;
            }
            break;
        }
    }
    return glyph < (u32)font->glyph_count ? (i32)glyph : 0;
}

i32 bmf_ttf_advance(const bmf_ttf_font* font, i32 glyph) {
    BMF_ASSERT(glyph >= 0 && glyph < font->glyph_count);
    i32 index = glyph < font->hmetric_count ? glyph : font->hmetric_count - 1;
    return (i32)ttf_u16(font->data + font->hmtx_offset + (i64)index * 4);
}

i32 bmf_ttf_kerning(const bmf_ttf_font* font, i32 left, i32 right) {
    u32 key = (u32)left << 16 | (u32)right;
    i32 low = 0, high = font->kern_count - 1;
    while (low <= high) {
        i32 mid = low + (high - low) / 2;
        const u8* pair = font->data + font->kern_offset + (i64)mid * 6;
        u32 at = ttf_u32(pair);
        if (key < at) high = mid - 1;
        else if (key > at) low = mid + 1;
        else return ttf_i16(pair + 4);
    }
    return 0;
}

// ---------------------------------------------------------------- outlines
typedef struct ttf_builder {
    const bmf_ttf_font* font;
    bmf_arena* arena;
    bmf_ttf_edge* edges;     // 0 in the counting pass; else room for the counted edges
    i32 edge_count;
    i32 contour_count;
    i32 component_count;     // components visited (nested ones included), at most BMF_TTF_MAX_COMPONENTS
    const char** detail;
} ttf_builder;

// x' = m[0] x + m[2] y + m[4], y' = m[1] x + m[3] y + m[5]
static bmf_err ttf_emit(ttf_builder* b, i32 kind, const f64* xs, const f64* ys, const f64 m[6]) {
    f64 x[3], y[3];
    i32 n = kind == BMF_TTF_EDGE_LINE ? 2 : 3;
    for (i32 i = 0; i < n; i++) {
        x[i] = m[0] * xs[i] + m[2] * ys[i] + m[4];
        y[i] = m[1] * xs[i] + m[3] * ys[i] + m[5];
    }
    if (kind == BMF_TTF_EDGE_LINE && x[0] == x[1] && y[0] == y[1]) return BMF_OK;   // zero length
    if (kind == BMF_TTF_EDGE_QUAD && x[0] == x[2] && y[0] == y[2] && x[0] == x[1] && y[0] == y[1]) return BMF_OK;
    if (b->edge_count == BMF_TTF_MAX_EDGES) return ttf_fail(BMF_ERR_UNSUPPORTED, "a glyph with more than 8192 edges", b->detail);
    if (!b->edges) { b->edge_count++; return BMF_OK; }   // counting pass
    bmf_ttf_edge* e = &b->edges[b->edge_count++];
    e->kind = kind;
    e->contour = b->contour_count;
    for (i32 i = 0; i < 3; i++) { e->x[i] = i < n ? x[i] : 0.0; e->y[i] = i < n ? y[i] : 0.0; }
    return BMF_OK;
}

static bmf_err ttf_append_glyph(ttf_builder* b, i32 glyph, const f64 m[6], i32 depth) {
    const bmf_ttf_font* f = b->font;
    const u8* loca = f->data + f->loca_offset;
    u64 start = f->loca_long ? ttf_u32(loca + (i64)glyph * 4) : (u64)ttf_u16(loca + (i64)glyph * 2) * 2;
    u64 end = f->loca_long ? ttf_u32(loca + (i64)glyph * 4 + 4) : (u64)ttf_u16(loca + (i64)glyph * 2 + 2) * 2;
    if (start > end || end > (u64)f->glyf_size) return ttf_fail(BMF_ERR_INVALID, "loca: a glyph lies outside the glyf table", b->detail);
    if (start == end) return BMF_OK;   // no outline (a space)
    const u8* g = f->data + f->glyf_offset + start;
    i64 size = (i64)(end - start);
    if (size < 10) return ttf_fail(BMF_ERR_INVALID, "glyf: a glyph shorter than its 10-byte header", b->detail);
    i32 contours = ttf_i16(g);

    if (contours < 0) {   // ---- composite
        if (depth >= BMF_TTF_MAX_COMPONENT_DEPTH) return ttf_fail(BMF_ERR_INVALID, "glyf: composite glyphs nested deeper than 8 (a cycle?)", b->detail);
        i64 at = 10;
        for (;;) {
            if (at + 4 > size) return ttf_fail(BMF_ERR_INVALID, "glyf: a component runs past the glyph", b->detail);
            u32 flags = ttf_u16(g + at), component = ttf_u16(g + at + 2);
            at += 4;
            if (component >= (u32)f->glyph_count) return ttf_fail(BMF_ERR_INVALID, "glyf: a component names a glyph past numGlyphs", b->detail);
            if (++b->component_count > BMF_TTF_MAX_COMPONENTS) return ttf_fail(BMF_ERR_INVALID, "glyf: more than 1024 components in one glyph (nested ones included)", b->detail);
            if (!(flags & 0x0002u)) return ttf_fail(BMF_ERR_UNSUPPORTED, "glyf: a component placed by matching points (only x/y offsets are read)", b->detail);
            f64 dx, dy;
            if (flags & 0x0001u) {   // ARG_1_AND_2_ARE_WORDS
                if (at + 4 > size) return ttf_fail(BMF_ERR_INVALID, "glyf: a component runs past the glyph", b->detail);
                dx = (f64)ttf_i16(g + at);
                dy = (f64)ttf_i16(g + at + 2);
                at += 4;
            } else {
                if (at + 2 > size) return ttf_fail(BMF_ERR_INVALID, "glyf: a component runs past the glyph", b->detail);
                dx = (f64)(i8)g[at];
                dy = (f64)(i8)g[at + 1];
                at += 2;
            }
            f64 c[4] = { 1.0, 0.0, 0.0, 1.0 };   // a b c d: x' = a x + c y, y' = b x + d y
            i32 scale_words = (flags & 0x0008u) ? 1 : (flags & 0x0040u) ? 2 : (flags & 0x0080u) ? 4 : 0;
            if (at + (i64)scale_words * 2 > size) return ttf_fail(BMF_ERR_INVALID, "glyf: a component's scale runs past the glyph", b->detail);
            if (scale_words == 1) c[0] = c[3] = (f64)ttf_i16(g + at) / 16384.0;
            if (scale_words == 2) { c[0] = (f64)ttf_i16(g + at) / 16384.0; c[3] = (f64)ttf_i16(g + at + 2) / 16384.0; }
            if (scale_words == 4) {
                c[0] = (f64)ttf_i16(g + at) / 16384.0;
                c[1] = (f64)ttf_i16(g + at + 2) / 16384.0;
                c[2] = (f64)ttf_i16(g + at + 4) / 16384.0;
                c[3] = (f64)ttf_i16(g + at + 6) / 16384.0;
            }
            at += (i64)scale_words * 2;
            if ((flags & 0x0800u) && !(flags & 0x1000u)) {   // SCALED_COMPONENT_OFFSET: the offset is transformed too
                f64 ox = c[0] * dx + c[2] * dy, oy = c[1] * dx + c[3] * dy;
                dx = ox;
                dy = oy;
            }
            // Parent after component: p -> m(c p + d).
            f64 child[6] = {
                m[0] * c[0] + m[2] * c[1], m[1] * c[0] + m[3] * c[1],
                m[0] * c[2] + m[2] * c[3], m[1] * c[2] + m[3] * c[3],
                m[0] * dx + m[2] * dy + m[4], m[1] * dx + m[3] * dy + m[5],
            };
            bmf_err err = ttf_append_glyph(b, (i32)component, child, depth + 1);
            if (err != BMF_OK) return err;
            if (!(flags & 0x0020u)) break;   // MORE_COMPONENTS
        }
        return BMF_OK;
    }

    // ---- simple glyph: end points, instructions, flags, x, y
    i64 at = 10;
    if (at + (i64)contours * 2 + 2 > size) return ttf_fail(BMF_ERR_INVALID, "glyf: contour end points run past the glyph", b->detail);
    const u8* ends = g + at;
    i32 point_count = contours > 0 ? (i32)ttf_u16(ends + (i64)(contours - 1) * 2) + 1 : 0;
    for (i32 c = 1; c < contours; c++)
        if (ttf_u16(ends + (i64)c * 2) <= ttf_u16(ends + (i64)(c - 1) * 2)) return ttf_fail(BMF_ERR_INVALID, "glyf: contour end points not increasing", b->detail);
    at += (i64)contours * 2;
    at += 2 + (i64)ttf_u16(g + at);   // instructions, skipped
    if (at > size) return ttf_fail(BMF_ERR_INVALID, "glyf: instructions run past the glyph", b->detail);
    if (point_count == 0) return BMF_OK;
    bmf_arena* arena = b->arena;
    if (arena->reserved - arena->used < (i64)point_count * 9 + 64) return ttf_fail(BMF_ERR_RANGE, "the arena cannot hold a glyph's points", b->detail);
    i64 mark = bmf_arena_mark(arena);
    u8* flags = (u8*)bmf_arena_push(arena, point_count);
    i32* xs = (i32*)bmf_arena_push(arena, (i64)point_count * 4);
    i32* ys = (i32*)bmf_arena_push(arena, (i64)point_count * 4);
    bmf_err err = BMF_OK;
    for (i32 p = 0; p < point_count && err == BMF_OK;) {
        if (at >= size) { err = ttf_fail(BMF_ERR_INVALID, "glyf: flags run past the glyph", b->detail); break; }
        u8 flag = g[at++];
        i32 repeat = 0;
        if (flag & 0x08u) {
            if (at >= size) { err = ttf_fail(BMF_ERR_INVALID, "glyf: a flag repeat count runs past the glyph", b->detail); break; }
            repeat = g[at++];
        }
        if (p + 1 + repeat > point_count) { err = ttf_fail(BMF_ERR_INVALID, "glyf: flags repeat past the last point", b->detail); break; }
        for (i32 r = 0; r <= repeat; r++) flags[p++] = flag;
    }
    for (i32 axis = 0; axis < 2 && err == BMF_OK; axis++) {   // x (short 0x02, same/positive 0x10), then y (0x04, 0x20)
        u8 short_bit = axis == 0 ? 0x02u : 0x04u, same_bit = axis == 0 ? 0x10u : 0x20u;
        i32* coord = axis == 0 ? xs : ys;
        i32 value = 0;
        for (i32 p = 0; p < point_count; p++) {
            if (flags[p] & short_bit) {
                if (at + 1 > size) { err = ttf_fail(BMF_ERR_INVALID, "glyf: coordinates run past the glyph", b->detail); break; }
                value += (flags[p] & same_bit) ? (i32)g[at] : -(i32)g[at];
                at += 1;
            } else if (!(flags[p] & same_bit)) {
                if (at + 2 > size) { err = ttf_fail(BMF_ERR_INVALID, "glyf: coordinates run past the glyph", b->detail); break; }
                value += ttf_i16(g + at);
                at += 2;
            }
            coord[p] = value;
        }
    }

    // ---- contours to edges. A contour starts at its first on-curve point (or, with none, at the
    // midpoint of its last and first points); two off-curve points in a row imply the on-curve
    // point between them.
    for (i32 c = 0, first = 0; c < contours && err == BMF_OK; c++) {
        i32 last = (i32)ttf_u16(ends + (i64)c * 2);
        i32 n = last - first + 1;
        i32 on = -1;
        for (i32 k = 0; k < n && on < 0; k++) if (flags[first + k] & 1u) on = k;
        f64 start_x, start_y;
        i32 visit_from, visit_count;
        if (on >= 0) {
            start_x = (f64)xs[first + on];
            start_y = (f64)ys[first + on];
            visit_from = on + 1;
            visit_count = n - 1;
        } else {
            start_x = ((f64)xs[last] + (f64)xs[first]) * 0.5;
            start_y = ((f64)ys[last] + (f64)ys[first]) * 0.5;
            visit_from = 0;
            visit_count = n;
        }
        i32 edges_before = b->edge_count;
        f64 cx = start_x, cy = start_y, control_x = 0.0, control_y = 0.0;
        b32 have_control = 0;
        for (i32 v = 0; v <= visit_count && err == BMF_OK; v++) {
            f64 px, py;
            b32 on_curve;
            if (v == visit_count) { px = start_x; py = start_y; on_curve = 1; }   // close at the start
            else {
                i32 k = first + (visit_from + v) % n;
                px = (f64)xs[k];
                py = (f64)ys[k];
                on_curve = (flags[k] & 1u) != 0;
            }
            if (on_curve) {
                f64 ex[3] = { cx, have_control ? control_x : px, px }, ey[3] = { cy, have_control ? control_y : py, py };
                err = have_control ? ttf_emit(b, BMF_TTF_EDGE_QUAD, ex, ey, m) : ttf_emit(b, BMF_TTF_EDGE_LINE, (f64[2]){ cx, px }, (f64[2]){ cy, py }, m);
                cx = px;
                cy = py;
                have_control = 0;
            } else {
                if (have_control) {
                    f64 mx = (control_x + px) * 0.5, my = (control_y + py) * 0.5;
                    err = ttf_emit(b, BMF_TTF_EDGE_QUAD, (f64[3]){ cx, control_x, mx }, (f64[3]){ cy, control_y, my }, m);
                    cx = mx;
                    cy = my;
                }
                control_x = px;
                control_y = py;
                have_control = 1;
            }
        }
        if (b->edge_count > edges_before) b->contour_count++;
        first = last + 1;
    }
    bmf_arena_pop_to(arena, mark);
    return err;
}

bmf_err bmf_ttf_glyph_outline(const bmf_ttf_font* font, i32 glyph, bmf_arena* arena, bmf_ttf_outline* out, const char** detail) {
    BMF_ASSERT(font && font->data && glyph >= 0 && glyph < font->glyph_count && arena && out && detail);
    bmf_memset(out, 0, sizeof *out);
    *detail = "";
    // Two passes over the glyph: one counts the edges (and finds every error), the second writes
    // them into exactly that much arena space, so the arena keeps only the edges.
    static const f64 identity[6] = { 1.0, 0.0, 0.0, 1.0, 0.0, 0.0 };
    i64 mark = bmf_arena_mark(arena);
    ttf_builder b = { font, arena, 0, 0, 0, 0, detail };
    bmf_err err = ttf_append_glyph(&b, glyph, identity, 0);
    if (err != BMF_OK) return err;   // the temporaries are popped already
    i32 edge_count = b.edge_count;
    if (edge_count == 0) return BMF_OK;
    if (arena->reserved - arena->used < (i64)edge_count * (i64)sizeof(bmf_ttf_edge) + 64) return ttf_fail(BMF_ERR_RANGE, "the arena cannot hold a glyph outline", detail);
    b.edges = (bmf_ttf_edge*)bmf_arena_push(arena, (i64)edge_count * (i64)sizeof(bmf_ttf_edge));
    b.edge_count = 0;
    b.contour_count = 0;
    b.component_count = 0;
    err = ttf_append_glyph(&b, glyph, identity, 0);
    BMF_ASSERT((err == BMF_OK && b.edge_count == edge_count) || err == BMF_ERR_RANGE);   // the same reads as the counting pass
    if (err != BMF_OK) {   // only RANGE: the points no longer fit after the edges
        bmf_arena_pop_to(arena, mark);
        return err;
    }
    out->edges = b.edges;
    out->edge_count = b.edge_count;
    out->contour_count = b.contour_count;
    for (i32 e = 0; e < b.edge_count; e++) {
        const bmf_ttf_edge* edge = &out->edges[e];
        for (i32 i = 0; i < (edge->kind == BMF_TTF_EDGE_LINE ? 2 : 3); i++) {
            if (e == 0 && i == 0) { out->x_min = out->x_max = edge->x[0]; out->y_min = out->y_max = edge->y[0]; }
            out->x_min = edge->x[i] < out->x_min ? edge->x[i] : out->x_min;
            out->x_max = edge->x[i] > out->x_max ? edge->x[i] : out->x_max;
            out->y_min = edge->y[i] < out->y_min ? edge->y[i] : out->y_min;
            out->y_max = edge->y[i] > out->y_max ? edge->y[i] : out->y_max;
        }
    }
    return BMF_OK;
}
