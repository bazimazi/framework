// synth.c: the procedural sound synthesizer (task 1B-21). See synth.h for the model and
// src/audio/README.md for numbers and limits.

// ---------------------------------------------------------------- presets
// Parameter sets chosen by ear for this synth (physical units, see synth.h).

static const char* const SYNTH_PRESET_NAMES[BMF_SFX_PRESET_COUNT] = {
    "jump", "coin", "hit", "explosion", "power_up", "blip", "laser", "bounce",
};

bmf_sfx_desc bmf_sfx_preset(bmf_sfx_preset_id id) {
    BMF_ASSERT(id >= 0 && id < BMF_SFX_PRESET_COUNT && "bmf_sfx_preset: unknown preset id");
    bmf_sfx_desc d = { 0 };
    switch (id) {
    case BMF_SFX_PRESET_JUMP:        // a short square chirp rising about an octave
        d.wave = BMF_SFX_WAVE_SQUARE; d.gain = 0.45f; d.duty = 0.5f;
        d.sustain_level = 1.0f; d.sustain = 0.06f; d.release = 0.16f;
        d.frequency = 280.0f; d.slide = 3.0f;
        d.lowpass = 5000.0f;
        break;
    case BMF_SFX_PRESET_COIN:        // two square notes a fourth apart (B5, E6)
        d.wave = BMF_SFX_WAVE_SQUARE; d.gain = 0.4f; d.duty = 0.5f;
        d.sustain_level = 1.0f; d.sustain = 0.09f; d.release = 0.3f;
        d.frequency = 987.77f; d.jump = 5.0f; d.jump_time = 0.07f;
        break;
    case BMF_SFX_PRESET_HIT:         // a falling noise burst
        d.wave = BMF_SFX_WAVE_NOISE; d.gain = 0.6f; d.seed = 7u;
        d.sustain_level = 1.0f; d.sustain = 0.02f; d.release = 0.16f;
        d.frequency = 1600.0f; d.slide = -3.0f;
        d.lowpass = 5000.0f;
        break;
    case BMF_SFX_PRESET_EXPLOSION:   // low noise with a closing low-pass and a long tail
        d.wave = BMF_SFX_WAVE_NOISE; d.gain = 0.8f; d.seed = 3u;
        d.attack = 0.005f; d.sustain_level = 1.0f; d.sustain = 0.12f; d.release = 0.9f;
        d.frequency = 220.0f; d.slide = -0.8f;
        d.lowpass = 3000.0f; d.lowpass_sweep = -1.8f; d.lowpass_resonance = 0.2f;
        break;
    case BMF_SFX_PRESET_POWER_UP:    // a rising square sweep restarted every 90 ms, with vibrato
        d.wave = BMF_SFX_WAVE_SQUARE; d.gain = 0.35f; d.duty = 0.3f; d.duty_sweep = 1.5f;
        d.sustain_level = 1.0f; d.sustain = 0.35f; d.release = 0.25f;
        d.frequency = 330.0f; d.slide = 6.0f; d.repeat = 0.09f;
        d.vibrato_depth = 0.3f; d.vibrato_rate = 14.0f;
        break;
    case BMF_SFX_PRESET_BLIP:        // a very short high square (menus)
        d.wave = BMF_SFX_WAVE_SQUARE; d.gain = 0.35f; d.duty = 0.5f;
        d.sustain_level = 1.0f; d.sustain = 0.035f; d.release = 0.03f;
        d.frequency = 1320.0f;
        d.highpass = 300.0f;
        break;
    case BMF_SFX_PRESET_LASER:       // a fast falling saw that slows its fall
        d.wave = BMF_SFX_WAVE_SAW; d.gain = 0.35f;
        d.sustain_level = 1.0f; d.sustain = 0.05f; d.release = 0.18f;
        d.frequency = 1500.0f; d.slide = -9.0f; d.delta_slide = 30.0f;
        d.lowpass = 8000.0f;
        break;
    case BMF_SFX_PRESET_BOUNCE:      // a rising sine with a wide fast vibrato ("boing")
        d.wave = BMF_SFX_WAVE_SINE; d.gain = 0.6f;
        d.attack = 0.003f; d.sustain_level = 1.0f; d.sustain = 0.08f; d.release = 0.22f;
        d.frequency = 200.0f; d.slide = 1.6f;
        d.vibrato_depth = 1.5f; d.vibrato_rate = 18.0f;
        break;
    default:
        break;
    }
    return d;
}

const char* bmf_sfx_preset_name(bmf_sfx_preset_id id) {
    BMF_ASSERT(id >= 0 && id < BMF_SFX_PRESET_COUNT && "bmf_sfx_preset_name: unknown preset id");
    return SYNTH_PRESET_NAMES[id];
}

// ---------------------------------------------------------------- checks

// Debug check of one field (BMF_ASSERT semantics: nothing in release). `what` names the field.
static void synth_check_range(f32 value, f32 low, f32 high, i32 line, const char* what) {
#if BMF_DEBUG
    if (!(value >= low && value <= high)) bmf_assert_fail(__FILE__, line, what);
#else
    (void)value; (void)low; (void)high; (void)line; (void)what;
#endif
}

static void synth_check(const bmf_sfx_desc* d) {
    BMF_ASSERT(d->wave >= 0 && d->wave < BMF_SFX_WAVE_COUNT && "bmf_sfx: desc.wave is not a bmf_sfx_wave");
    synth_check_range(d->gain, 0.0f, 1.0f, __LINE__, "bmf_sfx: desc.gain must be 0..1");
    synth_check_range(d->attack, 0.0f, 5.0f, __LINE__, "bmf_sfx: desc.attack must be 0..5 s");
    synth_check_range(d->decay, 0.0f, 5.0f, __LINE__, "bmf_sfx: desc.decay must be 0..5 s");
    synth_check_range(d->sustain_level, 0.0f, 1.0f, __LINE__, "bmf_sfx: desc.sustain_level must be 0..1");
    synth_check_range(d->sustain, 0.0f, 5.0f, __LINE__, "bmf_sfx: desc.sustain must be 0..5 s");
    synth_check_range(d->release, 0.0f, 5.0f, __LINE__, "bmf_sfx: desc.release must be 0..5 s");
    synth_check_range(d->frequency, 20.0f, 20000.0f, __LINE__, "bmf_sfx: desc.frequency must be 20..20000 Hz");
    synth_check_range(d->slide, -50.0f, 50.0f, __LINE__, "bmf_sfx: desc.slide must be -50..50 octaves/s");
    synth_check_range(d->delta_slide, -500.0f, 500.0f, __LINE__, "bmf_sfx: desc.delta_slide must be -500..500 octaves/s^2");
    synth_check_range(d->jump, -48.0f, 48.0f, __LINE__, "bmf_sfx: desc.jump must be -48..48 semitones");
    synth_check_range(d->jump_time, 0.0f, 5.0f, __LINE__, "bmf_sfx: desc.jump_time must be 0..5 s");
    synth_check_range(d->vibrato_depth, 0.0f, 12.0f, __LINE__, "bmf_sfx: desc.vibrato_depth must be 0..12 semitones");
    synth_check_range(d->vibrato_rate, 0.0f, 100.0f, __LINE__, "bmf_sfx: desc.vibrato_rate must be 0..100 Hz");
    synth_check_range(d->duty, 0.0f, 1.0f, __LINE__, "bmf_sfx: desc.duty must be 0..1");
    synth_check_range(d->duty_sweep, -10.0f, 10.0f, __LINE__, "bmf_sfx: desc.duty_sweep must be -10..10 per second");
    synth_check_range(d->lowpass, 0.0f, 20000.0f, __LINE__, "bmf_sfx: desc.lowpass must be 0 (off) or up to 20000 Hz");
    synth_check_range(d->lowpass_sweep, -50.0f, 50.0f, __LINE__, "bmf_sfx: desc.lowpass_sweep must be -50..50 octaves/s");
    synth_check_range(d->lowpass_resonance, 0.0f, 0.95f, __LINE__, "bmf_sfx: desc.lowpass_resonance must be 0..0.95");
    synth_check_range(d->highpass, 0.0f, 20000.0f, __LINE__, "bmf_sfx: desc.highpass must be 0 (off) or up to 20000 Hz");
    synth_check_range(d->highpass_sweep, -50.0f, 50.0f, __LINE__, "bmf_sfx: desc.highpass_sweep must be -50..50 octaves/s");
    BMF_ASSERT((d->repeat == 0.0f || (d->repeat >= 0.01f && d->repeat <= 5.0f)) && "bmf_sfx: desc.repeat must be 0 (off) or 0.01..5 s");
    synth_check_range(d->attack_curve, -20.0f, 20.0f, __LINE__, "bmf_sfx: desc.attack_curve must be -20..20 halvings");
    synth_check_range(d->decay_curve, -20.0f, 20.0f, __LINE__, "bmf_sfx: desc.decay_curve must be -20..20 halvings");
    synth_check_range(d->release_curve, -20.0f, 20.0f, __LINE__, "bmf_sfx: desc.release_curve must be -20..20 halvings");
    synth_check_range(d->bandpass, 0.0f, 20000.0f, __LINE__, "bmf_sfx: desc.bandpass must be 0 (off) or up to 20000 Hz");
    synth_check_range(d->bandpass_sweep, -50.0f, 50.0f, __LINE__, "bmf_sfx: desc.bandpass_sweep must be -50..50 octaves/s");
    BMF_ASSERT((d->bandpass_q == 0.0f || (d->bandpass_q >= 1.0f && d->bandpass_q <= 20.0f)) && "bmf_sfx: desc.bandpass_q must be 0 (= 1) or 1..20");
}

// ---------------------------------------------------------------- envelope

typedef struct synth_envelope {
    i32 attack, decay, sustain, release;   // frames per stage
    f32 sustain_level;
    f32 attack_curve, decay_curve, release_curve;   // halvings (task B-05); 0 = straight
} synth_envelope;

static i32 synth_frames(f32 seconds) { return bmf_f32_to_i32(seconds * (f32)BMF_SFX_SAMPLE_RATE + 0.5f); }

static synth_envelope synth_envelope_make(const bmf_sfx_desc* d) {
    synth_envelope e;
    e.attack = synth_frames(d->attack);
    e.decay = synth_frames(d->decay);
    e.sustain = synth_frames(d->sustain);
    e.release = synth_frames(d->release);
    e.sustain_level = d->sustain_level;
    e.attack_curve = d->attack_curve;
    e.decay_curve = d->decay_curve;
    e.release_curve = d->release_curve;
    return e;
}

// The part of a stage's change made at fraction u (0..1) of it (task B-05): u itself for a
// straight stage (curve 0: the same operations as before curves existed), else the exponential
// (1 - 2^(-curve u)) / (1 - 2^(-curve)), which is 0 at u = 0 and exactly 1 at u = 1.
static f32 synth_curve(f32 u, f32 curve) {
    if (curve == 0.0f) return u;
    return (1.0f - bmf_exp2f(-curve * u)) / (1.0f - bmf_exp2f(-curve));
}

static i32 synth_envelope_frames(const synth_envelope* e) {
    i32 total = e->attack + e->decay + e->sustain + e->release;
    return total > 0 ? total : 1;
}

// Level at frame n: attack rises from 0 (frame 0) toward 1, decay falls from 1 toward the
// sustain level, sustain holds it, release falls to exactly 0 on its last frame.
// Each stage follows its curve (synth_curve; straight when 0).
static f32 synth_envelope_level(const synth_envelope* e, i32 n) {
    if (n < e->attack) return synth_curve((f32)n / (f32)e->attack, e->attack_curve);
    n -= e->attack;
    if (n < e->decay) return 1.0f + (e->sustain_level - 1.0f) * synth_curve((f32)n / (f32)e->decay, e->decay_curve);
    n -= e->decay;
    if (n < e->sustain) return e->sustain_level;
    n -= e->sustain;
    if (n < e->release) return e->sustain_level * (1.0f - synth_curve((f32)(n + 1) / (f32)e->release, e->release_curve));
    return e->attack + e->decay + e->sustain + e->release == 0 ? e->sustain_level : 0.0f;
}

i32 bmf_sfx_frame_count(const bmf_sfx_desc* desc) {
    synth_check(desc);
    synth_envelope e = synth_envelope_make(desc);
    return synth_envelope_frames(&e);
}

// ---------------------------------------------------------------- bake

// Noise: xorshift32 (Marsaglia), mapped to [-1, 1).
static f32 synth_noise_next(u32* state) {
    u32 x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return (f32)(x >> 8) * (1.0f / 8388608.0f) - 1.0f;
}

static f32 synth_clamp_frequency(f32 hz) { return bmf_clampf(hz, 20.0f, 20000.0f); }

bmf_mixer_sound bmf_sfx_bake(const bmf_sfx_desc* desc, bmf_arena* arena) {
    synth_check(desc);
    const bmf_sfx_desc d = *desc;
    synth_envelope envelope = synth_envelope_make(&d);
    i32 frame_count = synth_envelope_frames(&envelope);
    i16* samples = (i16*)bmf_arena_push(arena, (i64)frame_count * (i64)sizeof(i16));

    const f32 rate = (f32)BMF_SFX_SAMPLE_RATE;
    const f64 oversampled_rate = (f64)BMF_SFX_SAMPLE_RATE * (f64)BMF_SFX_OVERSAMPLE;
    const f32 pi = 3.14159265358979f;
    i32 repeat_frames = d.repeat > 0.0f ? synth_frames(d.repeat) : 0;
    f32 duty_start = d.duty > 0.0f ? d.duty : 0.5f;
    // Damping of the state-variable low-pass: 1.414 (flat) at resonance 0, down to 0.07 at 0.95.
    f32 damping = 1.41421356f * (1.0f - d.lowpass_resonance);
    if (damping < 0.07f) damping = 0.07f;

    f64 phase = 0.0;                 // oscillator phase in cycles, [0, 1)
    u32 noise_state = d.seed * 2654435761u + 0x9E3779B9u;
    if (noise_state == 0) noise_state = 1;
    f32 noise_value = synth_noise_next(&noise_state);
    f32 low = 0.0f, band = 0.0f;     // low-pass state
    f32 high_out = 0.0f, high_in = 0.0f;   // high-pass state (previous output and input)
    // Band-pass (task B-05): a second state-variable filter with damping 1 / q; its band output
    // times the damping has gain 1 at the center (the RBJ constant-peak band-pass, WebAudio's).
    f32 bandpass_damping = 1.0f / (d.bandpass_q > 0.0f ? d.bandpass_q : 1.0f);
    f32 band_low = 0.0f, band_band = 0.0f;   // band-pass state

    for (i32 n = 0; n < frame_count; n++) {
        f32 t_total = (f32)n / rate;
        i32 n_local = repeat_frames > 0 ? n % repeat_frames : n;
        f32 t = (f32)n_local / rate;

        // Per-frame parameters (constant over the frame's oversampled steps).
        f32 octaves = d.slide * t + 0.5f * d.delta_slide * t * t;
        if (d.jump != 0.0f && t >= d.jump_time) octaves += d.jump * (1.0f / 12.0f);
        if (d.vibrato_depth > 0.0f) octaves += d.vibrato_depth * (1.0f / 12.0f) * bmf_sinf(2.0f * pi * d.vibrato_rate * t_total);
        octaves = bmf_clampf(octaves, -20.0f, 20.0f);   // keeps exp2 finite; the clamp below decides
        f32 frequency = synth_clamp_frequency(d.frequency * bmf_exp2f(octaves));
        f64 phase_step = (f64)frequency / oversampled_rate;
        f32 duty = bmf_clampf(duty_start + d.duty_sweep * t, 0.01f, 0.99f);
        f32 lowpass_f = 0.0f;
        if (d.lowpass > 0.0f) {
            f32 cutoff = synth_clamp_frequency(d.lowpass * bmf_exp2f(bmf_clampf(d.lowpass_sweep * t_total, -20.0f, 20.0f)));
            lowpass_f = 2.0f * bmf_sinf(pi * cutoff / (f32)oversampled_rate);
        }
        f32 highpass_a = 1.0f;
        if (d.highpass > 0.0f) {
            f32 cutoff = synth_clamp_frequency(d.highpass * bmf_exp2f(bmf_clampf(d.highpass_sweep * t_total, -20.0f, 20.0f)));
            f32 rc = 1.0f / (2.0f * pi * cutoff);
            f32 dt = 1.0f / (f32)oversampled_rate;
            highpass_a = rc / (rc + dt);
        }
        f32 bandpass_f = 0.0f;
        if (d.bandpass > 0.0f) {
            f32 center = synth_clamp_frequency(d.bandpass * bmf_exp2f(bmf_clampf(d.bandpass_sweep * t_total, -20.0f, 20.0f)));
            bandpass_f = 2.0f * bmf_sinf(pi * center / (f32)oversampled_rate);
        }

        f32 sum = 0.0f;
        for (i32 k = 0; k < BMF_SFX_OVERSAMPLE; k++) {
            f64 previous = phase;
            phase += phase_step;
            if (phase >= 1.0) phase -= 1.0;
            f32 p = (f32)phase;
            f32 x;
            switch (d.wave) {
            case BMF_SFX_WAVE_SQUARE: x = p < duty ? 1.0f : -1.0f; break;
            case BMF_SFX_WAVE_SAW: x = 2.0f * p - 1.0f; break;
            case BMF_SFX_WAVE_SINE: x = bmf_sinf(2.0f * pi * p); break;
            case BMF_SFX_WAVE_TRIANGLE: x = 1.0f - 4.0f * bmf_fabsf(p - 0.5f); break;
            default:   // noise: a new value at every half cycle
                if (phase < previous || (previous < 0.5 && phase >= 0.5)) noise_value = synth_noise_next(&noise_state);
                x = noise_value;
                break;
            }
            if (d.lowpass > 0.0f) {   // Chamberlin state-variable filter, low-pass output
                low += lowpass_f * band;
                f32 high = x - low - damping * band;
                band += lowpass_f * high;
                x = low;
            }
            if (d.highpass > 0.0f) {  // one-pole RC high-pass
                high_out = highpass_a * (high_out + x - high_in);
                high_in = x;
                x = high_out;
            }
            if (d.bandpass > 0.0f) {  // Chamberlin state-variable filter, band output at unity peak
                band_low += bandpass_f * band_band;
                f32 high = x - band_low - bandpass_damping * band_band;
                band_band += bandpass_f * high;
                x = band_band * bandpass_damping;
            }
            sum += x;
        }
        f32 value = sum * (1.0f / (f32)BMF_SFX_OVERSAMPLE) * synth_envelope_level(&envelope, n) * d.gain;
        value = bmf_clampf(value, -1.0f, 1.0f);
        f32 scaled = value * 32767.0f;
        samples[n] = (i16)bmf_f32_to_i32(scaled + (scaled >= 0.0f ? 0.5f : -0.5f));
    }

    bmf_mixer_sound sound = { samples, frame_count, 1, BMF_SFX_SAMPLE_RATE, 0 };
    return sound;
}
