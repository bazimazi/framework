// games/_text: a minimal example and test scene for text with baked fonts (bmf_draw_text_font,
// tasks 2-20 and 2-21). It is not a template; new games start from games/hello. The font is
// assets/font/bmftest.ttf, the fixture font that tests/fixtures/fonts/make_fixture_font.py
// draws on a 5 x 9 grid (rounded pixels, kerning pairs, composite Latin-1 letters).
// `build test`'s webgpu host check renders this scene natively (WARP) and in headless Edge
// (WebGPU) and compares the two (scene "text", tests/test_webgpu.c), and the golden script
// tests/sheet.script keeps the WARP image.
//
// Static content (the same image every frame), at any view size (laid out for 320 x 180):
//   layer 0  screen camera: a text sheet at three sizes (9, 16 and 30 px em), kerning pairs, the
//            Latin-1 composites and the replacement glyph (U+20AC is not in the font), the three
//            alignments with MIDDLE around a cross, a wrapped box with its measured outline;
//   layer 1  a rotated world camera: one line turning with it.
//
// bmf-lint: sim

#include "bmf.h"
#include "assets.h"

typedef struct text_state {
    i32 ticks;
} text_state;

static void text_init(bmf_ctx* cx, void* state, u64 seed) {
}

static void text_tick(bmf_ctx* cx, void* state, const bmf_input* in) {
    text_state* s = (text_state*)state;
    s->ticks++;
}

// A 1-pixel outline of a screen-pixel box.
static void text_outline(i32 layer, bmf_rect box, bmf_color color) {
    bmf_v2 a = bmf_v2_make(box.x - 0.5f, box.y - 0.5f), b = bmf_v2_make(box.x + box.w + 0.5f, box.y + box.h + 0.5f);
    bmf_draw_line(layer, a, bmf_v2_make(b.x, a.y), 1.0f, color);
    bmf_draw_line(layer, bmf_v2_make(b.x, a.y), b, 1.0f, color);
    bmf_draw_line(layer, b, bmf_v2_make(a.x, b.y), 1.0f, color);
    bmf_draw_line(layer, bmf_v2_make(a.x, b.y), a, 1.0f, color);
}

static void text_draw(bmf_ctx* cx, const void* state, f32 alpha) {
    const u32 font = BMF_ASSET_FONT_BMFTEST;
    bmf_camera screen = bmf_camera_screen_default();
    bmf_draw_camera_push(0, &screen);
    bmf_draw_camera_push(2, &screen);

    // The sheet: three sizes.
    bmf_str pangram = bmf_str_from_cstr("The quick brown fox jumps over the lazy dog. 0123456789");
    bmf_draw_text_font(0, font, bmf_v2_make(4.0f, 3.0f), 9.0f, 0xFFFFFFFFu, BMF_TEXT_ALIGN_LEFT, pangram);
    bmf_draw_text_font(0, font, bmf_v2_make(4.0f, 15.0f), 9.0f, 0xC0C8D0FFu, BMF_TEXT_ALIGN_LEFT,
                       bmf_str_from_cstr("!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~"));
    bmf_draw_text_font(0, font, bmf_v2_make(4.0f, 27.0f), 16.0f, 0xFFD070FFu, BMF_TEXT_ALIGN_LEFT, bmf_str_from_cstr("AVATAR To LT F. P. r. Yo"));
    bmf_draw_text_font(0, font, bmf_v2_make(4.0f, 47.0f), 30.0f, 0x80E0FFFFu, BMF_TEXT_ALIGN_LEFT,
                       bmf_str_from_cstr("\xC3\x84\xC3\xB6\xC3\xBC \xC3\xA9\xC2\xB2 9\xC2\xB0 \xE2\x82\xAC"));

    // Alignments with MIDDLE around a cross at x 160, y 106.
    bmf_draw_line(2, bmf_v2_make(40.0f, 106.0f), bmf_v2_make(280.0f, 106.0f), 1.0f, 0x505860FFu);
    bmf_draw_line(2, bmf_v2_make(160.0f, 92.0f), bmf_v2_make(160.0f, 120.0f), 1.0f, 0x505860FFu);
    bmf_draw_text_font(0, font, bmf_v2_make(150.0f, 106.0f), 12.0f, 0xFFFFFFFFu, BMF_TEXT_ALIGN_RIGHT | BMF_TEXT_ALIGN_MIDDLE, bmf_str_from_cstr("right"));
    bmf_draw_text_font(0, font, bmf_v2_make(160.0f, 106.0f), 12.0f, 0xFF9090FFu, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, bmf_str_from_cstr("|"));
    bmf_draw_text_font(0, font, bmf_v2_make(170.0f, 106.0f), 12.0f, 0xFFFFFFFFu, BMF_TEXT_ALIGN_LEFT | BMF_TEXT_ALIGN_MIDDLE, bmf_str_from_cstr("left\nTwo"));

    // A wrapped box and its measured outline.
    bmf_rect box = bmf_rect_make(6.0f, 124.0f, 120.0f, 0.0f);
    bmf_v2 size = bmf_draw_text_font_box(0, font, bmf_v2_make(box.x, box.y), 10.0f, 0xD0FFD0FFu, BMF_TEXT_ALIGN_LEFT, box.w, 1.0f,
                                         bmf_str_from_cstr("Wrapped at spaces to the box width, kerning and all."));
    text_outline(2, bmf_rect_make(box.x, box.y, size.x, size.y), 0x406040FFu);

    // World space, rotated camera: the text turns with it.
    bmf_camera world = bmf_camera_world_default();
    world.rotation = 0.3f;
    world.position = bmf_v2_make(-1.2f, 0.9f);
    bmf_draw_camera_push(1, &world);
    bmf_draw_text_font(1, font, bmf_v2_make(0.0f, 0.0f), 0.3f, 0xF0A0FFFFu, BMF_TEXT_ALIGN_CENTER | BMF_TEXT_ALIGN_MIDDLE, bmf_str_from_cstr("Turning"));
}

static const bmf_game_desc text_game = {
    .api_version = BMF_API_VERSION,
    .name = "_text",
    .state_size = sizeof(text_state),
    .init = text_init,
    .tick = text_tick,
    .draw = text_draw,
};

BMF_EXPORT const bmf_game_desc* bmf_game(void) { return &text_game; }
