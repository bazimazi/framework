// test_synth.c: procedural synth tests (task 1B-21): presets bake to stable hashes (twice, from
// different arenas) and are written as WAV files for listening (out/test/sfx_<name>.wav);
// oscillator frequency, duty and noise; envelope stages; slide, jump, vibrato and repeat;
// low-pass, resonance, high-pass and sweeps.

// One 64 MiB arena for every synth test, emptied at each call.
static bmf_arena* synth_test_arena(void) {
    static u8* base;
    static bmf_arena arena;
    if (!base) {
        base = (u8*)bmf_platform_reserve(((i64)64 << 20) + BMF_PAGE_GRANULE);   // + guard granule
        bmf_arena_init(&arena, "synth test", base, (i64)64 << 20);
    }
    bmf_arena_reset(&arena);
    return &arena;
}

static bmf_sfx_desc synth_test_tone(bmf_sfx_wave wave, f32 frequency, f32 seconds) {
    bmf_sfx_desc d = { 0 };
    d.wave = wave;
    d.gain = 1.0f;
    d.sustain_level = 1.0f;
    d.sustain = seconds;
    d.frequency = frequency;
    return d;
}

static f32 synth_test_value(const bmf_mixer_sound* s, i32 n) { return (f32)s->samples[n] * (1.0f / 32767.0f); }

// Rising zero crossings in frames [first, end).
static i32 synth_test_crossings(const bmf_mixer_sound* s, i32 first, i32 end) {
    i32 count = 0;
    for (i32 n = first + 1; n < end; n++) {
        if (s->samples[n - 1] < 0 && s->samples[n] >= 0) count++;
    }
    return count;
}

static f32 synth_test_rms(const bmf_mixer_sound* s, i32 first, i32 end) {
    f64 sum = 0.0;
    for (i32 n = first; n < end; n++) {
        f64 x = (f64)synth_test_value(s, n);
        sum += x * x;
    }
    return bmf_sqrtf((f32)(sum / (f64)(end - first)));
}

static void synth_test_check_count(bmf_test* t, i32 actual, i32 low, i32 high, i32 line, const char* what) {
    char message[200];
    bmf_fmt_buf(message, (i32)sizeof message, "%s: %i, expected %i..%i", what, actual, low, high);
    bmf_check_at(t, actual >= low && actual <= high, __FILE__, line, message);
}

static void synth_test_check_range(bmf_test* t, f32 actual, f32 low, f32 high, i32 line, const char* what) {
    char message[200];
    bmf_fmt_buf(message, (i32)sizeof message, "%s: %f, expected %f..%f", what, actual, low, high);
    bmf_check_at(t, actual >= low && actual <= high, __FILE__, line, message);
}

// A 16-bit mono PCM WAV file (RIFF, 44-byte header) for listening.
static void synth_test_write_wav(const char* path, const bmf_mixer_sound* s) {
    u8 header[44];
    u32 data_bytes = (u32)s->frame_count * 2u;
    u32 values[11] = {
        0x46464952u, 36u + data_bytes, 0x45564157u,        // "RIFF", size, "WAVE"
        0x20746D66u, 16u, 1u | (1u << 16),                 // "fmt ", 16, PCM | mono
        (u32)s->sample_rate, (u32)s->sample_rate * 2u,     // rate, bytes per second
        2u | (16u << 16),                                  // block align | bits
        0x61746164u, data_bytes,                           // "data", size
    };
    bmf_memcpy(header, values, 44);
    const void* parts[2] = { header, s->samples };
    i64 sizes[2] = { 44, (i64)data_bytes };
    bmf_platform_file_write_atomic_parts(path, parts, sizes, 2);
}

// ---------------------------------------------------------------- presets

static void test_synth_presets(bmf_test* t) {
    bmf_arena* arena = synth_test_arena();
    char note[512];
    i32 note_length = bmf_fmt_buf(note, (i32)sizeof note, "hashes:");
    i64 start = bmf_platform_time_ns();
    i64 baked_frames = 0;
    for (i32 id = 0; id < BMF_SFX_PRESET_COUNT; id++) {
        const char* name = bmf_sfx_preset_name((bmf_sfx_preset_id)id);
        bmf_sfx_desc d = bmf_sfx_preset((bmf_sfx_preset_id)id);
        bmf_mixer_sound first = bmf_sfx_bake(&d, arena);
        bmf_arena_push(arena, 4096 + id * 16);   // the second bake lands at another address
        bmf_mixer_sound second = bmf_sfx_bake(&d, arena);
        baked_frames += 2 * (i64)first.frame_count;
        u64 hash = bmf_hash(first.samples, (i64)first.frame_count * 2, 0);
        char message[160];
        bmf_fmt_buf(message, (i32)sizeof message, "%s: two bakes give the same samples", name);
        bmf_check(t, first.frame_count == second.frame_count && bmf_hash(second.samples, (i64)second.frame_count * 2, 0) == hash, __FILE__, __LINE__, message);
        bmf_fmt_buf(message, (i32)sizeof message, "%s: frame count matches bmf_sfx_frame_count", name);
        bmf_check(t, first.frame_count == bmf_sfx_frame_count(&d) && first.channel_count == 1 && first.sample_rate == 48000, __FILE__, __LINE__, message);
        i32 peak = 0;
        for (i32 n = 0; n < first.frame_count; n++) {
            i32 a = first.samples[n] < 0 ? -first.samples[n] : first.samples[n];
            if (a > peak) peak = a;
        }
        bmf_fmt_buf(message, (i32)sizeof message, "%s: audible (peak %i)", name, peak);
        bmf_check(t, peak > 3000, __FILE__, __LINE__, message);
        bmf_fmt_buf(message, (i32)sizeof message, "%s: ends silent (last sample %i)", name, (i32)first.samples[first.frame_count - 1]);
        bmf_check(t, first.samples[first.frame_count - 1] == 0, __FILE__, __LINE__, message);
        char path[96];
        bmf_fmt_buf(path, (i32)sizeof path, "out/test/sfx_%s.wav", name);
        synth_test_write_wav(path, &first);
        note_length += bmf_fmt_buf(note + note_length, (i32)sizeof note - note_length, " %s %x", name, (u32)hash);
    }
    i64 elapsed = bmf_platform_time_ns() - start;
    bmf_fmt_buf(note + note_length, (i32)sizeof note - note_length, "; %.1f ms per second of sound (includes WAV writes); out/test/sfx_*.wav",
                (f64)elapsed / 1e6 / ((f64)baked_frames / 48000.0));
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- oscillators

static void test_synth_oscillators(bmf_test* t) {
    bmf_arena* arena = synth_test_arena();
    // Frequency: 440 Hz for 1 s gives 440 rising crossings for every periodic wave.
    for (i32 wave = BMF_SFX_WAVE_SQUARE; wave <= BMF_SFX_WAVE_TRIANGLE; wave++) {
        bmf_sfx_desc d = synth_test_tone((bmf_sfx_wave)wave, 440.0f, 1.0f);
        d.gain = 0.5f;
        bmf_mixer_sound s = bmf_sfx_bake(&d, arena);
        char what[64];
        bmf_fmt_buf(what, (i32)sizeof what, "wave %i: crossings in 1 s at 440 Hz", wave);
        synth_test_check_count(t, synth_test_crossings(&s, 0, s.frame_count), 439, 441, __LINE__, what);
    }
    // Sine shape: compare to the analytic sine (4x box oversampling lowers the level by sinc(f / 48000) ~ 1 - 1e-4).
    bmf_sfx_desc d = synth_test_tone(BMF_SFX_WAVE_SINE, 1000.0f, 0.1f);
    bmf_mixer_sound s = bmf_sfx_bake(&d, arena);
    f32 worst = 0.0f;
    for (i32 n = 0; n < s.frame_count; n++) {
        // The frame averages the 4 steps after it: centered at n + 2.5 / 4 steps of 1 / 192000 s.
        f32 expected = bmf_sinf(2.0f * 3.14159265f * 1000.0f * ((f32)n + 0.625f) / 48000.0f);
        f32 error = bmf_fabsf(synth_test_value(&s, n) - expected);
        if (error > worst) worst = error;
    }
    synth_test_check_range(t, worst, 0.0f, 0.003f, __LINE__, "sine vs analytic, max error");
    // Duty: the fraction of positive samples follows desc.duty.
    f32 duties[3] = { 0.125f, 0.25f, 0.75f };
    for (i32 i = 0; i < 3; i++) {
        d = synth_test_tone(BMF_SFX_WAVE_SQUARE, 100.0f, 1.0f);
        d.duty = duties[i];
        s = bmf_sfx_bake(&d, arena);
        i32 positive = 0;
        for (i32 n = 0; n < s.frame_count; n++) positive += s.samples[n] > 0;
        synth_test_check_range(t, (f32)positive / (f32)s.frame_count, duties[i] - 0.005f, duties[i] + 0.005f, __LINE__, "square duty");
    }
    // Duty sweep: 0.1 + 0.8 / s reaches 0.9 at the end.
    d = synth_test_tone(BMF_SFX_WAVE_SQUARE, 100.0f, 1.0f);
    d.duty = 0.1f;
    d.duty_sweep = 0.8f;
    s = bmf_sfx_bake(&d, arena);
    i32 early = 0, late = 0;
    for (i32 n = 0; n < 4800; n++) { early += s.samples[n] > 0; late += s.samples[s.frame_count - 4800 + n] > 0; }
    synth_test_check_range(t, (f32)early / 4800.0f, 0.10f, 0.20f, __LINE__, "duty sweep: first 0.1 s");
    synth_test_check_range(t, (f32)late / 4800.0f, 0.80f, 0.90f, __LINE__, "duty sweep: last 0.1 s");
    // Noise: zero mean, uniform RMS (1 / sqrt 3), seeded.
    d = synth_test_tone(BMF_SFX_WAVE_NOISE, 20000.0f, 1.0f);
    d.seed = 1;
    s = bmf_sfx_bake(&d, arena);
    f64 mean = 0.0;
    for (i32 n = 0; n < s.frame_count; n++) mean += (f64)synth_test_value(&s, n);
    mean /= (f64)s.frame_count;
    synth_test_check_range(t, (f32)mean, -0.02f, 0.02f, __LINE__, "noise mean");
    synth_test_check_range(t, synth_test_rms(&s, 0, s.frame_count), 0.40f, 0.60f, __LINE__, "noise RMS (box-averaged uniform noise)");
    u64 seed1 = bmf_hash(s.samples, (i64)s.frame_count * 2, 0);
    d.seed = 2;
    bmf_mixer_sound other = bmf_sfx_bake(&d, arena);
    bmf_check(t, bmf_hash(other.samples, (i64)other.frame_count * 2, 0) != seed1, __FILE__, __LINE__, "another seed gives other noise");
    // Pitched noise: at 200 Hz the value changes 400 times per second.
    d = synth_test_tone(BMF_SFX_WAVE_NOISE, 200.0f, 1.0f);
    s = bmf_sfx_bake(&d, arena);
    i32 changes = 0;
    for (i32 n = 1; n < s.frame_count; n++) {
        // A change spreads over at most 2 frames (oversampled average); count the starts of runs.
        if (s.samples[n] != s.samples[n - 1] && (n < 2 || s.samples[n - 1] == s.samples[n - 2])) changes++;
    }
    synth_test_check_count(t, changes, 395, 401, __LINE__, "pitched noise: value changes per second at 200 Hz");
}

// ---------------------------------------------------------------- envelope

static void test_synth_envelope(bmf_test* t) {
    bmf_sfx_desc d = synth_test_tone(BMF_SFX_WAVE_SQUARE, 100.0f, 0.1f);
    d.attack = 0.01f;
    d.decay = 0.02f;
    d.sustain_level = 0.5f;
    d.release = 0.05f;
    synth_envelope e = synth_envelope_make(&d);
    bmf_check(t, e.attack == 480 && e.decay == 960 && e.sustain == 4800 && e.release == 2400, __FILE__, __LINE__, "stages round to whole frames");
    bmf_check_eq_i64(t, bmf_sfx_frame_count(&d), 480 + 960 + 4800 + 2400, __FILE__, __LINE__, "frame count is the sum of the stages");
    bmf_check(t, synth_envelope_level(&e, 0) == 0.0f && synth_envelope_level(&e, 240) == 0.5f, __FILE__, __LINE__, "attack rises from 0");
    bmf_check(t, synth_envelope_level(&e, 480) == 1.0f && synth_envelope_level(&e, 480 + 480) == 0.75f, __FILE__, __LINE__, "decay falls from 1 toward the sustain level");
    bmf_check(t, synth_envelope_level(&e, 1440) == 0.5f && synth_envelope_level(&e, 1440 + 4799) == 0.5f, __FILE__, __LINE__, "sustain holds");
    i32 last = 1440 + 4800 + 2399;
    bmf_check(t, synth_envelope_level(&e, last) == 0.0f && synth_envelope_level(&e, last - 1200) > 0.24f && synth_envelope_level(&e, last - 1200) < 0.26f, __FILE__, __LINE__, "release reaches 0 on the last frame");
    // Baked: the square's level follows the envelope (gain 1).
    bmf_arena* arena = synth_test_arena();
    bmf_mixer_sound s = bmf_sfx_bake(&d, arena);
    f32 sustain_peak = 0.0f;
    for (i32 n = 2000; n < 6000; n++) if (bmf_fabsf(synth_test_value(&s, n)) > sustain_peak) sustain_peak = bmf_fabsf(synth_test_value(&s, n));
    synth_test_check_range(t, sustain_peak, 0.49f, 0.51f, __LINE__, "sustain level 0.5 in the baked sound");
    bmf_check(t, s.samples[0] == 0 && s.samples[s.frame_count - 1] == 0, __FILE__, __LINE__, "the baked sound starts and ends at 0");
}

// ---------------------------------------------------------------- pitch

static void test_synth_pitch(bmf_test* t) {
    bmf_arena* arena = synth_test_arena();
    // Slide 1 octave/s from 220 Hz: about 220 * 2^0.05 * 0.1 = 23 crossings in the first 0.1 s, 220 * 2^0.95 * 0.1 = 42 in the last.
    bmf_sfx_desc d = synth_test_tone(BMF_SFX_WAVE_SINE, 220.0f, 1.0f);
    d.slide = 1.0f;
    bmf_mixer_sound s = bmf_sfx_bake(&d, arena);
    synth_test_check_count(t, synth_test_crossings(&s, 0, 4800), 22, 24, __LINE__, "slide: crossings in the first 0.1 s");
    synth_test_check_count(t, synth_test_crossings(&s, 43200, 48000), 41, 43, __LINE__, "slide: crossings in the last 0.1 s");
    // Delta slide 2 octaves/s^2 from rest: 1 octave after 1 s, 0.25 after 0.5 s.
    d.slide = 0.0f;
    d.delta_slide = 2.0f;
    s = bmf_sfx_bake(&d, arena);
    synth_test_check_count(t, synth_test_crossings(&s, 43200, 48000), 40, 42, __LINE__, "delta slide: crossings in the last 0.1 s (about 41.1)");
    // Jump +12 semitones at 0.5 s: 440 Hz after it.
    d.delta_slide = 0.0f;
    d.jump = 12.0f;
    d.jump_time = 0.5f;
    s = bmf_sfx_bake(&d, arena);
    synth_test_check_count(t, synth_test_crossings(&s, 0, 24000), 109, 111, __LINE__, "jump: 220 Hz before");
    synth_test_check_count(t, synth_test_crossings(&s, 24000, 48000), 219, 221, __LINE__, "jump: 440 Hz after");
    // Vibrato 6 semitones at 1 Hz: the first half second is sharp, the second flat.
    d.jump = 0.0f;
    d.vibrato_depth = 6.0f;
    d.vibrato_rate = 1.0f;
    s = bmf_sfx_bake(&d, arena);
    i32 sharp = synth_test_crossings(&s, 0, 24000), flat = synth_test_crossings(&s, 24000, 48000);
    synth_test_check_count(t, sharp, 128, 146, __LINE__, "vibrato: sharp half (about 137)");
    synth_test_check_count(t, flat, 80, 98, __LINE__, "vibrato: flat half (about 89)");
    // Repeat 0.25 s with slide 4 octaves/s: every period sweeps 220..440 Hz, 220 / (4 ln 2) = 79.3 cycles.
    d = synth_test_tone(BMF_SFX_WAVE_SINE, 220.0f, 1.0f);
    d.slide = 4.0f;
    d.repeat = 0.25f;
    s = bmf_sfx_bake(&d, arena);
    i32 period0 = synth_test_crossings(&s, 0, 12000), period2 = synth_test_crossings(&s, 24000, 36000);
    bmf_check(t, period0 >= 78 && period0 <= 80 && period2 >= period0 - 1 && period2 <= period0 + 1, __FILE__, __LINE__, "repeat: the same sweep every period");
    f32 largest_step = 0.0f;
    for (i32 n = 1; n < s.frame_count; n++) {
        f32 step = bmf_fabsf(synth_test_value(&s, n) - synth_test_value(&s, n - 1));
        if (step > largest_step) largest_step = step;
    }
    synth_test_check_range(t, largest_step, 0.0f, 6.2832f * 440.0f / 48000.0f * 1.02f, __LINE__, "repeat: the phase continues (max sample step of a 440 Hz sine)");
    // The frequency clamp: a slide far below 20 Hz stays at 20 Hz.
    d = synth_test_tone(BMF_SFX_WAVE_SINE, 40.0f, 1.0f);
    d.slide = -40.0f;
    s = bmf_sfx_bake(&d, arena);
    synth_test_check_count(t, synth_test_crossings(&s, 24000, 48000), 9, 11, __LINE__, "frequency clamps at 20 Hz");
}

// ---------------------------------------------------------------- filters

static void test_synth_filters(bmf_test* t) {
    bmf_arena* arena = synth_test_arena();
    bmf_sfx_desc d = synth_test_tone(BMF_SFX_WAVE_SINE, 8000.0f, 0.5f);
    d.gain = 0.5f;
    bmf_mixer_sound s = bmf_sfx_bake(&d, arena);
    f32 dry = synth_test_rms(&s, 4800, 24000);
    d.lowpass = 500.0f;
    s = bmf_sfx_bake(&d, arena);
    f32 cut = synth_test_rms(&s, 4800, 24000);
    synth_test_check_range(t, cut / dry, 0.0f, 0.01f, __LINE__, "low-pass 500 Hz on 8 kHz (two-pole: 4 octaves = about -48 dB)");
    d = synth_test_tone(BMF_SFX_WAVE_SINE, 200.0f, 0.5f);
    d.gain = 0.5f;
    s = bmf_sfx_bake(&d, arena);
    dry = synth_test_rms(&s, 4800, 24000);
    d.lowpass = 5000.0f;
    s = bmf_sfx_bake(&d, arena);
    synth_test_check_range(t, synth_test_rms(&s, 4800, 24000) / dry, 0.98f, 1.01f, __LINE__, "low-pass 5 kHz passes 200 Hz");
    // Resonance: a sine at the cutoff is boosted (about 1 / damping).
    d.lowpass = 200.0f;
    d.lowpass_resonance = 0.8f;
    d.gain = 0.2f;
    s = bmf_sfx_bake(&d, arena);
    synth_test_check_range(t, synth_test_rms(&s, 4800, 24000) / (dry * 0.4f), 2.5f, 4.5f, __LINE__, "resonance 0.8 boosts the cutoff frequency");
    // High-pass 2 kHz on 100 Hz: one pole, 4.3 octaves = about -26 dB.
    d = synth_test_tone(BMF_SFX_WAVE_SINE, 100.0f, 0.5f);
    d.gain = 0.5f;
    s = bmf_sfx_bake(&d, arena);
    dry = synth_test_rms(&s, 4800, 24000);
    d.highpass = 2000.0f;
    s = bmf_sfx_bake(&d, arena);
    synth_test_check_range(t, synth_test_rms(&s, 4800, 24000) / dry, 0.03f, 0.07f, __LINE__, "high-pass 2 kHz on 100 Hz");
    // Sweeps: a low-pass opening from 100 Hz at 6 octaves/s lets more noise through at the end;
    // a high-pass rising from 50 Hz removes more of a 400 Hz tone at the end.
    d = synth_test_tone(BMF_SFX_WAVE_NOISE, 20000.0f, 1.0f);
    d.gain = 0.5f;
    d.lowpass = 100.0f;
    d.lowpass_sweep = 6.0f;
    s = bmf_sfx_bake(&d, arena);
    bmf_check(t, synth_test_rms(&s, 43200, 48000) > 4.0f * synth_test_rms(&s, 0, 4800), __FILE__, __LINE__, "low-pass sweep opens");
    d = synth_test_tone(BMF_SFX_WAVE_SINE, 400.0f, 1.0f);
    d.gain = 0.5f;
    d.highpass = 50.0f;
    d.highpass_sweep = 6.0f;
    s = bmf_sfx_bake(&d, arena);
    bmf_check(t, synth_test_rms(&s, 43200, 48000) < 0.25f * synth_test_rms(&s, 2400, 7200), __FILE__, __LINE__, "high-pass sweep closes");
}

// ---------------------------------------------------------------- curves and band-pass (task B-05)

// Envelope curves: curve 0 is the straight stage bit for bit; a curved stage follows
// (1 - 2^(-k u)) / (1 - 2^(-k)), ends exactly at its target, and keeps the stage lengths.
static void test_synth_curves(bmf_test* t) {
    bmf_sfx_desc d = synth_test_tone(BMF_SFX_WAVE_SQUARE, 100.0f, 0.1f);
    d.attack = 0.01f;
    d.decay = 0.02f;
    d.sustain_level = 0.5f;
    d.release = 0.05f;
    synth_envelope straight = synth_envelope_make(&d);
    i32 total = synth_envelope_frames(&straight);
    i32 same = 1;
    for (i32 n = 0; n < total; n++) {   // the old formulas, written out
        f32 old;
        i32 m = n;
        if (m < 480) old = (f32)m / 480.0f;
        else if ((m -= 480) < 960) old = 1.0f + (0.5f - 1.0f) * ((f32)m / 960.0f);
        else if ((m -= 960) < 4800) old = 0.5f;
        else { m -= 4800; old = 0.5f * (1.0f - (f32)(m + 1) / 2400.0f); }
        if (bmf_f32_bits(synth_envelope_level(&straight, n)) != bmf_f32_bits(old)) same = 0;
    }
    bmf_check(t, same, __FILE__, __LINE__, "curves 0: every level bit for bit the straight stages'");

    d.attack_curve = -6.0f;
    d.decay_curve = 8.0f;
    d.release_curve = 13.2877f;   // log2(10000): -80 dB
    synth_envelope e = synth_envelope_make(&d);
    bmf_check_eq_i64(t, bmf_sfx_frame_count(&d), total, __FILE__, __LINE__, "curves keep the stage lengths");
    f32 attack_half = synth_envelope_level(&e, 240);
    f32 expected = (1.0f - bmf_exp2f(3.0f)) / (1.0f - bmf_exp2f(6.0f));   // u 0.5, k -6
    synth_test_check_range(t, attack_half, expected - 1e-6f, expected + 1e-6f, __LINE__, "attack -6 at half: (1 - 2^3) / (1 - 2^6)");
    bmf_check(t, synth_envelope_level(&e, 0) == 0.0f && attack_half < 0.12f && synth_envelope_level(&e, 480) == 1.0f, __FILE__, __LINE__,
              "a negative attack curve rises late, from 0 to 1");
    f32 decay_quarter = synth_envelope_level(&e, 480 + 240);   // u 0.25, k 8: (1 - 2^-2) / (1 - 2^-8) of the way down
    f32 decay_expected = 1.0f + (0.5f - 1.0f) * ((1.0f - bmf_exp2f(-2.0f)) / (1.0f - bmf_exp2f(-8.0f)));
    synth_test_check_range(t, decay_quarter, decay_expected - 1e-6f, decay_expected + 1e-6f, __LINE__, "decay 8 at a quarter");
    bmf_check(t, synth_envelope_level(&e, 1440) == 0.5f, __FILE__, __LINE__, "the decay lands on the sustain level");
    i32 release_first = 1440 + 4800, last = release_first + 2399;
    bmf_check(t, synth_envelope_level(&e, last) == 0.0f, __FILE__, __LINE__, "a curved release still reaches exactly 0 on its last frame");
    // The release as an exponential ramp: -20 dB (level 0.05 of 0.5) after about a quarter, -40 dB after half.
    f32 quarter = synth_envelope_level(&e, release_first + 600) / 0.5f, half = synth_envelope_level(&e, release_first + 1200) / 0.5f;
    synth_test_check_range(t, quarter, 0.095f, 0.105f, __LINE__, "release 13.3 at a quarter: 2^(-3.32) = -20 dB");
    synth_test_check_range(t, half, 0.0095f, 0.0105f, __LINE__, "release 13.3 at half: 2^(-6.64) = -40 dB");
    // Baked: a square at gain 1 follows the curved release.
    bmf_arena* arena = synth_test_arena();
    bmf_mixer_sound s = bmf_sfx_bake(&d, arena);
    f32 peak = 0.0f;
    for (i32 n = release_first + 1195; n < release_first + 1205; n++) if (bmf_fabsf(synth_test_value(&s, n)) > peak) peak = bmf_fabsf(synth_test_value(&s, n));
    synth_test_check_range(t, peak, 0.0048f, 0.0054f, __LINE__, "baked: the square at half the release is about 0.5 x 0.0102");
    bmf_check(t, s.samples[s.frame_count - 1] == 0, __FILE__, __LINE__, "baked: ends at 0");
}

// Band-pass: unity at the center, the RBJ band-pass's attenuation off it (Q 1: 4 x the center
// is -11.8 dB; Q 4: 2 x is -15.7 dB), below the center too, and a sweep moving the band.
static void test_synth_bandpass(bmf_test* t) {
    bmf_arena* arena = synth_test_arena();
    struct { f32 tone, center, q, low, high; const char* what; } cases[5] = {
        { 1000.0f, 1000.0f, 0.0f, 0.95f, 1.03f, "a sine at the center passes (Q 0 = 1)" },
        { 4000.0f, 1000.0f, 1.0f, 0.22f, 0.30f, "4 x the center at Q 1: about 0.258" },
        { 250.0f, 1000.0f, 1.0f, 0.22f, 0.30f, "a quarter of the center at Q 1: about 0.258" },
        { 2000.0f, 1000.0f, 4.0f, 0.14f, 0.19f, "2 x the center at Q 4: about 0.164" },
        { 1000.0f, 1000.0f, 4.0f, 0.95f, 1.03f, "the center at Q 4 passes" },
    };
    for (i32 c = 0; c < 5; c++) {
        bmf_sfx_desc d = synth_test_tone(BMF_SFX_WAVE_SINE, cases[c].tone, 0.5f);
        d.gain = 0.5f;
        bmf_mixer_sound s = bmf_sfx_bake(&d, arena);
        f32 dry = synth_test_rms(&s, 4800, 24000);
        d.bandpass = cases[c].center;
        d.bandpass_q = cases[c].q;
        s = bmf_sfx_bake(&d, arena);
        synth_test_check_range(t, synth_test_rms(&s, 4800, 24000) / dry, cases[c].low, cases[c].high, __LINE__, cases[c].what);
    }
    // A band rising from 200 Hz at 4 octaves per second: a 3.2 kHz tone grows louder toward its end.
    bmf_sfx_desc d = synth_test_tone(BMF_SFX_WAVE_SINE, 3200.0f, 1.0f);
    d.gain = 0.5f;
    d.bandpass = 200.0f;
    d.bandpass_sweep = 4.0f;
    d.bandpass_q = 2.0f;
    bmf_mixer_sound s = bmf_sfx_bake(&d, arena);
    bmf_check(t, synth_test_rms(&s, 43200, 48000) > 8.0f * synth_test_rms(&s, 2400, 7200), __FILE__, __LINE__, "the band-pass sweep reaches the tone");
    // Broadband noise: a band ten times narrower passes about a tenth of the power (Q 10 against
    // Q 1 at 1 kHz: RMS ratio near sqrt(0.1) = 0.32).
    d = synth_test_tone(BMF_SFX_WAVE_NOISE, 20000.0f, 1.0f);
    d.bandpass = 1000.0f;
    d.bandpass_q = 1.0f;
    s = bmf_sfx_bake(&d, arena);
    f32 wide = synth_test_rms(&s, 4800, 48000);
    d.bandpass_q = 10.0f;
    s = bmf_sfx_bake(&d, arena);
    synth_test_check_range(t, synth_test_rms(&s, 4800, 48000) / wide, 0.26f, 0.39f, __LINE__, "noise: a Q 10 band against Q 1 at 1 kHz");
}
