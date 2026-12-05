// test_bake.c: the baker (tools/bake/bake.c, task 1B-31), the skyline packer
// (src/asset/skyline.c) and bmf_platform_dir_list. A fixture game is written under
// out/test/bake/ (PNGs from the runtime writer and the test encoder, WAVs from tests/test_wav.c's
// builder) and baked in-process: the pak is checked byte by byte against the sources (pixels,
// extrusion, padding, alignment, sounds, hashes), baked twice for identical bytes, skipped when
// unchanged, and every rejection is checked to write nothing. Uses the helpers of
// tests/test_inflate.c and tests/test_wav.c.

// ---------------------------------------------------------------- asset.skyline
static void test_asset_skyline(bmf_test* t) {
    static bmf_skyline s;
    i32 x = -1, y = -1;
    bmf_skyline_init(&s, 10, 10);
    bmf_check(t, bmf_skyline_insert(&s, 4, 2, &x, &y) && x == 0 && y == 0, __FILE__, __LINE__, "first rect at the origin");
    bmf_check(t, bmf_skyline_insert(&s, 3, 3, &x, &y) && x == 4 && y == 0, __FILE__, __LINE__, "next to it on the floor");
    bmf_check(t, bmf_skyline_insert(&s, 4, 1, &x, &y) && x == 0 && y == 2, __FILE__, __LINE__, "the lowest top wins over x");
    bmf_check(t, bmf_skyline_insert(&s, 3, 5, &x, &y) && x == 7 && y == 0, __FILE__, __LINE__, "the right gap");
    bmf_check(t, !bmf_skyline_insert(&s, 11, 1, &x, &y), __FILE__, __LINE__, "wider than the page");
    bmf_check(t, !bmf_skyline_insert(&s, 1, 11, &x, &y), __FILE__, __LINE__, "taller than the page");
    bmf_skyline before = s;
    bmf_check(t, !bmf_skyline_insert(&s, 10, 9, &x, &y) && bmf_memcmp(&before, &s, sizeof s) == 0, __FILE__, __LINE__, "a failed insert changes nothing");
    bmf_check(t, s.used_height == 5, __FILE__, __LINE__, "used height");
    // Two separate segments at the same height (a taller one between them): the left one wins.
    bmf_skyline_init(&s, 10, 10);
    bmf_skyline_insert(&s, 3, 2, &x, &y);
    bmf_skyline_insert(&s, 3, 5, &x, &y);
    bmf_skyline_insert(&s, 4, 2, &x, &y);
    bmf_check(t, x == 6 && y == 0 && s.count == 3, __FILE__, __LINE__, "three segments: heights 2, 5, 2");
    bmf_check(t, bmf_skyline_insert(&s, 3, 1, &x, &y) && x == 0 && y == 2, __FILE__, __LINE__, "a tie at height 2: the leftmost segment");

    // 2000 random rectangles into 1024 x 1024 pages: inside the page, no overlaps, same result twice.
    enum { RECTS = 2000 };
    static i32 rx[RECTS], ry[RECTS], rw[RECTS], rh[RECTS], rpage[RECTS], first_x[RECTS], first_y[RECTS];
    i64 area = 0;
    i32 pages = 0;
    for (i32 run = 0; run < 2; run++) {
        u32 rng = 12345u;
        pages = 0;
        area = 0;
        for (i32 i = 0; i < RECTS; i++) { rw[i] = 1 + (i32)(decode_test_next(&rng) % 64); rh[i] = 1 + (i32)(decode_test_next(&rng) % 64); rpage[i] = -1; }
        for (i32 placed = 0; placed < RECTS; pages++) {
            bmf_skyline_init(&s, 1024, 1024);
            for (i32 i = 0; i < RECTS; i++) {
                if (rpage[i] >= 0) continue;
                if (bmf_skyline_insert(&s, rw[i], rh[i], &rx[i], &ry[i])) { rpage[i] = pages; placed++; area += (i64)rw[i] * rh[i]; }
            }
        }
        if (run == 0) { bmf_memcpy(first_x, rx, sizeof rx); bmf_memcpy(first_y, ry, sizeof ry); }
    }
    bmf_check(t, bmf_memcmp(first_x, rx, sizeof rx) == 0 && bmf_memcmp(first_y, ry, sizeof ry) == 0, __FILE__, __LINE__, "deterministic");
    i32 outside = 0, overlaps = 0;
    for (i32 i = 0; i < RECTS; i++) {
        if (rx[i] < 0 || ry[i] < 0 || rx[i] + rw[i] > 1024 || ry[i] + rh[i] > 1024) outside++;
        for (i32 j = i + 1; j < RECTS; j++)
            if (rpage[i] == rpage[j] && rx[i] < rx[j] + rw[j] && rx[j] < rx[i] + rw[i] && ry[i] < ry[j] + rh[j] && ry[j] < ry[i] + rh[i]) overlaps++;
    }
    bmf_check(t, outside == 0 && overlaps == 0, __FILE__, __LINE__, "inside the page, no overlaps");
    char note[96];
    bmf_fmt_buf(note, (i32)sizeof note, "2000 random rects up to 64x64: %i pages of 1024x1024, %li%% filled", pages, area * 100 / ((i64)pages * 1024 * 1024));
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- bake.names
static void test_bake_names(bmf_test* t) {
    static const struct { const char* in; const char* out; } cases[] = {
        { "player", "PLAYER" }, { "ui/Button-Big", "UI_BUTTON_BIG" }, { "--a  b--", "A_B" }, { "2x/hero", "2X_HERO" },
        { "caf\xC3\xA9", "CAF" }, { "a.b.c", "A_B_C" }, { "___", "" }, { "x", "X" }, { "a__b", "A_B" },
    };
    for (i32 c = 0; c < (i32)(sizeof cases / sizeof cases[0]); c++) {
        char out[64];
        i32 n = bmf_bake_sanitize_name(cases[c].in, bmf_cstr_len(cases[c].in), out, (i32)sizeof out);
        bmf_check(t, n == bmf_cstr_len(cases[c].out) && bmf_cstr_eq(out, cases[c].out), __FILE__, __LINE__, cases[c].in);
    }
    char small[4];
    bmf_check(t, bmf_bake_sanitize_name("abcd", 4, small, 4) == 0 && bmf_bake_sanitize_name("abc", 3, small, 4) == 3 &&
                 bmf_bake_sanitize_name("a_bc", 4, small, 4) == 0, __FILE__, __LINE__, "too long for the buffer: 0");
}

// ---------------------------------------------------------------- platform.dir_list
static void bake_test_mkdirs(const char* path) {   // creates every folder of a '/' path
    char partial[512];
    i32 n = bmf_cstr_len(path);
    for (i32 i = 0; i <= n; i++) {
        if (path[i] != '/' && path[i] != 0) continue;
        bmf_memcpy(partial, path, i);
        partial[i] = 0;
        if (i > 0) bmf_platform_dir_create(partial);
    }
}

static void bake_test_write(const char* path, const void* data, i64 size) {
    char folder[512];
    i32 n = bmf_cstr_len(path);
    while (n > 0 && path[n - 1] != '/') n--;
    bmf_memcpy(folder, path, n > 0 ? n - 1 : 0);
    folder[n > 0 ? n - 1 : 0] = 0;
    if (folder[0]) bake_test_mkdirs(folder);
    bmf_err err = bmf_platform_file_write_atomic(path, data, size);
    BMF_ASSERT(err == BMF_OK && "bake test: cannot write a fixture file");
    (void)err;
}

static void test_platform_dir_list(bmf_test* t) {
    bake_test_write("out/test/dir_list/b.txt", "b", 1);
    bake_test_write("out/test/dir_list/a.txt", "a", 1);
    bake_test_write("out/test/dir_list/C.txt", "c", 1);
    bake_test_write("out/test/dir_list/sub/x.txt", "x", 1);
    bmf_arena* arena = decode_test_arena();
    bmf_dir_entry* entries = 0;
    i32 count = 0;
    bmf_err err = bmf_platform_dir_list("out/test/dir_list", arena, &entries, &count);
    bmf_check(t, err == BMF_OK && count == 4, __FILE__, __LINE__, "4 entries");
    if (err == BMF_OK && count == 4) {
        bmf_check(t, bmf_cstr_eq(entries[0].name, "C.txt") && bmf_cstr_eq(entries[1].name, "a.txt") && bmf_cstr_eq(entries[2].name, "b.txt") &&
                     bmf_cstr_eq(entries[3].name, "sub"), __FILE__, __LINE__, "byte order (upper case first)");
        bmf_check(t, !entries[0].is_dir && entries[3].is_dir, __FILE__, __LINE__, "folders flagged");
    }
    i64 used = arena->used;
    bmf_check(t, bmf_platform_dir_list("out/test/dir_list/missing", arena, &entries, &count) == BMF_ERR_NOT_FOUND && count == 0 && arena->used == used,
              __FILE__, __LINE__, "missing folder: not found, nothing pushed");
}

// ---------------------------------------------------------------- bake.fixture
typedef struct bake_test_image { const char* path; i32 width, height; u32 seed; } bake_test_image;
static const bake_test_image BAKE_TEST_IMAGES[] = {
    { "img/player.png", 16, 24, 1 }, { "img/ui/Button-Big.png", 40, 12, 2 }, { "img/tiles/grass.png", 32, 32, 3 },
    { "img/dot.png", 1, 1, 4 }, { "img/wide.png", 58, 3, 5 }, { "img/tiles/water.png", 32, 32, 6 },
};
enum { BAKE_TEST_IMAGE_COUNT = 6 };
static u8 bake_test_pixels[BAKE_TEST_IMAGE_COUNT][90 * 90 * 4];

static void bake_test_fill_pixels(void) {
    for (i32 i = 0; i < BAKE_TEST_IMAGE_COUNT; i++) {
        u32 rng = BAKE_TEST_IMAGES[i].seed;
        for (i32 p = 0; p < BAKE_TEST_IMAGES[i].width * BAKE_TEST_IMAGES[i].height * 4; p++) bake_test_pixels[i][p] = (u8)decode_test_next(&rng);
    }
}

static void bake_test_write_fixture(const char* game) {
    static u8 png[1 << 16];
    char path[512];
    bake_test_fill_pixels();
    for (i32 i = 0; i < BAKE_TEST_IMAGE_COUNT; i++) {
        const bake_test_image* im = &BAKE_TEST_IMAGES[i];
        i64 size = 0;
        if (i % 2 == 0) {
            size = bmf_png_write_stored(bake_test_pixels[i], im->width, im->height, png, (i64)sizeof png);
        } else {
            ref_png_desc d;
            bmf_memset(&d, 0, sizeof d);
            d.samples = bake_test_pixels[i];
            d.width = im->width;
            d.height = im->height;
            d.color_type = 6;
            d.filter = 5;
            d.deflate_mode = REF_DEFLATE_DYNAMIC;
            d.block_size = 4000;
            d.interlaced = i == 3;
            size = ref_png_write(&d, png);
        }
        bmf_fmt_buf(path, (i32)sizeof path, "%s/assets/%s", game, im->path);
        bake_test_write(path, png, size);
    }
    static i16 pcm[2000];
    for (i32 i = 0; i < 2000; i++) pcm[i] = (i16)(i * 37 - 20000);
    wav_test_desc jump = { 1, 1, 48000, 16, 0, pcm, 1000 * 2, 0, 0, 0, 0, 0 };
    i64 size = wav_test_build(&jump);
    bmf_fmt_buf(path, (i32)sizeof path, "%s/assets/sfx/jump.wav", game);
    bake_test_write(path, wav_test_file, size);
    wav_test_desc coin = { 1, 2, 44100, 16, 0, pcm, 500 * 4, 0, 0, 0, 0, 0 };
    size = wav_test_build(&coin);
    bmf_fmt_buf(path, (i32)sizeof path, "%s/assets/sfx/Coin.wav", game);
    bake_test_write(path, wav_test_file, size);
    wav_test_desc theme = { 1, 2, 48000, 16, 0, pcm, 500 * 4, 0, 0, 0, 0, 0 };
    size = wav_test_build(&theme);
    bmf_fmt_buf(path, (i32)sizeof path, "%s/assets/music/theme.wav", game);
    bake_test_write(path, wav_test_file, size);
    bmf_fmt_buf(path, (i32)sizeof path, "%s/assets/img/.gitkeep", game);   // ignored
    bake_test_write(path, "", 0);
}

static bmf_err bake_test_run(const char* game, const char* out_dir, b32 force, i32 page_size, bmf_bake_result* result, char* error) {
    bake_test_mkdirs(out_dir);
    bmf_bake_options options = { game, out_dir, page_size, force, 0 };
    bmf_arena* arena = decode_test_arena();
    bmf_err err = bmf_bake(&options, arena, result, error, 512);
    BMF_ASSERT(arena->used == 0 && "bmf_bake: the arena must be popped back");
    return err;
}

static bmf_str bake_test_read(const char* path) {
    static bmf_arena read_arena;
    if (!read_arena.base) {
        u8* base = (u8*)bmf_platform_reserve((64ll << 20) + BMF_PAGE_GRANULE);
        bmf_arena_init(&read_arena, "bake_read", base, 64ll << 20);
    }
    bmf_arena_reset(&read_arena);
    bmf_str s = { 0, 0 };
    if (bmf_platform_file_read(path, &read_arena, &s) != BMF_OK) s.len = -1;
    return s;
}

static void test_bake_fixture(bmf_test* t) {
    const char* game = "out/test/bake/fixture";
    bake_test_write_fixture(game);
    bmf_bake_result result;
    char error[512] = { 0 };
    bmf_err err = bake_test_run(game, "out/test/bake/fixture_out", 1, 64, &result, error);
    bmf_check(t, err == BMF_OK, __FILE__, __LINE__, error[0] ? error : "bake");
    if (err != BMF_OK) return;
    bmf_check(t, !result.skipped && result.texture_count == 6 && result.sound_count == 2 && result.music_count == 1 && result.page_count >= 2,
              __FILE__, __LINE__, "counts (64 x 64 pages: more than one)");

    static u8 pak[1 << 20];
    bmf_str file = bake_test_read("out/test/bake/fixture_out/game.pak");
    bmf_check(t, file.len > 0 && file.len <= (i64)sizeof pak, __FILE__, __LINE__, "pak written");
    if (file.len <= 0 || file.len > (i64)sizeof pak) return;
    bmf_memcpy(pak, file.ptr, file.len);
    i64 pak_size = file.len;
    const bmf_pak_header* h = (const bmf_pak_header*)pak;
    bmf_check(t, h->magic == BMF_PAK_MAGIC && h->version == BMF_PAK_VERSION && h->entry_count == 9 + (u32)result.page_count &&
                 h->page_count == (u32)result.page_count && h->file_size == (u64)pak_size && pak_size % 64 == 0 && h->input_hash == result.input_hash,
              __FILE__, __LINE__, "header");
    bmf_check(t, h->content_hash == bmf_hash(pak + 64, pak_size - 64, 0) && h->content_hash == result.content_hash, __FILE__, __LINE__, "content hash");
    const bmf_pak_entry* e = (const bmf_pak_entry*)(pak + 64);
    // Ids: sfx (COIN, JUMP), music (THEME), textures by name (DOT, PLAYER, TILES_GRASS, TILES_WATER, UI_BUTTON_BIG, WIDE).
    static const struct { u32 type; i32 image; } expected[9] = {
        { BMF_PAK_TYPE_SOUND, -1 }, { BMF_PAK_TYPE_SOUND, -1 }, { BMF_PAK_TYPE_MUSIC, -1 },
        { BMF_PAK_TYPE_TEXTURE, 3 }, { BMF_PAK_TYPE_TEXTURE, 0 }, { BMF_PAK_TYPE_TEXTURE, 2 }, { BMF_PAK_TYPE_TEXTURE, 5 },
        { BMF_PAK_TYPE_TEXTURE, 1 }, { BMF_PAK_TYPE_TEXTURE, 4 },
    };
    b32 ids_ok = 1, pixels_ok = 1, borders_ok = 1, aligned = 1;
    for (i32 i = 0; i < 9; i++) ids_ok &= e[i].id == (u32)(i + 1) && e[i].type == expected[i].type;
    for (i32 p = 0; p < result.page_count; p++) {
        const bmf_pak_entry* page = &e[9 + p];
        ids_ok &= page->id == (u32)(BMF_PAK_PAGE_ID_BASE + p) && page->type == BMF_PAK_TYPE_PAGE &&
                  page->size == (u64)page->params.page.width * page->params.page.height * 4 && page->params.page.width <= 64 && page->params.page.height <= 64;
        aligned &= page->offset % 64 == 0 && page->offset + page->size <= (u64)pak_size;
    }
    bmf_check(t, ids_ok, __FILE__, __LINE__, "entry ids, types and pages");
    for (i32 i = 3; i < 9 && ids_ok; i++) {
        const bake_test_image* im = &BAKE_TEST_IMAGES[expected[i].image];
        const u8* source = bake_test_pixels[expected[i].image];
        u32 page_index = e[i].params.texture.page;
        const bmf_pak_entry* page = &e[9 + page_index];
        const u8* pixels = pak + page->offset;
        i32 pw = (i32)page->params.page.width, ph = (i32)page->params.page.height;
        i32 x0 = (i32)e[i].params.texture.x, y0 = (i32)e[i].params.texture.y;
        pixels_ok &= e[i].params.texture.width == (u32)im->width && e[i].params.texture.height == (u32)im->height && e[i].offset == 0 && e[i].size == 0;
        if (x0 < 2 || y0 < 2 || x0 + im->width + 2 > pw || y0 + im->height + 2 > ph) { pixels_ok = 0; continue; }
        for (i32 r = -2; r < im->height + 2; r++)
            for (i32 c = -2; c < im->width + 2; c++) {
                const u8* d = pixels + ((i64)(y0 + r) * pw + x0 + c) * 4;
                if (r == -2 || c == -2 || r == im->height + 1 || c == im->width + 1) {   // padding ring: transparent zero
                    borders_ok &= d[0] == 0 && d[1] == 0 && d[2] == 0 && d[3] == 0;
                    continue;
                }
                i32 sr = r < 0 ? 0 : r >= im->height ? im->height - 1 : r;   // extrusion ring: the nearest edge pixel
                i32 sc = c < 0 ? 0 : c >= im->width ? im->width - 1 : c;
                // Pages are premultiplied (1B-61): each color byte is round(c * a / 255).
                const u8* s = source + ((i64)sr * im->width + sc) * 4;
                b32 same = d[3] == s[3];
                for (i32 k = 0; k < 3; k++) same &= d[k] == (u8)((s[k] * (u32)s[3] + 127) / 255);
                if (r >= 0 && c >= 0 && r < im->height && c < im->width) pixels_ok &= same;
                else borders_ok &= same;
            }
    }
    bmf_check(t, pixels_ok, __FILE__, __LINE__, "every texture's pixels in its page");
    bmf_check(t, borders_ok, __FILE__, __LINE__, "1-pixel extrusion, then 1 pixel of transparent padding");
    // Bordered cells never overlap.
    b32 apart = 1;
    for (i32 i = 3; i < 9; i++)
        for (i32 j = i + 1; j < 9; j++) {
            if (e[i].params.texture.page != e[j].params.texture.page) continue;
            i32 ax = (i32)e[i].params.texture.x - 2, ay = (i32)e[i].params.texture.y - 2, aw = (i32)e[i].params.texture.width + 4, ah = (i32)e[i].params.texture.height + 4;
            i32 bx = (i32)e[j].params.texture.x - 2, by = (i32)e[j].params.texture.y - 2, bw = (i32)e[j].params.texture.width + 4, bh = (i32)e[j].params.texture.height + 4;
            if (ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah) apart = 0;
        }
    bmf_check(t, apart, __FILE__, __LINE__, "bordered cells do not overlap");
    // Tallest first, then by name: TILES_GRASS (32 high, before TILES_WATER) takes the first corner.
    bmf_check(t, e[5].params.texture.page == 0 && e[5].params.texture.x == 2 && e[5].params.texture.y == 2, __FILE__, __LINE__,
              "the tallest image (first by name) is placed first, at the page's corner");
    // Sounds: what bmf_wav_decode makes of the files; music: that, ADPCM-encoded (task 2-30).
    static const char* const sound_files[3] = { "out/test/bake/fixture/assets/sfx/Coin.wav", "out/test/bake/fixture/assets/sfx/jump.wav", "out/test/bake/fixture/assets/music/theme.wav" };
    b32 sounds_ok = 1, music_ok = 1;
    static u8 encoded[4 * 2 * BMF_ADPCM_CHANNEL_BYTES];
    for (i32 i = 0; i < 3; i++) {
        bmf_str wav = bake_test_read(sound_files[i]);
        bmf_wav_sound sound;
        b32 decoded = wav.len > 0 && bmf_wav_decode(wav.ptr, wav.len, decode_test_arena(), &sound) == BMF_OK &&
                      e[i].params.sound.frame_count == (u32)sound.frame_count && e[i].params.sound.channel_count == (u32)sound.channel_count &&
                      e[i].params.sound.sample_rate == 48000 && e[i].offset % 64 == 0;
        if (i < 2) {
            sounds_ok &= decoded && e[i].size == (u64)sound.frame_count * (u64)sound.channel_count * 2 && bmf_memcmp(pak + e[i].offset, sound.samples, (i64)e[i].size) == 0;
        } else {
            music_ok &= decoded && e[i].size == (u64)bmf_adpcm_size(sound.frame_count, sound.channel_count) && e[i].size <= sizeof encoded;
            if (music_ok) bmf_adpcm_encode(sound.samples, sound.frame_count, sound.channel_count, encoded);
            music_ok &= bmf_memcmp(pak + e[i].offset, encoded, (i64)e[i].size) == 0;
        }
    }
    bmf_check(t, sounds_ok && aligned, __FILE__, __LINE__, "sounds: decoded PCM16 at 48 kHz, 64-byte aligned blobs");
    bmf_check(t, music_ok, __FILE__, __LINE__, "music: the decoded WAV as ADPCM blocks (500 frames stereo: 2 blocks of 264 bytes)");

    // assets.h
    bmf_str header = bake_test_read("out/test/bake/fixture_out/assets.h");
    static const char* const lines[] = {
        "    BMF_ASSET_NONE = 0,\n", "    BMF_ASSET_SFX_COIN = 1,   // sfx/Coin.wav, 545 frames, stereo\n",
        "    BMF_ASSET_SFX_JUMP = 2,   // sfx/jump.wav, 1000 frames, mono\n", "    BMF_ASSET_MUSIC_THEME = 3,   // music/theme.wav, 500 frames, stereo\n",
        "    BMF_ASSET_TEX_DOT = 4,   // img/dot.png, 1x1\n", "    BMF_ASSET_TEX_PLAYER = 5,   // img/player.png, 16x24\n",
        "    BMF_ASSET_TEX_TILES_GRASS = 6,", "    BMF_ASSET_TEX_TILES_WATER = 7,", "    BMF_ASSET_TEX_UI_BUTTON_BIG = 8,   // img/ui/Button-Big.png, 40x12\n",
        "    BMF_ASSET_TEX_WIDE = 9,", "    BMF_ASSET_COUNT = 10,\n} bmf_asset_id;\n",
    };
    b32 lines_ok = header.len > 0;
    for (i32 l = 0; l < (i32)(sizeof lines / sizeof lines[0]) && lines_ok; l++) {
        bmf_str needle = bmf_str_from_cstr(lines[l]);
        b32 found = 0;
        for (i64 at = 0; at + needle.len <= header.len && !found; at++) found = bmf_memcmp(header.ptr + at, needle.ptr, needle.len) == 0;
        lines_ok &= found;
    }
    bmf_check(t, lines_ok, __FILE__, __LINE__, "assets.h: ids, names and comments");

    // Determinism: a second bake into another folder gives the same bytes.
    err = bake_test_run(game, "out/test/bake/fixture_out2", 1, 64, &result, error);
    bmf_str again = bake_test_read("out/test/bake/fixture_out2/game.pak");
    bmf_check(t, err == BMF_OK && again.len == pak_size && bmf_memcmp(again.ptr, pak, pak_size) == 0, __FILE__, __LINE__, "identical pak bytes across bakes");
    // Incremental: unchanged inputs are skipped; a changed page size or file is not.
    err = bake_test_run(game, "out/test/bake/fixture_out", 0, 64, &result, error);
    bmf_check(t, err == BMF_OK && result.skipped, __FILE__, __LINE__, "unchanged inputs: skipped");
    err = bake_test_run(game, "out/test/bake/fixture_out", 0, 256, &result, error);
    bmf_check(t, err == BMF_OK && !result.skipped, __FILE__, __LINE__, "another page size: baked");
    bmf_platform_file_delete("out/test/bake/fixture_out/assets.h");
    err = bake_test_run(game, "out/test/bake/fixture_out", 0, 256, &result, error);
    bmf_file_info before;
    bmf_check(t, err == BMF_OK && !result.skipped && bmf_platform_file_info("out/test/bake/fixture_out/assets.h", &before) == BMF_OK,
              __FILE__, __LINE__, "assets.h missing: baked again even with the same inputs");
    bake_test_pixels[0][0] ^= 0xFF;
    static u8 png[1 << 16];
    i64 size = bmf_png_write_stored(bake_test_pixels[0], 16, 24, png, (i64)sizeof png);
    bake_test_write("out/test/bake/fixture/assets/img/player.png", png, size);
    err = bake_test_run(game, "out/test/bake/fixture_out", 0, 256, &result, error);
    bmf_file_info after;
    bmf_platform_file_info("out/test/bake/fixture_out/assets.h", &after);
    bmf_check(t, err == BMF_OK && !result.skipped && before.modified == after.modified, __FILE__, __LINE__, "a changed pixel: baked; assets.h untouched (same text)");
}

// ---------------------------------------------------------------- bake.errors
static void test_bake_errors(bmf_test* t) {
    static u8 png[4096];
    static u8 pixels[64 * 16 * 4];
    i64 png_size = bmf_png_write_stored(pixels, 4, 4, png, (i64)sizeof png);
    i64 wide_size = bmf_png_write_stored(pixels, 61, 4, png + 2048, 2048);
    static const struct { const char* name; const char* files[2]; i32 page_size; bmf_err expected; const char* detail; } cases[] = {
        { "collision", { "img/a-b.png", "img/a_b.png" }, 0, BMF_ERR_INVALID, "both are BMF_ASSET_TEX_A_B" },
        { "unsupported", { "img/a.png", "img/b.jpg" }, 0, BMF_ERR_INVALID, "unsupported file" },
        { "unknown_folder", { "img/a.png", "textures/b.png" }, 0, BMF_ERR_INVALID, "not an asset folder" },
        { "top_level_file", { "img/a.png", "readme.txt" }, 0, BMF_ERR_INVALID, "not an asset folder" },
        { "empty_name", { "img/a.png", "img/---.png" }, 0, BMF_ERR_INVALID, "no letters or digits" },
        { "broken_png", { "img/a.png", "img/broken.png" }, 0, BMF_ERR_INVALID, "not a usable PNG" },
        { "broken_wav", { "img/a.png", "sfx/broken.wav" }, 0, BMF_ERR_INVALID, "not a usable WAV" },
        { "too_large", { "img/a.png", "img/wide.png" }, 64, BMF_ERR_INVALID, "larger than an atlas page" },
        { "same_name_other_types", { "img/jump.png", "sfx/jump.wav" }, 0, BMF_OK, "" },
    };
    static i16 pcm[64];
    wav_test_desc jump = { 1, 1, 48000, 16, 0, pcm, 128, 0, 0, 0, 0, 0 };
    i64 wav_size = wav_test_build(&jump);
    for (i32 c = 0; c < (i32)(sizeof cases / sizeof cases[0]); c++) {
        char game[256], out_dir[256], path[512];
        bmf_fmt_buf(game, (i32)sizeof game, "out/test/bake/error_%s", cases[c].name);
        bmf_fmt_buf(out_dir, (i32)sizeof out_dir, "out/test/bake/error_%s_out", cases[c].name);
        for (i32 f = 0; f < 2; f++) {
            const char* file = cases[c].files[f];
            bmf_fmt_buf(path, (i32)sizeof path, "%s/assets/%s", game, file);
            b32 broken = bmf_str_ends_with(bmf_str_from_cstr(file), bmf_str_from_cstr("broken.png")) || bmf_str_ends_with(bmf_str_from_cstr(file), bmf_str_from_cstr("broken.wav"));
            if (broken) bake_test_write(path, "not really", 10);
            else if (bmf_str_ends_with(bmf_str_from_cstr(file), bmf_str_from_cstr("wide.png"))) bake_test_write(path, png + 2048, wide_size);
            else if (bmf_str_ends_with(bmf_str_from_cstr(file), bmf_str_from_cstr(".wav"))) bake_test_write(path, wav_test_file, wav_size);
            else bake_test_write(path, png, png_size);
        }
        bake_test_mkdirs(out_dir);
        bmf_fmt_buf(path, (i32)sizeof path, "%s/game.pak", out_dir);
        bmf_platform_file_delete(path);
        bmf_bake_result result;
        char error[512] = { 0 };
        bmf_err err = bake_test_run(game, out_dir, 1, cases[c].page_size, &result, error);
        bmf_file_info info;
        b32 pak_exists = bmf_platform_file_info(path, &info) == BMF_OK;
        b32 detail_found = bmf_str_find(bmf_str_from_cstr(error), bmf_str_from_cstr(cases[c].detail), 0) >= 0;
        char message[700];
        bmf_fmt_buf(message, (i32)sizeof message, "%s: %s", cases[c].name, error[0] ? error : "(no error)");
        bmf_check(t, err == cases[c].expected && detail_found && pak_exists == (cases[c].expected == BMF_OK), __FILE__, __LINE__, message);
    }
    bmf_bake_result result;
    char error[512] = { 0 };
    bmf_check(t, bake_test_run("out/test/bake/no_such_game", "out/test/bake/no_such_out", 1, 0, &result, error) == BMF_ERR_NOT_FOUND,
              __FILE__, __LINE__, "no assets folder: not found");
}
