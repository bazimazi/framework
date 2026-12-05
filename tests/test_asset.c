// test_asset.c: the runtime pak loader (src/asset/asset.c, task 1B-32): a fixture baked with the
// real baker (tests/test_bake.c's helpers) opened from the file and from memory, sprites and
// sounds checked against the pak's table, sounds reaching the core's mixer through bmf_sfx_play,
// every corruption rejected with its own message, and a fuzz loop of 100 000 damaged paks (half
// with the hash and size repaired so the structural checks run). Uses tests/test_inflate.c's
// guard-page input and mutator, tests/test_gpu.c's null backend and tests/test_core.c's game.

static u8 asset_test_pak[1 << 20] __attribute__((aligned(64)));
static i64 asset_test_pak_size;

// Bakes the fixture game into out/test/asset/ and loads game.pak into asset_test_pak.
static b32 asset_test_bake(bmf_test* t) {
    bake_test_write_fixture("out/test/asset/game");
    bmf_bake_result result;
    char error[512] = { 0 };
    bmf_err err = bake_test_run("out/test/asset/game", "out/test/asset/out", 1, 64, &result, error);
    bmf_check(t, err == BMF_OK, __FILE__, __LINE__, error[0] ? error : "bake the fixture");
    bmf_str pak = bake_test_read("out/test/asset/out/game.pak");
    if (err != BMF_OK || pak.len <= 0 || pak.len > (i64)sizeof asset_test_pak) return 0;
    bmf_memcpy(asset_test_pak, pak.ptr, pak.len);
    asset_test_pak_size = pak.len;
    return 1;
}

// ---------------------------------------------------------------- asset.load
static void test_asset_load(bmf_test* t) {
    if (!asset_test_bake(t)) return;
    gpu_test_init_null(0, 0);
    char error[BMF_ASSET_ERROR_MAX] = { 0 };
    bmf_err err = bmf_asset_open_file("out/test/asset/out/game.pak", 1, error, (i32)sizeof error);
    bmf_check(t, err == BMF_OK && bmf_asset_count() == 9, __FILE__, __LINE__, error[0] ? error : "open the baked pak: 9 assets");
    const bmf_pak_header* h = (const bmf_pak_header*)asset_test_pak;
    const bmf_pak_entry* e = (const bmf_pak_entry*)(asset_test_pak + 64);
    i32 asset_count = (i32)(h->entry_count - h->page_count);
    b32 sprites_ok = 1, sounds_ok = 1, kinds_ok = 1;
    bmf_gpu_texture first_page_texture = { 0 };
    for (i32 i = 0; i < asset_count; i++) {
        u32 id = (u32)(i + 1);
        bmf_asset_sprite_info sprite;
        bmf_mixer_sound sound;
        b32 is_sprite = bmf_asset_sprite(id, &sprite), is_sound = bmf_asset_sound(id, &sound);
        kinds_ok &= is_sprite == (e[i].type == BMF_PAK_TYPE_TEXTURE) && is_sound == (e[i].type != BMF_PAK_TYPE_TEXTURE);
        if (is_sprite) {
            const bmf_pak_entry* page = &e[asset_count + (i32)e[i].params.texture.page];
            f32 pw = (f32)page->params.page.width, ph = (f32)page->params.page.height;
            sprites_ok &= sprite.texture.id != 0 && sprite.page == (i32)e[i].params.texture.page &&
                          sprite.x == (i32)e[i].params.texture.x && sprite.y == (i32)e[i].params.texture.y &&
                          sprite.width == (i32)e[i].params.texture.width && sprite.height == (i32)e[i].params.texture.height &&
                          sprite.uv.x == (f32)sprite.x / pw && sprite.uv.y == (f32)sprite.y / ph &&
                          sprite.uv.w == (f32)sprite.width / pw && sprite.uv.h == (f32)sprite.height / ph;
            if (sprite.page == 0) first_page_texture = sprite.texture;
            else sprites_ok &= sprite.texture.id != first_page_texture.id;   // one texture per page
        }
        if (is_sound) {   // sounds: PCM16 in place; music: ADPCM blocks in place (task 2-30)
            b32 music = e[i].type == BMF_PAK_TYPE_MUSIC;
            const void* data = music ? (const void*)sound.adpcm : (const void*)sound.samples;
            sounds_ok &= sound.frame_count == (i32)e[i].params.sound.frame_count && sound.channel_count == (i32)e[i].params.sound.channel_count &&
                         sound.sample_rate == 48000 && (music ? sound.samples == 0 : sound.adpcm == 0) && data != 0 &&
                         bmf_memcmp(data, asset_test_pak + e[i].offset, (i64)e[i].size) == 0;
        }
    }
    bmf_check(t, kinds_ok, __FILE__, __LINE__, "textures answer bmf_asset_sprite, sounds and music bmf_asset_sound");
    bmf_check(t, sprites_ok, __FILE__, __LINE__, "sprite rects and uvs from the table, a texture per page");
    bmf_check(t, sounds_ok, __FILE__, __LINE__, "sound samples and music blocks in place");
    bmf_asset_sprite_info sprite;
    bmf_mixer_sound sound;
    bmf_check(t, !bmf_asset_sprite(0, &sprite) && !bmf_asset_sprite(10, &sprite) && !bmf_asset_sound(0, &sound) && !bmf_asset_sound(10, &sound),
              __FILE__, __LINE__, "ids outside 1..9: nothing");

    // Sounds are bound to their ids: the core test game plays ids 0..3 (0 none, 1..3 the sounds).
    bmf_game_desc game = core_test_game();
    bmf_core_options options = core_test_options();
    core_test_state* s = core_test_start(t, &game, &options);
    bmf_core_audio_open(1);
    s->sfx_per_tick = 4;
    bmf_core_step(1);
    bmf_core_stats stats = bmf_core_get_stats();
    bmf_check(t, stats.sfx_played == 4 && stats.sfx_silent == 1, __FILE__, __LINE__, "pak sounds play: only id 0 is silent");
    bmf_core_audio_close();
    bmf_asset_close();
    bmf_check(t, bmf_asset_count() == 0 && !bmf_asset_sprite(4, &sprite), __FILE__, __LINE__, "closed: nothing");
    bmf_core_audio_open(1);
    bmf_core_step(1);
    bmf_core_audio_close();
    bmf_check_eq_i64(t, bmf_core_get_stats().sfx_silent, 5, __FILE__, __LINE__, "closed: the sounds are unbound");
    bmf_core_stop();

    // From memory, without textures (the web path hands over a fetched buffer).
    err = bmf_asset_open_memory(asset_test_pak, asset_test_pak_size, 0, error, (i32)sizeof error);
    bmf_check(t, err == BMF_OK && bmf_asset_sprite(4, &sprite) && sprite.texture.id == 0 && bmf_asset_sound(1, &sound) &&
                 (const u8*)sound.samples >= asset_test_pak && (const u8*)sound.samples < asset_test_pak + asset_test_pak_size,
              __FILE__, __LINE__, "open from memory: no textures, samples point into the buffer");
    bmf_asset_close();

    // 1B-60: the game's init runs before the pak opens; a pak whose sound ids include one bound by
    // bmf_sfx_bind is refused, so the clash cannot go unnoticed.
    core_test_sound.bind_sound = 1;
    core_test_start(t, &game, &options);
    err = bmf_asset_open_memory(asset_test_pak, asset_test_pak_size, 0, error, (i32)sizeof error);
    bmf_check(t, err == BMF_ERR_INVALID && bmf_str_find(bmf_str_from_cstr(error), bmf_str_from_cstr("sound id 1 is an asset of this pak and was bound by bmf_sfx_bind"), 0) >= 0 &&
                 bmf_asset_count() == 0, __FILE__, __LINE__, error[0] ? error : "a pak over a bound sound id must fail to open");
    bmf_core_stop();
    core_test_sound.bind_sound = 0;
    bmf_mixer_sound unbound = { 0, 0, 0, 0, 0 };
    bmf_core_sound_set(1, unbound);
    bmf_gpu_shutdown();
}

// ---------------------------------------------------------------- asset.corrupt
static u8 asset_test_copy[1 << 20] __attribute__((aligned(64)));

static void asset_test_rehash(u8* pak, i64 size) {
    bmf_pak_header* h = (bmf_pak_header*)pak;
    h->content_hash = bmf_hash(pak + 64, size - 64, 0);
}

static void test_asset_corrupt(bmf_test* t) {
    if (!asset_test_bake(t)) return;
    char error[BMF_ASSET_ERROR_MAX];
    i64 size = asset_test_pak_size;
    bmf_check_eq_i64(t, bmf_asset_validate(asset_test_pak, size, error, (i32)sizeof error), BMF_OK, __FILE__, __LINE__, "the baked pak is valid");
    const bmf_pak_header* h = (const bmf_pak_header*)asset_test_pak;
    i32 asset_count = (i32)(h->entry_count - h->page_count);
    i32 first_page = asset_count, first_sound = 0, first_music = 2, first_texture = 3;
    enum { CASES = 20 };
    static const char* const names[CASES] = {
        "unchanged", "shorter than the header", "bad magic", "next version", "truncated by 64 bytes", "entry count too large",
        "id out of order", "a page entry typed as a sound", "a texture with a blob", "sound blob not aligned",
        "sound blob past the end", "page width 0", "page size not width * height * 4", "sound with 3 channels",
        "sound at 44100 Hz", "texture on a missing page", "texture rect past the page edge", "one pixel byte changed (hash)",
        "music blob a block short", "music frames a block more",
    };
    static const char* const expected[CASES] = {
        "", "shorter than the 64-byte pak header", "not a pak", "pak version 5", "the header says", "does not fit",
        "id 99, expected", "is not allowed there", "a texture has no blob", "not 64-byte aligned",
        "not 64-byte aligned inside", "pixels a side", "pixels a side", "expected 1 or 2 channels",
        "expected 1 or 2 channels", "is not inside page", "is not inside page", "content hash",
        "music of 500 frames, 2 channels, 48000 Hz with 264 bytes", "music of 756 frames, 2 channels, 48000 Hz with 528 bytes (expected 1 or 2 channels at 48000 Hz, ADPCM blocks",
    };
    for (i32 c = 0; c < CASES; c++) {
        bmf_memcpy(asset_test_copy, asset_test_pak, size);
        bmf_pak_header* ch = (bmf_pak_header*)asset_test_copy;
        bmf_pak_entry* ce = (bmf_pak_entry*)(asset_test_copy + 64);
        i64 use = size;
        b32 rehash = 1;
        switch (c) {
        case 1: use = 40; break;
        case 2: ch->magic ^= 1; break;
        case 3: ch->version = BMF_PAK_VERSION + 1; break;
        case 4: use = size - 64; rehash = 0; break;
        case 5: ch->entry_count = 1u << 30; break;
        case 6: ce[2].id = 99; break;
        case 7: ce[first_page].type = BMF_PAK_TYPE_SOUND; break;
        case 8: ce[first_texture].offset = 64; ce[first_texture].size = 4; break;
        case 9: ce[first_sound].offset += 2; break;
        case 10: ce[first_sound].size = (u64)size; break;
        case 11: ce[first_page].params.page.width = 0; break;
        case 12: ce[first_page].size += 4; break;
        case 13: ce[first_sound].params.sound.channel_count = 3; break;
        case 14: ce[first_sound].params.sound.sample_rate = 44100; break;
        case 15: ce[first_texture].params.texture.page = 99; break;
        case 16: ce[first_texture].params.texture.x = ce[first_page + (i32)ce[first_texture].params.texture.page].params.page.width; break;
        case 17: asset_test_copy[ce[first_page].offset + 7] ^= 0x40; rehash = 0; break;
        case 18: ce[first_music].size -= 264; break;
        case 19: ce[first_music].params.sound.frame_count += 256; break;
        default: break;
        }
        if (rehash && c > 1) asset_test_rehash(asset_test_copy, size);
        error[0] = 0;
        bmf_err err = bmf_asset_validate(decode_test_input(asset_test_copy, use), use, error, (i32)sizeof error);
        bmf_err want = c == 0 ? BMF_OK : c == 3 ? BMF_ERR_UNSUPPORTED : BMF_ERR_INVALID;
        b32 message_ok = bmf_str_find(bmf_str_from_cstr(error), bmf_str_from_cstr(expected[c]), 0) >= 0;
        char message[400];
        bmf_fmt_buf(message, (i32)sizeof message, "%s: %s", names[c], error[0] ? error : "(accepted)");
        bmf_check(t, err == want && message_ok, __FILE__, __LINE__, message);
    }
    // A damaged file: the error names the path, nothing stays open, the previous pak is closed.
    gpu_test_init_null(0, 0);
    bmf_err err = bmf_asset_open_file("out/test/asset/out/game.pak", 1, error, (i32)sizeof error);
    bmf_memcpy(asset_test_copy, asset_test_pak, size);
    asset_test_copy[size - 1] ^= 1;
    bake_test_write("out/test/asset/damaged.pak", asset_test_copy, size);
    err = bmf_asset_open_file("out/test/asset/damaged.pak", 1, error, (i32)sizeof error);
    bmf_check(t, err == BMF_ERR_INVALID && bmf_asset_count() == 0 && bmf_str_find(bmf_str_from_cstr(error), bmf_str_from_cstr("out/test/asset/damaged.pak: content hash"), 0) == 0,
              __FILE__, __LINE__, error);
    err = bmf_asset_open_file("out/test/asset/missing.pak", 1, error, (i32)sizeof error);
    bmf_check(t, err == BMF_ERR_NOT_FOUND && bmf_asset_count() == 0, __FILE__, __LINE__, "a missing file: not found");
    bmf_gpu_shutdown();
}

// ---------------------------------------------------------------- asset.fuzz
static void test_asset_fuzz(bmf_test* t) {
    if (!asset_test_bake(t)) return;
    enum { ITERATIONS = 100000 };
    static u8 buffer[(1 << 17) + 64] __attribute__((aligned(64)));
    i64 size = asset_test_pak_size;
    bmf_check(t, size <= (1 << 17), __FILE__, __LINE__, "fixture pak fits the fuzz buffer");
    if (size > (1 << 17)) return;
    const bmf_pak_header* h = (const bmf_pak_header*)asset_test_pak;
    i64 table_end = 64 + (i64)h->entry_count * 64;
    u32 rng = 0x1B32u;
    i64 results[3] = { 0, 0, 0 };   // ok, invalid or unsupported, other
    for (i32 i = 0; i < ITERATIONS; i++) {
        bmf_memcpy(buffer, asset_test_pak, size);
        i64 used = size;
        if (decode_test_next(&rng) & 1) {
            used = decode_test_mutate(buffer, size, (i64)sizeof buffer, &rng);   // anything, hash left stale
        } else {
            // Header and table only, then the size and hash repaired: the structural checks decide.
            i32 edits = 1 + (i32)(decode_test_next(&rng) % 3);
            for (i32 k = 0; k < edits; k++) {
                u32 r = decode_test_next(&rng);
                i64 at = (i64)(decode_test_next(&rng) % (u32)table_end);
                buffer[at] = r % 3 == 0 ? (u8)(r >> 8) : r % 3 == 1 ? (u8)(buffer[at] ^ (1u << ((r >> 8) % 8))) : (u8)(buffer[at] + 1);
            }
            ((bmf_pak_header*)buffer)->file_size = (u64)size;
            ((bmf_pak_header*)buffer)->magic = BMF_PAK_MAGIC;
            asset_test_rehash(buffer, size);
        }
        char error[BMF_ASSET_ERROR_MAX];
        bmf_err err = bmf_asset_validate(decode_test_input(buffer, used), used, error, (i32)sizeof error);
        results[err == BMF_OK ? 0 : err == BMF_ERR_INVALID || err == BMF_ERR_UNSUPPORTED ? 1 : 2]++;
    }
    bmf_check_eq_i64(t, results[2], 0, __FILE__, __LINE__, "only OK, INVALID or UNSUPPORTED");
    char note[160];
    bmf_fmt_buf(note, (i32)sizeof note, "%i damaged paks: %li still valid, %li rejected", (i32)ITERATIONS, results[0], results[1]);
    bmf_test_note(t, note);
}
