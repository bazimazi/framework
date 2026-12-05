// font_msdf.c: text with baked TTF fonts (task 2-21; the baker side is task 2-20, tools/bake).
// Included by bmf.c after font_stroke.c. Contracts in bmf.h ("text with fonts"); the font's
// tables come from the pak (bmf_asset_font, src/asset/pak.h).
//
// Layout in em (multiplied by `size` at the end): a line's pen starts at 0; for each code point
// (UTF-8; "\r" skipped) the pen moves by the kerning with the previous glyph of the line, the
// glyph is drawn at the pen, and the pen moves by its advance. Measuring and drawing add the same
// f32 values in the same order, so a drawn line is exactly as wide as measured. Each glyph with
// ink is one MSDF instance (draw2d.h): its quad (the glyph's cell, em from the pen) placed through
// the layer's camera like the stroke font's segments (upright on screen, turning with the camera),
// its texture the glyph's atlas page, and the distance range converted to target pixels.

// The glyph of a code point: its own when the font has it, else the replacement (the last glyph).
// Code points 32..126 are usually at index code point - 32 (the baker writes them first, in
// order), which is checked before the binary search.
static i32 font_msdf_glyph(const bmf_asset_font_info* font, u32 codepoint) {
    i32 replacement = font->glyph_count - 1;
    if (codepoint >= 32u && codepoint - 32u < (u32)replacement && font->glyphs[codepoint - 32u].codepoint == codepoint) return (i32)(codepoint - 32u);
    i32 low = 0, high = replacement - 1;
    while (low <= high) {
        i32 mid = low + (high - low) / 2;
        u32 at = font->glyphs[mid].codepoint;
        if (codepoint < at) high = mid - 1;
        else if (codepoint > at) low = mid + 1;
        else return mid;
    }
    return replacement;
}

// The kerning (em) between glyphs `left` (-1: none, at a line start) and `right`.
static f32 font_msdf_kerning(const bmf_asset_font_info* font, i32 left, i32 right) {
    if (left < 0 || font->kerning_count == 0) return 0.0f;
    u32 key = (u32)left << 16 | (u32)right;
    i32 low = 0, high = font->kerning_count - 1;
    while (low <= high) {
        i32 mid = low + (high - low) / 2;
        u32 at = font->kerning[mid].pair;
        if (key < at) high = mid - 1;
        else if (key > at) low = mid + 1;
        else return font->kerning[mid].value;
    }
    return 0.0f;
}

// The advance sum (em, kerning included) of one line (no "\n" inside).
static f32 font_msdf_line_em(const bmf_asset_font_info* font, bmf_str line) {
    f32 pen = 0.0f;
    i32 previous = -1;
    for (i32 at = 0; at < line.len;) {
        u32 codepoint;
        at += bmf_utf8_decode(line, at, &codepoint);
        if (codepoint == '\r') continue;
        i32 glyph = font_msdf_glyph(font, codepoint);
        pen += font_msdf_kerning(font, previous, glyph);
        pen += font->glyphs[glyph].advance;
        previous = glyph;
    }
    return pen;
}

// The font's tables, or all zero (glyph_count 0) when `font` is no font of the open pak.
static bmf_asset_font_info font_msdf_get(u32 font) {
    bmf_asset_font_info info;
    bmf_memset(&info, 0, sizeof info);
    bmf_asset_font(font, &info);
    return info;
}

static inline f32 font_msdf_line_height(const bmf_asset_font_info* font) { return font->ascent - font->descent + font->line_gap; }
static inline f32 font_msdf_baseline(const bmf_asset_font_info* font) { return font->line_gap * 0.5f + font->ascent; }

bmf_v2 bmf_text_measure_font(u32 font, f32 size, bmf_str text) {
    BMF_ASSERT(size > 0.0f && "bmf_text_measure_font: size must be > 0");
    bmf_asset_font_info f = font_msdf_get(font);
    BMF_ASSERT(f.glyph_count > 0 && "bmf_text_measure_font: no font has this id (BMF_ASSET_FONT_<NAME> of the pak)");
    if (f.glyph_count == 0) return bmf_v2_make(0.0f, 0.0f);
    f32 widest = 0.0f;
    i32 lines = 1;
    for (i32 at = 0;;) {
        i32 end = bmf_str_find_byte(text, '\n', at);
        f32 em = font_msdf_line_em(&f, bmf_str_slice(text, at, end < 0 ? text.len : end));
        if (em > widest) widest = em;
        if (end < 0) break;
        at = end + 1;
        lines++;
    }
    return bmf_v2_make(widest * size, (f32)lines * font_msdf_line_height(&f) * size);
}

void bmf_draw_text_font(i32 layer, u32 font, bmf_v2 position, f32 size, bmf_color color, bmf_text_align align, bmf_str text) {
    BMF_ASSERT(draw2d.frame && "bmf_draw_text_font: outside a frame (bmf_draw2d_begin_frame)");
    BMF_ASSERT(layer >= 0 && layer < BMF_DRAW2D_MAX_LAYERS && "bmf_draw_text_font: layer must be 0..255");
    BMF_ASSERT(size > 0.0f && "bmf_draw_text_font: size must be > 0");
    u32 horizontal = (u32)align & ~(u32)BMF_TEXT_ALIGN_MIDDLE;
    BMF_ASSERT((horizontal == BMF_TEXT_ALIGN_LEFT || horizontal == BMF_TEXT_ALIGN_CENTER || horizontal == BMF_TEXT_ALIGN_RIGHT) &&
               "bmf_draw_text_font: unknown align (LEFT, CENTER or RIGHT, optionally | MIDDLE)");
    bmf_asset_font_info f = font_msdf_get(font);
    BMF_ASSERT(f.glyph_count > 0 && "bmf_draw_text_font: no font has this id (BMF_ASSET_FONT_<NAME> of the pak)");
    if (f.glyph_count == 0 || !f.textures) return;   // release: unknown id; a pak opened without textures: nothing to sample

    // Text space as in bmf_draw_text: x right, y down the screen, here in em from `position`.
    const draw2d_transform* t = &draw2d.layer_transforms[layer];
    bmf_m3x2 m = t->to_pixels;
    f32 determinant = bmf_m3x2_determinant(m);
    bmf_v2 right = bmf_v2_scale(m.x_axis, size);
    bmf_v2 down = bmf_v2_scale(m.y_axis, determinant > 0.0f ? size : -size);
    bmf_v2 origin = bmf_m3x2_apply_point(m, position);
    f32 pixels_per_em = size * t->scale;
    // The distance range in target pixels; at least 1 so the edge ramp never gets wider than a pixel.
    f32 screen_range = f.distance_range * pixels_per_em / f.pixels_per_em;
    u32 kind_corner = (u32)BMF_DRAW_KIND_MSDF | bmf_draw_f16(screen_range > 1.0f ? screen_range : 1.0f) << 16;
    f32 line_height = font_msdf_line_height(&f);
    f32 lift = 0.0f;   // MIDDLE: the middle between the first line's cap top and the last line's baseline
    if ((u32)align & (u32)BMF_TEXT_ALIGN_MIDDLE) {
        i32 line_count = 1;
        for (i32 i = 0; i < text.len; i++) line_count += text.ptr[i] == '\n';
        lift = font_msdf_baseline(&f) - f.cap_height * 0.5f + (f32)(line_count - 1) * line_height * 0.5f;
    }

    i32 line = 0;
    for (i32 at = 0;;) {
        i32 end = bmf_str_find_byte(text, '\n', at);
        bmf_str line_text = bmf_str_slice(text, at, end < 0 ? text.len : end);
        f32 start = 0.0f;
        if (horizontal != BMF_TEXT_ALIGN_LEFT) {
            f32 width = font_msdf_line_em(&f, line_text);
            start = horizontal == BMF_TEXT_ALIGN_CENTER ? width * -0.5f : -width;
        }
        f32 baseline = (f32)line * line_height + font_msdf_baseline(&f) - lift;
        f32 pen = 0.0f;
        i32 previous = -1;
        for (i32 i = 0; i < line_text.len;) {
            u32 codepoint;
            i += bmf_utf8_decode(line_text, i, &codepoint);
            if (codepoint == '\r') continue;
            i32 glyph = font_msdf_glyph(&f, codepoint);
            pen += font_msdf_kerning(&f, previous, glyph);
            const bmf_pak_glyph* g = &f.glyphs[glyph];
            if (g->width > 0) {
                bmf_draw_instance* d = draw2d_push(layer, f.pages[g->page].id);
                if (d) {
                    f32 x = start + pen + (g->left + g->right) * 0.5f;
                    f32 y = baseline - (g->bottom + g->top) * 0.5f;   // down from the line top
                    const bmf_pak_entry* page = &f.page_entries[g->page];
                    f32 inverse_w = 1.0f / (f32)page->params.page.width, inverse_h = 1.0f / (f32)page->params.page.height;
                    d->position = bmf_v2_add_scaled(bmf_v2_add_scaled(origin, right, x), down, y);
                    d->size = bmf_v2_make((g->right - g->left) * pixels_per_em, (g->top - g->bottom) * pixels_per_em);
                    d->rotation = t->rotation;
                    d->color = color;
                    // The quad spans the cell's outer texel centers, so bilinear sampling stays inside the cell.
                    d->extra = (bmf_v4){ ((f32)g->x + 0.5f) * inverse_w, ((f32)g->y + 0.5f) * inverse_h,
                                         ((f32)g->x + (f32)g->width - 0.5f) * inverse_w, ((f32)g->y + (f32)g->height - 0.5f) * inverse_h };
                    d->kind_corner = kind_corner;
                    d->stroke_softness = 0;
                }
            }
            pen += g->advance;
            previous = glyph;
        }
        if (end < 0) break;
        at = end + 1;
        line++;
    }
}

// ---------------------------------------------------------------- wrapped text
// The next line of `text` from *at, wrapped to max_em (0 = no wrap): [*line_start, *line_end).
// The rules of the stroke font's font_stroke_next_line, with this font's advances and kerning.
static b32 font_msdf_next_line(const bmf_asset_font_info* font, bmf_str text, i32* at, f32 max_em, i32* line_start, i32* line_end) {
    if (*at > text.len) return 0;
    i32 start = *at;
    i32 paragraph_end = bmf_str_find_byte(text, '\n', start);
    if (paragraph_end < 0) paragraph_end = text.len;
    i32 end = paragraph_end;
    if (max_em > 0.0f) {
        f32 pen = 0.0f;
        i32 fit_end = -1, previous = -1;
        for (i32 i = start; i < paragraph_end;) {
            u32 codepoint;
            i32 n = bmf_utf8_decode(text, i, &codepoint);
            if (codepoint == ' ' && i > start && pen <= max_em) fit_end = i;   // the line could end before this space
            if (codepoint != '\r') {
                i32 glyph = font_msdf_glyph(font, codepoint);
                pen += font_msdf_kerning(font, previous, glyph);
                pen += font->glyphs[glyph].advance;
                previous = glyph;
            }
            i += n;
            if (pen > max_em && codepoint != ' ') {
                if (fit_end > start) { end = fit_end; break; }
                i32 space = bmf_str_find_byte(text, ' ', i);   // one word wider than the line: it stays whole
                end = space >= 0 && space < paragraph_end ? space : paragraph_end;
                break;
            }
        }
    }
    *line_start = start;
    *line_end = end;
    i32 next = end;
    while (next < paragraph_end && text.ptr[next] == ' ' && end < paragraph_end) next++;   // the spaces at a wrap
    *at = next >= paragraph_end ? paragraph_end + 1 : next;
    return 1;
}

bmf_v2 bmf_text_measure_font_box(u32 font, f32 size, f32 max_width, f32 line_height, bmf_str text) {
    BMF_ASSERT(size > 0.0f && max_width > 0.0f && line_height >= 0.0f && "bmf_text_measure_font_box: size > 0, max_width > 0, line_height >= 0");
    bmf_asset_font_info f = font_msdf_get(font);
    BMF_ASSERT(f.glyph_count > 0 && "bmf_text_measure_font_box: no font has this id (BMF_ASSET_FONT_<NAME> of the pak)");
    if (f.glyph_count == 0) return bmf_v2_make(0.0f, 0.0f);
    f32 step = (line_height > 0.0f ? line_height : 1.0f) * font_msdf_line_height(&f) * size;
    f32 widest = 0.0f;
    i32 lines = 0, at = 0, line_start, line_end;
    while (font_msdf_next_line(&f, text, &at, max_width / size, &line_start, &line_end)) {
        f32 em = font_msdf_line_em(&f, bmf_str_slice(text, line_start, line_end));
        if (em > widest) widest = em;
        lines++;
    }
    return bmf_v2_make(widest * size, (f32)(lines - 1) * step + font_msdf_line_height(&f) * size);
}

bmf_v2 bmf_draw_text_font_box(i32 layer, u32 font, bmf_v2 position, f32 size, bmf_color color, bmf_text_align align, f32 max_width,
                              f32 line_height, bmf_str text) {
    BMF_ASSERT(draw2d.frame && "bmf_draw_text_font_box: outside a frame (bmf_draw2d_begin_frame)");
    BMF_ASSERT(layer >= 0 && layer < BMF_DRAW2D_MAX_LAYERS && "bmf_draw_text_font_box: layer must be 0..255");
    bmf_v2 box = bmf_text_measure_font_box(font, size, max_width, line_height, text);
    bmf_asset_font_info f = font_msdf_get(font);
    BMF_ASSERT(f.glyph_count > 0 && "bmf_draw_text_font_box: no font has this id (BMF_ASSET_FONT_<NAME> of the pak)");
    if (f.glyph_count == 0) return box;
    // "Down the screen" in the layer's camera space, as bmf_draw_text_box.
    f32 down = bmf_m3x2_determinant(draw2d.layer_transforms[layer].to_pixels) > 0.0f ? 1.0f : -1.0f;
    f32 step = (line_height > 0.0f ? line_height : 1.0f) * font_msdf_line_height(&f) * size;
    bmf_text_align horizontal = (bmf_text_align)((u32)align & ~(u32)BMF_TEXT_ALIGN_MIDDLE);
    if ((u32)align & (u32)BMF_TEXT_ALIGN_MIDDLE) {   // the block's middle from the first cap top to the last baseline
        f32 cap_top = (font_msdf_baseline(&f) - f.cap_height) * size;
        f32 last_baseline = box.y - font_msdf_line_height(&f) * size + font_msdf_baseline(&f) * size;
        position.y -= down * (cap_top + last_baseline) * 0.5f;
    }
    i32 at = 0, line = 0, line_start, line_end;
    while (font_msdf_next_line(&f, text, &at, max_width / size, &line_start, &line_end)) {
        bmf_v2 at_line = bmf_v2_make(position.x, position.y + down * (f32)line * step);
        bmf_draw_text_font(layer, font, at_line, size, color, horizontal, bmf_str_slice(text, line_start, line_end));
        line++;
    }
    return box;
}
