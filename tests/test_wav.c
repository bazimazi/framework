// test_wav.c: tools/bake/wav.c (task 1B-30): every accepted layout (PCM16, float32, extensible,
// extra and odd-sized chunks), conversion and rounding, resampling to 48 kHz against analytic
// sines at common and odd rates (both weight paths), DC, alias rejection, every rejection path,
// and a fuzz loop of 100 000 mutated files. Uses the helpers of tests/test_inflate.c.

static u8 wav_test_file[1 << 20];

typedef struct wav_test_desc {
    u32 format;            // 1 PCM, 3 float, or any other tag
    u32 channels, rate, bits;
    u32 block_align;       // 0: channels * bits / 8
    const void* samples;
    i64 sample_bytes;
    b32 extensible;        // WAVE_FORMAT_EXTENSIBLE with `format` as the subformat
    u32 valid_bits;        // extensible: 0 = bits
    b32 extra_chunks;      // an odd-sized LIST chunk before fmt and a fact chunk before data
    b32 data_first;        // data before fmt
    u32 riff_size_add;     // added to the true RIFF size
} wav_test_desc;

static void wav_test_put16(u8* p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void wav_test_put32(u8* p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }

static i64 wav_test_build(const wav_test_desc* d) {
    u8* p = wav_test_file;
    bmf_memcpy(p, "RIFFsizeWAVE", 12);
    i64 pos = 12;
    if (d->extra_chunks) {
        bmf_memcpy(p + pos, "LIST", 4); wav_test_put32(p + pos + 4, 5); bmf_memcpy(p + pos + 8, "INFOx", 5); p[pos + 13] = 0;
        pos += 14;   // 8 + 5 + pad
    }
    u8 format_chunk[48];
    u32 format_length = d->extensible ? 40 : 16;
    wav_test_put16(format_chunk, d->extensible ? 0xFFFE : d->format);
    wav_test_put16(format_chunk + 2, d->channels);
    wav_test_put32(format_chunk + 4, d->rate);
    u32 block_align = d->block_align ? d->block_align : d->channels * d->bits / 8;
    wav_test_put32(format_chunk + 8, d->rate * block_align);
    wav_test_put16(format_chunk + 12, block_align);
    wav_test_put16(format_chunk + 14, d->bits);
    if (d->extensible) {
        static const u8 tail[14] = { 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x80, 0x00, 0x00, 0xAA, 0x00, 0x38, 0x9B, 0x71 };
        wav_test_put16(format_chunk + 16, 22);
        wav_test_put16(format_chunk + 18, d->valid_bits ? d->valid_bits : d->bits);
        wav_test_put32(format_chunk + 20, d->channels == 1 ? 4u : 3u);
        wav_test_put16(format_chunk + 24, d->format);
        bmf_memcpy(format_chunk + 26, tail, 14);
    }
    for (i32 pass = 0; pass < 2; pass++) {
        b32 write_format = (pass == 0) != (d->data_first != 0);
        if (write_format) {
            bmf_memcpy(p + pos, "fmt ", 4); wav_test_put32(p + pos + 4, format_length);
            bmf_memcpy(p + pos + 8, format_chunk, format_length);
            pos += 8 + format_length;
            if (d->extra_chunks) { bmf_memcpy(p + pos, "fact", 4); wav_test_put32(p + pos + 4, 4); wav_test_put32(p + pos + 8, 0); pos += 12; }
        } else {
            bmf_memcpy(p + pos, "data", 4); wav_test_put32(p + pos + 4, (u32)d->sample_bytes);
            if (d->sample_bytes) bmf_memcpy(p + pos + 8, d->samples, d->sample_bytes);
            pos += 8 + d->sample_bytes;
            if (d->sample_bytes & 1) p[pos++] = 0;
        }
    }
    wav_test_put32(p + 4, (u32)(pos - 8) + d->riff_size_add);
    return pos;
}

static bmf_err wav_test_decode(const wav_test_desc* d, bmf_wav_sound* out) {
    i64 size = wav_test_build(d);
    return bmf_wav_decode(decode_test_input(wav_test_file, size), size, decode_test_arena(), out);
}

// ---------------------------------------------------------------- wav.formats
static void test_wav_formats(bmf_test* t) {
    static i16 pcm[200];
    for (i32 i = 0; i < 200; i++) pcm[i] = (i16)(i * 300 - 30000);
    bmf_wav_sound sound;
    wav_test_desc d = { 1, 1, 48000, 16, 0, pcm, 200, 0, 0, 0, 0, 0 };
    bmf_err err = wav_test_decode(&d, &sound);
    bmf_check(t, err == BMF_OK && sound.frame_count == 100 && sound.channel_count == 1 && sound.sample_rate == 48000 && sound.source_rate == 48000 &&
                 bmf_memcmp(sound.samples, pcm, 200) == 0, __FILE__, __LINE__, "PCM16 48 kHz mono: copied unchanged");
    d.channels = 2; d.sample_bytes = 400; d.extra_chunks = 1; d.riff_size_add = 1000;
    err = wav_test_decode(&d, &sound);
    bmf_check(t, err == BMF_OK && sound.frame_count == 100 && sound.channel_count == 2 && bmf_memcmp(sound.samples, pcm, 400) == 0,
              __FILE__, __LINE__, "PCM16 stereo, odd LIST chunk, fact chunk, RIFF size past the file");
    d.extensible = 1; d.extra_chunks = 0; d.riff_size_add = 0;
    err = wav_test_decode(&d, &sound);
    bmf_check(t, err == BMF_OK && sound.frame_count == 100 && bmf_memcmp(sound.samples, pcm, 400) == 0, __FILE__, __LINE__, "extensible PCM16");

    // Float: clamping, NaN, infinities, round half away from zero (0.5 / 32768 -> 1).
    u32 nan_bits = 0x7FC00000u, inf_bits = 0x7F800000u, ninf_bits = 0xFF800000u;
    f32 floats[12] = { 0.0f, 0.5f, -0.5f, 1.0f, -1.0f, 2.0f, 0.0f, 0.0f, 0.0f, 0.5f / 32768.0f, -0.5f / 32768.0f, 0.49f / 32768.0f };
    bmf_memcpy(&floats[6], &nan_bits, 4);
    bmf_memcpy(&floats[7], &inf_bits, 4);
    bmf_memcpy(&floats[8], &ninf_bits, 4);
    static const i16 expected[12] = { 0, 16384, -16384, 32767, -32768, 32767, 0, 32767, -32768, 1, -1, 0 };
    wav_test_desc f = { 3, 2, 48000, 32, 0, floats, sizeof floats, 0, 0, 0, 0, 0 };
    err = wav_test_decode(&f, &sound);
    bmf_check(t, err == BMF_OK && sound.frame_count == 6 && bmf_memcmp(sound.samples, expected, sizeof expected) == 0,
              __FILE__, __LINE__, "float32: scale, clamp, NaN 0, infinities, rounding half away from zero");
    f.extensible = 1;
    err = wav_test_decode(&f, &sound);
    bmf_check(t, err == BMF_OK && bmf_memcmp(sound.samples, expected, sizeof expected) == 0, __FILE__, __LINE__, "extensible float32");
}

// ---------------------------------------------------------------- wav.resample
static i16 wav_test_pcm[400000];

// Writes `frames` of amplitude * sin(2 pi hz n / rate) (+ offset) as PCM16 (both channels alike).
static void wav_test_sine(i32 frames, i32 channels, u32 rate, f32 hz, f32 amplitude, f32 offset) {
    for (i32 n = 0; n < frames; n++) {
        // Phase reduced exactly in integers, so long sounds stay accurate in f32.
        f32 phase = (f32)(((i64)n * (i64)(hz * 1000.0f)) % ((i64)rate * 1000)) / ((f32)rate * 1000.0f);
        f32 v = offset + amplitude * bmf_sinf(BMF_TAU * phase);
        i32 s = (i32)bmf_roundf(v * 32768.0f);
        for (i32 c = 0; c < channels; c++) wav_test_pcm[n * channels + c] = (i16)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
    }
}

static void test_wav_resample(bmf_test* t) {
    static const u32 rates[8] = { 44100, 22050, 96000, 8000, 32000, 11025, 192000, 44101 };
    char note[600];
    i32 note_length = bmf_fmt_buf(note, (i32)sizeof note, "max error vs analytic 1 kHz sine (LSB):");
    bmf_wav_sound sound;
    for (i32 r = 0; r < 8; r++) {
        u32 rate = rates[r];
        i32 frames = (i32)(rate / 4);   // 0.25 s
        wav_test_sine(frames, 2, rate, 1000.0f, 0.5f, 0.0f);
        wav_test_desc d = { 1, 2, rate, 16, 0, wav_test_pcm, (i64)frames * 4, 0, 0, 0, 0, 0 };
        bmf_err err = wav_test_decode(&d, &sound);
        i64 expected_frames = ((i64)frames * 48000 + rate - 1) / rate;
        i32 worst = 0;
        b32 channels_equal = 1;
        i32 margin = 200;   // the kernel's reach at the ends (8 kHz: 17 source samples = 102 output frames)
        for (i32 n = margin; err == BMF_OK && n < sound.frame_count - margin; n++) {
            f32 phase = (f32)(((i64)n * 1000) % 48000) / 48000.0f;
            i32 ideal = (i32)bmf_roundf(0.5f * bmf_sinf(BMF_TAU * phase) * 32768.0f);
            i32 error = sound.samples[n * 2] - ideal;
            if (error < 0) error = -error;
            if (error > worst) worst = error;
            channels_equal &= sound.samples[n * 2] == sound.samples[n * 2 + 1];
        }
        char message[128];
        bmf_fmt_buf(message, (i32)sizeof message, "%u Hz: %li frames, max error %i LSB", rate, (i64)sound.frame_count, worst);
        bmf_check(t, err == BMF_OK && sound.frame_count == expected_frames && sound.source_rate == (i32)rate && channels_equal && worst <= 2,   // input and output rounding
                  __FILE__, __LINE__, message);
        note_length += bmf_fmt_buf(note + note_length, (i32)sizeof note - note_length, " %u:%i", rate, worst);
    }
    // DC is exact (weights sum to 1), and the bake is deterministic.
    for (i32 n = 0; n < 4410; n++) wav_test_pcm[n] = 8192;
    wav_test_desc dc = { 1, 1, 44100, 16, 0, wav_test_pcm, 4410 * 2, 0, 0, 0, 0, 0 };
    bmf_err err = wav_test_decode(&dc, &sound);
    b32 flat = err == BMF_OK;
    for (i32 n = 100; flat && n < sound.frame_count - 100; n++) flat = sound.samples[n] == 8192;
    bmf_check(t, flat, __FILE__, __LINE__, "44.1 kHz DC 8192 stays exactly 8192 away from the ends");
    static i16 first_run[4800];
    bmf_memcpy(first_run, sound.samples, (i64)sound.frame_count * 2);
    err = wav_test_decode(&dc, &sound);
    bmf_check(t, err == BMF_OK && bmf_memcmp(first_run, sound.samples, (i64)sound.frame_count * 2) == 0, __FILE__, __LINE__, "deterministic");
    // A 30 kHz tone at 96 kHz is above the 48 kHz output's band: removed, not folded to 18 kHz.
    wav_test_sine(24000, 1, 96000, 30000.0f, 0.5f, 0.0f);
    wav_test_desc alias = { 1, 1, 96000, 16, 0, wav_test_pcm, 24000 * 2, 0, 0, 0, 0, 0 };
    err = wav_test_decode(&alias, &sound);
    f64 energy = 0.0;
    i32 count = 0;
    for (i32 n = 200; err == BMF_OK && n < sound.frame_count - 200; n++, count++) energy += (f64)sound.samples[n] * sound.samples[n];
    f32 rms = count ? bmf_sqrtf((f32)(energy / count)) : 99999.0f;
    char message[128];
    bmf_fmt_buf(message, (i32)sizeof message, "30 kHz at 96 kHz: output RMS %f LSB (input RMS 11585)", (f64)rms);
    bmf_check(t, err == BMF_OK && rms < 3.66f, __FILE__, __LINE__, message);   // at least -70 dB
    note_length += bmf_fmt_buf(note + note_length, (i32)sizeof note - note_length, "; 30 kHz alias RMS %f LSB", (f64)rms);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- wav.errors
static void test_wav_errors(bmf_test* t) {
    static i16 pcm[64];
    for (i32 i = 0; i < 64; i++) pcm[i] = (i16)(i * 100);
    struct { const char* name; wav_test_desc d; bmf_err expected; } cases[] = {
        { "valid", { 1, 1, 48000, 16, 0, pcm, 128, 0, 0, 0, 0, 0 }, BMF_OK },
        { "data before fmt", { 1, 1, 48000, 16, 0, pcm, 128, 0, 0, 0, 1, 0 }, BMF_ERR_INVALID },
        { "ADPCM (format 2)", { 2, 1, 48000, 4, 1, pcm, 128, 0, 0, 0, 0, 0 }, BMF_ERR_UNSUPPORTED },
        { "PCM 8-bit", { 1, 1, 48000, 8, 0, pcm, 128, 0, 0, 0, 0, 0 }, BMF_ERR_UNSUPPORTED },
        { "PCM 24-bit", { 1, 1, 48000, 24, 0, pcm, 126, 0, 0, 0, 0, 0 }, BMF_ERR_UNSUPPORTED },
        { "float 64-bit", { 3, 1, 48000, 64, 0, pcm, 128, 0, 0, 0, 0, 0 }, BMF_ERR_UNSUPPORTED },
        { "3 channels", { 1, 3, 48000, 16, 0, pcm, 126, 0, 0, 0, 0, 0 }, BMF_ERR_UNSUPPORTED },
        { "0 channels", { 1, 0, 48000, 16, 2, pcm, 128, 0, 0, 0, 0, 0 }, BMF_ERR_INVALID },
        { "rate 999", { 1, 1, 999, 16, 0, pcm, 128, 0, 0, 0, 0, 0 }, BMF_ERR_INVALID },
        { "rate 384001", { 1, 1, 384001, 16, 0, pcm, 128, 0, 0, 0, 0, 0 }, BMF_ERR_INVALID },
        { "rate 384000", { 1, 1, 384000, 16, 0, pcm, 128, 0, 0, 0, 0, 0 }, BMF_OK },
        { "rate 1000", { 1, 1, 1000, 16, 0, pcm, 128, 0, 0, 0, 0, 0 }, BMF_OK },
        { "block align 4 for mono 16-bit", { 1, 1, 48000, 16, 4, pcm, 128, 0, 0, 0, 0, 0 }, BMF_ERR_INVALID },
        { "data of 127 bytes (half a frame)", { 1, 1, 48000, 16, 0, pcm, 127, 0, 0, 0, 0, 0 }, BMF_ERR_INVALID },
        { "no samples", { 1, 1, 48000, 16, 0, pcm, 0, 0, 0, 0, 0, 0 }, BMF_ERR_INVALID },
        { "extensible, 12 valid bits in 16", { 1, 1, 48000, 16, 0, pcm, 128, 1, 12, 0, 0, 0 }, BMF_ERR_UNSUPPORTED },
        { "extensible, ADPCM subformat", { 2, 1, 48000, 16, 0, pcm, 128, 1, 0, 0, 0, 0 }, BMF_ERR_UNSUPPORTED },
    };
    bmf_wav_sound sound;
    for (i32 c = 0; c < (i32)(sizeof cases / sizeof cases[0]); c++) {
        bmf_arena* arena = decode_test_arena();
        i64 size = wav_test_build(&cases[c].d);
        bmf_err err = bmf_wav_decode(decode_test_input(wav_test_file, size), size, arena, &sound);
        b32 clean = err == BMF_OK || (arena->used == 0 && sound.samples == 0 && sound.frame_count == 0);
        bmf_check(t, err == cases[c].expected && clean, __FILE__, __LINE__, cases[c].name);
    }
    // Byte-level damage to a valid file.
    wav_test_desc valid = { 1, 1, 48000, 16, 0, pcm, 128, 0, 0, 0, 0, 0 };
    i64 size = wav_test_build(&valid);
    struct { const char* name; i32 offset; u8 value; i64 size; bmf_err expected; } damage[] = {
        { "not RIFF", 0, 'X', 0, BMF_ERR_INVALID },
        { "not WAVE", 8, 'X', 0, BMF_ERR_INVALID },
        { "fmt chunk shorter than 16 bytes", 16, 14, 0, BMF_ERR_INVALID },
        { "data chunk past the end of the file", 40, 0xFF, 0, BMF_ERR_INVALID },
        { "file cut inside the data", -1, 0, 100, BMF_ERR_INVALID },
        { "file cut before data", -1, 0, 36, BMF_ERR_INVALID },
        { "shorter than a RIFF header", -1, 0, 11, BMF_ERR_INVALID },
        { "renamed data chunk (no data)", 36, 'x', 0, BMF_ERR_INVALID },
        { "renamed fmt chunk (no fmt)", 12, 'x', 0, BMF_ERR_INVALID },
    };
    for (i32 c = 0; c < (i32)(sizeof damage / sizeof damage[0]); c++) {
        static u8 copy[4096];
        bmf_memcpy(copy, wav_test_file, size);
        if (damage[c].offset >= 0) copy[damage[c].offset] = damage[c].value;
        i64 use = damage[c].size ? damage[c].size : size;
        bmf_check_eq_i64(t, bmf_wav_decode(decode_test_input(copy, use), use, decode_test_arena(), &sound), damage[c].expected, __FILE__, __LINE__, damage[c].name);
    }
    // An arena too small: BMF_ERR_RANGE with nothing pushed.
    static bmf_arena small;
    if (!small.base) {
        u8* base = (u8*)bmf_platform_reserve(2 * BMF_PAGE_GRANULE);
        bmf_arena_init(&small, "wav_small", base, BMF_PAGE_GRANULE);
    }
    bmf_arena_reset(&small);
    wav_test_sine(20000, 1, 44100, 440.0f, 0.5f, 0.0f);
    wav_test_desc big = { 1, 1, 44100, 16, 0, wav_test_pcm, 40000, 0, 0, 0, 0, 0 };
    size = wav_test_build(&big);
    bmf_check(t, bmf_wav_decode(wav_test_file, size, &small, &sound) == BMF_ERR_RANGE && small.used == 0 && sound.samples == 0,
              __FILE__, __LINE__, "arena too small: range, nothing pushed");
    // The output stays when temporaries are popped.
    bmf_arena* arena = decode_test_arena();
    bmf_wav_sound first, second;
    bmf_err e1 = bmf_wav_decode(wav_test_file, size, arena, &first);
    bmf_err e2 = bmf_wav_decode(wav_test_file, size, arena, &second);
    bmf_check(t, e1 == BMF_OK && e2 == BMF_OK && first.samples != second.samples && first.frame_count == second.frame_count &&
                 bmf_memcmp(first.samples, second.samples, (i64)first.frame_count * 2) == 0 && arena->used <= 2 * ((i64)first.frame_count * 2 + 64),
              __FILE__, __LINE__, "two decodes in one arena: only the two outputs remain");
}

// ---------------------------------------------------------------- wav.fuzz
static void test_wav_fuzz(bmf_test* t) {
    enum { CORPUS = 6, ITERATIONS = 100000 };
    static u8 corpus[CORPUS][512];
    static i64 corpus_size[CORPUS];
    static i16 pcm[64];
    for (i32 i = 0; i < 64; i++) pcm[i] = (i16)(i * 997);
    static const f32 floats[16] = { 0.0f, 0.1f, -0.2f, 0.3f, -0.4f, 0.5f, -0.6f, 0.7f, -0.8f, 0.9f, -1.0f, 1.5f, 0.25f, -0.25f, 0.125f, 0.0f };
    wav_test_desc descs[CORPUS] = {
        { 1, 1, 48000, 16, 0, pcm, 32, 0, 0, 0, 0, 0 },
        { 1, 2, 44100, 16, 0, pcm, 64, 0, 0, 1, 0, 0 },
        { 3, 1, 22050, 32, 0, floats, 64, 0, 0, 0, 0, 0 },
        { 3, 2, 96000, 32, 0, floats, 64, 1, 0, 0, 0, 0 },
        { 1, 1, 8000, 16, 0, pcm, 24, 1, 0, 1, 0, 0 },
        { 1, 2, 32000, 16, 0, pcm, 48, 0, 0, 0, 0, 0 },
    };
    bmf_wav_sound sound;
    i32 corpus_ok = 0;
    for (i32 c = 0; c < CORPUS; c++) {
        corpus_size[c] = wav_test_build(&descs[c]);
        bmf_memcpy(corpus[c], wav_test_file, corpus_size[c]);
        corpus_ok += bmf_wav_decode(corpus[c], corpus_size[c], decode_test_arena(), &sound) == BMF_OK;
    }
    bmf_check_eq_i64(t, corpus_ok, CORPUS, __FILE__, __LINE__, "the unmutated corpus decodes");
    static u8 buffer[512 + 64];
    u32 rng = 0x3A7Eu;
    i64 results[5] = { 0, 0, 0, 0, 0 };   // ok, invalid, unsupported, range, other
    i32 dirty = 0;
    bmf_arena* arena = decode_test_arena();
    for (i32 i = 0; i < ITERATIONS; i++) {
        i32 c = (i32)(decode_test_next(&rng) % CORPUS);
        bmf_memcpy(buffer, corpus[c], corpus_size[c]);
        i64 size = decode_test_mutate(buffer, corpus_size[c], (i64)sizeof buffer, &rng);
        bmf_arena_pop_to(arena, 0);
        bmf_err err = bmf_wav_decode(decode_test_input(buffer, size), size, arena, &sound);
        if (err != BMF_OK && (arena->used != 0 || sound.samples)) dirty++;
        results[err == BMF_OK ? 0 : err == BMF_ERR_INVALID ? 1 : err == BMF_ERR_UNSUPPORTED ? 2 : err == BMF_ERR_RANGE ? 3 : 4]++;
    }
    bmf_check_eq_i64(t, results[4], 0, __FILE__, __LINE__, "only OK, INVALID, UNSUPPORTED or RANGE");
    bmf_check_eq_i64(t, dirty, 0, __FILE__, __LINE__, "every error leaves the arena and the output clean");
    char note[200];
    bmf_fmt_buf(note, (i32)sizeof note, "%i mutated files: %li decoded, %li invalid, %li unsupported, %li range",
                (i32)ITERATIONS, results[0], results[1], results[2], results[3]);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- wav.throughput
static void test_wav_throughput(bmf_test* t) {
    wav_test_sine(44100, 2, 44100, 440.0f, 0.5f, 0.0f);
    wav_test_desc d = { 1, 2, 44100, 16, 0, wav_test_pcm, 44100 * 4, 0, 0, 0, 0, 0 };
    i64 size = wav_test_build(&d);
    bmf_wav_sound sound;
    i64 start = bmf_platform_time_ns();
    bmf_err err = bmf_wav_decode(wav_test_file, size, decode_test_arena(), &sound);
    i64 elapsed = bmf_platform_time_ns() - start;
    bmf_check(t, err == BMF_OK && sound.frame_count == 48000, __FILE__, __LINE__, "1 s stereo 44.1 kHz -> 48000 frames");
    char note[128];
    bmf_fmt_buf(note, (i32)sizeof note, "1 s of 44.1 kHz stereo resampled in %li us", elapsed / 1000);
    bmf_test_note(t, note);
}
