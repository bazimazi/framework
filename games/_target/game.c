// games/_target: a minimal example and test scene for render targets (bmf_draw_target, task
// B-01). It is not a template; new games start from games/hello. `build test`'s webgpu, vulkan
// and linux_vulkan host checks render it natively (WARP), in headless Edge (WebGPU), on Vulkan and
// on lavapipe and compare the images (scene "target", tests/test_webgpu.c); its golden script
// (tests/scene.script) checks the same picture on WARP, on Linux and in replays on wasm.
//
// Static content (the same image every frame), at any view size:
//   layer 0      the old scene: vertical bands and a label;
//   target 0     the whole view (transparent): the new scene on layers 10..12 (a world-camera
//                sun, overlapping translucent discs, a rotated bar, a generated sprite, clipped
//                stripes, a label), drawn on layer 20 at half alpha: a crossfade of the whole
//                picture (where the discs overlap, nothing shows through twice);
//   target 1     a 96 x 64 map (opaque dark) on layers 30..31 (world camera: a planet, a ring and
//                an orbit), drawn on layer 40 twice: turned, framed, and at half size tinted.
//
// bmf-lint: sim

#include "bmf.h"

enum { TARGET_TEX_BADGE = BMF_TEX_GEN_ID_BASE };
enum { TARGET_NEW = BMF_DRAW_TARGET_ID_BASE + 0, TARGET_MAP = BMF_DRAW_TARGET_ID_BASE + 1 };

typedef struct target_state {
    i32 ticks;
} target_state;

static void target_init(bmf_ctx* cx, void* state, u64 seed) {
    bmf_tex_image badge = bmf_tex_gen_image(cx->frame, 48, 48, 0);
    bmf_tex_gradient_desc gradient = { .kind = BMF_TEX_GRADIENT_LINEAR, .from = { 0.0f, 0.0f }, .to = { 48.0f, 48.0f },
                                       .from_color = 0x3060C0FFu, .to_color = 0xF0A040FFu };
    bmf_tex_gen_gradient(&badge, &gradient);
    bmf_tex_shape_desc star = { .kind = BMF_TEX_SHAPE_STAR, .center = { 24.0f, 24.0f }, .radius = 21.0f, .inner_radius = 9.0f,
                                .points = 5, .fill = 0xFFF0A0FFu, .outline = 0x302010FFu, .outline_width = 2.0f };
    bmf_tex_gen_shape(&badge, &star);
    bmf_tex_gen_atlas_add(TARGET_TEX_BADGE, &badge);
}

static void target_tick(bmf_ctx* cx, void* state, const bmf_input* in) {
    target_state* s = (target_state*)state;
    s->ticks++;
}

static void target_draw(bmf_ctx* cx, const void* state, f32 alpha) {
    bmf_v2 view = cx->view_size;
    bmf_camera screen = bmf_camera_screen_default();

    // Targets first: before anything is drawn or a camera pushed on their layers.
    bmf_draw_target(TARGET_NEW, 10, 12, view, 0x00000000u);
    bmf_draw_target(TARGET_MAP, 30, 31, bmf_v2_make(96.0f, 64.0f), 0x14202CFFu);

    // The old scene, straight into the view.
    bmf_draw_camera_push(0, &screen);
    static const u32 bands[5] = { 0x203060FFu, 0x305080FFu, 0x407060FFu, 0x606030FFu, 0x704050FFu };
    f32 band = view.x / 5.0f;
    for (i32 i = 0; i < 5; i++) bmf_draw_rect(0, bmf_v2_make(band * ((f32)i + 0.5f), view.y * 0.5f), bmf_v2_make(band, view.y), 0.0f, bands[i]);
    bmf_draw_text(0, bmf_v2_make(view.x * 0.5f, 8.0f), 16.0f, 0.0f, 0xC0C8D0FFu, BMF_TEXT_ALIGN_CENTER, bmf_str_from_cstr("OLD SCENE"));

    // The new scene into TARGET_NEW: layer 10 world camera (meters, y up, origin at the center),
    // layers 11 and 12 screen pixels.
    bmf_draw_circle(10, bmf_v2_make(-1.6f, 0.6f), 0.55f, 0xFFD040FFu);
    bmf_draw_camera_push(11, &screen);
    bmf_draw_camera_push(12, &screen);
    bmf_draw_circle(11, bmf_v2_make(150.0f, 100.0f), 34.0f, 0xE05050C0u);   // overlapping translucent discs
    bmf_draw_circle(11, bmf_v2_make(185.0f, 100.0f), 34.0f, 0x50C0E0C0u);
    bmf_draw_rect(11, bmf_v2_make(160.0f, 150.0f), bmf_v2_make(220.0f, 14.0f), 0.18f, 0xF0F0F0FFu);
    bmf_draw_sprite(11, TARGET_TEX_BADGE, bmf_v2_make(260.0f, 70.0f), bmf_v2_make(56.0f, 56.0f), 0.3f, 0xFFFFFFFFu);
    bmf_draw_set_clip(12, bmf_rect_make(220.0f, 112.0f, 80.0f, 40.0f));
    for (i32 i = 0; i < 9; i++) {
        f32 x = 206.0f + 12.0f * (f32)i;
        bmf_draw_line(12, bmf_v2_make(x, 160.0f), bmf_v2_make(x + 30.0f, 104.0f), 5.0f, 0xF0C020FFu);
    }
    bmf_draw_clear_clip(12);
    bmf_draw_text(12, bmf_v2_make(view.x * 0.5f, 32.0f), 20.0f, 0.0f, 0xFFFFFFFFu, BMF_TEXT_ALIGN_CENTER, bmf_str_from_cstr("NEW SCENE"));

    // The map into TARGET_MAP (96 x 64, world camera: 64 px per meter around its center).
    bmf_draw_circle(30, bmf_v2_make(0.0f, 0.0f), 0.3f, 0x4080E0FFu);
    bmf_draw_ring(30, bmf_v2_make(0.0f, 0.0f), 0.42f, 0.04f, 0xE0E0F0FFu);
    bmf_draw_ellipse_ring(31, bmf_v2_make(0.0f, 0.0f), bmf_v2_make(0.68f, 0.36f), 0.2f, 0.02f, 0x80A0C0FFu);
    bmf_draw_circle(31, bmf_v2_make(0.6f, 0.25f), 0.07f, 0xF0F0A0FFu);

    // The new scene over the old one at half alpha: one picture fading, not each shape.
    bmf_draw_camera_push(20, &screen);
    bmf_draw_sprite(20, TARGET_NEW, bmf_v2_scale(view, 0.5f), view, 0.0f, 0xFFFFFF80u);

    // The map: turned with a frame at the bottom left, and at half size tinted at the top right.
    // (The frame is on a layer of its own: within a layer, sprites and shapes batch by texture.)
    bmf_draw_camera_push(39, &screen);
    bmf_draw_camera_push(40, &screen);
    bmf_v2 map = bmf_v2_make(60.0f, view.y - 44.0f);
    bmf_draw_rect(39, map, bmf_v2_make(102.0f, 70.0f), 0.15f, 0xE0E0E0FFu);
    bmf_draw_sprite(40, TARGET_MAP, map, bmf_sprite_size(TARGET_MAP), 0.15f, 0xFFFFFFFFu);
    bmf_draw_sprite(40, TARGET_MAP, bmf_v2_make(view.x - 30.0f, 24.0f), bmf_v2_make(48.0f, 32.0f), 0.0f, 0xFFC080FFu);
}

static const bmf_game_desc target_game = {
    .api_version = BMF_API_VERSION,
    .name = "_target",
    .state_size = sizeof(target_state),
    .init = target_init,
    .tick = target_tick,
    .draw = target_draw,
};

BMF_EXPORT const bmf_game_desc* bmf_game(void) { return &target_game; }
