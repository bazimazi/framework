// games/_clip: a minimal example and test scene for clipping (bmf_draw_set_clip, task 2-02). It
// is not a template; new games start from games/hello. `build test`'s webgpu host check renders
// it natively (WARP) and in headless Edge (WebGPU) and compares the two (scene "clip",
// tests/test_webgpu.c), so the scissor path of both backends is checked against each other.
//
// Static content (the same image every frame), at any view size, 64 px per meter:
//   layer 0  the clip boxes as thin outlines (unclipped), so a shot shows where the cuts are;
//   layer 1  clip A (screen pixels): a rotated rect, a circle and text running past its edges;
//            then a second clip on the same layer around a small box with a cut disc;
//   layer 2  the same clip A: a line across (one clip index with layer 1's first group);
//   layer 3  three clips one after the other (stateful, like the blend), the way a game clips
//            each platform or zone on one layer: a rotated generated sprite, a ring, hazard
//            stripes; then clear_clip and an unclipped dot;
//   layer 4  a clip in world meters (default world camera) around a longer, rotated bar;
//   layer 5  unclipped text.
//
// bmf-lint: sim

#include "bmf.h"

enum { CLIP_TEX_BADGE = BMF_TEX_GEN_ID_BASE };

typedef struct clip_state {
    i32 ticks;
} clip_state;

static void clip_init(bmf_ctx* cx, void* state, u64 seed) {
    // A sprite with detail at every edge: a blue-to-orange gradient under a star.
    bmf_tex_image badge = bmf_tex_gen_image(cx->frame, 48, 48, 0);
    bmf_tex_gradient_desc gradient = { .kind = BMF_TEX_GRADIENT_LINEAR, .from = { 0.0f, 0.0f }, .to = { 48.0f, 48.0f },
                                       .from_color = 0x3060C0FFu, .to_color = 0xF0A040FFu };
    bmf_tex_gen_gradient(&badge, &gradient);
    bmf_tex_shape_desc star = { .kind = BMF_TEX_SHAPE_STAR, .center = { 24.0f, 24.0f }, .radius = 21.0f, .inner_radius = 9.0f,
                                .points = 5, .fill = 0xFFF0A0FFu, .outline = 0x302010FFu, .outline_width = 2.0f };
    bmf_tex_gen_shape(&badge, &star);
    bmf_tex_gen_atlas_add(CLIP_TEX_BADGE, &badge);
}

static void clip_tick(bmf_ctx* cx, void* state, const bmf_input* in) {
    clip_state* s = (clip_state*)state;
    s->ticks++;
}

// A 1-pixel outline of a screen-pixel box (unclipped layer 0).
static void clip_outline(bmf_rect box, bmf_color color) {
    bmf_v2 a = bmf_v2_make(box.x - 0.5f, box.y - 0.5f), b = bmf_v2_make(box.x + box.w + 0.5f, box.y + box.h + 0.5f);
    bmf_draw_line(0, a, bmf_v2_make(b.x, a.y), 1.0f, color);
    bmf_draw_line(0, bmf_v2_make(b.x, a.y), b, 1.0f, color);
    bmf_draw_line(0, b, bmf_v2_make(a.x, b.y), 1.0f, color);
    bmf_draw_line(0, bmf_v2_make(a.x, b.y), a, 1.0f, color);
}

static void clip_draw(bmf_ctx* cx, const void* state, f32 alpha) {
    bmf_camera screen = bmf_camera_screen_default();
    bmf_draw_camera_push(0, &screen);
    bmf_draw_camera_push(1, &screen);
    bmf_draw_camera_push(2, &screen);
    bmf_draw_camera_push(3, &screen);
    bmf_draw_camera_push(5, &screen);

    // Screen-pixel clips; layer 4 keeps the default world camera (meters, y up, origin at the
    // view center), so its clip is in meters: x -1.5..1.5, y -1.25..-0.75.
    bmf_v2 center = bmf_v2_scale(cx->view_size, 0.5f);
    bmf_rect clip_a = bmf_rect_make(20.0f, 20.0f, 130.0f, 90.0f);
    bmf_rect clip_small = bmf_rect_make(20.0f, 120.0f, 36.0f, 24.0f);
    bmf_rect clip_b = bmf_rect_make(170.0f, 20.0f, 130.0f, 40.0f);
    bmf_rect clip_c = bmf_rect_make(170.0f, 64.0f, 60.0f, 46.0f);
    bmf_rect clip_d = bmf_rect_make(236.0f, 64.0f, 64.0f, 46.0f);
    bmf_rect clip_world = bmf_rect_make(-1.5f, -1.25f, 3.0f, 0.5f);
    clip_outline(clip_a, 0x606870FFu);
    clip_outline(clip_small, 0x606870FFu);
    clip_outline(clip_b, 0x606870FFu);
    clip_outline(clip_c, 0x606870FFu);
    clip_outline(clip_d, 0x606870FFu);
    clip_outline(bmf_rect_make(center.x - 96.0f, center.y + 48.0f, 192.0f, 32.0f), 0x606870FFu);   // clip_world in pixels

    bmf_draw_set_clip(1, clip_a);
    bmf_draw_rect(1, bmf_v2_make(80.0f, 60.0f), bmf_v2_make(190.0f, 26.0f), 0.55f, 0xE05050FFu);
    bmf_draw_circle(1, bmf_v2_make(140.0f, 100.0f), 28.0f, 0x50C0E0C0u);
    bmf_draw_text(1, bmf_v2_make(10.0f, 70.0f), 22.0f, 0.0f, 0xFFFFFFFFu, BMF_TEXT_ALIGN_LEFT, bmf_str_from_cstr("CLIPPED TEXT"));
    bmf_draw_set_clip(1, clip_small);
    bmf_draw_circle(1, bmf_v2_make(52.0f, 140.0f), 16.0f, 0xF0A040FFu);
    bmf_draw_set_clip(2, clip_a);
    bmf_draw_line(2, bmf_v2_make(0.0f, 0.0f), bmf_v2_make(170.0f, 130.0f), 5.0f, 0xF0E040FFu);

    bmf_draw_set_clip(3, clip_b);
    bmf_draw_sprite(3, CLIP_TEX_BADGE, bmf_v2_make(285.0f, 35.0f), bmf_v2_make(90.0f, 90.0f), 0.4f, 0xFFFFFFFFu);
    bmf_draw_set_clip(3, clip_c);
    bmf_draw_ring(3, bmf_v2_make(180.0f, 100.0f), 30.0f, 6.0f, 0x80FF80FFu);
    bmf_draw_set_clip(3, clip_d);
    for (i32 i = 0; i < 8; i++) {
        f32 x = 226.0f + 14.0f * (f32)i;
        bmf_draw_line(3, bmf_v2_make(x, 120.0f), bmf_v2_make(x + 30.0f, 54.0f), 5.0f, 0xF0C020FFu);
    }
    bmf_draw_clear_clip(3);
    bmf_draw_circle(3, bmf_v2_make(305.0f, 125.0f), 6.0f, 0xFFFFFFFFu);

    bmf_draw_set_clip(4, clip_world);
    bmf_draw_rect(4, bmf_v2_make(0.0f, -1.0f), bmf_v2_make(4.0f, 0.2f), 0.12f, 0xC080FFFFu);

    bmf_draw_text(5, bmf_v2_make(center.x, 118.0f), 14.0f, 0.0f, 0xA0A0A0FFu, BMF_TEXT_ALIGN_CENTER, bmf_str_from_cstr("no clip here"));
}

static const bmf_game_desc clip_game = {
    .api_version = BMF_API_VERSION,
    .name = "_clip",
    .state_size = sizeof(clip_state),
    .init = clip_init,
    .tick = clip_tick,
    .draw = clip_draw,
};

BMF_EXPORT const bmf_game_desc* bmf_game(void) { return &clip_game; }
