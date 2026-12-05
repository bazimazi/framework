// games/infinitebounce/ib_look.c: each biome's look (task 1B-51 stage F; render/draw.ts LOOKS,
// TRAIL_COLOR, CORE_TINT). Colors are 0xRRGGBBAA. Included by game.c after ib_fx.c.
// bmf-lint: sim

enum { IB_BGL_SOFT, IB_BGL_JAG, IB_BGL_CITY, IB_BGL_FACTORY, IB_BGL_CLOUD, IB_BGL_CAVE, IB_BGL_ISLANDS };
enum { IB_DECO_NONE, IB_DECO_PINES, IB_DECO_TREES, IB_DECO_WINDOWS, IB_DECO_LIGHTS, IB_DECO_CRYSTALS };
enum { IB_CEL_SUN, IB_CEL_SYNTH, IB_CEL_PLANET, IB_CEL_ECLIPSE, IB_CEL_SHAFTS, IB_CEL_NONE };
enum { IB_WEATHER_POLLEN, IB_WEATHER_ASH, IB_WEATHER_WIND, IB_WEATHER_RAIN, IB_WEATHER_DUST, IB_WEATHER_EMBERS, IB_WEATHER_MOTES, IB_WEATHER_SPARKS, IB_WEATHER_GLITTER, IB_WEATHER_GOLD };
enum { IB_CAP_GRASS, IB_CAP_METAL, IB_CAP_CLOUD, IB_CAP_NEON, IB_CAP_CRYSTAL, IB_CAP_ROCK, IB_CAP_GLOW };

typedef struct ib_bg_layer { i32 kind; u32 color; f32 base, amp, freq, par; i32 seed, deco; } ib_bg_layer;
typedef struct ib_look {
    u32 top, mid, horizon;
    i32 celestial;
    f32 sun_x, sun_y, sun_r;
    u32 sun, sun_glow;
    f32 stars;
    b32 nebula;
    u32 fog;
    f32 fog_a;
    ib_bg_layer layers[3];
    i32 weather, cap;
    u32 body, body2, lip, accent, dust;
} ib_look;

static const ib_look IB_LOOKS[IB_BIOME_COUNT] = {
    {   // meadow
        0x1B1D3AFFu, 0x6B3F5CFFu, 0xF4A868FFu, IB_CEL_SUN, 0.74f, 0.5f, 38, 0xFFF1CFFFu, 0xFFA860FFu, 0.35f, 0,
        0xFFC9A0FFu, 0.32f,
        { { IB_BGL_SOFT, 0xB77478FFu, 0.6f, 110, 0.0024f, 0.06f, 1, IB_DECO_NONE }, { IB_BGL_SOFT, 0x6C4A6CFFu, 0.68f, 60, 0.004f, 0.16f, 2, IB_DECO_PINES },
          { IB_BGL_SOFT, 0x2F344DFFu, 0.8f, 34, 0.006f, 0.34f, 3, IB_DECO_TREES } },
        IB_WEATHER_POLLEN, IB_CAP_GRASS, 0x6E9464FFu, 0x33483AFFu, 0xC3F08AFFu, 0xFFE08AFFu, 0xE8FFD0FFu,
    },
    {   // industrial
        0x14171FFFu, 0x3D4552FFu, 0xD98C55FFu, IB_CEL_SUN, 0.3f, 0.54f, 54, 0xFFD9A8FFu, 0xFF9A4AFFu, 0, 0,
        0xC9A08AFFu, 0.3f,
        { { IB_BGL_FACTORY, 0x6B5A58FFu, 0.62f, 120, 0, 0.07f, 4, IB_DECO_NONE }, { IB_BGL_FACTORY, 0x3C3A42FFu, 0.7f, 90, 0, 0.18f, 5, IB_DECO_LIGHTS },
          { IB_BGL_JAG, 0x1E2027FFu, 0.84f, 40, 0.005f, 0.4f, 6, IB_DECO_NONE } },
        IB_WEATHER_ASH, IB_CAP_METAL, 0x6A6258FFu, 0x2E2A26FFu, 0xF2D2A2FFu, 0xFFB15AFFu, 0xD8C8B0FFu,
    },
    {   // sky
        0x2A5A8AFFu, 0x7FB0D8FFu, 0xFFE6BDFFu, IB_CEL_SUN, 0.72f, 0.22f, 34, 0xFFFDF0FFu, 0xFFF2C0FFu, 0, 0,
        0xFFFFFFFFu, 0.3f,
        { { IB_BGL_CLOUD, 0xF6EFFFFFu, 0.62f, 70, 0, 0.05f, 7, IB_DECO_NONE }, { IB_BGL_CLOUD, 0xDCE7F5FFu, 0.74f, 60, 0, 0.14f, 8, IB_DECO_NONE },
          { IB_BGL_CLOUD, 0xBCD1EAFFu, 0.87f, 50, 0, 0.3f, 9, IB_DECO_NONE } },
        IB_WEATHER_WIND, IB_CAP_CLOUD, 0xF2F8FFFFu, 0x7896BAFFu, 0xFFFFFFFFu, 0xFFE08AFFu, 0xFFFFFFFFu,
    },
    {   // neon
        0x0D0618FFu, 0x3A1458FFu, 0xFF4F9AFFu, IB_CEL_SYNTH, 0.5f, 0.56f, 96, 0xFFD35AFFu, 0xFF4F9AFFu, 0.7f, 0,
        0xFF4FA0FFu, 0.16f,
        { { IB_BGL_CITY, 0x2B1548FFu, 0.64f, 150, 0, 0.06f, 10, IB_DECO_WINDOWS }, { IB_BGL_CITY, 0x1A0C2EFFu, 0.72f, 120, 0, 0.16f, 11, IB_DECO_WINDOWS },
          { IB_BGL_CITY, 0x0C0716FFu, 0.86f, 70, 0, 0.36f, 12, IB_DECO_NONE } },
        IB_WEATHER_RAIN, IB_CAP_NEON, 0x231B3DFFu, 0x0F0B1DFFu, 0x67F7FFFFu, 0xFF4FD8FFu, 0x9AF7FFFFu,
    },
    {   // cavern
        0x06090BFFu, 0x12201EFFu, 0x3D5E52FFu, IB_CEL_SHAFTS, 0.6f, 0, 0, 0xBFFFE4FFu, 0x9EF0C4FFu, 0, 0,
        0x6E9F8AFFu, 0.16f,
        { { IB_BGL_CAVE, 0x1D2B29FFu, 0.64f, 60, 0.004f, 0.08f, 13, IB_DECO_NONE }, { IB_BGL_JAG, 0x131C1BFFu, 0.74f, 70, 0.005f, 0.2f, 14, IB_DECO_CRYSTALS },
          { IB_BGL_JAG, 0x0A1010FFu, 0.86f, 40, 0.008f, 0.42f, 15, IB_DECO_NONE } },
        IB_WEATHER_DUST, IB_CAP_CRYSTAL, 0x3D4E48FFu, 0x1A2522FFu, 0x9EF0C4FFu, 0x9EF0C4FFu, 0xBFE8D8FFu,
    },
    {   // inferno
        0x1A0808FFu, 0x6A1F14FFu, 0xFF7A3CFFu, IB_CEL_SUN, 0.66f, 0.58f, 80, 0xFF8A4AFFu, 0xFF3A1AFFu, 0, 0,
        0xFF7A3CFFu, 0.24f,
        { { IB_BGL_JAG, 0x7A2A1CFFu, 0.6f, 140, 0.0022f, 0.06f, 16, IB_DECO_NONE }, { IB_BGL_JAG, 0x461610FFu, 0.7f, 90, 0.004f, 0.17f, 17, IB_DECO_NONE },
          { IB_BGL_JAG, 0x1E0906FFu, 0.84f, 44, 0.007f, 0.38f, 18, IB_DECO_NONE } },
        IB_WEATHER_EMBERS, IB_CAP_ROCK, 0x5A3024FFu, 0x240E09FFu, 0xFFB070FFu, 0xFFB703FFu, 0xFFB28AFFu,
    },
    {   // void
        0x05050DFFu, 0x151036FFu, 0x5A4CE0FFu, IB_CEL_PLANET, 0.72f, 0.3f, 64, 0x8A7CFFFFu, 0x6A5CFFFFu, 1, 0,
        0x7A6CFFFFu, 0.14f,
        { { IB_BGL_ISLANDS, 0x2A2458FFu, 0.58f, 0, 0, 0.06f, 19, IB_DECO_NONE }, { IB_BGL_ISLANDS, 0x1B1740FFu, 0.68f, 0, 0, 0.16f, 20, IB_DECO_NONE },
          { IB_BGL_JAG, 0x0B0A1EFFu, 0.86f, 44, 0.006f, 0.4f, 21, IB_DECO_CRYSTALS } },
        IB_WEATHER_MOTES, IB_CAP_GLOW, 0x2E2A5EFFu, 0x120F2AFFu, 0xDDD6FFFFu, 0xC4B5FDFFu, 0xDDD6FFFFu,
    },
    {   // machine
        0x0B0E11FFu, 0x22302FFFu, 0x6FBFAEFFu, IB_CEL_NONE, 0.5f, 0.5f, 0, 0xD8FFF6FFu, 0x7EE0C8FFu, 0.2f, 0,
        0x8FD0C0FFu, 0.14f,
        { { IB_BGL_FACTORY, 0x2C3A3AFFu, 0.62f, 140, 0, 0.07f, 22, IB_DECO_LIGHTS }, { IB_BGL_FACTORY, 0x1B2424FFu, 0.72f, 100, 0, 0.18f, 23, IB_DECO_LIGHTS },
          { IB_BGL_JAG, 0x0D1313FFu, 0.86f, 40, 0.006f, 0.4f, 24, IB_DECO_NONE } },
        IB_WEATHER_SPARKS, IB_CAP_METAL, 0x4E5C60FFu, 0x20282AFFu, 0xD8FFF6FFu, 0x7EE0C8FFu, 0xC8FFF0FFu,
    },
    {   // cosmic
        0x0A0B24FFu, 0x2A1F63FFu, 0xE9A6FFFFu, IB_CEL_PLANET, 0.28f, 0.3f, 46, 0xFFB8E8FFu, 0xFF8AD8FFu, 1, 1,
        0xF0B0FFFFu, 0.16f,
        { { IB_BGL_ISLANDS, 0x4A3A7AFFu, 0.6f, 0, 0, 0.06f, 25, IB_DECO_NONE }, { IB_BGL_ISLANDS, 0x2E2656FFu, 0.7f, 0, 0, 0.16f, 26, IB_DECO_NONE },
          { IB_BGL_SOFT, 0x15122CFFu, 0.86f, 30, 0.006f, 0.4f, 27, IB_DECO_CRYSTALS } },
        IB_WEATHER_GLITTER, IB_CAP_GLOW, 0x6A5A90FFu, 0x261F3EFFu, 0xFFE8FFFFu, 0xFFD0F0FFu, 0xFFE8FFFFu,
    },
    {   // infinite
        0x07070CFFu, 0x201C30FFu, 0xF2C14EFFu, IB_CEL_ECLIPSE, 0.5f, 0.4f, 54, 0x07070CFFu, 0xF2C14EFFu, 0.8f, 0,
        0xF2C14EFFu, 0.12f,
        { { IB_BGL_JAG, 0x3A3448FFu, 0.62f, 120, 0.0024f, 0.06f, 28, IB_DECO_NONE }, { IB_BGL_JAG, 0x231F30FFu, 0.72f, 80, 0.004f, 0.17f, 29, IB_DECO_NONE },
          { IB_BGL_SOFT, 0x0F0D16FFu, 0.86f, 30, 0.006f, 0.4f, 30, IB_DECO_NONE } },
        IB_WEATHER_GOLD, IB_CAP_GLOW, 0x5C5870FFu, 0x22202BFFu, 0xFFF1C9FFu, 0xFFE08AFFu, 0xFFF1C9FFu,
    },
};
static const u32 IB_CORE_TINTS[IB_CORE_COUNT] = { 0xF7F2FFFFu, 0xE4FFF2FFu, 0xDFE3ECFFu, 0xFFE6F2FFu, 0xE2EFFFFFu, 0xFFF0DCFFu };

// Additive trails (draw.ts ADDITIVE_TRAILS): ember, ion, void, aurora, nova, halo.
static b32 ib_trail_additive(i32 trail) {
    return trail == IB_TRAIL_EMBER || trail == IB_TRAIL_ION || trail == IB_TRAIL_VOID || trail == IB_TRAIL_AURORA || trail == IB_TRAIL_NOVA || trail == IB_TRAIL_HALO;
}

// Color helpers: alpha (0..1) on a color, and a mix of two colors.
static u32 ib_alpha(u32 c, f32 a) {
    i32 v = bmf_f32_to_i32(bmf_floorf(ib_clamp(a, 0.0f, 1.0f) * 255.0f + 0.5f));
    return (c & 0xFFFFFF00u) | (u32)v;
}

static u32 ib_mix(u32 a, u32 b, f32 t) {
    u32 out = 0xFFu;
    for (i32 shift = 8; shift <= 24; shift += 8) {
        f32 ca = (f32)((a >> shift) & 0xFFu), cb = (f32)((b >> shift) & 0xFFu);
        i32 v = bmf_f32_to_i32(bmf_floorf(ca + (cb - ca) * t + 0.5f));
        out |= (u32)bmf_clamp_i32(v, 0, 255) << shift;
    }
    return out;
}
