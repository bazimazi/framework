// test_font.c: fonts from the baker to the screen (tasks 2-20 and 2-21): the font entry of a pak
// baked from tests/fixtures/fonts/bmftest.ttf (bake.font), its validation and lookup in the loader
// (asset.font), the MSDF text layout on the null backend (draw2d.text_font), a WARP text sheet at
// three sizes against a CPU model of the shader and its golden image (draw2d.d3d11_text_font), and
// the submit cost (draw2d.bench_text_font). Included after test_asset.c; uses the helpers of
// test_bake.c, test_ttf.c, test_asset.c, test_draw2d.c, test_gpu.c and test_gpu_d3d11.c.

static u8 font_test_pak[1 << 20] __attribute__((aligned(64)));
static i64 font_test_pak_size;

// Writes out/test/font/game (assets/font/bmftest.ttf and one image, so the font pages follow a
// texture page), bakes it with 512-pixel pages and loads game.pak into font_test_pak.
static b32 font_test_bake(bmf_test* t, bmf_bake_result* result) {
    if (!ttf_test_load(t)) return 0;
    bake_test_write("out/test/font/game/assets/font/bmftest.ttf", ttf_test_fonts[0], ttf_test_font_sizes[0]);
    static u8 png[4096];
    static u8 pixels[8 * 8 * 4];
    for (i32 i = 0; i < 8 * 8 * 4; i++) pixels[i] = (u8)(i * 7);
    bake_test_write("out/test/font/game/assets/img/dot.png", png, bmf_png_write_stored(pixels, 8, 8, png, (i64)sizeof png));
    char error[512] = { 0 };
    bmf_err err = bake_test_run("out/test/font/game", "out/test/font/out", 1, 512, result, error);
    bmf_check(t, err == BMF_OK, __FILE__, __LINE__, error[0] ? error : "bake the font fixture");
    bmf_str pak = bake_test_read("out/test/font/out/game.pak");
    if (err != BMF_OK || pak.len <= 0 || pak.len > (i64)sizeof font_test_pak) return 0;
    bmf_memcpy(font_test_pak, pak.ptr, pak.len);
    font_test_pak_size = pak.len;
    return 1;
}

// The baked glyph index of a code point (code points 32..126 first, in order).
static i32 font_test_index(u32 codepoint) { return codepoint >= 32 && codepoint <= 126 ? (i32)codepoint - 32 : -1; }

// ---------------------------------------------------------------- bake.font
static void test_bake_font(bmf_test* t) {
    bmf_bake_result result;
    if (!font_test_bake(t, &result)) return;
    bmf_check(t, result.font_count == 1 && result.texture_count == 1 && result.glyph_count == 107 && result.page_count == 2, __FILE__, __LINE__,
              "1 font of 107 glyphs, 1 texture; a texture page and a font page");
    const bmf_pak_header* h = (const bmf_pak_header*)font_test_pak;
    const bmf_pak_entry* e = (const bmf_pak_entry*)(font_test_pak + 64);
    bmf_check(t, h->version == 4 && h->entry_count == 4 && h->page_count == 2 && e[0].type == BMF_PAK_TYPE_TEXTURE && e[0].params.texture.page == 0 &&
                 e[1].type == BMF_PAK_TYPE_FONT && e[1].id == 2, __FILE__, __LINE__, "pak version 4 (2-30; fonts since 3); id 1 the texture (page 0), id 2 the font");
    const bmf_pak_entry* f = &e[1];
    bmf_check(t, f->params.font.glyph_count == 107 && f->params.font.kerning_count == 10 && f->params.font.pixels_per_em == 48.0f &&
                 f->params.font.distance_range == 6.0f && f->params.font.ascent == 0.9f && f->params.font.descent == -0.2f &&
                 f->params.font.line_gap == 0.1f && f->params.font.cap_height == 0.7f && f->size == 107 * 36 + 10 * 8 && f->offset % 64 == 0,
              __FILE__, __LINE__, "font entry: 107 glyphs, 10 pairs, 48 px/em, range 6, metrics 0.9 / -0.2 / 0.1, cap 0.7");
    const bmf_pak_glyph* glyphs = (const bmf_pak_glyph*)(font_test_pak + f->offset);
    const bmf_pak_kerning* kerning = (const bmf_pak_kerning*)(glyphs + 107);
    // Code points: 32..126, the 11 Latin-1 ones of the font, the replacement.
    static const u32 latin[11] = { 0xA8, 0xB0, 0xB2, 0xB4, 0xC4, 0xD6, 0xDC, 0xE4, 0xE9, 0xF6, 0xFC };
    b32 order = 1;
    for (i32 i = 0; i < 95; i++) order &= glyphs[i].codepoint == (u32)(32 + i);
    for (i32 i = 0; i < 11; i++) order &= glyphs[95 + i].codepoint == latin[i];
    order &= glyphs[106].codepoint == BMF_PAK_GLYPH_REPLACEMENT;
    bmf_check(t, order, __FILE__, __LINE__, "code points 32..126, the font's Latin-1 ones, the replacement last");
    // '.': outline 50..150 x 0..100 units = 2.4..7.2 x 0..4.8 px; cell floor(2.4 - 4) .. ceil(7.2 + 4) = -2..12,
    // floor(0 - 4) .. ceil(4.8 + 4) = -4..9 (14 x 13); the quad is the cell inset by half a texel.
    const bmf_pak_glyph* period = &glyphs[font_test_index('.')];
    bmf_check(t, period->advance == 0.2f && period->width == 14 && period->height == 13 && period->page == 1 && period->left == -1.5f / 48.0f &&
                 period->right == 11.5f / 48.0f && period->bottom == -3.5f / 48.0f && period->top == 8.5f / 48.0f,
              __FILE__, __LINE__, "'.': advance 0.2 em, a 14 x 13 cell on page 1, quad (-1.5, -3.5)..(11.5, 8.5) / 48 em");
    const bmf_pak_glyph* space = &glyphs[0];
    bmf_check(t, space->advance == 0.4f && space->width == 0 && space->height == 0 && space->left == 0.0f, __FILE__, __LINE__, "space: advance only");
    // The cell holds what bmf_msdf_generate makes of the outline.
    bmf_ttf_font font;
    const char* detail = "";
    bmf_ttf_open(ttf_test_fonts[0], ttf_test_font_sizes[0], &font, &detail);
    bmf_arena* arena = decode_test_arena();
    bmf_ttf_outline o;
    bmf_ttf_glyph_outline(&font, 15, arena, &o, &detail);
    static u8 cell[14 * 13 * 4];
    bmf_msdf_desc desc = { o.edges, o.edge_count, 0.048, 2.0, 4.0, 6.0, 14, 13 };
    bmf_msdf_stats stats;
    bmf_msdf_generate(&desc, arena, cell, 14 * 4, &stats);
    const bmf_pak_entry* page = &e[2 + 1];
    b32 cell_same = page->type == BMF_PAK_TYPE_PAGE;
    for (i32 r = 0; r < 13 && cell_same; r++)
        cell_same = bmf_memcmp(font_test_pak + page->offset + ((i64)(period->y + r) * page->params.page.width + period->x) * 4, cell + r * 14 * 4, 14 * 4) == 0;
    bmf_check(t, cell_same, __FILE__, __LINE__, "the page holds the generator's field of '.' at its cell");
    // Kerning: pairs of baked indices, sorted, in em.
    u32 av = (u32)font_test_index('A') << 16 | (u32)font_test_index('V');
    b32 pairs_ok = 1, found = 0;
    for (i32 k = 0; k < 10; k++) {
        if (k > 0) pairs_ok &= kerning[k].pair > kerning[k - 1].pair;
        if (kerning[k].pair == av) found = kerning[k].value == -0.08f;
    }
    bmf_check(t, pairs_ok && found, __FILE__, __LINE__, "kerning: 10 sorted pairs, AV -0.08 em");
    bmf_str header = bake_test_read("out/test/font/out/assets.h");
    bmf_check(t, bmf_str_find(header, bmf_str_from_cstr("    BMF_ASSET_FONT_BMFTEST = 2,   // font/bmftest.ttf, 107 glyphs, 10 kerning pairs\n"), 0) >= 0,
              __FILE__, __LINE__, "assets.h: BMF_ASSET_FONT_BMFTEST after the textures");
    // Determinism, and the bake time.
    static u8 first[1 << 20];
    bmf_memcpy(first, font_test_pak, font_test_pak_size);
    i64 first_size = font_test_pak_size;
    i64 start = bmf_platform_time_ns();
    bmf_bake_result again;
    font_test_bake(t, &again);
    i64 bake_ns = bmf_platform_time_ns() - start;
    bmf_check(t, font_test_pak_size == first_size && bmf_memcmp(first, font_test_pak, first_size) == 0, __FILE__, __LINE__, "the same pak bytes twice");

    // Errors: a file that is no font, CFF outlines, a glyph larger than a 64-pixel page.
    static u8 broken[32768];
    struct { const char* name; i32 page_size; bmf_err expected; const char* detail; } cases[3] = {
        { "not a font", 0, BMF_ERR_INVALID, "not a usable TrueType font (invalid: not a TrueType font" },
        { "CFF", 0, BMF_ERR_UNSUPPORTED, "not a usable TrueType font (unsupported: CFF" },
        { "glyph too large", 64, BMF_ERR_INVALID, "glyph 106 (U+00b2) is larger than an atlas page" },
    };
    for (i32 c = 0; c < 3; c++) {
        bmf_memcpy(broken, ttf_test_fonts[0], ttf_test_font_sizes[0]);
        if (c == 0) bmf_memcpy(broken, "not a font at all", 17);
        if (c == 1) ttf_test_put32(broken, 0x4F54544Fu);
        if (c == 2) ttf_test_put16(broken + ttf_test_glyph_data(broken, 106) + 18, 0x7FFF);   // '2' scaled by almost 2
        char game[128], out_dir[128], error[512] = { 0 };
        bmf_fmt_buf(game, (i32)sizeof game, "out/test/font/error_%i", c);
        bmf_fmt_buf(out_dir, (i32)sizeof out_dir, "out/test/font/error_%i_out", c);
        char path[256];
        bmf_fmt_buf(path, (i32)sizeof path, "%s/assets/font/x.ttf", game);
        bake_test_write(path, broken, ttf_test_font_sizes[0]);
        bmf_bake_result r;
        bmf_err err = bake_test_run(game, out_dir, 1, cases[c].page_size, &r, error);
        char message[700];
        bmf_fmt_buf(message, (i32)sizeof message, "%s: %s", cases[c].name, error[0] ? error : "(no error)");
        bmf_check(t, err == cases[c].expected && bmf_str_find(bmf_str_from_cstr(error), bmf_str_from_cstr(cases[c].detail), 0) >= 0, __FILE__, __LINE__, message);
    }
    char note[200];
    bmf_fmt_buf(note, (i32)sizeof note, "bake of the fixture font (107 glyphs) + 1 image: %li ms (-O0 + UBSan), of which distance fields %li ms; pak %li bytes",
                bake_ns / 1000000, again.msdf_ms, font_test_pak_size);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- asset.font
static void test_asset_font(bmf_test* t) {
    bmf_bake_result result;
    if (!font_test_bake(t, &result)) return;
    gpu_test_init_null(0, 0);
    char error[BMF_ASSET_ERROR_MAX] = { 0 };
    bmf_err err = bmf_asset_open_memory(font_test_pak, font_test_pak_size, 1, error, (i32)sizeof error);
    bmf_check(t, err == BMF_OK, __FILE__, __LINE__, error[0] ? error : "open the font pak");
    bmf_asset_font_info info;
    bmf_asset_sprite_info sprite;
    b32 is_font = bmf_asset_font(2, &info);
    bmf_check(t, is_font && info.glyph_count == 107 && info.kerning_count == 10 && info.pixels_per_em == 48.0f && info.distance_range == 6.0f &&
                 info.glyphs[33].codepoint == 'A' && info.kerning[0].pair >> 16 < 107 && info.textures && info.pages[1].id != 0 &&
                 info.page_entries[1].type == BMF_PAK_TYPE_PAGE, __FILE__, __LINE__, "bmf_asset_font: the tables in place and the page textures");
    bmf_check(t, !bmf_asset_font(1, &info) && !bmf_asset_font(3, &info) && !bmf_asset_font(0, &info) && !bmf_asset_sprite(2, &sprite),
              __FILE__, __LINE__, "the texture is no font, the font no sprite, ids outside: nothing");
    bmf_asset_close();
    bmf_gpu_shutdown();

    // Corruptions of the font entry and tables (hash repaired, so the font checks decide).
    const bmf_pak_entry* fe = (const bmf_pak_entry*)(font_test_pak + 64) + 1;
    i64 blob = (i64)fe->offset;
    enum { CASES = 9 };
    static const char* const names[CASES] = {
        "glyph count 0", "blob size off by 8", "atlas scale 0", "ascent NaN", "code points out of order", "replacement not last",
        "cell past its page", "glyph on a missing page", "kerning pair past the glyphs",
    };
    static const char* const expected[CASES] = {
        "font of 0 glyphs", "kerning pairs with", "metrics out of range", "metrics out of range", "out of code point order",
        "out of code point order", "outside its atlas page", "outside its atlas page", "names no glyph",
    };
    static u8 copy[1 << 20] __attribute__((aligned(64)));
    for (i32 c = 0; c < CASES; c++) {
        bmf_memcpy(copy, font_test_pak, font_test_pak_size);
        bmf_pak_entry* ce = (bmf_pak_entry*)(copy + 64) + 1;
        bmf_pak_glyph* glyphs = (bmf_pak_glyph*)(copy + blob);
        bmf_pak_kerning* pairs = (bmf_pak_kerning*)(glyphs + 107);
        switch (c) {
        case 0: ce->params.font.glyph_count = 0; break;
        case 1: ce->size -= 8; break;
        case 2: ce->params.font.pixels_per_em = 0.0f; break;
        case 3: ce->params.font.ascent = bmf_f32_from_bits(0x7FC00000u); break;
        case 4: glyphs[10].codepoint = 5; break;
        case 5: glyphs[106].codepoint = 0x10000; break;
        case 6: glyphs[33].x = (u16)(((const bmf_pak_entry*)(copy + 64))[3].params.page.width - 1); break;
        case 7: glyphs[33].page = 7; break;
        case 8: pairs[9].pair = (u32)200 << 16; break;
        default: break;
        }
        asset_test_rehash(copy, font_test_pak_size);
        error[0] = 0;
        err = bmf_asset_validate(copy, font_test_pak_size, error, (i32)sizeof error);
        char message[400];
        bmf_fmt_buf(message, (i32)sizeof message, "%s: %s", names[c], error[0] ? error : "(accepted)");
        bmf_check(t, err == BMF_ERR_INVALID && bmf_str_find(bmf_str_from_cstr(error), bmf_str_from_cstr(expected[c]), 0) >= 0, __FILE__, __LINE__, message);
    }

    // Fuzz: damage in the table and the font blob only (the 0.5 MB page is the same every time and
    // the content hash is checked last, so the structural checks see every damaged table).
    enum { ITERATIONS = 20000 };
    u32 rng = 0xF0A7u;
    i64 table_end = 64 + 4 * 64, results[3] = { 0, 0, 0 };
    bmf_memcpy(copy, font_test_pak, font_test_pak_size);
    for (i32 i = 0; i < ITERATIONS; i++) {
        bmf_memcpy(copy, font_test_pak, table_end);
        bmf_memcpy(copy + blob, font_test_pak + blob, (i64)fe->size);
        i32 edits = 1 + (i32)(decode_test_next(&rng) % 4);
        for (i32 k = 0; k < edits; k++) {
            u32 r = decode_test_next(&rng);
            i64 at = (r & 1) ? (i64)(decode_test_next(&rng) % (u32)table_end) : blob + (i64)(decode_test_next(&rng) % (u32)fe->size);
            copy[at] = r % 3 == 0 ? (u8)(r >> 8) : r % 3 == 1 ? (u8)(copy[at] ^ (1u << ((r >> 8) % 8))) : (u8)(copy[at] + 1);
        }
        err = bmf_asset_validate(copy, font_test_pak_size, error, (i32)sizeof error);
        results[err == BMF_OK ? 0 : err == BMF_ERR_INVALID || err == BMF_ERR_UNSUPPORTED ? 1 : 2]++;
    }
    bmf_check_eq_i64(t, results[2], 0, __FILE__, __LINE__, "fuzz: only OK, INVALID or UNSUPPORTED");
    char note[160];
    bmf_fmt_buf(note, (i32)sizeof note, "%i damaged font tables: %li rejected, %li accepted (edits that changed no byte)", (i32)ITERATIONS, results[1], results[0]);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- draw2d.text_font
// The pen in em after each code point of `text` (one line), as the layout adds it: kerning, then
// the advance. Returns the line's width; pens[i] is where glyph i is drawn.
static f32 font_test_pens(const bmf_asset_font_info* f, const char* text, f32* pens) {
    f32 pen = 0.0f;
    i32 previous = -1;
    for (i32 i = 0; text[i]; i++) {
        i32 glyph = font_test_index((u32)(u8)text[i]);
        f32 kern = 0.0f;
        for (i32 k = 0; k < f->kerning_count && previous >= 0; k++)
            if (f->kerning[k].pair == ((u32)previous << 16 | (u32)glyph)) kern = f->kerning[k].value;
        pen += kern;
        pens[i] = pen;
        pen += f->glyphs[glyph].advance;
        previous = glyph;
    }
    return pen;
}

// Positions computed in another order of the same float operations: equal within 1/1000 pixel.
static b32 font_test_near(f32 a, f32 b) { return bmf_fabsf(a - b) < 1e-3f; }

static void test_draw2d_text_font(bmf_test* t) {
    bmf_bake_result result;
    if (!font_test_bake(t, &result)) return;
    draw2d_test_init_null(0);
    char error[BMF_ASSET_ERROR_MAX] = { 0 };
    bmf_check(t, bmf_asset_open_memory(font_test_pak, font_test_pak_size, 1, error, (i32)sizeof error) == BMF_OK, __FILE__, __LINE__, error);
    bmf_asset_font_info f;
    bmf_asset_font(2, &f);
    const u32 font = 2;
    bmf_draw2d_view view = { 256, 256, 1.0f };
    bmf_draw2d_begin_frame(draw2d_test_frame_arena(), view);
    bmf_camera screen = bmf_camera_screen_default();
    bmf_draw_camera_push(0, &screen);   // layer 1 keeps the default world camera
    const bmf_draw_instance* d = draw2d.instances;
    bmf_v2 at = bmf_v2_make(10.0f, 20.0f);
    const f32 size = 100.0f;

    // "AV": one MSDF instance per glyph; V's pen is A's advance plus the AV kerning (-0.08 em).
    f32 pens[16];
    f32 width = font_test_pens(&f, "AV", pens);
    bmf_draw_text_font(0, font, at, size, 0x11223344u, BMF_TEXT_ALIGN_LEFT, bmf_str_from_cstr("AV"));
    bmf_check(t, draw2d.count == 2 && pens[1] == 0.6f + -0.08f && width == pens[1] + 0.6f, __FILE__, __LINE__, "AV: 2 instances, V kerned to 0.52 em");
    const bmf_pak_glyph* a = &f.glyphs[font_test_index('A')];
    const bmf_pak_entry* page = &f.page_entries[a->page];
    f32 pw = (f32)page->params.page.width, ph = (f32)page->params.page.height;
    f32 baseline = f.line_gap * 0.5f + f.ascent;   // 0.95 em below the line top
    bmf_check(t, d[0].position.x == at.x + size * (0.0f + (a->left + a->right) * 0.5f) && d[0].position.y == at.y + size * (baseline - (a->bottom + a->top) * 0.5f) &&
                 d[0].size.x == (a->right - a->left) * size && d[0].size.y == (a->top - a->bottom) * size && d[0].rotation == 0.0f && d[0].color == 0x11223344u,
              __FILE__, __LINE__, "A: the quad's center and size from its em box at the pen, the baseline 0.95 em down");
    bmf_check(t, d[0].extra.x == ((f32)a->x + 0.5f) * (1.0f / pw) && d[0].extra.y == ((f32)a->y + 0.5f) * (1.0f / ph) &&
                 d[0].extra.z == ((f32)a->x + (f32)a->width - 0.5f) * (1.0f / pw) && d[0].extra.w == ((f32)a->y + (f32)a->height - 0.5f) * (1.0f / ph),
              __FILE__, __LINE__, "A: uv from the cell's outer texel centers");
    bmf_check(t, d[0].kind_corner == ((u32)BMF_DRAW_KIND_MSDF | bmf_draw_f16(6.0f * 100.0f / 48.0f) << 16) && d[0].stroke_softness == 0,
              __FILE__, __LINE__, "MSDF kind, distance range 6 x 100 / 48 = 12.5 target pixels");
    bmf_check_eq_u64(t, draw2d.keys[0] >> BMF_DRAW_KEY_TEXTURE_SHIFT & 0xFFFu, (u64)(f.pages[a->page].id >> BMF_HANDLE_GENERATION_BITS), __FILE__, __LINE__,
                     "the glyph's atlas page is the instance's texture");
    const bmf_pak_glyph* v = &f.glyphs[font_test_index('V')];
    bmf_check(t, d[1].position.x == at.x + size * (pens[1] + (v->left + v->right) * 0.5f), __FILE__, __LINE__, "V at its kerned pen");
    bmf_v2 box = bmf_text_measure_font(font, size, bmf_str_from_cstr("AV"));
    bmf_check(t, box.x == width * size && box.y == (f.ascent - f.descent + f.line_gap) * size, __FILE__, __LINE__, "measure: the advance sum, one line height (1.2 em)");

    // Alignment per line, a second line one line height down, MIDDLE, spaces cost nothing.
    i32 before = draw2d.count;
    bmf_draw_text_font(0, font, at, size, 0xFFFFFFFFu, BMF_TEXT_ALIGN_CENTER, bmf_str_from_cstr("AV\nA"));
    bmf_draw_text_font(0, font, at, size, 0xFFFFFFFFu, BMF_TEXT_ALIGN_RIGHT | BMF_TEXT_ALIGN_MIDDLE, bmf_str_from_cstr("A"));
    bmf_draw_text_font(0, font, at, size, 0xFFFFFFFFu, BMF_TEXT_ALIGN_LEFT, bmf_str_from_cstr("A \rA"));
    f32 line_height = f.ascent - f.descent + f.line_gap;
    f32 lift = baseline - f.cap_height * 0.5f;   // one line: from the cap top to the baseline, halved
    bmf_check(t, draw2d.count == before + 6 && font_test_near(d[before].position.x, d[0].position.x - width * 0.5f * size) &&
                 font_test_near(d[before + 2].position.x, at.x + size * (-0.6f * 0.5f + (a->left + a->right) * 0.5f)) &&
                 font_test_near(d[before + 2].position.y, d[0].position.y + line_height * size),
              __FILE__, __LINE__, "CENTER: each line centered on its own; the second line one line height down");
    bmf_check(t, font_test_near(d[before + 3].position.x, at.x + size * (-0.6f + (a->left + a->right) * 0.5f)) &&
                 font_test_near(d[before + 3].position.y, at.y + size * (baseline - lift - (a->bottom + a->top) * 0.5f)) && font_test_near(lift, 0.6f),
              __FILE__, __LINE__, "RIGHT | MIDDLE: ends at the anchor, lifted by 0.6 em (the cap middle at the anchor)");
    f32 space_pens[8];
    font_test_pens(&f, "A A", space_pens);
    bmf_check(t, font_test_near(d[before + 5].position.x, at.x + size * (space_pens[2] + (a->left + a->right) * 0.5f)), __FILE__, __LINE__,
              "a space advances without an instance, \\r takes nothing");
    // Code points the font lacks and invalid UTF-8 draw the replacement glyph (the .notdef box).
    before = draw2d.count;
    bmf_draw_text_font(0, font, at, size, 0xFFFFFFFFu, BMF_TEXT_ALIGN_LEFT, bmf_str_from_cstr("\xE2\x82\xAC\xFF\xC3\x84"));
    const bmf_pak_glyph* box_glyph = &f.glyphs[106];
    bmf_check(t, draw2d.count == before + 3 && d[before].size.x == (box_glyph->right - box_glyph->left) * size &&
                 d[before + 1].position.x == d[before].position.x + box_glyph->advance * size && d[before + 2].size.y == (f.glyphs[99].top - f.glyphs[99].bottom) * size,
              __FILE__, __LINE__, "U+20AC and a stray 0xFF byte: the replacement glyph; U+00C4 its own");

    // The default world camera gives the same pixels as the screen camera (text upright in both).
    before = draw2d.count;
    bmf_draw_text_font(0, font, bmf_v2_make(64.0f, 64.0f), size, 0xFFFFFFFFu, BMF_TEXT_ALIGN_LEFT, bmf_str_from_cstr("AV"));
    i32 middle = draw2d.count;
    bmf_draw_text_font(1, font, bmf_v2_make(-1.0f, 1.0f), size / 64.0f, 0xFFFFFFFFu, BMF_TEXT_ALIGN_LEFT, bmf_str_from_cstr("AV"));
    b32 same = draw2d.count - middle == middle - before;
    for (i32 i = 0; i < middle - before && same; i++)
        same = bmf_fabsf(d[before + i].position.x - d[middle + i].position.x) < 1e-3f && bmf_fabsf(d[before + i].position.y - d[middle + i].position.y) < 1e-3f &&
               bmf_fabsf(d[before + i].size.x - d[middle + i].size.x) < 1e-3f && d[before + i].rotation == d[middle + i].rotation &&
               d[before + i].kind_corner == d[middle + i].kind_corner;
    bmf_check(t, same, __FILE__, __LINE__, "world camera: the same quads, upright, in pixels");
    // A rotated camera turns the text: the quads take its rotation, the pen runs along its x axis.
    bmf_camera turned = bmf_camera_screen_default();
    turned.rotation = BMF_HALF_PI;
    bmf_draw_camera_push(2, &turned);
    before = draw2d.count;
    bmf_draw_text_font(2, font, bmf_v2_make(0.0f, 0.0f), size, 0xFFFFFFFFu, BMF_TEXT_ALIGN_LEFT, bmf_str_from_cstr("AV"));
    bmf_check(t, d[before].rotation == BMF_HALF_PI && bmf_fabsf(d[before + 1].position.y - d[before].position.y - (d[1].position.x - d[0].position.x)) < 1e-3f,
              __FILE__, __LINE__, "rotated camera: quads turned, the pen runs down the screen");

    // Wrapping: the box equals drawing its lines one by one.
    before = draw2d.count;
    f32 av = bmf_text_measure_font(font, size, bmf_str_from_cstr("AV AV")).x;
    bmf_v2 wrapped = bmf_text_measure_font_box(font, size, av, 1.5f, bmf_str_from_cstr("AV AV AV"));
    bmf_check(t, wrapped.x == av && wrapped.y == 1.5f * line_height * size + line_height * size, __FILE__, __LINE__, "box: two lines, 1.5 line heights apart");
    bmf_v2 drawn = bmf_draw_text_font_box(0, font, at, size, 0xFFFFFFFFu, BMF_TEXT_ALIGN_LEFT, av, 1.5f, bmf_str_from_cstr("AV AV AV"));
    i32 box_count = draw2d.count - before;
    bmf_draw_text_font(0, font, at, size, 0xFFFFFFFFu, BMF_TEXT_ALIGN_LEFT, bmf_str_from_cstr("AV AV"));
    bmf_draw_text_font(0, font, bmf_v2_make(at.x, at.y + 1.5f * line_height * size), size, 0xFFFFFFFFu, BMF_TEXT_ALIGN_LEFT, bmf_str_from_cstr("AV"));
    bmf_check(t, drawn.x == wrapped.x && drawn.y == wrapped.y && box_count == 6 && draw2d.count - before == 12 &&
                 bmf_memcmp(&d[before], &d[before + 6], 6 * (i64)sizeof(bmf_draw_instance)) == 0,
              __FILE__, __LINE__, "the box's instances equal its two lines drawn one by one");
    bmf_v2 long_word = bmf_text_measure_font_box(font, size, 1.0f, 0.0f, bmf_str_from_cstr("AVAVAV AV"));
    bmf_check(t, long_word.x == bmf_text_measure_font(font, size, bmf_str_from_cstr("AVAVAV")).x && long_word.y == 2.0f * line_height * size, __FILE__, __LINE__,
              "a word wider than the box stays whole on its line");
    draw2d_test_begin_frame_pixels();   // drop the frame
    bmf_asset_close();
    draw2d_test_shutdown();

    // Budget: past max_instances glyphs are dropped and counted.
    draw2d_test_init_null(4);
    bmf_asset_open_memory(font_test_pak, font_test_pak_size, 1, error, (i32)sizeof error);
    draw2d_test_begin_frame_pixels();
    bmf_draw_text_font(0, font, at, 16.0f, 0xFFFFFFFFu, BMF_TEXT_ALIGN_LEFT, bmf_str_from_cstr("AVATAR"));
    bmf_check(t, draw2d.count == 4 && bmf_draw2d_get_stats().dropped == 2, __FILE__, __LINE__, "4 drawn, 2 dropped");
    draw2d_test_begin_frame_pixels();
    bmf_asset_close();
    draw2d_test_shutdown();
}

// ---------------------------------------------------------------- draw2d.d3d11_text_font
// A text sheet on WARP: the fixture font at 12, 24 and 48 px em (the printable ASCII, kerning
// pairs, the Latin-1 composites and the replacement glyph), then a line through a rotated camera.
// Compared with a CPU model of the shader (bilinear per channel on the 8-bit page, median,
// coverage = saturate((median - 0.5) x range + 0.5), blended over the 8-bit target like the
// stroke sheet's model), the measured boxes (no ink outside, the fringe aside) and the golden
// draw2d.msdf.
enum { FONT_TEST_SHEET_W = 512, FONT_TEST_SHEET_H = 288 };

#if BMF_OS_WINDOWS   // D3D11
static void test_draw2d_d3d11_text_font(bmf_test* t) {
    enum { W = FONT_TEST_SHEET_W, H = FONT_TEST_SHEET_H, MAX_BOXES = 16 };
    bmf_bake_result result;
    if (!font_test_bake(t, &result)) return;
    gpu_d3d11_test_init(t, 0, 0, 0, 1);
    bmf_draw2d_desc draw_desc = { 0 };
    bmf_draw2d_init(&draw_desc);
    char error[BMF_ASSET_ERROR_MAX] = { 0 };
    bmf_check(t, bmf_asset_open_memory(font_test_pak, font_test_pak_size, 1, error, (i32)sizeof error) == BMF_OK, __FILE__, __LINE__, error);
    bmf_gpu_texture_desc target_desc = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET | BMF_GPU_TEXTURE_COPY_SRC, W, H, 0, "font sheet" };
    bmf_gpu_texture target = bmf_gpu_texture_create(&target_desc);
    bmf_draw2d_view view = { W, H, 1.0f };
    bmf_draw2d_begin_frame(draw2d_test_frame_arena(), view);
    bmf_camera screen = bmf_camera_screen_default();
    bmf_draw_camera_push(0, &screen);
    const u32 font = 2;

    static char rows[3][40];
    for (i32 c = 32; c < 127; c++) rows[(c - 32) / 32][(c - 32) % 32] = (char)c;
    bmf_str row_text[3] = { bmf_str_make(rows[0], 32), bmf_str_make(rows[1], 32), bmf_str_make(rows[2], 31) };
    struct { f32 x0, y0, x1, y1; } boxes[MAX_BOXES];
    i32 box_count = 0;
    f32 y = 2.0f;
    for (i32 r = 0; r < 3; r++) {   // 12 px: every printable character
        bmf_v2 box = bmf_text_measure_font(font, 12.0f, row_text[r]);
        bmf_draw_text_font(0, font, bmf_v2_make(4.0f, y), 12.0f, 0xFFFFFFFFu, BMF_TEXT_ALIGN_LEFT, row_text[r]);
        boxes[box_count].x0 = 4.0f, boxes[box_count].y0 = y, boxes[box_count].x1 = 4.0f + box.x, boxes[box_count].y1 = y + box.y;
        box_count++;
        y += box.y;
    }
    static const char* const lines[4] = { "The quick brown fox jumps", "over the lazy dog 0123456789", "AVATAR To LT F. P. r. Yo",
                                          "\xC3\x84\xC3\xB6\xC3\xBC \xC3\xA9\xC2\xB2 9\xC2\xB0 \xE2\x82\xAC" };
    static const f32 sizes[4] = { 24.0f, 24.0f, 40.0f, 48.0f };
    for (i32 l = 0; l < 4; l++) {
        bmf_str text = bmf_str_from_cstr(lines[l]);
        bmf_v2 box = bmf_text_measure_font(font, sizes[l], text);
        bmf_draw_text_font(0, font, bmf_v2_make(4.0f, y), sizes[l], l == 2 ? 0xFFD070FFu : 0xFFFFFFFFu, BMF_TEXT_ALIGN_LEFT, text);
        boxes[box_count].x0 = 4.0f, boxes[box_count].y0 = y, boxes[box_count].x1 = 4.0f + box.x, boxes[box_count].y1 = y + box.y;
        bmf_check(t, 4.0f + box.x <= (f32)W, __FILE__, __LINE__, "the line fits the sheet");
        box_count++;
        y += box.y;
    }
    bmf_check(t, y <= (f32)H - 4.0f, __FILE__, __LINE__, "the sheet fits");
    // A rotated camera (pure red, left out of the box check: turned text has no axis-aligned box):
    // the line starts at pixel (300, 228) and rises to the right. A screen camera maps p to
    // M (p - position) with M the rotation, so position = -M^T (300, 228) puts the origin there.
    bmf_camera turned = bmf_camera_screen_default();
    turned.rotation = -0.15f;
    f32 tc = bmf_cosf(turned.rotation), ts = bmf_sinf(turned.rotation);
    turned.position = bmf_v2_make(-(tc * 300.0f + ts * 228.0f), -(-ts * 300.0f + tc * 228.0f));
    bmf_draw_camera_push(1, &turned);
    bmf_draw_text_font(1, font, bmf_v2_make(0.0f, 0.0f), 28.0f, 0xFF0000FFu, BMF_TEXT_ALIGN_LEFT, bmf_str_from_cstr("Turned"));

    i32 n = draw2d.count;
    bmf_draw_instance* instances = (bmf_draw_instance*)bmf_arena_push_aligned(draw2d.frame, (i64)n * (i64)sizeof(bmf_draw_instance), 64);
    bmf_memcpy(instances, draw2d.instances, (i64)n * (i64)sizeof(bmf_draw_instance));
    bmf_gpu_begin_frame();
    draw2d_test_begin_pass(target, (bmf_v4){ 0.0f, 0.0f, 0.0f, 1.0f });
    bmf_draw2d_flush(W, H, BMF_GPU_FORMAT_RGBA8_UNORM);
    bmf_gpu_end_pass();
    bmf_gpu_end_frame();
    bmf_check_eq_i64(t, bmf_draw2d_get_stats().batches, 1, __FILE__, __LINE__, "the whole sheet is one draw (one atlas page)");
    static u8 actual[W * H * 4];
    bmf_check_eq_i64(t, bmf_gpu_texture_read_begin(target), BMF_OK, __FILE__, __LINE__, "read_begin");
    bmf_check_eq_i64(t, bmf_gpu_texture_read_end(actual, (i64)sizeof actual), BMF_OK, __FILE__, __LINE__, "read_end");
    test_golden_image(t, "draw2d.msdf", actual, W, H);   // tests/golden/d3d11 (task 2-21)

    // CPU model, instance by instance in draw order (one layer per camera; layer 0 then 1).
    static u8 expected[W * H * 4];
    gpu_d3d11_test_fill(expected, W, H, 0, 0, 0, 255);
    bmf_asset_font_info f;
    bmf_asset_font(font, &f);
    const bmf_pak_entry* page_entry = &f.page_entries[f.glyphs[33].page];
    const u8* page = font_test_pak + page_entry->offset;
    i32 pw = (i32)page_entry->params.page.width, ph = (i32)page_entry->params.page.height;
    for (i32 i = 0; i < n; i++) {
        const bmf_draw_instance* d = &instances[i];
        f32 c = bmf_cosf(d->rotation), s = bmf_sinf(d->rotation);
        f32 half_x = d->size.x * 0.5f, half_y = d->size.y * 0.5f;
        f32 reach = half_x + half_y + 2.0f;
        f32 range = (f32)draw2d_test_half_value(d->kind_corner >> 16);   // the distance range in target pixels
        u32 rgba[4] = { d->color >> 24, (d->color >> 16) & 0xFFu, (d->color >> 8) & 0xFFu, d->color & 0xFFu };
        for (i32 py = bmf_f32_to_i32(bmf_floorf(d->position.y - reach)); py <= bmf_f32_to_i32(d->position.y + reach); py++)
            for (i32 px = bmf_f32_to_i32(bmf_floorf(d->position.x - reach)); px <= bmf_f32_to_i32(d->position.x + reach); px++) {
                if (px < 0 || py < 0 || px >= W || py >= H) continue;
                f32 ox = (f32)px + 0.5f - d->position.x, oy = (f32)py + 0.5f - d->position.y;
                f32 lx = c * ox + s * oy, ly = c * oy - s * ox;   // into the quad's frame
                if (lx < -half_x || lx >= half_x || ly < -half_y || ly >= half_y) continue;
                f32 u = d->extra.x + (d->extra.z - d->extra.x) * (lx / d->size.x + 0.5f);
                f32 v = d->extra.y + (d->extra.w - d->extra.y) * (ly / d->size.y + 0.5f);
                f32 tu = u * (f32)pw - 0.5f, tv = v * (f32)ph - 0.5f;
                i32 u0 = bmf_f32_to_i32(bmf_floorf(tu)), v0 = bmf_f32_to_i32(bmf_floorf(tv));
                f32 fu = tu - (f32)u0, fv = tv - (f32)v0;
                f32 channel[3];
                for (i32 ch = 0; ch < 3; ch++) {
                    f32 texel[4];
                    for (i32 k = 0; k < 4; k++) {
                        i32 cu = u0 + (k & 1), cv = v0 + (k >> 1);
                        cu = cu < 0 ? 0 : cu >= pw ? pw - 1 : cu;
                        cv = cv < 0 ? 0 : cv >= ph ? ph - 1 : cv;
                        texel[k] = (f32)page[((i64)cv * pw + cu) * 4 + ch] * (1.0f / 255.0f);
                    }
                    channel[ch] = (texel[0] * (1.0f - fu) + texel[1] * fu) * (1.0f - fv) + (texel[2] * (1.0f - fu) + texel[3] * fu) * fv;
                }
                f32 median = bmf_fmaxf(bmf_fminf(channel[0], channel[1]), bmf_fminf(bmf_fmaxf(channel[0], channel[1]), channel[2]));
                f32 alpha = (f32)rgba[3] * (1.0f / 255.0f) * bmf_saturatef((median - 0.5f) * range + 0.5f);
                if (alpha <= 0.0f) continue;
                u8* p = &expected[(py * W + px) * 4];
                f32 source_alpha = (f32)bmf_f32_to_i32(alpha * 255.0f + 0.5f);
                for (i32 ch = 0; ch < 3; ch++) {
                    f32 source = (f32)bmf_f32_to_i32((f32)rgba[ch] * alpha + 0.5f);
                    f32 value = source + (f32)p[ch] * (1.0f - source_alpha / 255.0f);
                    p[ch] = (u8)bmf_f32_to_i32(value + 0.5f);
                }
            }
    }
    i32 off = 0, max_difference = 0;
    for (i32 i = 0; i < W * H * 4; i++) {
        i32 difference = (i32)actual[i] - (i32)expected[i];
        difference = difference < 0 ? -difference : difference;
        max_difference = difference > max_difference ? difference : max_difference;
        off += difference > 4;
    }
    char message[200];
    bmf_fmt_buf(message, (i32)sizeof message, "WARP vs the CPU model: %i channels differ by more than 4 (largest difference %i)", off, max_difference);
    bmf_check(t, off <= W * H * 4 / 1000, __FILE__, __LINE__, message);

    // No ink outside the measured boxes (plus a 1-pixel fringe) on layer 0's rows.
    i32 stray = 0, lit = 0;
    f32 rows_end = boxes[box_count - 1].y1;
    for (i32 py = 0; py < (i32)rows_end; py++)
        for (i32 px = 0; px < W; px++) {
            if (actual[(py * W + px) * 4 + 1] < 24) continue;   // green: the rotated line (pure red) is left out
            lit++;
            b32 inside = 0;
            for (i32 bi = 0; bi < box_count && !inside; bi++)
                inside = (f32)px + 1.0f >= boxes[bi].x0 - 1.0f && (f32)px <= boxes[bi].x1 + 1.0f && (f32)py + 1.0f >= boxes[bi].y0 - 1.0f &&
                         (f32)py <= boxes[bi].y1 + 1.0f;
            if (!inside) stray++;
        }
    bmf_check(t, lit > 5000 && stray == 0, __FILE__, __LINE__, "ink lies inside the measured boxes (the rotated line aside)");
    char note[220];
    bmf_fmt_buf(note, (i32)sizeof note, "%i instances, %i lit pixels, %i stray; vs the CPU model: largest difference %i, %i channels over 4; golden tests/golden/d3d11/draw2d.msdf.png",
                n, lit, stray, max_difference, off);
    bmf_test_note(t, note);

    bmf_gpu_texture_destroy(target);
    bmf_asset_close();
    bmf_draw2d_shutdown();
    bmf_gpu_shutdown();
}
#endif

// ---------------------------------------------------------------- draw2d.bench_text_font
// Submit + sort + upload + batch of 1000 characters (10 lines of 100) with the fixture font on the
// null backend, best of 5 (debug -O0): one instance per visible glyph against about 9 per character
// for the stroke font (draw2d.bench_text).
static void test_draw2d_bench_text_font(bmf_test* t) {
    bmf_bake_result result;
    if (!font_test_bake(t, &result)) return;
    draw2d_test_init_null(0);
    char error[BMF_ASSET_ERROR_MAX] = { 0 };
    bmf_asset_open_memory(font_test_pak, font_test_pak_size, 1, error, (i32)sizeof error);
    bmf_gpu_texture target = draw2d_test_target(64, 64);
    static char line[101];
    for (i32 i = 0; i < 100; i++) line[i] = (char)(33 + (i * 7) % 94);
    line[100] = '\n';
    static char text[101 * 10];
    for (i32 l = 0; l < 10; l++) bmf_memcpy(&text[l * 101], line, 101);
    bmf_str all = bmf_str_make(text, (i32)sizeof text - 1);
    i64 best_ns = 1ll << 62, best_submit_ns = 1ll << 62;
    i32 instances = 0, batches = 0;
    for (i32 run = 0; run < 5; run++) {
        draw2d_test_begin_frame_pixels();
        bmf_gpu_begin_frame();
        draw2d_test_begin_pass(target, (bmf_v4){ 0.0f, 0.0f, 0.0f, 1.0f });
        i64 start = bmf_platform_time_ns();
        bmf_draw_text_font(0, 2, bmf_v2_make(4.0f, 4.0f), 16.0f, 0xFFFFFFFFu, BMF_TEXT_ALIGN_CENTER, all);
        i64 submitted = bmf_platform_time_ns();
        instances = draw2d.count;
        bmf_draw2d_flush(64, 64, BMF_GPU_FORMAT_RGBA8_UNORM);
        i64 elapsed = bmf_platform_time_ns() - start;
        batches = bmf_draw2d_get_stats().batches;
        if (elapsed < best_ns) best_ns = elapsed;
        if (submitted - start < best_submit_ns) best_submit_ns = submitted - start;
        bmf_gpu_end_pass();
        bmf_gpu_end_frame();
    }
    bmf_check(t, instances == 1000 && batches == 1, __FILE__, __LINE__, "one instance per visible glyph, one draw");
    char note[200];
    bmf_fmt_buf(note, (i32)sizeof note, "1000 characters (%i instances, %i draw): submit %i us, submit+sort+upload+batch %i us, best of 5 (debug -O0, null backend)",
                instances, batches, (i32)(best_submit_ns / 1000), (i32)(best_ns / 1000));
    bmf_test_note(t, note);
    bmf_gpu_texture_destroy(target);
    bmf_asset_close();
    draw2d_test_shutdown();
}
