// test_ttf.c: the TrueType reader (tools/bake/ttf.c) and the MSDF generator (tools/bake/msdf.c),
// task 2-20. The fixtures are tests/fixtures/fonts/bmftest.ttf (cmap formats 4 and 12, long loca,
// kern, an hmtx tail) and bmftest_min.ttf (the same glyphs, cmap format 4 only, short loca, no
// kern), written by tests/fixtures/fonts/make_fixture_font.py, whose rules give the hand-computed
// contours below. Uses tests/test_inflate.c's guard-page input, arena and mutator and
// tests/test_bake.c's file helpers. Included after test_bake.c.

static u8 ttf_test_fonts[2][32768];
static i64 ttf_test_font_sizes[2];

static b32 ttf_test_load(bmf_test* t) {
    static const char* const paths[2] = { "tests/fixtures/fonts/bmftest.ttf", "tests/fixtures/fonts/bmftest_min.ttf" };
    for (i32 i = 0; i < 2; i++) {
        bmf_str file = bake_test_read(paths[i]);
        bmf_check(t, file.len > 0 && file.len <= (i64)sizeof ttf_test_fonts[i], __FILE__, __LINE__, paths[i]);
        if (file.len <= 0 || file.len > (i64)sizeof ttf_test_fonts[i]) return 0;
        bmf_memcpy(ttf_test_fonts[i], file.ptr, file.len);
        ttf_test_font_sizes[i] = file.len;
    }
    return 1;
}

static u32 ttf_test_be32(const u8* p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | (u32)p[3]; }
static u32 ttf_test_be16(const u8* p) { return (u32)p[0] << 8 | (u32)p[1]; }
static void ttf_test_put16(u8* p, u32 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static void ttf_test_put32(u8* p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }

// Offset of a table (its directory record in *record when asked), -1 when missing.
static i64 ttf_test_table(const u8* font, const char* tag, i64* record) {
    i32 count = (i32)ttf_test_be16(font + 4);
    for (i32 i = 0; i < count; i++) {
        const u8* r = font + 12 + i * 16;
        if (bmf_memcmp(r, tag, 4) != 0) continue;
        if (record) *record = 12 + i * 16;
        return (i64)ttf_test_be32(r + 8);
    }
    return -1;
}

// Offset of a glyph's data in bmftest.ttf (long loca).
static i64 ttf_test_glyph_data(const u8* font, i32 glyph) {
    return ttf_test_table(font, "glyf", 0) + (i64)ttf_test_be32(font + ttf_test_table(font, "loca", 0) + glyph * 4);
}

typedef struct ttf_test_edge { i32 kind; f64 x0, y0, x1, y1, x2, y2; } ttf_test_edge;

static b32 ttf_test_edges_equal(const bmf_ttf_outline* o, const ttf_test_edge* expected, i32 count) {
    if (o->edge_count != count) return 0;
    for (i32 i = 0; i < count; i++) {
        const bmf_ttf_edge* e = &o->edges[i];
        const ttf_test_edge* x = &expected[i];
        if (e->kind != x->kind || e->x[0] != x->x0 || e->y[0] != x->y0 || e->x[1] != x->x1 || e->y[1] != x->y1) return 0;
        if (x->kind == BMF_TTF_EDGE_QUAD && (e->x[2] != x->x2 || e->y[2] != x->y2)) return 0;
    }
    return 1;
}

// Shoelace sum over each edge's end points (and control points: the sign of a contour of
// rounded corners does not change): negative = clockwise (y up).
static f64 ttf_test_contour_area(const bmf_ttf_outline* o, i32 contour) {
    f64 sum = 0.0;
    for (i32 i = 0; i < o->edge_count; i++) {
        const bmf_ttf_edge* e = &o->edges[i];
        if (e->contour != contour) continue;
        i32 last = e->kind == BMF_TTF_EDGE_LINE ? 1 : 2;
        for (i32 k = 0; k < last; k++) sum += e->x[k] * e->y[k + 1] - e->x[k + 1] * e->y[k];
    }
    return sum * 0.5;
}

// ---------------------------------------------------------------- ttf.read
static void test_ttf_read(bmf_test* t) {
    if (!ttf_test_load(t)) return;
    bmf_ttf_font font, min;
    const char* detail = "";
    bmf_check(t, bmf_ttf_open(ttf_test_fonts[0], ttf_test_font_sizes[0], &font, &detail) == BMF_OK, __FILE__, __LINE__, detail);
    bmf_check(t, bmf_ttf_open(ttf_test_fonts[1], ttf_test_font_sizes[1], &min, &detail) == BMF_OK, __FILE__, __LINE__, detail);
    bmf_check(t, font.glyph_count == 107 && font.units_per_em == 1000 && font.ascender == 900 && font.descender == -200 && font.line_gap == 100 &&
                 font.hmetric_count == 106 && font.loca_long && font.cmap_format == 12 && font.kern_count == 10,
              __FILE__, __LINE__, "bmftest.ttf: 107 glyphs, 1000 units, hhea 900/-200/100, 106 hmetrics, long loca, cmap 12, 10 kerning pairs");
    bmf_check(t, min.glyph_count == 107 && min.hmetric_count == 107 && !min.loca_long && min.cmap_format == 4 && min.kern_count == 0,
              __FILE__, __LINE__, "bmftest_min.ttf: short loca, cmap 4, no kern");

    // cmap: ASCII by idDelta (glyph = code point - 31), Latin-1 through the glyph id array.
    bmf_check(t, bmf_ttf_glyph_index(&font, ' ') == 1 && bmf_ttf_glyph_index(&font, '.') == 15 && bmf_ttf_glyph_index(&font, 'A') == 34 &&
                 bmf_ttf_glyph_index(&font, '~') == 95 && bmf_ttf_glyph_index(&font, 0xA8) == 96 && bmf_ttf_glyph_index(&font, 0xC4) == 98 &&
                 bmf_ttf_glyph_index(&font, 0xB0) == 105 && bmf_ttf_glyph_index(&font, 0xB2) == 106,
              __FILE__, __LINE__, "cmap 12: space 1, '.' 15, 'A' 34, '~' 95, U+00A8 96, U+00C4 98, U+00B0 105, U+00B2 106");
    bmf_check(t, bmf_ttf_glyph_index(&font, 0x1F) == 0 && bmf_ttf_glyph_index(&font, 0x7F) == 0 && bmf_ttf_glyph_index(&font, 0xA9) == 0 &&
                 bmf_ttf_glyph_index(&font, 0x20AC) == 0 && bmf_ttf_glyph_index(&font, 0x10FFFF) == 0,
              __FILE__, __LINE__, "unmapped code points: glyph 0");
    i32 differ = 0;
    for (u32 c = 0; c < 0x400; c++) differ += bmf_ttf_glyph_index(&font, c) != bmf_ttf_glyph_index(&min, c);
    bmf_check_eq_i64(t, differ, 0, __FILE__, __LINE__, "cmap format 4 (bmftest_min) maps U+0000..U+03FF like format 12");
    // The same font with its (3, 10) record turned into platform 7: format 4 is chosen.
    static u8 patched[32768];
    bmf_memcpy(patched, ttf_test_fonts[0], ttf_test_font_sizes[0]);
    i64 cmap = ttf_test_table(patched, "cmap", 0);
    ttf_test_put16(patched + cmap + 4 + 8, 7);
    bmf_ttf_font fallback;
    b32 opened = bmf_ttf_open(patched, ttf_test_font_sizes[0], &fallback, &detail) == BMF_OK && fallback.cmap_format == 4;
    differ = 0;
    for (u32 c = 0; c < 0x400 && opened; c++) differ += bmf_ttf_glyph_index(&font, c) != bmf_ttf_glyph_index(&fallback, c);
    bmf_check(t, opened && differ == 0, __FILE__, __LINE__, "bmftest.ttf without its format 12 record: format 4, the same mapping");

    // hmtx: proportional advances; glyph 106 (past numberOfHMetrics) repeats the last advance.
    bmf_check(t, bmf_ttf_advance(&font, 15) == 200 && bmf_ttf_advance(&font, 45) == 600 && bmf_ttf_advance(&font, 1) == 400 &&
                 bmf_ttf_advance(&font, 105) == 400 && bmf_ttf_advance(&font, 106) == 400 && bmf_ttf_advance(&min, 106) == 400,
              __FILE__, __LINE__, "advances: '.' 200, 'L' 600, space 400, glyph 106 from the hmtx tail");
    // kern
    bmf_check(t, bmf_ttf_kerning(&font, 34, 55) == -80 && bmf_ttf_kerning(&font, 55, 34) == -80 && bmf_ttf_kerning(&font, 45, 53) == -100 &&
                 bmf_ttf_kerning(&font, 53, 80) == -60 && bmf_ttf_kerning(&font, 34, 34) == 0 && bmf_ttf_kerning(&min, 34, 55) == 0,
              __FILE__, __LINE__, "kern: AV -80, VA -80, LT -100, To -60, AA 0; none without the table");

    // Outlines, hand-computed from the generator's rules (rounded convex corners: on, off, on).
    bmf_arena* arena = decode_test_arena();
    bmf_ttf_outline o;
    static const ttf_test_edge period[8] = {
        { 2, 50, 70, 50, 100, 80, 100 }, { 1, 80, 100, 120, 100, 0, 0 }, { 2, 120, 100, 150, 100, 150, 70 }, { 1, 150, 70, 150, 30, 0, 0 },
        { 2, 150, 30, 150, 0, 120, 0 }, { 1, 120, 0, 80, 0, 0, 0 }, { 2, 80, 0, 50, 0, 50, 30 }, { 1, 50, 30, 50, 70, 0, 0 },
    };
    bmf_check(t, bmf_ttf_glyph_outline(&font, 15, arena, &o, &detail) == BMF_OK && ttf_test_edges_equal(&o, period, 8) && o.contour_count == 1 &&
                 o.x_min == 50.0 && o.x_max == 150.0 && o.y_min == 0.0 && o.y_max == 100.0 && ttf_test_contour_area(&o, 0) < 0.0,
              __FILE__, __LINE__, "'.': 8 edges (4 rounded corners), clockwise, bounds 50..150 x 0..100");
    static const ttf_test_edge ell[11] = {
        { 2, 50, 670, 50, 700, 80, 700 }, { 1, 80, 700, 120, 700, 0, 0 }, { 2, 120, 700, 150, 700, 150, 670 }, { 1, 150, 670, 150, 100, 0, 0 },
        { 1, 150, 100, 520, 100, 0, 0 }, { 2, 520, 100, 550, 100, 550, 70 }, { 1, 550, 70, 550, 30, 0, 0 }, { 2, 550, 30, 550, 0, 520, 0 },
        { 1, 520, 0, 80, 0, 0, 0 }, { 2, 80, 0, 50, 0, 50, 30 }, { 1, 50, 30, 50, 670, 0, 0 },
    };
    bmf_check(t, bmf_ttf_glyph_outline(&font, 45, arena, &o, &detail) == BMF_OK && ttf_test_edges_equal(&o, ell, 11),
              __FILE__, __LINE__, "'L': 11 edges, the concave corner at (150, 100) sharp");
    // U+00B0: two contours of off-curve points only; implied on-curve midpoints, starting at the
    // midpoint of the last and first points.
    static const ttf_test_edge degree[8] = {
        { 2, 50, 550, 50, 700, 200, 700 }, { 2, 200, 700, 350, 700, 350, 550 }, { 2, 350, 550, 350, 400, 200, 400 }, { 2, 200, 400, 50, 400, 50, 550 },
        { 2, 200, 625, 125, 625, 125, 550 }, { 2, 125, 550, 125, 475, 200, 475 }, { 2, 200, 475, 275, 475, 275, 550 }, { 2, 275, 550, 275, 625, 200, 625 },
    };
    b32 degree_ok = bmf_ttf_glyph_outline(&font, 105, arena, &o, &detail) == BMF_OK && ttf_test_edges_equal(&o, degree, 8) && o.contour_count == 2;
    bmf_check(t, degree_ok && o.edges[3].contour == 0 && o.edges[4].contour == 1 && ttf_test_contour_area(&o, 0) < 0.0 && ttf_test_contour_area(&o, 1) > 0.0,
              __FILE__, __LINE__, "U+00B0: 8 implied-point quadratics in 2 contours, outer clockwise, hole counter-clockwise");

    // Composites: U+00C4 = 'A' + U+00A8 at (100, 200) (word offsets); U+00E9 = 'e' + U+00B4 at
    // (150, 100) (byte offsets); U+00B2 = '2' scaled by 0.5 at (25, 350).
    static const struct { i32 glyph, base, accent; f64 dx, dy, scale; const char* what; } composites[3] = {
        { 98, 34, 96, 100.0, 200.0, 1.0, "U+00C4 = 'A' + U+00A8 at (100, 200)" },
        { 104, 70, 97, 150.0, 100.0, 1.0, "U+00E9 = 'e' + U+00B4 at (150, 100)" },
        { 106, -1, 19, 25.0, 350.0, 0.5, "U+00B2 = '2' x 0.5 at (25, 350)" },
    };
    for (i32 c = 0; c < 3; c++) {
        i64 mark = bmf_arena_mark(arena);
        bmf_ttf_outline whole, base, accent;
        bmf_memset(&base, 0, sizeof base);
        b32 ok = bmf_ttf_glyph_outline(&font, composites[c].glyph, arena, &whole, &detail) == BMF_OK &&
                 (composites[c].base < 0 || bmf_ttf_glyph_outline(&font, composites[c].base, arena, &base, &detail) == BMF_OK) &&
                 bmf_ttf_glyph_outline(&font, composites[c].accent, arena, &accent, &detail) == BMF_OK &&
                 whole.edge_count == base.edge_count + accent.edge_count && whole.contour_count == base.contour_count + accent.contour_count;
        for (i32 i = 0; i < whole.edge_count && ok; i++) {
            b32 from_base = i < base.edge_count;
            const bmf_ttf_edge* source = from_base ? &base.edges[i] : &accent.edges[i - base.edge_count];
            const bmf_ttf_edge* e = &whole.edges[i];
            ok &= e->kind == source->kind && e->contour == source->contour + (from_base ? 0 : base.contour_count);
            for (i32 k = 0; k < 3 && ok; k++) {
                f64 x = from_base ? source->x[k] : source->x[k] * composites[c].scale + composites[c].dx;
                f64 y = from_base ? source->y[k] : source->y[k] * composites[c].scale + composites[c].dy;
                if (k < 2 || e->kind == BMF_TTF_EDGE_QUAD) ok &= e->x[k] == x && e->y[k] == y;
            }
        }
        bmf_check(t, ok, __FILE__, __LINE__, composites[c].what);
        bmf_arena_pop_to(arena, mark);
    }

    // Both fonts give every glyph the same outline; the space and glyph 0 as expected.
    i32 same = 0, total_edges = 0;
    for (i32 g = 0; g < 107; g++) {
        i64 mark = bmf_arena_mark(arena);
        bmf_ttf_outline a, b;
        if (bmf_ttf_glyph_outline(&font, g, arena, &a, &detail) == BMF_OK && bmf_ttf_glyph_outline(&min, g, arena, &b, &detail) == BMF_OK &&
            a.edge_count == b.edge_count && (a.edge_count == 0 || bmf_memcmp(a.edges, b.edges, (i64)a.edge_count * (i64)sizeof(bmf_ttf_edge)) == 0))
            same++;
        total_edges += a.edge_count;
        bmf_arena_pop_to(arena, mark);
    }
    bmf_check_eq_i64(t, same, 107, __FILE__, __LINE__, "every glyph: the same edges from both fonts");
    i64 used = arena->used;
    bmf_check(t, bmf_ttf_glyph_outline(&font, 1, arena, &o, &detail) == BMF_OK && o.edge_count == 0 && o.edges == 0 && arena->used == used,
              __FILE__, __LINE__, "the space: no edges, nothing pushed");
    bmf_check(t, bmf_ttf_glyph_outline(&font, 0, arena, &o, &detail) == BMF_OK && o.contour_count == 2, __FILE__, __LINE__, ".notdef: a box with a hole");
    char note[128];
    bmf_fmt_buf(note, (i32)sizeof note, "107 glyphs, %i edges in all", total_edges);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- ttf.errors
static void test_ttf_errors(bmf_test* t) {
    if (!ttf_test_load(t)) return;
    static u8 f[32768];
    const u8* good = ttf_test_fonts[0];
    i64 size = ttf_test_font_sizes[0];
    i64 head = ttf_test_table(good, "head", 0), hhea = ttf_test_table(good, "hhea", 0), cmap = ttf_test_table(good, "cmap", 0);
    i64 kern = ttf_test_table(good, "kern", 0), glyf_record = 0;
    ttf_test_table(good, "glyf", &glyf_record);
    i64 cmap_record = 0;
    ttf_test_table(good, "cmap", &cmap_record);
    // Open errors: (patch kind, offset, value), the expected error and a word of the detail.
    enum { PATCH_SIZE = 0, PATCH_U32 = 1, PATCH_U16 = 2, PATCH_TAG = 3, PATCH_SWAP_KERN = 4 };
    struct { const char* name; i32 kind; i64 at; u32 value; bmf_err expected; const char* word; } cases[] = {
        { "short file", PATCH_SIZE, 0, 8, BMF_ERR_INVALID, "shorter" },
        { "CFF", PATCH_U32, 0, 0x4F54544Fu, BMF_ERR_UNSUPPORTED, "CFF" },
        { "collection", PATCH_U32, 0, 0x74746366u, BMF_ERR_UNSUPPORTED, "collection" },
        { "not a font", PATCH_U32, 0, 0x12345678u, BMF_ERR_INVALID, "sfnt version" },
        { "no glyf", PATCH_TAG, glyf_record, 0x676C7958u, BMF_ERR_INVALID, "no glyf" },
        { "table outside", PATCH_U32, cmap_record + 8, 0x7FFF0000u, BMF_ERR_INVALID, "outside the file" },
        { "head magic", PATCH_U32, head + 12, 0x12345678u, BMF_ERR_INVALID, "magic" },
        { "unitsPerEm", PATCH_U16, head + 18, 0, BMF_ERR_INVALID, "unitsPerEm" },
        { "loca format", PATCH_U16, head + 50, 2, BMF_ERR_INVALID, "indexToLocFormat" },
        { "hmetrics", PATCH_U16, hhea + 34, 0, BMF_ERR_INVALID, "numberOfHMetrics" },
        { "no unicode cmap", PATCH_U16, cmap + 4, 1, BMF_ERR_UNSUPPORTED, "no Unicode" },
        { "cmap subtable outside", PATCH_U32, cmap + 8, 0x00FFFFFFu, BMF_ERR_INVALID, "subtable" },
        { "kern unsorted", PATCH_SWAP_KERN, kern, 0, BMF_ERR_INVALID, "not sorted" },
    };
    for (i32 c = 0; c < (i32)(sizeof cases / sizeof cases[0]); c++) {
        bmf_memcpy(f, good, size);
        i64 n = size;
        if (cases[c].kind == PATCH_SIZE) n = cases[c].value;
        if (cases[c].kind == PATCH_U32 || cases[c].kind == PATCH_TAG) ttf_test_put32(f + cases[c].at, cases[c].value);
        if (cases[c].kind == PATCH_U16) ttf_test_put16(f + cases[c].at, cases[c].value);
        if (cases[c].kind == PATCH_U16 && cases[c].at == cmap + 4) ttf_test_put16(f + cmap + 12, 1);   // both records: Macintosh
        if (cases[c].kind == PATCH_SWAP_KERN) {   // swap the first two pairs
            u8 pair[6];
            bmf_memcpy(pair, f + kern + 4 + 14, 6);
            bmf_memcpy(f + kern + 4 + 14, f + kern + 4 + 20, 6);
            bmf_memcpy(f + kern + 4 + 20, pair, 6);
        }
        bmf_ttf_font font;
        const char* detail = 0;
        bmf_err err = bmf_ttf_open(decode_test_input(f, n), n, &font, &detail);
        char message[256];
        bmf_fmt_buf(message, (i32)sizeof message, "%s: %s", cases[c].name, detail ? detail : "(no detail)");
        bmf_check(t, err == cases[c].expected && detail && bmf_str_find(bmf_str_from_cstr(detail), bmf_str_from_cstr(cases[c].word), 0) >= 0 &&
                     font.data == 0, __FILE__, __LINE__, message);
    }

    // Outline errors: the font opens, one glyph does not read; the arena stays where it was.
    i64 period = ttf_test_glyph_data(good, 15), a_umlaut = ttf_test_glyph_data(good, 98);
    i64 loca = ttf_test_table(good, "loca", 0);
    struct { const char* name; i64 at; i32 bytes; u32 value; i32 glyph; bmf_err expected; const char* word; } glyph_cases[] = {
        { "loca backwards", loca + 16 * 4, 4, 0, 15, BMF_ERR_INVALID, "loca" },
        { "glyph cut short", loca + 16 * 4, 4, 0, 15, BMF_ERR_INVALID, "past the glyph" },
        { "flag repeat past the end", period + 14, 2, 0x0950, 15, BMF_ERR_INVALID, "repeat" },
        { "end points not increasing", period, 2, 2, 15, BMF_ERR_INVALID, "" },
        { "point-matched component", a_umlaut + 10, 2, 0x0201, 98, BMF_ERR_UNSUPPORTED, "matching points" },
        { "component cycle", a_umlaut + 12, 2, 98, 98, BMF_ERR_INVALID, "nested" },
        { "component past numGlyphs", a_umlaut + 12, 2, 500, 98, BMF_ERR_INVALID, "past numGlyphs" },
    };
    bmf_arena* arena = decode_test_arena();
    for (i32 c = 0; c < (i32)(sizeof glyph_cases / sizeof glyph_cases[0]); c++) {
        bmf_memcpy(f, good, size);
        if (c == 0) ttf_test_put32(f + glyph_cases[c].at, ttf_test_be32(f + loca + 15 * 4) - 4);
        else if (c == 1) ttf_test_put32(f + glyph_cases[c].at, ttf_test_be32(f + loca + 15 * 4) + 16);   // '.' cut after 16 bytes
        else if (glyph_cases[c].bytes == 2) ttf_test_put16(f + glyph_cases[c].at, glyph_cases[c].value);
        if (c == 3) ttf_test_put16(f + period + 10, 3);   // two contours (patched count) with end points 3, then a smaller one
        bmf_ttf_font font;
        const char* detail = 0;
        bmf_err opened = bmf_ttf_open(f, size, &font, &detail);
        i64 used = arena->used;
        bmf_ttf_outline o = { 0, 0, 0, 0.0, 0.0, 0.0, 0.0 };
        bmf_err err = opened == BMF_OK ? bmf_ttf_glyph_outline(&font, glyph_cases[c].glyph, arena, &o, &detail) : opened;
        char message[256];
        bmf_fmt_buf(message, (i32)sizeof message, "%s: %s", glyph_cases[c].name, detail ? detail : "(no detail)");
        bmf_check(t, err == glyph_cases[c].expected && detail && bmf_str_find(bmf_str_from_cstr(detail), bmf_str_from_cstr(glyph_cases[c].word), 0) >= 0 &&
                     arena->used == used && o.edges == 0 && o.edge_count == 0, __FILE__, __LINE__, message);
    }
}

// ---------------------------------------------------------------- ttf.fuzz
// 100 000 mutated fonts (both fixtures): open, then the outline of the glyph the mutation touched
// and of 4 random glyphs, the cmap of U+0000..U+0200, advances and some kerning pairs. Only documented errors; the arena is back
// where it was after each failed outline.
static void test_ttf_fuzz(bmf_test* t) {
    if (!ttf_test_load(t)) return;
    enum { ITERATIONS = 100000 };
    static u8 buffer[32768 + 64];
    u32 rng = 0x77F0u;
    i64 opens[4] = { 0, 0, 0, 0 }, outlines[4] = { 0, 0, 0, 0 };   // ok, invalid, unsupported, range
    i64 other = 0, dirty = 0, no_detail = 0;
    bmf_arena* arena = decode_test_arena();
    i64 start = bmf_platform_time_ns();
    for (i32 i = 0; i < ITERATIONS; i++) {
        i32 c = (i32)(decode_test_next(&rng) % 2);
        bmf_memcpy(buffer, ttf_test_fonts[c], ttf_test_font_sizes[c]);
        i64 size = decode_test_mutate(buffer, ttf_test_font_sizes[c], (i64)sizeof buffer, &rng);
        const u8* mutated = decode_test_input(buffer, size);
        bmf_ttf_font font;
        const char* detail = 0;
        bmf_err err = bmf_ttf_open(mutated, size, &font, &detail);
        if (err != BMF_OK && err != BMF_ERR_INVALID && err != BMF_ERR_UNSUPPORTED) other++;
        if (err != BMF_OK && (!detail || !detail[0])) no_detail++;
        opens[err == BMF_OK ? 0 : err == BMF_ERR_INVALID ? 1 : err == BMF_ERR_UNSUPPORTED ? 2 : 3]++;
        if (err != BMF_OK) continue;
        bmf_arena_pop_to(arena, 0);
        // The glyph the mutation touched (the first changed byte inside a glyph's data or its loca
        // entry; a shifted file moves every glyph after it), then 4 random ones (composites
        // included: glyphs 98..106 are a twelfth of the font).
        i64 first_change = 0;
        while (first_change < size && first_change < ttf_test_font_sizes[c] && buffer[first_change] == ttf_test_fonts[c][first_change]) first_change++;
        i32 touched = -1;
        i32 loca_entry = font.loca_long ? 4 : 2;
        if (first_change >= font.loca_offset && first_change < font.loca_offset + (i64)(font.glyph_count + 1) * loca_entry)
            touched = (i32)((first_change - font.loca_offset) / loca_entry);
        for (i32 g = 0; g < font.glyph_count && touched < 0 && first_change >= font.glyf_offset && first_change < font.glyf_offset + font.glyf_size; g++) {
            const u8* l = mutated + font.loca_offset + (i64)g * loca_entry;
            i64 from = font.loca_long ? (i64)ttf_test_be32(l) : (i64)ttf_test_be16(l) * 2;
            i64 to = font.loca_long ? (i64)ttf_test_be32(l + 4) : (i64)ttf_test_be16(l + 2) * 2;
            if (first_change - font.glyf_offset >= from && first_change - font.glyf_offset < to) touched = g;
        }
        for (i32 k = 0; k < 5; k++) {
            i32 g = k == 0 ? touched : (i32)(decode_test_next(&rng) % (u32)font.glyph_count);
            if (g < 0 || g >= font.glyph_count) continue;
            bmf_ttf_outline o;
            err = bmf_ttf_glyph_outline(&font, g, arena, &o, &detail);
            if (err != BMF_OK && err != BMF_ERR_INVALID && err != BMF_ERR_UNSUPPORTED && err != BMF_ERR_RANGE) other++;
            if (err != BMF_OK && (arena->used != 0 || o.edges)) dirty++;
            if (err != BMF_OK && (!detail || !detail[0])) no_detail++;
            outlines[err == BMF_OK ? 0 : err == BMF_ERR_INVALID ? 1 : err == BMF_ERR_UNSUPPORTED ? 2 : 3]++;
            bmf_arena_pop_to(arena, 0);
            (void)bmf_ttf_advance(&font, g);
        }
        i32 sink = 0;
        for (u32 cp = 0; cp < 0x200; cp++) sink += bmf_ttf_glyph_index(&font, cp);
        for (i32 k = 0; k < 64; k++) {
            i32 right = (i32)(decode_test_next(&rng) % 128);   // the right glyph first, as win64 always drew (3-22c)
            i32 left = (i32)(decode_test_next(&rng) % 128);
            sink += bmf_ttf_kerning(&font, left, right);
        }
        (void)sink;
    }
    i64 elapsed = bmf_platform_time_ns() - start;
    bmf_check_eq_i64(t, other, 0, __FILE__, __LINE__, "only OK, INVALID, UNSUPPORTED or RANGE");
    bmf_check_eq_i64(t, dirty, 0, __FILE__, __LINE__, "every failed outline leaves the arena where it was");
    bmf_check_eq_i64(t, no_detail, 0, __FILE__, __LINE__, "every error has a detail");
    char note[300];
    bmf_fmt_buf(note, (i32)sizeof note, "%i mutated fonts in %li ms: %li opened, %li invalid, %li unsupported; %li outlines read, %li invalid, %li unsupported, %li range",
                (i32)ITERATIONS, elapsed / 1000000, opens[0], opens[1], opens[2], outlines[0], outlines[1], outlines[2], outlines[3]);
    bmf_test_note(t, note);
}
