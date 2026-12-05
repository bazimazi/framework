// test_adpcm.c: the music codec (task 2-30): the step table against its recurrence, the block
// format against hand-computed blocks (header, nibble order, clamps, padding), round-trip SNR on
// generated fixtures (a sine sweep, white noise, a synth chord and drum pattern) above set
// floors, a pinned decoder hash (integers only: the wasm side is checked by build test's
// music_codec host check), hostile blocks, and the mixer: an ADPCM voice gives exactly the
// output of a PCM voice playing the decoded samples, decoding each block once.
//
// SNR floors (2026-12-01, the encoder of tools/bake/adpcm.h: one frame of lookahead, start
// index search 1): measured sweep 25.05 dB, noise 16.25 dB, track 33.97 dB. Each floor is the
// measured value rounded down to a whole dB, minus 1 dB: an encoder change that costs a dB is
// noticed, while every planted decoder bug (a wrong step, a header off by one, swapped nibbles)
// falls far below (see src/audio/README.md).
static const f64 ADPCM_TEST_FLOOR_SWEEP = 24.0;
static const f64 ADPCM_TEST_FLOOR_NOISE = 15.0;
static const f64 ADPCM_TEST_FLOOR_TRACK = 32.0;
static const u64 ADPCM_TEST_DECODE_HASH = 0x05a561011f45576cull;   // bmf_hasher over the three decoded fixtures
static const u64 ADPCM_TEST_ENCODE_HASH = 0x5c7b3541bb6e59e8ull;   // the same over their encoded bytes

enum {
    ADPCM_TEST_RATE = 48000,
    ADPCM_TEST_BEAT = 24000,                    // 120 beats a minute
    ADPCM_TEST_PATTERN = 16 * ADPCM_TEST_BEAT,  // four bars of four beats: 8 s
};

// ---------------------------------------------------------------- fixtures
// A logarithmic sine sweep from 20 Hz to 20 kHz at half scale (-6 dBFS), mono. The phase is
// accumulated in f64 (basic operations only), the frequency from bmf_exp2f: deterministic.
static void adpcm_test_sweep(i16* out, i32 frames) {
    f64 phase = 0.0;
    for (i32 i = 0; i < frames; i++) {
        f32 t = (f32)i / (f32)frames;
        f64 frequency = 20.0 * (f64)bmf_exp2f(t * 9.9657843f);   // log2(1000)
        f32 value = 0.5f * bmf_sinf((f32)phase);
        out[i] = (i16)bmf_f32_to_i32(value * 32767.0f + (value >= 0.0f ? 0.5f : -0.5f));
        phase += 6.283185307179586 * frequency / (f64)ADPCM_TEST_RATE;
        if (phase >= 6.283185307179586) phase -= 6.283185307179586;
    }
}

// Uniform white noise at a quarter of full scale (-12 dBFS peak), stereo, independent channels.
static void adpcm_test_noise(i16* out, i32 frames) {
    u32 x = 0x2030u;
    for (i32 i = 0; i < 2 * frames; i++) {
        x ^= x << 13; x ^= x >> 17; x ^= x << 5;
        out[i] = (i16)((i32)(x >> 16) / 4 - 8192);
    }
}

static bmf_sfx_desc adpcm_test_desc(bmf_sfx_wave wave, f32 frequency, f32 gain, f32 decay, f32 sustain_level, f32 sustain, f32 release) {
    bmf_sfx_desc d;
    bmf_memset(&d, 0, sizeof d);
    d.wave = wave;
    d.frequency = frequency;
    d.gain = gain;
    d.attack = 0.004f;
    d.decay = decay;
    d.sustain_level = sustain_level;
    d.sustain = sustain;
    d.release = release;
    return d;
}

// Adds `sound` (mono) into the stereo i32 mix at frame `at`, weighted left/right in 1/256.
static void adpcm_test_add(i32* mix, i32 frames, const bmf_mixer_sound* sound, i32 at, i32 left, i32 right) {
    for (i32 i = 0; i < sound->frame_count && at + i < frames; i++) {
        i32 s = sound->samples[i];
        mix[2 * (at + i)] += s * left / 256;
        mix[2 * (at + i) + 1] += s * right / 256;
    }
}

// A synth chord and drum pattern, stereo 48 kHz, repeating every 8 s: four bars (C, Am, F, G) of
// saw pad chords on every beat (panned per voice), a square bass in eighths, a sine kick with a
// falling pitch on beats 1 and 3, a noise snare on 2 and 4 and noise hats in eighths. Loud
// enough that the kick and chord sometimes clip to full scale (as mastered music does). The
// notes are baked once with bmf_sfx_bake (exact math) and mixed in integers: deterministic.
static void adpcm_test_track(i16* out, i32 frames, bmf_arena* arena) {
    static const f32 CHORDS[4][3] = {
        { 261.63f, 329.63f, 392.00f }, { 220.00f, 261.63f, 329.63f }, { 174.61f, 220.00f, 261.63f }, { 196.00f, 246.94f, 293.66f },
    };
    bmf_mixer_sound pad[4][3], bass[4];
    for (i32 b = 0; b < 4; b++) {
        for (i32 k = 0; k < 3; k++) {
            bmf_sfx_desc d = adpcm_test_desc(BMF_SFX_WAVE_SAW, CHORDS[b][k], 0.45f, 0.1f, 0.6f, 0.3f, 0.12f);
            d.lowpass = 2400.0f;
            d.lowpass_resonance = 0.3f;
            pad[b][k] = bmf_sfx_bake(&d, arena);
        }
        bmf_sfx_desc d = adpcm_test_desc(BMF_SFX_WAVE_SQUARE, CHORDS[b][0] * 0.25f, 0.5f, 0.05f, 0.7f, 0.12f, 0.03f);
        d.duty = 0.3f;
        d.lowpass = 900.0f;
        bass[b] = bmf_sfx_bake(&d, arena);
    }
    bmf_sfx_desc d = adpcm_test_desc(BMF_SFX_WAVE_SINE, 140.0f, 1.0f, 0.16f, 0.0f, 0.0f, 0.04f);
    d.slide = -5.0f;
    bmf_mixer_sound kick = bmf_sfx_bake(&d, arena);
    d = adpcm_test_desc(BMF_SFX_WAVE_NOISE, 7000.0f, 0.7f, 0.14f, 0.0f, 0.0f, 0.02f);
    d.highpass = 300.0f;
    d.lowpass = 9000.0f;
    bmf_mixer_sound snare = bmf_sfx_bake(&d, arena);
    d = adpcm_test_desc(BMF_SFX_WAVE_NOISE, 16000.0f, 0.4f, 0.035f, 0.0f, 0.0f, 0.005f);
    d.highpass = 6000.0f;
    d.seed = 99;
    bmf_mixer_sound hat = bmf_sfx_bake(&d, arena);

    i32* mix = (i32*)bmf_arena_push_zero(arena, (i64)frames * 2 * 4, 64);
    for (i32 start = 0; start < frames; start += ADPCM_TEST_PATTERN) {
        for (i32 bar = 0; bar < 4; bar++) {
            i32 bar_start = start + bar * 4 * ADPCM_TEST_BEAT;
            for (i32 beat = 0; beat < 4; beat++) {
                i32 at = bar_start + beat * ADPCM_TEST_BEAT;
                adpcm_test_add(mix, frames, &pad[bar][0], at, 90, 40);
                adpcm_test_add(mix, frames, &pad[bar][1], at, 65, 65);
                adpcm_test_add(mix, frames, &pad[bar][2], at, 40, 90);
                if (beat % 2 == 0) adpcm_test_add(mix, frames, &kick, at, 210, 210);
                else adpcm_test_add(mix, frames, &snare, at, 120, 140);
            }
            for (i32 eighth = 0; eighth < 8; eighth++) {
                i32 at = bar_start + eighth * (ADPCM_TEST_BEAT / 2);
                adpcm_test_add(mix, frames, &bass[bar], at, 110, 110);
                adpcm_test_add(mix, frames, &hat, at, 30, 55);
            }
        }
    }
    for (i32 i = 0; i < 2 * frames; i++) out[i] = (i16)(mix[i] < -32768 ? -32768 : mix[i] > 32767 ? 32767 : mix[i]);
}

// Writes interleaved 16-bit samples as a WAV file (the --music-track mode and listening).
static b32 adpcm_test_write_wav(const char* path, const i16* samples, i32 frames, i32 channels) {
    u32 data_bytes = (u32)frames * (u32)channels * 2u;
    u32 block = (u32)channels * 2u;
    u32 fields[11] = {
        0x46464952u, 36u + data_bytes, 0x45564157u, 0x20746d66u, 16u, 1u | (u32)channels << 16,
        (u32)ADPCM_TEST_RATE, (u32)ADPCM_TEST_RATE * block, block | 16u << 16, 0x61746164u, data_bytes,
    };
    const void* parts[2] = { fields, samples };
    i64 sizes[2] = { (i64)sizeof fields, (i64)data_bytes };
    return bmf_platform_file_write_atomic_parts(path, parts, sizes, 2) == BMF_OK;
}

// Encodes and decodes `frames` frames; returns the decoded samples (on the arena) and the bytes.
static const i16* adpcm_test_round_trip(const i16* source, i32 frames, i32 channels, bmf_arena* arena, const u8** bytes_out) {
    u8* bytes = (u8*)bmf_arena_push_zero(arena, bmf_adpcm_size(frames, channels), 64);
    bmf_adpcm_encode(source, frames, channels, bytes);
    i32 blocks = bmf_adpcm_block_count(frames);
    i16* decoded = (i16*)bmf_arena_push_zero(arena, (i64)blocks * BMF_ADPCM_BLOCK_FRAMES * channels * 2, 64);
    for (i32 b = 0; b < blocks; b++) bmf_adpcm_decode_block(bytes, frames, channels, b, decoded + (i64)b * BMF_ADPCM_BLOCK_FRAMES * channels);
    if (bytes_out) *bytes_out = bytes;
    return decoded;
}

// Signal-to-noise ratio in dB of `decoded` against `source` (count samples), and the worst
// 256-frame block's (blocks whose signal is below -60 dBFS RMS are skipped).
static f64 adpcm_test_snr(const i16* source, const i16* decoded, i64 count, i32 channels, f64* worst_block) {
    f64 signal = 0.0, noise = 0.0;
    *worst_block = 1000.0;
    i64 block_samples = (i64)BMF_ADPCM_BLOCK_FRAMES * channels;
    for (i64 start = 0; start < count; start += block_samples) {
        f64 block_signal = 0.0, block_noise = 0.0;
        for (i64 i = start; i < count && i < start + block_samples; i++) {
            f64 x = (f64)source[i], e = (f64)source[i] - (f64)decoded[i];
            block_signal += x * x;
            block_noise += e * e;
        }
        signal += block_signal;
        noise += block_noise;
        if (block_signal > (f64)block_samples * 32.767 * 32.767 && block_noise > 0.0) {
            f64 db = 3.0102999566 * (f64)bmf_log2f((f32)(block_signal / block_noise));
            if (db < *worst_block) *worst_block = db;
        }
    }
    return noise > 0.0 ? 3.0102999566 * (f64)bmf_log2f((f32)(signal / noise)) : 1000.0;
}

// ---------------------------------------------------------------- audio.adpcm.tables
static void test_adpcm_tables(bmf_test* t) {
    i32 step = 7;
    b32 same = BMF_ADPCM_STEPS[0] == 7;
    for (i32 i = 1; i < BMF_ADPCM_STEP_COUNT; i++) {
        i32 next = (step * 11 + 5) / 10;
        if (next < step + 1) next = step + 1;
        if (next > 32767) next = 32767;
        step = next;
        same &= BMF_ADPCM_STEPS[i] == step;
    }
    bmf_check(t, same && step == 32767, __FILE__, __LINE__, "step table: step[0] = 7, then max(step + 1, (step * 11 + 5) / 10), ending at 32767");
    b32 adjust = 1;
    for (i32 m = 0; m < 8; m++) adjust &= BMF_ADPCM_INDEX_ADJUST[m] == (m < 4 ? -1 : 2 * (m - 3));
    bmf_check(t, adjust, __FILE__, __LINE__, "index adjustments: -1 for magnitudes 0..3, then 2, 4, 6, 8");
    bmf_check(t, BMF_ADPCM_CHANNEL_BYTES == BMF_ADPCM_HEADER_BYTES + BMF_ADPCM_BLOCK_FRAMES / 2 && bmf_adpcm_block_bytes(2) == 264,
              __FILE__, __LINE__, "a channel's block: 4 header bytes + 128 nibble bytes; stereo 264");
    bmf_check(t, bmf_adpcm_block_count(1) == 1 && bmf_adpcm_block_count(256) == 1 && bmf_adpcm_block_count(257) == 2 &&
                 bmf_adpcm_size(257, 1) == 264 && bmf_adpcm_size(48000, 2) == 188 * 264,
              __FILE__, __LINE__, "block counts and sizes");
}

// ---------------------------------------------------------------- audio.adpcm.format
static void test_adpcm_format(bmf_test* t) {
    // A hand-made mono block: first 1000, index 20 (step 50); nibbles 0x3, 0xC, 0x7, 0x8.
    //   0x3: +((7 * 50) >> 3) = +43 -> 1043, index 19 (step 45)
    //   0xC: -((9 * 45) >> 3) = -50 -> 993,  index 21 (step 55)
    //   0x7: +((15 * 55) >> 3) = +103 -> 1096, index 29 (step 119)
    //   0x8: -((1 * 119) >> 3) = -14 -> 1082
    // Low nibble first: byte 0 = 0xC3, byte 1 = 0x87.
    u8 block[BMF_ADPCM_CHANNEL_BYTES * 2];
    bmf_memset(block, 0, sizeof block);
    block[0] = 0xE8; block[1] = 0x03; block[2] = 20;
    block[4] = 0xC3; block[5] = 0x87;
    i16 out[BMF_ADPCM_BLOCK_FRAMES * 2];
    i32 frames = bmf_adpcm_decode_block(block, 5, 1, 0, out);
    bmf_check(t, frames == 5 && out[0] == 1000 && out[1] == 1043 && out[2] == 993 && out[3] == 1096 && out[4] == 1082,
              __FILE__, __LINE__, "hand-computed block: 1000 1043 993 1096 1082");
    // Clamps: from 32700 at the largest step (32767, delta (15 * 32767) >> 3 = 61438): +max
    // saturates to 32767, -max gives -28671, -max again saturates to -32768; a header index above
    // the table decodes as the last index.
    bmf_memset(block, 0, sizeof block);
    block[0] = 0xBC; block[1] = 0x7F; block[2] = 88;   // 32700
    block[4] = 0xF7; block[5] = 0x0F;
    frames = bmf_adpcm_decode_block(block, 4, 1, 0, out);
    b32 clamp_ok = frames == 4 && out[0] == 32700 && out[1] == 32767 && out[2] == -28671 && out[3] == -32768;
    block[2] = 200;
    i16 again[4];
    bmf_adpcm_decode_block(block, 4, 1, 0, again);
    bmf_check(t, clamp_ok && bmf_memcmp(again, out, sizeof again) == 0, __FILE__, __LINE__, "predictor clamps to i16; header index 200 decodes as 88");
    // Stereo: channel 1 follows channel 0's 132 bytes; samples interleave.
    bmf_memset(block, 0, sizeof block);
    block[0] = 0x10; block[2] = 0;   // left: 16, step 7: nibble 0x1 -> +((3 * 7) >> 3) = +2
    block[4] = 0x01;
    block[132] = 0xF0; block[133] = 0xFF; block[134] = 1;   // right: -16, step 8: nibble 0x9 -> -((3 * 8) >> 3) = -3
    block[136] = 0x09;
    frames = bmf_adpcm_decode_block(block, 2, 2, 0, out);
    bmf_check(t, frames == 2 && out[0] == 16 && out[1] == -16 && out[2] == 18 && out[3] == -19, __FILE__, __LINE__, "stereo: interleaved, channel 1 at byte 132");
    i16 first[2];
    bmf_adpcm_first_frame(block, 2, 0, first);
    bmf_check(t, first[0] == 16 && first[1] == -16, __FILE__, __LINE__, "first frame from the headers");

    // The encoder: 300 frames make two blocks; each header holds its first frame exactly; the
    // second block codes 43 nibbles and leaves the rest (and every block's 256th nibble) zero.
    static i16 ramp[300];
    for (i32 i = 0; i < 300; i++) ramp[i] = (i16)(i * 97 - 15000);
    static u8 bytes[2 * BMF_ADPCM_CHANNEL_BYTES];
    bmf_memset(bytes, 0xAA, sizeof bytes);
    bmf_adpcm_encode(ramp, 300, 1, bytes);
    i16 header0 = (i16)(u16)(bytes[0] | bytes[1] << 8), header1 = (i16)(u16)(bytes[132] | bytes[133] << 8);
    b32 padding_ok = bytes[3] == 0 && bytes[135] == 0 && (bytes[131] & 0xF0) == 0 && bytes[136 + 21] >> 4 == 0;
    for (i32 k = 22; k < 128; k++) padding_ok &= bytes[136 + k] == 0;
    bmf_check(t, header0 == ramp[0] && header1 == ramp[256] && bytes[2] < BMF_ADPCM_STEP_COUNT && bytes[134] < BMF_ADPCM_STEP_COUNT,
              __FILE__, __LINE__, "encoder: block headers hold frames 0 and 256 exactly, valid indices");
    bmf_check(t, padding_ok, __FILE__, __LINE__, "encoder: the reserved byte, the 256th nibble and the last block's unused nibbles are 0");
    i16 tail[BMF_ADPCM_BLOCK_FRAMES];
    bmf_check_eq_i64(t, bmf_adpcm_decode_block(bytes, 300, 1, 1, tail), 44, __FILE__, __LINE__, "the last block decodes 44 frames");
    i32 largest = 0;
    for (i32 i = 0; i < 44; i++) { i32 e = tail[i] - ramp[256 + i]; e = e < 0 ? -e : e; largest = e > largest ? e : largest; }
    bmf_check(t, largest <= 200, __FILE__, __LINE__, "the last block follows the ramp");
}

// ---------------------------------------------------------------- audio.adpcm.snr
static void test_adpcm_snr(bmf_test* t) {
    bmf_arena* arena = decode_test_arena();
    enum { SWEEP_FRAMES = 6 * ADPCM_TEST_RATE, NOISE_FRAMES = 2 * ADPCM_TEST_RATE, TRACK_FRAMES = ADPCM_TEST_PATTERN };
    i16* sweep = (i16*)bmf_arena_push(arena, (i64)SWEEP_FRAMES * 2);
    i16* noise = (i16*)bmf_arena_push(arena, (i64)NOISE_FRAMES * 4);
    i16* track = (i16*)bmf_arena_push(arena, (i64)TRACK_FRAMES * 4);
    adpcm_test_sweep(sweep, SWEEP_FRAMES);
    adpcm_test_noise(noise, NOISE_FRAMES);
    adpcm_test_track(track, TRACK_FRAMES, arena);
    struct { const char* name; const i16* source; i32 frames, channels; f64 floor; } fixtures[3] = {
        { "sweep", sweep, SWEEP_FRAMES, 1, ADPCM_TEST_FLOOR_SWEEP },
        { "noise", noise, NOISE_FRAMES, 2, ADPCM_TEST_FLOOR_NOISE },
        { "track", track, TRACK_FRAMES, 2, ADPCM_TEST_FLOOR_TRACK },
    };
    bmf_hasher decoded_hash, encoded_hash;
    bmf_hasher_init(&decoded_hash, 0);
    bmf_hasher_init(&encoded_hash, 0);
    char note[512];
    i32 length = 0;
    i64 encode_ns = 0, decode_ns = 0, samples = 0;
    for (i32 f = 0; f < 3; f++) {
        i64 count = (i64)fixtures[f].frames * fixtures[f].channels;
        const u8* bytes = 0;
        i64 start = bmf_platform_time_ns();
        u8* encoded = (u8*)bmf_arena_push_zero(arena, bmf_adpcm_size(fixtures[f].frames, fixtures[f].channels), 64);
        bmf_adpcm_encode(fixtures[f].source, fixtures[f].frames, fixtures[f].channels, encoded);
        encode_ns += bmf_platform_time_ns() - start;
        start = bmf_platform_time_ns();
        const i16* decoded = adpcm_test_round_trip(fixtures[f].source, fixtures[f].frames, fixtures[f].channels, arena, &bytes);
        decode_ns += bmf_platform_time_ns() - start;
        samples += count;
        bmf_check(t, bmf_memcmp(encoded, bytes, bmf_adpcm_size(fixtures[f].frames, fixtures[f].channels)) == 0, __FILE__, __LINE__, "encoding twice gives the same bytes");
        f64 worst = 0.0;
        f64 snr = adpcm_test_snr(fixtures[f].source, decoded, count, fixtures[f].channels, &worst);
        char message[200];
        bmf_fmt_buf(message, (i32)sizeof message, "%s: SNR %.2f dB, floor %.1f dB", fixtures[f].name, snr, fixtures[f].floor);
        bmf_check(t, snr >= fixtures[f].floor, __FILE__, __LINE__, message);
        length += bmf_fmt_buf(note + length, (i32)sizeof note - length, "%s %.2f dB (worst block %.1f); ", fixtures[f].name, snr, worst);
        bmf_hasher_update(&decoded_hash, decoded, count * 2);
        bmf_hasher_update(&encoded_hash, bytes, bmf_adpcm_size(fixtures[f].frames, fixtures[f].channels));
    }
    u64 decoded_value = bmf_hasher_final(&decoded_hash), encoded_value = bmf_hasher_final(&encoded_hash);
    bmf_check_eq_u64(t, decoded_value, ADPCM_TEST_DECODE_HASH, __FILE__, __LINE__, "decoder hash of the three fixtures");
    bmf_check_eq_u64(t, encoded_value, ADPCM_TEST_ENCODE_HASH, __FILE__, __LINE__, "encoder hash of the three fixtures");
    bmf_fmt_buf(note + length, (i32)sizeof note - length, "encode %.1f ns, encode+decode %.1f ns a sample; decoded %016lx encoded %016lx",
                (f64)encode_ns / (f64)samples, (f64)decode_ns / (f64)samples, decoded_value, encoded_value);
    bmf_test_note(t, note);
    adpcm_test_write_wav("out/test/adpcm_track.wav", track, TRACK_FRAMES, 2);   // for listening
}

// ---------------------------------------------------------------- audio.adpcm.hostile
// Random bytes are a valid ADPCM sound: every block decodes inside its bounds (the source ends at
// a guard granule), deterministically, with the header index clamped.
static void test_adpcm_hostile(bmf_test* t) {
    static u8 random[24 * 264];
    static i16 out[2][BMF_ADPCM_BLOCK_FRAMES * 2];
    u32 rng = 0x2030u;
    b32 same = 1;
    for (i32 i = 0; i < 2000; i++) {
        i32 channels = 1 + (i32)(decode_test_next(&rng) % 2);
        i32 frames = 1 + (i32)(decode_test_next(&rng) % (24 * 256));
        i64 size = bmf_adpcm_size(frames, channels);
        for (i64 k = 0; k < size; k++) random[k] = (u8)decode_test_next(&rng);
        const u8* data = decode_test_input(random, size);
        for (i32 b = 0; b < bmf_adpcm_block_count(frames); b++) {
            i32 n = bmf_adpcm_decode_block(data, frames, channels, b, out[0]);
            bmf_adpcm_decode_block(data, frames, channels, b, out[1]);
            same &= bmf_memcmp(out[0], out[1], (i64)n * channels * 2) == 0;
        }
    }
    bmf_check(t, same, __FILE__, __LINE__, "2000 random sounds: every block decodes in bounds, the same twice");
}

// ---------------------------------------------------------------- audio.mixer.adpcm
// The same session rendered twice: once from PCM sounds, once from ADPCM sounds whose decoded
// samples are those PCM sounds. The outputs must be bit-identical: decoding through the block
// buffer changes nothing but the memory a voice reads.
static const i16* adpcm_mixer_test_pcm[4];
static const u8* adpcm_mixer_test_bytes[4];
static const struct { i32 frames, channels, rate; } ADPCM_MIXER_TEST_SOUNDS[4] = {
    { 48000 + 77, 2, 48000 },   // stereo, a partial last block
    { 22050, 1, 22050 },        // mono, resampled
    { 256 * 3, 2, 44100 },      // whole blocks only
    { 300, 1, 48000 },          // short: loops many times
};

static void adpcm_mixer_test_sounds(bmf_arena* arena) {
    i16* track = (i16*)bmf_arena_push(arena, (i64)ADPCM_TEST_PATTERN * 4);
    adpcm_test_track(track, ADPCM_TEST_PATTERN, arena);
    for (i32 s = 0; s < 4; s++) {
        i32 frames = ADPCM_MIXER_TEST_SOUNDS[s].frames, channels = ADPCM_MIXER_TEST_SOUNDS[s].channels;
        i16* source = (i16*)bmf_arena_push(arena, (i64)frames * channels * 2);
        for (i32 i = 0; i < frames; i++)
            for (i32 c = 0; c < channels; c++) source[i * channels + c] = track[2 * (i + s * 9000) + c];
        adpcm_mixer_test_pcm[s] = adpcm_test_round_trip(source, frames, channels, arena, &adpcm_mixer_test_bytes[s]);
    }
}

static bmf_mixer_play_desc adpcm_mixer_test_desc(i32 s, b32 adpcm, f32 pitch, b32 loop, bmf_mixer_bus bus) {
    bmf_mixer_play_desc d = mixer_test_desc(adpcm ? 0 : adpcm_mixer_test_pcm[s], ADPCM_MIXER_TEST_SOUNDS[s].frames, ADPCM_MIXER_TEST_SOUNDS[s].channels,
                                            ADPCM_MIXER_TEST_SOUNDS[s].rate, 0.4f, 0.2f * (f32)(s - 1), loop);
    if (adpcm) d.sound.adpcm = adpcm_mixer_test_bytes[s];
    d.pitch = pitch;
    d.bus = bus;
    return d;
}

// 1 s in render calls of 480, 100 and 333 frames: two music voices (one looping), short sounds
// at pitches up to 16 started on the way, a pitch change, a stop and a 70-voice steal burst.
static void adpcm_mixer_test_session(bmf_mixer* m, f32* out, b32 adpcm) {
    bmf_mixer_init(m);
    static const i32 calls[3] = { 480, 100, 333 };
    i32 done = 0;
    u32 music = 0, loop = 0;
    for (i32 call = 0; done < 48000; call++) {
        if (call == 0) {
            bmf_mixer_play_desc d = adpcm_mixer_test_desc(0, adpcm, 1.0f, 0, BMF_MIXER_BUS_MUSIC);
            music = bmf_mixer_play(m, &d);
            d = adpcm_mixer_test_desc(3, adpcm, 1.0f, 1, BMF_MIXER_BUS_MUSIC);
            loop = bmf_mixer_play(m, &d);
        }
        if (call == 7) { bmf_mixer_play_desc d = adpcm_mixer_test_desc(1, adpcm, 0.37f, 1, BMF_MIXER_BUS_SFX); bmf_mixer_play(m, &d); }
        if (call == 9) { bmf_mixer_play_desc d = adpcm_mixer_test_desc(2, adpcm, 16.0f, 1, BMF_MIXER_BUS_SFX); bmf_mixer_play(m, &d); }
        if (call == 11) { bmf_mixer_play_desc d = adpcm_mixer_test_desc(2, adpcm, 2.5f, 0, BMF_MIXER_BUS_SFX); bmf_mixer_play(m, &d); }
        if (call == 20) bmf_mixer_set_param(m, music, BMF_MIXER_PARAM_PITCH, 1.21f);
        if (call == 30) bmf_mixer_stop(m, loop);
        if (call == 40) {
            for (i32 i = 0; i < 70; i++) {
                bmf_mixer_play_desc d = adpcm_mixer_test_desc(i % 4, adpcm, 0.5f + (f32)i * 0.05f, i % 2, BMF_MIXER_BUS_SFX);
                d.gain = 0.01f;
                d.priority = i % 3;
                bmf_mixer_play(m, &d);
            }
        }
        i32 frames = calls[call % 3] < 48000 - done ? calls[call % 3] : 48000 - done;
        bmf_mixer_render(m, out + 2 * done, frames);
        done += frames;
    }
}

static void test_mixer_adpcm(bmf_test* t) {
    mixer_test_sounds();
    adpcm_mixer_test_sounds(decode_test_arena());
    adpcm_mixer_test_session(&mixer_test_a, mixer_test_out_a, 0);
    adpcm_mixer_test_session(&mixer_test_b, mixer_test_out_b, 1);
    i32 first_difference = -1;
    for (i32 i = 0; i < 2 * 48000 && first_difference < 0; i++)
        if (bmf_memcmp(&mixer_test_out_a[i], &mixer_test_out_b[i], 4) != 0) first_difference = i;
    char message[200];
    bmf_fmt_buf(message, (i32)sizeof message, "ADPCM voices equal PCM voices of the decoded samples (first difference at sample %i)", first_difference);
    bmf_check(t, first_difference < 0, __FILE__, __LINE__, message);
    bmf_check(t, mixer_test_a.stats.voices_stolen > 0 && mixer_test_b.stats.voices_stolen == mixer_test_a.stats.voices_stolen && mixer_test_b.stats.adpcm_blocks > 0 &&
                 mixer_test_a.stats.adpcm_blocks == 0, __FILE__, __LINE__, "the session steals; only the ADPCM side decodes blocks");

    // One voice decodes each block once, whatever the render call sizes: 47 calls of 1021 frames
    // cross every mixer and codec block boundary at a different place.
    bmf_mixer* m = &mixer_test_b;
    bmf_mixer_init(m);
    bmf_mixer_play_desc d = adpcm_mixer_test_desc(0, 1, 1.0f, 0, BMF_MIXER_BUS_MUSIC);
    bmf_mixer_play(m, &d);
    for (i32 call = 0; call < 48; call++) bmf_mixer_render(m, mixer_test_out_b, 1021);
    bmf_check_eq_i64(t, m->stats.adpcm_blocks, bmf_adpcm_block_count(ADPCM_MIXER_TEST_SOUNDS[0].frames), __FILE__, __LINE__,
                     "a single music voice decodes each block exactly once");
    bmf_check_eq_i64(t, m->stats.voices_playing, 0, __FILE__, __LINE__, "and ends after its last frame");
}

// ---------------------------------------------------------------- audio.mixer.music_cost
// One stereo 48 kHz music voice for 10 s in 10 ms calls: PCM16 (music before task 2-30) and
// ADPCM (after). A measurement (note), not a budget.
static void test_mixer_music_cost(bmf_test* t) {
    bmf_arena* arena = decode_test_arena();
    enum { FRAMES = 10 * ADPCM_TEST_RATE };
    i16* track = (i16*)bmf_arena_push(arena, (i64)FRAMES * 4);
    adpcm_test_track(track, FRAMES, arena);
    const u8* bytes = 0;
    const i16* decoded = adpcm_test_round_trip(track, FRAMES, 2, arena, &bytes);
    i64 elapsed[2] = { 0, 0 };
    for (i32 adpcm = 0; adpcm < 2; adpcm++) {
        bmf_mixer* m = &mixer_test_a;
        bmf_mixer_init(m);
        bmf_mixer_play_desc d = mixer_test_desc(adpcm ? 0 : decoded, FRAMES, 2, ADPCM_TEST_RATE, 0.5f, 0.0f, 0);
        if (adpcm) d.sound.adpcm = bytes;
        d.bus = BMF_MIXER_BUS_MUSIC;
        bmf_mixer_play(m, &d);
        i64 start = bmf_platform_time_ns();
        for (i32 call = 0; call < 1000; call++) bmf_mixer_render(m, mixer_test_out_a, 480);
        elapsed[adpcm] = bmf_platform_time_ns() - start;
        bmf_check_eq_i64(t, m->stats.frames_rendered, FRAMES, __FILE__, __LINE__, "10 s rendered");
    }
    char note[200];
    bmf_fmt_buf(note, (i32)sizeof note, "one stereo music voice, 10 ms calls: PCM16 %.2f us, ADPCM %.2f us per call (%.3f / %.3f ms per second of audio)",
                (f64)elapsed[0] / 1e3 / 1000.0, (f64)elapsed[1] / 1e3 / 1000.0, (f64)elapsed[0] / 1e6 / 10.0, (f64)elapsed[1] / 1e6 / 10.0);
    bmf_test_note(t, note);
}

// test.exe --music-track SECONDS PATH: writes the fixture track (adpcm_test_track) as a stereo
// 48 kHz WAV of SECONDS seconds, for the 3-minute playback check of task 2-30.
static i32 test_music_track_main(i32 seconds, const char* path) {
    bmf_arena* arena = decode_test_arena();
    i32 frames = seconds * ADPCM_TEST_RATE;
    i16* track = (i16*)bmf_arena_push(arena, (i64)frames * 4);
    adpcm_test_track(track, frames, arena);
    b32 ok = adpcm_test_write_wav(path, track, frames, 2);
    char line[512];
    i32 length = bmf_fmt_buf(line, (i32)sizeof line, "{\"music_track\":\"%s\",\"ok\":%i,\"frames\":%i,\"bytes\":%li}\n", path, ok, frames, (i64)frames * 4 + 44);
    bmf_platform_write(BMF_STREAM_STDOUT, line, length);
    return ok ? 0 : 1;
}

// test.exe --music-soak SECONDS: the 3-minute playback check of task 2-30 on the default audio
// device. Generates the fixture track (SECONDS long), encodes it as ADPCM, plays it once on the
// music bus of a mixer rendered by the device's audio thread (the mixer decodes it block by
// block, as in a game), and prints a progress line every 10 s and a final
// {"music_soak":"done","ok":B,...} line. ok (exit 0) when a device opened once and stayed open
// with no underrun and every block was decoded once. Audible: it plays the track.
static i32 test_music_soak_main(i32 seconds) {
    static bmf_mixer mixer;
    bmf_arena* arena = decode_test_arena();
    i32 frames = seconds * ADPCM_TEST_RATE;
    i16* track = (i16*)bmf_arena_push(arena, (i64)frames * 4);
    adpcm_test_track(track, frames, arena);
    u8* blocks = (u8*)bmf_arena_push_zero(arena, bmf_adpcm_size(frames, 2), 64);
    i64 encode_start = bmf_platform_time_ns();
    bmf_adpcm_encode(track, frames, 2, blocks);
    i64 encode_ms = (bmf_platform_time_ns() - encode_start) / 1000000;
    bmf_mixer_init(&mixer);
    bmf_mixer_play_desc d = mixer_test_desc(0, frames, 2, ADPCM_TEST_RATE, 0.8f, 0.0f, 0);
    d.sound.adpcm = blocks;
    d.bus = BMF_MIXER_BUS_MUSIC;
    bmf_mixer_play(&mixer, &d);
    bmf_audio_desc desc = { core_audio_render, &mixer, 0 };
    bmf_platform_audio_open(&desc);
    b32 opened = test_audio_wait_open(0, 2000);
    i64 start = bmf_platform_time_ns();
    char line[512];
    bmf_audio_stats stats = bmf_platform_audio_stats();
    for (i32 elapsed = 0; elapsed < seconds + 2;) {
        i32 step = seconds + 2 - elapsed < 10 ? seconds + 2 - elapsed : 10;
        bmf_platform_sleep_ns((i64)step * 1000000000);
        elapsed += step;
        stats = bmf_platform_audio_stats();
        i32 length = bmf_fmt_buf(line, (i32)sizeof line,
                                 "{\"music_soak\":\"progress\",\"seconds\":%i,\"mode\":%i,\"frames\":%li,\"underruns\":%li,\"opens\":%li,\"music_blocks\":%li,\"voices_playing\":%i,\"render_max_us\":%li}\n",
                                 elapsed, (i32)stats.mode, (i64)stats.frames_rendered, (i64)stats.underruns, (i64)stats.opens,
                                 bmf_atomic_load_i64(&mixer.stats.adpcm_blocks), bmf_atomic_load_i32(&mixer.stats.voices_playing), (i64)(stats.render_max_ns / 1000));
        bmf_platform_write(BMF_STREAM_STDOUT, line, length);
    }
    i64 total_ms = (bmf_platform_time_ns() - start) / 1000000;
    bmf_platform_audio_close();
    i64 decoded = bmf_atomic_load_i64(&mixer.stats.adpcm_blocks);
    b32 ok = opened && stats.opens == 1 && stats.underruns == 0 && decoded == bmf_adpcm_block_count(frames);
    i32 length = bmf_fmt_buf(line, (i32)sizeof line,
                             "{\"music_soak\":\"done\",\"ok\":%i,\"device_opened\":%i,\"ms\":%li,\"mode\":%i,\"device_rate\":%i,\"period_frames\":%i,\"buffer_frames\":%i,\"frames\":%li,\"underruns\":%li,\"opens\":%li,"
                             "\"music_blocks\":%li,\"blocks\":%i,\"adpcm_bytes\":%li,\"pcm16_bytes\":%li,\"encode_ms\":%li}\n",
                             ok, opened, total_ms, (i32)stats.mode, stats.device_rate, stats.period_frames, stats.buffer_frames, (i64)stats.frames_rendered,
                             (i64)stats.underruns, (i64)stats.opens, decoded, bmf_adpcm_block_count(frames), bmf_adpcm_size(frames, 2), (i64)frames * 4, encode_ms);
    bmf_platform_write(BMF_STREAM_STDOUT, line, length);
    bmf_platform_flush(BMF_STREAM_STDOUT);
    return ok ? 0 : 1;
}
