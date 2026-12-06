// games/_math: a test game for cross-target math determinism (task 1B-46). It is not a template;
// new games start from games/hello. Every tick it evaluates the deterministic math functions of
// bmf.h on 1 000 inputs each and folds the result bits into one hash per function, so its golden
// replay (tests/math.script: 100 ticks, 100 000 inputs per function) checks that wasm computes
// the exact same bits as win64: the replay's checkpoint hashes cover the state, and the state is
// these hashes. Inputs are bit patterns over the whole f32 range (denormals, infinities and NaN
// included); a NaN result is folded as one canonical value, since targets may differ in NaN
// payloads (results are never stored as floats, so the state holds no NaN). `get hashes` reads them.
//
// Saturating conversions (task 3-22d): while the `convert` button is held (tests/convert.script),
// every sample also folds bmf_f32_to_i32 of x, of x * 2^32 and of y * 2^31 (mostly outside the i32
// range, with infinities and NaN from the full-range inputs) and bmf_color_from_v4 of (x, y, x * y,
// -y) (saturated to 0..1 per channel, NaN included) into hashes[MATH_CONVERT_HASH], and every tick
// the edge values around +-2^31, the infinities and NaN. A raw cast gives INT32_MIN for those on
// x64 and saturates on wasm and arm64, so the `.linux` and `.wasm` gates see any target where
// bmf_f32_to_i32 stops saturating. tests/math.script never presses it: its replays are unchanged.
// bmf-lint: sim

#include "bmf.h"

enum { MATH_FUNCTIONS = 14, MATH_SAMPLES_PER_TICK = 1000 };
enum { MATH_CONVERT_HASH = MATH_FUNCTIONS - 1 };   // the conversions share hypot's hash (same state layout)

// Button bits of bmf_input.down (BUTTON actions in table order).
enum { MATH_BUTTON_CONVERT = 0 };

static const bmf_action math_actions[] = {
    { "convert", BMF_ACTION_BUTTON, { BMF_KEY_C } },
};

typedef struct math_state {
    u64 hashes[MATH_FUNCTIONS];   // sin cos tan asin acos atan atan2 exp exp2 log log2 pow fmod hypot
    i64 samples;                  // inputs evaluated so far, per function
} math_state;

static const bmf_field math_fields[] = {
    { "hashes", BMF_FIELD_U64, offsetof(math_state, hashes), MATH_FUNCTIONS, 0 },
    { "samples", BMF_FIELD_I64, offsetof(math_state, samples), 1, 0 },
};

// Integer mixer: input bit patterns from the sample index (no floats involved).
static u32 math_mix(u32 h) {
    h ^= h >> 16; h *= 0x21F0AAADu;
    h ^= h >> 15; h *= 0x735A2D97u;
    h ^= h >> 15;
    return h;
}

static void math_fold(u64* hash, f32 value) {
    u32 bits = value != value ? 0x7FC00000u : bmf_f32_bits(value);   // one canonical NaN
    *hash = (*hash ^ bits) * 0x100000001B3ull;
}

static void math_fold_bits(u64* hash, u32 bits) {
    *hash = (*hash ^ bits) * 0x100000001B3ull;
}

static void math_init(bmf_ctx* cx, void* state, u64 seed) {
    math_state* s = (math_state*)state;
    for (i32 i = 0; i < MATH_FUNCTIONS; i++) s->hashes[i] = 0xCBF29CE484222325ull;
}

static void math_tick(bmf_ctx* cx, void* state, const bmf_input* in) {
    math_state* s = (math_state*)state;
    b32 convert = bmf_input_down(in, MATH_BUTTON_CONVERT);
    if (convert) {
        // The edges: the largest f32 below 2^31, 2^31, -2^31 (in range), the next f32 below it,
        // the infinities and NaN.
        static const u32 edges[7] = { 0x4EFFFFFFu, 0x4F000000u, 0xCF000000u, 0xCF000001u, 0x7F800000u, 0xFF800000u, 0x7FC00000u };
        for (i32 e = 0; e < 7; e++) math_fold_bits(&s->hashes[MATH_CONVERT_HASH], (u32)bmf_f32_to_i32(bmf_f32_from_bits(edges[e])));
    }
    for (i32 i = 0; i < MATH_SAMPLES_PER_TICK; i++) {
        u32 k = (u32)s->samples;
        // Half the inputs anywhere in f32, half in -64..64 where most game values live.
        f32 x = bmf_f32_from_bits(math_mix(k * 2u + 1u));
        f32 y = bmf_f32_from_bits(math_mix(k * 2u + 2u));
        if (k & 1u) {
            x = (f32)(i32)(math_mix(k ^ 0x5bd1e995u) & 0xFFFFFFu) / 131072.0f - 64.0f;
            y = (f32)(i32)(math_mix(k ^ 0x1b873593u) & 0xFFFFFFu) / 131072.0f - 64.0f;
        }
        math_fold(&s->hashes[0], bmf_sinf(x));
        math_fold(&s->hashes[1], bmf_cosf(x));
        math_fold(&s->hashes[2], bmf_tanf(x));
        math_fold(&s->hashes[3], bmf_asinf(x / 64.0f));
        math_fold(&s->hashes[4], bmf_acosf(x / 64.0f));
        math_fold(&s->hashes[5], bmf_atanf(x));
        math_fold(&s->hashes[6], bmf_atan2f(y, x));
        math_fold(&s->hashes[7], bmf_expf(x));
        math_fold(&s->hashes[8], bmf_exp2f(x));
        math_fold(&s->hashes[9], bmf_logf(x));
        math_fold(&s->hashes[10], bmf_log2f(x));
        math_fold(&s->hashes[11], bmf_powf(x, y));
        math_fold(&s->hashes[12], bmf_fmodf(x, y));
        math_fold(&s->hashes[13], bmf_hypotf(x, y));
        if (convert) {
            u64* h = &s->hashes[MATH_CONVERT_HASH];
            math_fold_bits(h, (u32)bmf_f32_to_i32(x));
            math_fold_bits(h, (u32)bmf_f32_to_i32(x * 4294967296.0f));
            math_fold_bits(h, (u32)bmf_f32_to_i32(y * 2147483648.0f));
            math_fold_bits(h, bmf_color_from_v4(bmf_v4_make(x, y, x * y, -y)));
        }
        s->samples++;
    }
}

static void math_draw(bmf_ctx* cx, const void* state, f32 alpha) {}

static const bmf_game_desc math_game = {
    .api_version = BMF_API_VERSION,
    .name = "_math",
    .state_size = sizeof(math_state),
    .state_layout_hash = 0xfc310ae5040fe992ull,
    .fields = math_fields,
    .field_count = 2,
    .actions = math_actions,
    .action_count = (i32)(sizeof math_actions / sizeof math_actions[0]),
    .init = math_init,
    .tick = math_tick,
    .draw = math_draw,
};

BMF_EXPORT const bmf_game_desc* bmf_game(void) { return &math_game; }
