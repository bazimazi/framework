// asset.c: the runtime pak loader (task 1B-32). Contract in asset.h; format in pak.h.

static struct {
    b32 open;
    bmf_file_map map;               // when opened from a file
    const u8* data;
    i64 size;
    const bmf_pak_entry* entries;   // into data (8-byte aligned: data is, offsets are multiples of 64)
    i32 asset_count;                // entries 0..asset_count-1 are ids 1..asset_count
    i32 page_count;
    b32 textures;
    bmf_gpu_texture pages[BMF_ASSET_MAX_PAGES];
} asset;

// A pak float is usable: not NaN, not infinite, below 1e30 in size.
static inline b32 asset_finite(f32 x) { return x > -1e30f && x < 1e30f; }

bmf_err bmf_asset_validate(const u8* data, i64 size, char* error, i32 error_capacity) {
    BMF_ASSERT((data || size == 0) && size >= 0 && error && error_capacity > 0);
    error[0] = 0;
    if (size < (i64)sizeof(bmf_pak_header)) {
        bmf_fmt_buf(error, error_capacity, "%li bytes: shorter than the 64-byte pak header", size);
        return BMF_ERR_INVALID;
    }
    bmf_pak_header h;
    bmf_memcpy(&h, data, (i64)sizeof h);
    if (h.magic != BMF_PAK_MAGIC) {
        bmf_fmt_buf(error, error_capacity, "not a pak (magic 0x%08x, expected 0x%08x)", h.magic, (u32)BMF_PAK_MAGIC);
        return BMF_ERR_INVALID;
    }
    if (h.version != BMF_PAK_VERSION) {
        bmf_fmt_buf(error, error_capacity, "pak version %u, this runtime reads version %u (bake again)", h.version, (u32)BMF_PAK_VERSION);
        return BMF_ERR_UNSUPPORTED;
    }
    if (h.file_size != (u64)size) {
        bmf_fmt_buf(error, error_capacity, "the header says %lu bytes but the file has %li (truncated or extended)", h.file_size, size);
        return BMF_ERR_INVALID;
    }
    u64 table_end = (u64)sizeof h + (u64)h.entry_count * (u64)sizeof(bmf_pak_entry);
    if (h.entry_count > (u64)(size - (i64)sizeof h) / sizeof(bmf_pak_entry) || h.page_count > h.entry_count) {
        bmf_fmt_buf(error, error_capacity, "a table of %u entries (%u pages) does not fit in %li bytes", h.entry_count, h.page_count, size);
        return BMF_ERR_INVALID;
    }
    i32 entry_count = (i32)h.entry_count, page_count = (i32)h.page_count, asset_count = entry_count - page_count;
    const u8* table = data + sizeof h;
    for (i32 i = 0; i < entry_count; i++) {
        bmf_pak_entry e;
        bmf_memcpy(&e, table + (i64)i * (i64)sizeof e, (i64)sizeof e);
        b32 is_page = i >= asset_count;
        u32 expected_id = is_page ? (u32)(BMF_PAK_PAGE_ID_BASE + (i - asset_count)) : (u32)(i + 1);
        if (e.id != expected_id) {
            bmf_fmt_buf(error, error_capacity, "entry %i: id %u, expected %u (assets 1..n, then pages from 0x%x)", i, e.id, expected_id, (u32)BMF_PAK_PAGE_ID_BASE);
            return BMF_ERR_INVALID;
        }
        b32 type_ok = is_page ? e.type == BMF_PAK_TYPE_PAGE
                              : (e.type == BMF_PAK_TYPE_TEXTURE || e.type == BMF_PAK_TYPE_SOUND || e.type == BMF_PAK_TYPE_MUSIC ||
                                 e.type == BMF_PAK_TYPE_FONT);
        if (!type_ok) {
            bmf_fmt_buf(error, error_capacity, "entry %i (id %u): type %u is not allowed there", i, e.id, e.type);
            return BMF_ERR_INVALID;
        }
        if (e.type == BMF_PAK_TYPE_TEXTURE) {
            if (e.offset != 0 || e.size != 0) {
                bmf_fmt_buf(error, error_capacity, "entry %i (id %u): a texture has no blob (offset %lu, size %lu)", i, e.id, e.offset, e.size);
                return BMF_ERR_INVALID;
            }
            continue;   // its rect is checked against its page below
        }
        if (e.offset % BMF_PAK_ALIGN != 0 || e.offset < table_end || e.offset > (u64)size || e.size > (u64)size - e.offset) {
            bmf_fmt_buf(error, error_capacity, "entry %i (id %u): blob [%lu, +%lu) is not 64-byte aligned inside [%lu, %li)", i, e.id, e.offset, e.size, table_end, size);
            return BMF_ERR_INVALID;
        }
        if (e.type == BMF_PAK_TYPE_FONT) {   // its glyphs and kerning are checked against the pages below
            u32 glyphs = e.params.font.glyph_count, pairs = e.params.font.kerning_count;
            f32 ppem = e.params.font.pixels_per_em, range = e.params.font.distance_range;
            if (glyphs < 1 || glyphs > 65535 || e.size != (u64)glyphs * sizeof(bmf_pak_glyph) + (u64)pairs * sizeof(bmf_pak_kerning) ||
                !(ppem > 0.0f && ppem < 4096.0f) || !(range > 0.0f && range < 4096.0f) || !asset_finite(e.params.font.ascent) ||
                !asset_finite(e.params.font.descent) || !asset_finite(e.params.font.line_gap) || !asset_finite(e.params.font.cap_height)) {
                bmf_fmt_buf(error, error_capacity, "entry %i (id %u): font of %u glyphs and %u kerning pairs with %lu bytes, or metrics out of range",
                            i, e.id, glyphs, pairs, e.size);
                return BMF_ERR_INVALID;
            }
            continue;
        }
        if (e.type == BMF_PAK_TYPE_PAGE) {
            u32 w = e.params.page.width, h_pixels = e.params.page.height;
            if (w < 1 || h_pixels < 1 || w > BMF_GPU_MAX_TEXTURE_SIZE || h_pixels > BMF_GPU_MAX_TEXTURE_SIZE || e.size != (u64)w * h_pixels * 4) {
                bmf_fmt_buf(error, error_capacity, "entry %i (page %i): %ux%u pixels with %lu bytes (pages are 1..%i pixels a side, 4 bytes each)",
                            i, i - asset_count, w, h_pixels, e.size, (i32)BMF_GPU_MAX_TEXTURE_SIZE);
                return BMF_ERR_INVALID;
            }
        } else {
            // Sounds are PCM16 (2 bytes a sample); music is ADPCM blocks (task 2-30, audio/adpcm.h).
            u32 frames = e.params.sound.frame_count, channels = e.params.sound.channel_count;
            b32 music = e.type == BMF_PAK_TYPE_MUSIC;
            b32 shape_ok = frames >= 1 && frames <= 0x7FFFFFFFu && (channels == 1 || channels == 2) && e.params.sound.sample_rate == 48000;
            u64 expected_size = !shape_ok ? 0 : music ? (u64)bmf_adpcm_size((i32)frames, (i32)channels) : (u64)frames * channels * 2;
            if (!shape_ok || e.size != expected_size) {
                bmf_fmt_buf(error, error_capacity, music ? "entry %i (id %u): music of %u frames, %u channels, %u Hz with %lu bytes (expected 1 or 2 channels at 48000 Hz, ADPCM blocks of 256 frames, 132 bytes a channel)"
                                                         : "entry %i (id %u): sound of %u frames, %u channels, %u Hz with %lu bytes (expected 1 or 2 channels at 48000 Hz, 2 bytes a sample)",
                            i, e.id, frames, channels, e.params.sound.sample_rate, e.size);
                return BMF_ERR_INVALID;
            }
            if (e.id >= BMF_CORE_MAX_SOUNDS) {
                bmf_fmt_buf(error, error_capacity, "entry %i: sound id %u is not below %i", i, e.id, (i32)BMF_CORE_MAX_SOUNDS);
                return BMF_ERR_INVALID;
            }
        }
    }
    for (i32 i = 0; i < asset_count; i++) {   // font tables (task 2-20)
        bmf_pak_entry e;
        bmf_memcpy(&e, table + (i64)i * (i64)sizeof e, (i64)sizeof e);
        if (e.type != BMF_PAK_TYPE_FONT) continue;
        i32 glyph_count = (i32)e.params.font.glyph_count, pair_count = (i32)e.params.font.kerning_count;
        const u8* blob = data + e.offset;
        for (i32 g = 0; g < glyph_count; g++) {
            bmf_pak_glyph glyph;
            bmf_memcpy(&glyph, blob + (i64)g * (i64)sizeof glyph, (i64)sizeof glyph);
            u32 previous = 0;
            if (g > 0) bmf_memcpy(&previous, blob + (i64)(g - 1) * (i64)sizeof glyph, 4);
            b32 last = g == glyph_count - 1;
            b32 order_ok = last ? glyph.codepoint == BMF_PAK_GLYPH_REPLACEMENT
                                : (glyph.codepoint < BMF_PAK_GLYPH_REPLACEMENT && (g == 0 || glyph.codepoint > previous));
            b32 numbers_ok = asset_finite(glyph.advance) && asset_finite(glyph.left) && asset_finite(glyph.bottom) && asset_finite(glyph.right) &&
                             asset_finite(glyph.top);
            b32 cell_ok = glyph.width == 0 || glyph.page < (u32)page_count;
            if (cell_ok && glyph.width > 0) {
                bmf_pak_entry p;
                bmf_memcpy(&p, table + (i64)(asset_count + (i32)glyph.page) * (i64)sizeof p, (i64)sizeof p);
                cell_ok = glyph.height > 0 && (u32)glyph.x + glyph.width <= p.params.page.width && (u32)glyph.y + glyph.height <= p.params.page.height;
            }
            if (!order_ok || !numbers_ok || !cell_ok) {
                bmf_fmt_buf(error, error_capacity, "entry %i (id %u): glyph %i (U+%04x) %s", i, e.id, g, glyph.codepoint,
                            !order_ok ? "is out of code point order (the replacement glyph 0xFFFFFFFF last)"
                            : !numbers_ok ? "has a metric that is not finite" : "has a cell outside its atlas page");
                return BMF_ERR_INVALID;
            }
        }
        const u8* pairs = blob + (i64)glyph_count * (i64)sizeof(bmf_pak_glyph);
        for (i32 k = 0; k < pair_count; k++) {
            bmf_pak_kerning pair, previous = { 0, 0.0f };
            bmf_memcpy(&pair, pairs + (i64)k * 8, 8);
            if (k > 0) bmf_memcpy(&previous, pairs + (i64)(k - 1) * 8, 8);
            if ((k > 0 && pair.pair <= previous.pair) || (i32)(pair.pair >> 16) >= glyph_count || (i32)(pair.pair & 0xFFFFu) >= glyph_count ||
                !asset_finite(pair.value)) {
                bmf_fmt_buf(error, error_capacity, "entry %i (id %u): kerning pair %i (0x%08x) is out of order, names no glyph or is not finite",
                            i, e.id, k, pair.pair);
                return BMF_ERR_INVALID;
            }
        }
    }
    for (i32 i = 0; i < asset_count; i++) {   // texture rects inside their pages
        bmf_pak_entry e;
        bmf_memcpy(&e, table + (i64)i * (i64)sizeof e, (i64)sizeof e);
        if (e.type != BMF_PAK_TYPE_TEXTURE) continue;
        u32 page = e.params.texture.page;
        bmf_pak_entry p;
        if (page < (u32)page_count) bmf_memcpy(&p, table + (i64)(asset_count + (i32)page) * (i64)sizeof p, (i64)sizeof p);
        if (page >= (u32)page_count || e.params.texture.width < 1 || e.params.texture.height < 1 ||
            e.params.texture.x > p.params.page.width || e.params.texture.width > p.params.page.width - e.params.texture.x ||
            e.params.texture.y > p.params.page.height || e.params.texture.height > p.params.page.height - e.params.texture.y) {
            bmf_fmt_buf(error, error_capacity, "entry %i (id %u): texture %ux%u at (%u, %u) is not inside page %u of %u",
                        i, e.id, e.params.texture.width, e.params.texture.height, e.params.texture.x, e.params.texture.y, page, (u32)page_count);
            return BMF_ERR_INVALID;
        }
    }
    u64 hash = bmf_hash(data + sizeof h, size - (i64)sizeof h, 0);
    if (hash != h.content_hash) {
        bmf_fmt_buf(error, error_capacity, "content hash %016lx, expected %016lx: the pak is damaged (bake again)", hash, h.content_hash);
        return BMF_ERR_INVALID;
    }
    return BMF_OK;
}

// Opens without closing first (bmf_asset_open_file has already closed and mapped).
static bmf_err asset_open(const u8* data, i64 size, b32 create_textures, char* error, i32 error_capacity) {
    BMF_ASSERT(((u64)data & 7) == 0 && "bmf_asset_open_memory: data must be 8-byte aligned");
    bmf_err err = bmf_asset_validate(data, size, error, error_capacity);
    if (err != BMF_OK) return err;
    bmf_pak_header h;
    bmf_memcpy(&h, data, (i64)sizeof h);
    if (h.page_count > BMF_ASSET_MAX_PAGES) {
        bmf_fmt_buf(error, error_capacity, "%u atlas pages: at most %i", h.page_count, (i32)BMF_ASSET_MAX_PAGES);
        return BMF_ERR_RANGE;
    }
    // The game's init (which runs before the pak opens) may have bound procedural sounds (1B-60).
    for (i32 i = 0; i < (i32)(h.entry_count - h.page_count); i++) {
        bmf_pak_entry e;
        bmf_memcpy(&e, data + sizeof h + (i64)i * (i64)sizeof e, (i64)sizeof e);
        if ((e.type == BMF_PAK_TYPE_SOUND || e.type == BMF_PAK_TYPE_MUSIC) && bmf_core_sound_is_bound(e.id)) {
            bmf_fmt_buf(error, error_capacity, "sound id %u is an asset of this pak and was bound by bmf_sfx_bind: bind procedural sounds to ids from BMF_ASSET_COUNT up", e.id);
            return BMF_ERR_INVALID;
        }
    }
    asset.open = 1;
    asset.data = data;
    asset.size = size;
    asset.entries = (const bmf_pak_entry*)(data + sizeof h);
    asset.page_count = (i32)h.page_count;
    asset.asset_count = (i32)h.entry_count - asset.page_count;
    asset.textures = create_textures;
    for (i32 p = 0; p < asset.page_count && create_textures; p++) {
        const bmf_pak_entry* e = &asset.entries[asset.asset_count + p];
        bmf_gpu_texture_desc desc;
        bmf_memset(&desc, 0, sizeof desc);
        desc.format = BMF_GPU_FORMAT_RGBA8_UNORM;
        desc.usage = BMF_GPU_TEXTURE_SAMPLED;
        desc.width = (i32)e->params.page.width;
        desc.height = (i32)e->params.page.height;
        desc.data = data + e->offset;
        desc.label = "asset.page";
        asset.pages[p] = bmf_gpu_texture_create(&desc);
    }
    for (i32 i = 0; i < asset.asset_count; i++) {
        const bmf_pak_entry* e = &asset.entries[i];
        if (e->type != BMF_PAK_TYPE_SOUND && e->type != BMF_PAK_TYPE_MUSIC) continue;
        bmf_mixer_sound sound;
        bmf_asset_sound(e->id, &sound);
        bmf_core_sound_set(e->id, sound);
    }
    return BMF_OK;
}

bmf_err bmf_asset_open_memory(const u8* data, i64 size, b32 create_textures, char* error, i32 error_capacity) {
    BMF_ASSERT(error && error_capacity > 0);
    bmf_asset_close();
    return asset_open(data, size, create_textures, error, error_capacity);
}

bmf_err bmf_asset_open_file(const char* path, b32 create_textures, char* error, i32 error_capacity) {
    BMF_ASSERT(path && error && error_capacity > 0);
    bmf_asset_close();
    bmf_file_map map;
    bmf_err err = bmf_platform_file_map(path, &map);
    if (err != BMF_OK) {
        bmf_fmt_buf(error, error_capacity, "%s: cannot open (%s)", path, err == BMF_ERR_NOT_FOUND ? "not found" : "I/O error");
        return err;
    }
    char reason[BMF_ASSET_ERROR_MAX];
    err = asset_open(map.data, map.size, create_textures, reason, (i32)sizeof reason);
    if (err != BMF_OK) {
        bmf_platform_file_unmap(&map);
        bmf_fmt_buf(error, error_capacity, "%s: %s", path, reason);
        return err;
    }
    asset.map = map;
    return BMF_OK;
}

void bmf_asset_close(void) {
    if (!asset.open) return;
    bmf_mixer_sound none = { 0, 0, 0, 0, 0 };
    for (i32 i = 0; i < asset.asset_count; i++)
        if (asset.entries[i].type == BMF_PAK_TYPE_SOUND || asset.entries[i].type == BMF_PAK_TYPE_MUSIC) bmf_core_sound_set(asset.entries[i].id, none);
    for (i32 p = 0; p < asset.page_count && asset.textures; p++) bmf_gpu_texture_destroy(asset.pages[p]);
    if (asset.map.data || asset.map.size) bmf_platform_file_unmap(&asset.map);
    bmf_memset(&asset, 0, sizeof asset);
}

i32 bmf_asset_count(void) { return asset.open ? asset.asset_count : 0; }

// ---------------------------------------------------------------- public sprites (bmf.h, task 1B-61)
static b32 asset_any_sprite(u32 sprite, bmf_asset_sprite_info* out) {
    return sprite >= (u32)BMF_TEX_GEN_ID_BASE ? bmf_tex_gen_sprite(sprite, out) : bmf_asset_sprite(sprite, out);
}

// A render target's id (bmf_draw_target, task B-01): draw2d owns them.
static inline b32 asset_is_target(u32 sprite) {
    return sprite >= (u32)BMF_DRAW_TARGET_ID_BASE && sprite < (u32)BMF_DRAW_TARGET_ID_BASE + BMF_DRAW_MAX_TARGETS;
}

void bmf_draw_sprite(i32 layer, u32 sprite, bmf_v2 center, bmf_v2 size, f32 rotation, bmf_color tint) {
    if (asset_is_target(sprite)) {
        bmf_draw2d_target_sprite(layer, sprite, center, size, rotation, tint);
        return;
    }
    bmf_asset_sprite_info info;
    b32 known = asset_any_sprite(sprite, &info);
    BMF_ASSERT(known && "bmf_draw_sprite: no sprite has this id (a texture asset of the pak, or BMF_TEX_GEN_ID_BASE + n added in init)");
    if (!known || info.texture.id == 0) return;   // release: nothing; a pak opened without textures: nothing to sample
    bmf_draw_texture(layer, info.texture, info.uv, center, size, rotation, tint);
}

bmf_v2 bmf_sprite_size(u32 sprite) {
    if (asset_is_target(sprite)) return bmf_draw2d_target_size(sprite);
    bmf_asset_sprite_info info;
    if (!asset_any_sprite(sprite, &info)) return bmf_v2_make(0.0f, 0.0f);
    return bmf_v2_make((f32)info.width, (f32)info.height);
}

b32 bmf_asset_sprite(u32 id, bmf_asset_sprite_info* out) {
    BMF_ASSERT(out);
    if (!asset.open || id < 1 || id > (u32)asset.asset_count) return 0;
    const bmf_pak_entry* e = &asset.entries[id - 1];
    if (e->type != BMF_PAK_TYPE_TEXTURE) return 0;
    const bmf_pak_entry* page = &asset.entries[asset.asset_count + (i32)e->params.texture.page];
    f32 pw = (f32)page->params.page.width, ph = (f32)page->params.page.height;
    out->texture = asset.textures ? asset.pages[e->params.texture.page] : (bmf_gpu_texture){ 0 };
    out->page = (i32)e->params.texture.page;
    out->x = (i32)e->params.texture.x;
    out->y = (i32)e->params.texture.y;
    out->width = (i32)e->params.texture.width;
    out->height = (i32)e->params.texture.height;
    out->uv = (bmf_rect){ (f32)out->x / pw, (f32)out->y / ph, (f32)out->width / pw, (f32)out->height / ph };
    return 1;
}

b32 bmf_asset_font(u32 id, bmf_asset_font_info* out) {
    BMF_ASSERT(out);
    if (!asset.open || id < 1 || id > (u32)asset.asset_count) return 0;
    const bmf_pak_entry* e = &asset.entries[id - 1];
    if (e->type != BMF_PAK_TYPE_FONT) return 0;
    out->glyphs = (const bmf_pak_glyph*)(asset.data + e->offset);
    out->glyph_count = (i32)e->params.font.glyph_count;
    out->kerning = (const bmf_pak_kerning*)(asset.data + e->offset + (u64)e->params.font.glyph_count * sizeof(bmf_pak_glyph));
    out->kerning_count = (i32)e->params.font.kerning_count;
    out->pixels_per_em = e->params.font.pixels_per_em;
    out->distance_range = e->params.font.distance_range;
    out->ascent = e->params.font.ascent;
    out->descent = e->params.font.descent;
    out->line_gap = e->params.font.line_gap;
    out->cap_height = e->params.font.cap_height;
    out->pages = asset.pages;
    out->page_entries = &asset.entries[asset.asset_count];
    out->textures = asset.textures;
    return 1;
}

b32 bmf_asset_sound(u32 id, bmf_mixer_sound* out) {
    BMF_ASSERT(out);
    if (!asset.open || id < 1 || id > (u32)asset.asset_count) return 0;
    const bmf_pak_entry* e = &asset.entries[id - 1];
    if (e->type != BMF_PAK_TYPE_SOUND && e->type != BMF_PAK_TYPE_MUSIC) return 0;
    b32 music = e->type == BMF_PAK_TYPE_MUSIC;   // ADPCM blocks (task 2-30); sounds are PCM16
    out->samples = music ? 0 : (const i16*)(asset.data + e->offset);
    out->adpcm = music ? asset.data + e->offset : 0;
    out->frame_count = (i32)e->params.sound.frame_count;
    out->channel_count = (i32)e->params.sound.channel_count;
    out->sample_rate = 48000;
    return 1;
}
