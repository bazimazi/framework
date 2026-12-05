// games/infinitebounce/ib_audio.c: sound and music (task 1B-51 stage E; port of src/audio/audio.ts).
// Included by game.c after the state.
//
// The original synthesizes every sound live with WebAudio: oscillators with exponential gain
// ramps, saw sweeps, band-passed noise, a compressor. Here every sound is a bmf_sfx_desc baked
// once in init (ib_audio_bind) and played from tick with bmf_sfx_play_ex (presentation only: plays
// are never read back). Mapping, by numbers:
// - tone(freq, dur, wave, gain): that wave at freq, attack 3 ms, then a two-segment linear decay
//   (to 12% at 35% of dur, to 0 at dur) for the exponential ramp to 0.0001; `gain` goes to the
//   play's volume.
// - sweep(from, to, dur): a saw sliding log2(to / from) / dur octaves per second, the same decay.
// - noiseHit(dur, gain, f): the noise wave clocked at 4 f, low-passed at 1.6 f and high-passed at
//   0.6 f (resonance 0.5) for the band-pass at f.
// Pitched voices (pads, bass, arp, perfect-landing notes, chord) are one baked note each, at the
// middle of the MIDI range the biomes use (IB_VOICE_BASE_NOTE; every range spans at most 45
// semitones, so pitch = 2^((note - base) / 12) stays within 0.26..3.8), played by resampling. As a
// resampled note is also shorter or longer by the pitch, notes far from the base last
// dur / pitch instead of dur. The bounce thump (150 + min(280, speed * 0.18) Hz) is one sine at
// 254 Hz played at f / 254.
// Notes are named by note ids (IB_NOTE_FIRST + voice * 128 + midi): the delayed-note queue keeps
// them and they resolve to (voice sound, pitch) when played.
// Mix: volume = gain * 0.9 (master) * IB_AUDIO_LEVEL; the music's tones play on the music bus,
// everything else (as in the original, also the music's noise kick and hat) on the sfx bus. Bus
// volumes come from the settings (ib_audio_buses: sfx, and 0.05 + 0.22 * music as audio.ts). A
// sfx setting of 0 also skips the sounds (audio.ts returns early); the compressor is left out.
// Notes that the original starts a few ms later (chord arpeggio, pickup's second note, the
// perfect landing's octave) wait in a small queue of ticks in the state.
// Music (audio.ts update/schedule): 96 BPM eighths from cx->tick: step k starts on the tick
// ceil(75 k / 2) (37.5 ticks per eighth, no drift, no state), root and scale by biome, layers by
// intensity = min(1, flow / 90 * 0.65 + speed * 0.45) (0.2 with reduced motion), as Game.ts feeds
// it. The original does not duck the music on pause or in menus; neither does the port.
// bmf-lint: sim

static const i32 IB_MAJOR[5] = { 0, 2, 4, 7, 9 };
static const i32 IB_MINOR[5] = { 0, 3, 5, 7, 10 };
static const i32 IB_BIOME_ROOT[IB_BIOME_COUNT] = { 50, 45, 52, 46, 43, 44, 41, 42, 53, 48 };
static const f32 IB_AUDIO_LEVEL = 8.0f;

static const i32* ib_scale_of(i32 biome) {
    return biome == IB_BIOME_MEADOW || biome == IB_BIOME_SKY || biome == IB_BIOME_COSMIC ? IB_MAJOR : IB_MINOR;
}

// Pitched voices (audio.ts tone calls that take many pitches) and their base notes: the middle of
// the range each uses over every biome (pad 41..62, fifth 48..69, bass 29..50, arp 53..74,
// perfect 65..110, octave 77..122, chord 65..86).
enum { IB_VOICE_PAD, IB_VOICE_PAD_FIFTH, IB_VOICE_BASS, IB_VOICE_ARP, IB_VOICE_PERFECT, IB_VOICE_PERFECT_OCTAVE, IB_VOICE_CHORD, IB_VOICE_COUNT };
static const i32 IB_VOICE_BASE_NOTE[IB_VOICE_COUNT] = { 51, 58, 39, 63, 87, 99, 75 };
typedef struct ib_voice_def { bmf_sfx_wave wave; f32 dur; } ib_voice_def;
static const ib_voice_def IB_VOICES[IB_VOICE_COUNT] = {
    { BMF_SFX_WAVE_TRIANGLE, 1.4f }, { BMF_SFX_WAVE_SINE, 1.4f }, { BMF_SFX_WAVE_SINE, 0.22f }, { BMF_SFX_WAVE_SQUARE, 0.12f },
    { BMF_SFX_WAVE_TRIANGLE, 0.18f }, { BMF_SFX_WAVE_SINE, 0.12f }, { BMF_SFX_WAVE_TRIANGLE, 0.4f },
};
enum { IB_NOTE_FIRST = 1, IB_NOTE_END = IB_NOTE_FIRST + IB_VOICE_COUNT * 128 };   // note ids (not sound ids)
static const f32 IB_BOUNCE_BASE_HZ = 254.0f;   // the thump spans 150..430 Hz: pitch 0.59..1.69

// Sound ids.
enum {
    IB_SOUND_VOICE = 1,      // IB_SOUND_VOICE + voice: 1..7
    IB_SOUND_BOUNCE = 900, IB_SOUND_THUD = 920, IB_SOUND_KICK, IB_SOUND_HAT, IB_SOUND_WALL_LOW, IB_SOUND_WALL_HIGH,
    IB_SOUND_WALL_NOISE, IB_SOUND_DASH, IB_SOUND_NEAR, IB_SOUND_NEAR_NOISE, IB_SOUND_PICKUP_LOW, IB_SOUND_PICKUP_HIGH,
    IB_SOUND_DEATH, IB_SOUND_BLIP,
};
// Kinds counted for agents (`audio.counts`).
enum { IB_AUDIO_BOUNCE, IB_AUDIO_PERFECT, IB_AUDIO_CHORD, IB_AUDIO_WALL, IB_AUDIO_DASH, IB_AUDIO_NEAR, IB_AUDIO_PICKUP, IB_AUDIO_DEATH, IB_AUDIO_BLIP, IB_AUDIO_MUSIC, IB_AUDIO_KINDS };

static f32 ib_midi_hz(i32 n) { return 440.0f * bmf_exp2f((f32)(n - 69) / 12.0f); }
static u32 ib_note(i32 voice, i32 midi) { return (u32)(IB_NOTE_FIRST + voice * 128 + midi); }

// The perfect-landing note of `chain` in `biome` (audio.ts bounce): the scale climbs per perfect.
static i32 ib_perfect_note(i32 biome, i32 chain) {
    const i32* scale = ib_scale_of(biome);
    i32 step = bmf_min_i32(14, bmf_max_i32(0, chain - 1));
    return IB_BIOME_ROOT[biome] + 24 + scale[step % 5] + 12 * (step / 5);
}

// tone(): attack 3 ms, then the exponential ramp as two linear segments.
static bmf_sfx_desc ib_tone_desc(bmf_sfx_wave wave, f32 freq, f32 dur) {
    bmf_sfx_desc d;
    __builtin_memset(&d, 0, sizeof d);
    d.wave = wave;
    d.gain = 0.9f;
    d.frequency = bmf_clampf(freq, 20.0f, 20000.0f);
    d.attack = 0.003f;
    d.decay = dur * 0.35f;
    d.sustain_level = 0.12f;
    d.sustain = 0.0f;
    d.release = bmf_fmaxf(0.01f, dur * 0.65f - 0.003f);
    return d;
}

static bmf_sfx_desc ib_noise_desc(f32 band, f32 dur) {
    bmf_sfx_desc d = ib_tone_desc(BMF_SFX_WAVE_NOISE, bmf_fminf(20000.0f, band * 4.0f), dur);
    d.gain = 1.0f;
    d.lowpass = bmf_fminf(20000.0f, band * 1.6f);
    d.lowpass_resonance = 0.5f;
    d.highpass = band * 0.6f;
    d.seed = 0x1b0u;
    return d;
}

static bmf_sfx_desc ib_sweep_desc(f32 from, f32 to, f32 dur) {
    bmf_sfx_desc d = ib_tone_desc(BMF_SFX_WAVE_SAW, from, dur);
    d.slide = bmf_log2f(bmf_fmaxf(40.0f, to) / from) / dur;
    return d;
}

// In init: bakes every sound (20). Returns the number bound.
static i32 ib_audio_bind(bmf_ctx* cx) {
    for (i32 v = 0; v < IB_VOICE_COUNT; v++) {
        bmf_sfx_desc d = ib_tone_desc(IB_VOICES[v].wave, ib_midi_hz(IB_VOICE_BASE_NOTE[v]), IB_VOICES[v].dur);
        bmf_sfx_bind(cx, (u32)(IB_SOUND_VOICE + v), &d);
    }
    bmf_sfx_desc d;
    d = ib_tone_desc(BMF_SFX_WAVE_SINE, IB_BOUNCE_BASE_HZ, 0.09f); bmf_sfx_bind(cx, IB_SOUND_BOUNCE, &d);
    d = ib_noise_desc(260.0f, 0.03f); bmf_sfx_bind(cx, IB_SOUND_THUD, &d);
    d = ib_noise_desc(180.0f, 0.05f); bmf_sfx_bind(cx, IB_SOUND_KICK, &d);
    d = ib_noise_desc(5000.0f, 0.02f); bmf_sfx_bind(cx, IB_SOUND_HAT, &d);
    d = ib_tone_desc(BMF_SFX_WAVE_SQUARE, 120.0f, 0.08f); bmf_sfx_bind(cx, IB_SOUND_WALL_LOW, &d);
    d = ib_tone_desc(BMF_SFX_WAVE_SQUARE, 210.0f, 0.08f); bmf_sfx_bind(cx, IB_SOUND_WALL_HIGH, &d);
    d = ib_noise_desc(800.0f, 0.05f); bmf_sfx_bind(cx, IB_SOUND_WALL_NOISE, &d);
    d = ib_sweep_desc(220.0f, 880.0f, 0.16f); bmf_sfx_bind(cx, IB_SOUND_DASH, &d);
    d = ib_tone_desc(BMF_SFX_WAVE_SINE, 740.0f, 0.12f); bmf_sfx_bind(cx, IB_SOUND_NEAR, &d);
    d = ib_noise_desc(2000.0f, 0.08f); bmf_sfx_bind(cx, IB_SOUND_NEAR_NOISE, &d);
    d = ib_tone_desc(BMF_SFX_WAVE_SINE, 660.0f, 0.08f); bmf_sfx_bind(cx, IB_SOUND_PICKUP_LOW, &d);
    d = ib_tone_desc(BMF_SFX_WAVE_SINE, 990.0f, 0.1f); bmf_sfx_bind(cx, IB_SOUND_PICKUP_HIGH, &d);
    d = ib_sweep_desc(240.0f, 50.0f, 0.45f); bmf_sfx_bind(cx, IB_SOUND_DEATH, &d);
    d = ib_tone_desc(BMF_SFX_WAVE_SINE, 520.0f, 0.05f); bmf_sfx_bind(cx, IB_SOUND_BLIP, &d);
    return IB_VOICE_COUNT + 14;
}

// Bus volumes from the settings (audio.ts setVolumes); applied when they change. The last values
// applied are presentation, kept outside the state (a new process applies them on its first tick).
static f32 ib_applied_bus[2] = { -1.0f, -1.0f };
static void ib_audio_buses(const ib_settings* s) {
    f32 sfx = bmf_clampf(s->sfx, 0.0f, 1.0f);
    f32 music = bmf_clampf(0.05f + s->music * 0.22f, 0.0f, 1.0f);
    if (sfx != ib_applied_bus[BMF_SFX_BUS_SFX]) {
        bmf_sfx_set_bus_volume(BMF_SFX_BUS_SFX, sfx);
        ib_applied_bus[BMF_SFX_BUS_SFX] = sfx;
    }
    if (music != ib_applied_bus[BMF_SFX_BUS_MUSIC]) {
        bmf_sfx_set_bus_volume(BMF_SFX_BUS_MUSIC, music);
        ib_applied_bus[BMF_SFX_BUS_MUSIC] = music;
    }
}

// The audio part of the state: delayed notes and counters (presentation, never read by the
// simulation).
enum { IB_AUDIO_PENDING = 16 };
typedef struct ib_audio {
    i32 pending_count;
    i32 pending_ticks[IB_AUDIO_PENDING];   // ticks left until the play
    u32 pending_sound[IB_AUDIO_PENDING];   // a sound id, or a note id (IB_NOTE_FIRST..)
    f32 pending_volume[IB_AUDIO_PENDING];
    i32 plays;                             // bmf_sfx_play_ex calls since init
    i32 counts[IB_AUDIO_KINDS];            // requests per kind
    i32 music_step;                        // the last eighth played
    f32 intensity;
} ib_audio;

static void ib_play_raw(bmf_ctx* cx, ib_audio* a, u32 sound, f32 volume, f32 pitch, bmf_sfx_bus bus) {
    bmf_sfx_play_ex(cx, sound, ib_clamp(volume * 0.9f * IB_AUDIO_LEVEL, 0.0f, 1.0f), 0.0f, pitch, bus);
    a->plays++;
}

// Plays a sound id, or a note id as its voice at the note's pitch.
static void ib_play_id(bmf_ctx* cx, ib_audio* a, u32 id, f32 volume, bmf_sfx_bus bus) {
    if (id >= IB_NOTE_FIRST && id < IB_NOTE_END) {
        i32 voice = (i32)(id - IB_NOTE_FIRST) / 128, midi = (i32)(id - IB_NOTE_FIRST) % 128;
        ib_play_raw(cx, a, (u32)(IB_SOUND_VOICE + voice), volume, bmf_exp2f((f32)(midi - IB_VOICE_BASE_NOTE[voice]) / 12.0f), bus);
    } else {
        ib_play_raw(cx, a, id, volume, 1.0f, bus);
    }
}

static void ib_play(bmf_ctx* cx, ib_audio* a, i32 kind, u32 id, f32 volume, bmf_sfx_bus bus) {
    ib_play_id(cx, a, id, volume, bus);
    a->counts[kind]++;
}

// Plays a sfx-bus sound or note after `delay` seconds (rounded to ticks); a full queue plays it now.
static void ib_play_later(bmf_ctx* cx, ib_audio* a, i32 kind, u32 id, f32 volume, f32 delay) {
    i32 ticks = bmf_f32_to_i32(bmf_floorf(delay * (f32)cx->tick_rate + 0.5f));
    if (ticks <= 0 || a->pending_count >= IB_AUDIO_PENDING) {
        ib_play(cx, a, kind, id, volume, BMF_SFX_BUS_SFX);
        return;
    }
    i32 k = a->pending_count++;
    a->pending_ticks[k] = ticks;
    a->pending_sound[k] = id;
    a->pending_volume[k] = volume;
    a->counts[kind]++;
}

// audio.ts bounce: the thump by speed, the thud, and on a perfect the chain's scale note.
static void ib_sound_bounce(bmf_ctx* cx, ib_audio* a, const ib_settings* st, f32 speed, b32 perfect, f32 chain, i32 biome) {
    if (st->sfx <= 0.0f) return;
    f32 f = 150.0f + bmf_fminf(280.0f, speed * 0.18f);
    ib_play_raw(cx, a, IB_SOUND_BOUNCE, perfect ? 0.14f : 0.09f, f / IB_BOUNCE_BASE_HZ, BMF_SFX_BUS_SFX);
    a->counts[IB_AUDIO_BOUNCE]++;
    ib_play(cx, a, IB_AUDIO_BOUNCE, IB_SOUND_THUD, 0.04f, BMF_SFX_BUS_SFX);
    if (perfect) {
        i32 note = ib_perfect_note(biome, bmf_f32_to_i32(bmf_floorf(chain)));
        ib_play(cx, a, IB_AUDIO_PERFECT, ib_note(IB_VOICE_PERFECT, note), 0.09f, BMF_SFX_BUS_SFX);
        ib_play_later(cx, a, IB_AUDIO_PERFECT, ib_note(IB_VOICE_PERFECT_OCTAVE, note + 12), 0.04f, 0.04f);
    }
}

// audio.ts chord: the biome's triad two octaves up, 50 ms apart.
static void ib_sound_chord(bmf_ctx* cx, ib_audio* a, const ib_settings* st, i32 biome) {
    if (st->sfx <= 0.0f) return;
    const i32* scale = ib_scale_of(biome);
    i32 root = IB_BIOME_ROOT[biome] + 24;
    static const i32 degrees[3] = { 0, 2, 4 };
    for (i32 i = 0; i < 3; i++) ib_play_later(cx, a, IB_AUDIO_CHORD, ib_note(IB_VOICE_CHORD, root + scale[degrees[i]]), 0.06f, 0.05f * (f32)i);
}

static void ib_sound_simple(bmf_ctx* cx, ib_audio* a, const ib_settings* st, i32 kind) {
    if (st->sfx <= 0.0f) return;
    switch (kind) {
    case IB_AUDIO_DASH: ib_play(cx, a, kind, IB_SOUND_DASH, 0.08f, BMF_SFX_BUS_SFX); break;
    case IB_AUDIO_NEAR:
        ib_play(cx, a, kind, IB_SOUND_NEAR, 0.05f, BMF_SFX_BUS_SFX);
        ib_play(cx, a, kind, IB_SOUND_NEAR_NOISE, 0.03f, BMF_SFX_BUS_SFX);
        break;
    case IB_AUDIO_PICKUP:
        ib_play(cx, a, kind, IB_SOUND_PICKUP_LOW, 0.06f, BMF_SFX_BUS_SFX);
        ib_play_later(cx, a, kind, IB_SOUND_PICKUP_HIGH, 0.05f, 0.06f);
        break;
    case IB_AUDIO_DEATH: ib_play(cx, a, kind, IB_SOUND_DEATH, 0.1f, BMF_SFX_BUS_SFX); break;
    case IB_AUDIO_BLIP: ib_play(cx, a, kind, IB_SOUND_BLIP, 0.05f, BMF_SFX_BUS_SFX); break;
    default: break;
    }
}

static void ib_sound_wall(bmf_ctx* cx, ib_audio* a, const ib_settings* st, b32 skill) {
    if (st->sfx <= 0.0f) return;
    ib_play(cx, a, IB_AUDIO_WALL, skill ? IB_SOUND_WALL_HIGH : IB_SOUND_WALL_LOW, 0.06f, BMF_SFX_BUS_SFX);
    ib_play(cx, a, IB_AUDIO_WALL, IB_SOUND_WALL_NOISE, 0.05f, BMF_SFX_BUS_SFX);
}

// Once per tick: the bus volumes, the delayed notes and the music's eighth on the beat grid
// (audio.ts schedule).
static void ib_audio_tick(bmf_ctx* cx, ib_audio* a, const ib_settings* st, i32 biome, f32 intensity) {
    ib_audio_buses(st);
    a->intensity = intensity;
    i32 kept = 0;
    for (i32 k = 0; k < a->pending_count; k++) {
        if (--a->pending_ticks[k] <= 0) {
            ib_play_id(cx, a, a->pending_sound[k], a->pending_volume[k], BMF_SFX_BUS_SFX);
            continue;
        }
        a->pending_ticks[kept] = a->pending_ticks[k];
        a->pending_sound[kept] = a->pending_sound[k];
        a->pending_volume[kept] = a->pending_volume[k];
        kept++;
    }
    a->pending_count = kept;

    // An eighth is 60 / 96 / 2 s = tick_rate * 5 / 16 ticks (37.5 at 120 Hz): eighth k starts on the
    // first tick t with 16 t >= 5 k tick_rate.
    i64 t = cx->tick;
    i64 rate5 = 5 * (i64)cx->tick_rate;
    i64 step = (16 * t) / rate5;
    i64 previous = t > 0 ? (16 * (t - 1)) / rate5 : -1;
    if (step == previous) return;
    a->music_step = (i32)step;
    i32 s = (i32)(step & 0x7fffffff);
    const i32* scale = ib_scale_of(biome);
    i32 root = IB_BIOME_ROOT[biome];
    i32 beat = s % 8;
    i32 chord = scale[(s / 32) % 5];
    b32 sfx_on = st->sfx > 0.0f;
    if (beat == 0) {
        ib_play(cx, a, IB_AUDIO_MUSIC, ib_note(IB_VOICE_PAD, root + chord), 0.05f, BMF_SFX_BUS_MUSIC);
        ib_play(cx, a, IB_AUDIO_MUSIC, ib_note(IB_VOICE_PAD_FIFTH, root + chord + 7), 0.03f, BMF_SFX_BUS_MUSIC);
    }
    if (intensity > 0.25f && (beat == 0 || beat == 4))
        ib_play(cx, a, IB_AUDIO_MUSIC, ib_note(IB_VOICE_BASS, root - 12 + chord), 0.07f, BMF_SFX_BUS_MUSIC);
    if (sfx_on && intensity > 0.35f && (beat == 0 || beat == 4 || (intensity > 0.7f && beat == 2)))
        ib_play(cx, a, IB_AUDIO_MUSIC, IB_SOUND_KICK, 0.08f, BMF_SFX_BUS_SFX);   // the original's noise goes to the sfx bus
    if (sfx_on && intensity > 0.5f && beat % 2 == 0) ib_play(cx, a, IB_AUDIO_MUSIC, IB_SOUND_HAT, 0.025f, BMF_SFX_BUS_SFX);
    if (intensity > 0.62f) ib_play(cx, a, IB_AUDIO_MUSIC, ib_note(IB_VOICE_ARP, root + 12 + scale[s % 5]), 0.018f, BMF_SFX_BUS_MUSIC);
}
