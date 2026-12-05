// games/_assets: a test game for the asset pipeline (task 1B-31). It is not a template; new games
// start from games/hello. Its assets/ folder (img/hero.png, img/ui/button.png, sfx/jump.wav,
// music/loop.wav) is baked by `build win64` into out/gen/_assets/game.pak and assets.h, which
// this file includes: `build test`'s api host check compiles it, and also checks that a
// misspelled BMF_ASSET_ id does not compile. It plays its jump sound every 30 ticks (the pak
// loader binds it), which the web audio session check uses (task 1B-43), and a procedural coin
// sound baked in init (bmf_sfx_bind, task 1B-60) 15 ticks later. It draws its two texture assets
// and two textures generated in init (task 1B-61), scaled up 4x so bilinear filtering reaches the
// atlas edges: the golden image `tests/sprites` shows them (no neighbour bleeds in). Its music
// (stored as ADPCM in the pak, task 2-30) is exported natively and on the web by build test's
// music_codec host check, which compares the decoded samples' hash.

#include "bmf.h"
#include "assets.h"

// Procedural sounds take ids after the asset ids; generated textures ids from BMF_TEX_GEN_ID_BASE.
enum { ASSETS_SOUND_COIN = BMF_ASSET_COUNT };
enum { ASSETS_TEX_STAR = BMF_TEX_GEN_ID_BASE, ASSETS_TEX_MARBLE = BMF_TEX_GEN_ID_BASE + 1 };

typedef struct assets_state {
    i32 ticks;
} assets_state;

static void assets_init(bmf_ctx* cx, void* state, u64 seed) {
    bmf_sfx_desc coin = bmf_sfx_preset(BMF_SFX_PRESET_COIN);
    coin.frequency *= 1.25f;   // a major third above the preset
    bmf_sfx_bind(cx, ASSETS_SOUND_COIN, &coin);

    // A yellow star with a dark outline on transparency, and tileable marble-like noise.
    bmf_tex_image star = bmf_tex_gen_image(cx->frame, 48, 48, 0);
    bmf_tex_shape_desc shape = { .kind = BMF_TEX_SHAPE_STAR, .center = { 24.0f, 24.0f }, .radius = 22.0f, .inner_radius = 9.0f,
                                 .points = 5, .fill = 0xFFD040FFu, .outline = 0x603000FFu, .outline_width = 2.0f };
    bmf_tex_gen_shape(&star, &shape);
    bmf_tex_gen_atlas_add(ASSETS_TEX_STAR, &star);
    bmf_tex_image marble = bmf_tex_gen_image(cx->frame, 32, 32, 0);
    bmf_tex_noise_desc noise = { .kind = BMF_TEX_NOISE_GRADIENT, .seed = 7, .frequency = 4.0f, .octaves = 4, .tile = 1,
                                 .low = 0x203060FFu, .high = 0xC0E0FFFFu };
    bmf_tex_gen_noise(&marble, &noise);
    bmf_tex_gen_atlas_add(ASSETS_TEX_MARBLE, &marble);
}

static void assets_tick(bmf_ctx* cx, void* state, const bmf_input* in) {
    assets_state* s = (assets_state*)state;
    if (s->ticks % 30 == 0) bmf_sfx_play(cx, BMF_ASSET_SFX_JUMP, 1.0f, 0.0f);
    if (s->ticks % 30 == 15) bmf_sfx_play(cx, ASSETS_SOUND_COIN, 0.8f, 0.0f);
    s->ticks++;
}

// Screen pixels (y down): each image 4x its size, one rotated and one tinted, on a gray backdrop
// so transparent edges show.
static void assets_draw(bmf_ctx* cx, const void* state, f32 alpha) {
    bmf_camera camera = bmf_camera_screen_default();
    bmf_draw_camera_push(0, &camera);
    bmf_draw_camera_push(1, &camera);
    bmf_draw_rect(0, bmf_v2_make(cx->view_size.x * 0.5f, cx->view_size.y * 0.5f), cx->view_size, 0.0f, 0x505860FFu);
    bmf_v2 hero = bmf_v2_scale(bmf_sprite_size(BMF_ASSET_TEX_HERO), 4.0f);
    bmf_v2 button = bmf_v2_scale(bmf_sprite_size(BMF_ASSET_TEX_UI_BUTTON), 4.0f);
    bmf_v2 star = bmf_v2_scale(bmf_sprite_size(ASSETS_TEX_STAR), 1.5f);
    bmf_v2 marble = bmf_v2_scale(bmf_sprite_size(ASSETS_TEX_MARBLE), 2.0f);
    bmf_draw_sprite(1, BMF_ASSET_TEX_HERO, bmf_v2_make(48.0f, 48.0f), hero, 0.0f, 0xFFFFFFFFu);
    bmf_draw_sprite(1, BMF_ASSET_TEX_HERO, bmf_v2_make(128.0f, 48.0f), hero, 0.4f, 0xFFFFFFFFu);
    bmf_draw_sprite(1, BMF_ASSET_TEX_UI_BUTTON, bmf_v2_make(72.0f, 132.0f), button, 0.0f, 0xFFFFFFFFu);
    bmf_draw_sprite(1, BMF_ASSET_TEX_UI_BUTTON, bmf_v2_make(72.0f, 162.0f), button, 0.0f, 0xFF8080C0u);   // tinted, translucent
    bmf_draw_sprite(1, ASSETS_TEX_STAR, bmf_v2_make(210.0f, 52.0f), star, -0.3f, 0xFFFFFFFFu);
    bmf_draw_sprite(1, ASSETS_TEX_MARBLE, bmf_v2_make(220.0f, 136.0f), marble, 0.0f, 0xFFFFFFFFu);
    bmf_draw_sprite(1, ASSETS_TEX_MARBLE, bmf_v2_make(284.0f, 136.0f), marble, 0.0f, 0xFFFFFFFFu);   // tileable: the pattern continues
}

// Every id the bake makes, so renaming an asset breaks this build (the point of assets.h).
static const u32 ASSETS_USED[] = { BMF_ASSET_TEX_HERO, BMF_ASSET_TEX_UI_BUTTON, BMF_ASSET_SFX_JUMP, BMF_ASSET_MUSIC_LOOP };
BMF_STATIC_ASSERT(sizeof ASSETS_USED / sizeof ASSETS_USED[0] + 1 == BMF_ASSET_COUNT, "every asset is listed");

static const bmf_game_desc assets_game = {
    .api_version = BMF_API_VERSION,
    .name = "_assets",
    .state_size = sizeof(assets_state),
    .init = assets_init,
    .tick = assets_tick,
    .draw = assets_draw,
};

BMF_EXPORT const bmf_game_desc* bmf_game(void) { (void)ASSETS_USED; return &assets_game; }
