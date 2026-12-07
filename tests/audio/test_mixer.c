// test_mixer.c: audio mixer tests (task 1B-20): deterministic offline renders (same hash on
// every run and for any split of the render calls), no clicks at voice start, stop, steal,
// parameter or bus gain changes (max sample-delta bounds), exact linear resampling, voice
// stealing and tail slots, the command ring (full ring, and a real audio thread against the
// producer) and the soft clipper.

static i16 mixer_test_dc[4800];             // mono, every sample 32767: the worst case for clicks
static i16 mixer_test_sine440[48000];       // mono 48 kHz, 440 Hz cosine, full scale (loops seamlessly)
static i16 mixer_test_sine1k[24000];        // mono 24 kHz, 1 kHz sine, full scale
static i16 mixer_test_stereo[2 * 22050];    // stereo 22.05 kHz: left 300 Hz sine, right silent
static i16 mixer_test_cycle[100];           // one cosine cycle (441 Hz looping at 44.1 kHz; frame 0 is the peak, so the loop point is tested)
static i16 mixer_test_noise[2 * 4410];      // stereo 44.1 kHz noise
static bmf_mixer mixer_test_a, mixer_test_b;
static f32 mixer_test_out_a[2 * 48000], mixer_test_out_b[2 * 48000];

static i16 mixer_test_sample(f32 x) {   // x in [-1, 1]
    return (i16)bmf_f32_to_i32(x * 32767.0f + (x >= 0.0f ? 0.5f : -0.5f));
}

static void mixer_test_sounds(void) {
    const f32 two_pi = 6.28318530718f;
    for (i32 i = 0; i < 4800; i++) mixer_test_dc[i] = 32767;
    for (i32 i = 0; i < 48000; i++) mixer_test_sine440[i] = mixer_test_sample(bmf_cosf(two_pi * 440.0f * (f32)i / 48000.0f));
    for (i32 i = 0; i < 24000; i++) mixer_test_sine1k[i] = mixer_test_sample(bmf_sinf(two_pi * 1000.0f * (f32)i / 24000.0f));
    for (i32 i = 0; i < 22050; i++) {
        mixer_test_stereo[2 * i] = mixer_test_sample(bmf_sinf(two_pi * 300.0f * (f32)i / 22050.0f));
        mixer_test_stereo[2 * i + 1] = 0;
    }
    for (i32 i = 0; i < 100; i++) mixer_test_cycle[i] = mixer_test_sample(bmf_cosf(two_pi * (f32)i / 100.0f));
    u32 x = 12345u;
    for (i32 i = 0; i < 2 * 4410; i++) {
        x = x * 1664525u + 1013904223u;
        mixer_test_noise[i] = (i16)(x >> 16);
    }
}

static bmf_mixer_play_desc mixer_test_desc(const i16* samples, i32 frames, i32 channels, i32 rate, f32 gain, f32 pan, b32 loop) {
    bmf_mixer_play_desc d = { 0 };
    d.sound.samples = samples;
    d.sound.frame_count = frames;
    d.sound.channel_count = channels;
    d.sound.sample_rate = rate;
    d.gain = gain;
    d.pan = pan;
    d.pitch = 1.0f;
    d.bus = BMF_MIXER_BUS_SFX;
    d.loop = loop;
    return d;
}

// Largest |out[i] - out[i - 1]| of one channel over frames [first, end).
static f32 mixer_test_max_delta(const f32* out, i32 first, i32 end, i32 channel) {
    f32 largest = 0.0f;
    for (i32 i = first < 1 ? 1 : first; i < end; i++) {
        f32 d = bmf_fabsf(out[2 * i + channel] - out[2 * (i - 1) + channel]);
        if (d > largest) largest = d;
    }
    return largest;
}

static bmf_mixer_voice* mixer_test_voice(bmf_mixer* m, u32 handle) {
    for (i32 i = 0; i < BMF_MIXER_SLOT_COUNT; i++) {
        if (m->voices[i].handle == handle) return &m->voices[i];
    }
    return 0;
}

static void mixer_test_check_delta(bmf_test* t, f32 actual, f32 bound, i32 line, const char* what) {
    char message[200];
    bmf_fmt_buf(message, (i32)sizeof message, "%s: max sample delta %f, bound %f", what, actual, bound);
    bmf_check_at(t, actual <= bound, __FILE__, line, message);
}

// ---------------------------------------------------------------- determinism

// A fixed 1 s session: 100 render calls of 480 frames, with plays (music and sfx, mono and
// stereo, 4 rates, pitches, loops), a burst of 70 plays that steals, parameter changes, bus
// gains and stops between calls. split: each call is rendered as 100 + 256 + 124 frames.
static u64 mixer_test_session(bmf_mixer* m, f32* out, b32 split) {
    bmf_mixer_init(m);
    u32 sine = 0, cycle = 0, music = 0;
    for (i32 call = 0; call < 100; call++) {
        if (call == 0) {
            bmf_mixer_play_desc d = mixer_test_desc(mixer_test_sine440, 48000, 1, 48000, 0.3f, -0.5f, 1);
            sine = bmf_mixer_play(m, &d);
            d = mixer_test_desc(mixer_test_stereo, 22050, 2, 22050, 0.4f, 0.0f, 1);
            d.bus = BMF_MIXER_BUS_MUSIC;
            music = bmf_mixer_play(m, &d);
        }
        if (call == 5) {
            bmf_mixer_play_desc d = mixer_test_desc(mixer_test_cycle, 100, 1, 44100, 0.2f, 0.7f, 1);
            d.pitch = 1.5f;
            cycle = bmf_mixer_play(m, &d);
        }
        if (call >= 10 && call <= 80) {
            bmf_mixer_play_desc d = mixer_test_desc(mixer_test_dc, 4800, 1, 48000, 0.01f, (f32)(call % 9 - 4) * 0.25f, 0);
            d.priority = call % 3;
            bmf_mixer_play(m, &d);
        }
        if (call == 20) {
            for (i32 i = 0; i < 70; i++) {
                bmf_mixer_play_desc d = mixer_test_desc(mixer_test_noise, 4410, 2, 44100, 0.003f, 0.0f, i % 2);
                d.priority = i % 4;
                d.pitch = 0.5f + (f32)i * 0.05f;
                bmf_mixer_play(m, &d);
            }
        }
        if (call == 30) bmf_mixer_set_param(m, sine, BMF_MIXER_PARAM_PAN, 0.8f);
        if (call == 35) bmf_mixer_set_param(m, cycle, BMF_MIXER_PARAM_PITCH, 0.5f);
        if (call == 40) bmf_mixer_set_bus_gain(m, BMF_MIXER_BUS_MUSIC, 0.3f);
        if (call == 50) bmf_mixer_set_bus_gain(m, BMF_MIXER_BUS_MASTER, 0.8f);
        if (call == 60) bmf_mixer_stop(m, sine);
        if (call == 70) bmf_mixer_set_param(m, music, BMF_MIXER_PARAM_GAIN, 0.1f);
        f32* target = out + 2 * 480 * call;
        if (split) {
            bmf_mixer_render(m, target, 100);
            bmf_mixer_render(m, target + 2 * 100, 256);
            bmf_mixer_render(m, target + 2 * 356, 124);
        } else {
            bmf_mixer_render(m, target, 480);
        }
    }
    return bmf_hash(out, 2 * 48000 * (i64)sizeof(f32), 0);
}

static void test_mixer_render_hash(bmf_test* t) {
    mixer_test_sounds();
    u64 first = mixer_test_session(&mixer_test_a, mixer_test_out_a, 0);
    u64 second = mixer_test_session(&mixer_test_b, mixer_test_out_b, 0);
    bmf_check_eq_u64(t, second, first, __FILE__, __LINE__, "the same session renders the same samples twice");
    u64 split = mixer_test_session(&mixer_test_b, mixer_test_out_b, 1);
    bmf_check_eq_u64(t, split, first, __FILE__, __LINE__, "splitting the render calls does not change the samples");
    b32 bounded = 1;
    f32 peak = 0.0f;
    for (i32 i = 0; i < 2 * 48000; i++) {
        f32 x = mixer_test_out_a[i];
        if (!(x > -1.0f && x < 1.0f)) bounded = 0;
        if (bmf_fabsf(x) > peak) peak = bmf_fabsf(x);
    }
    bmf_check(t, bounded, __FILE__, __LINE__, "every output sample is finite and in (-1, 1)");
    bmf_check(t, peak > 0.3f, __FILE__, __LINE__, "the session is audible");
    bmf_check_eq_i64(t, mixer_test_a.stats.plays, 2 + 1 + 71 + 70, __FILE__, __LINE__, "every play command was applied");
    bmf_check(t, mixer_test_a.stats.voices_stolen > 0, __FILE__, __LINE__, "the burst stole voices");
    char note[160];
    bmf_fmt_buf(note, (i32)sizeof note, "session hash %lx, peak %f, stolen %li, dropped %li, tails cut %li", first, peak,
                mixer_test_a.stats.voices_stolen, mixer_test_a.stats.plays_dropped, mixer_test_a.stats.tails_cut);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- clicks

static void test_mixer_no_clicks(bmf_test* t) {
    mixer_test_sounds();
    bmf_mixer* m = &mixer_test_a;
    f32* out = mixer_test_out_a;
    const f32 center = 0.70711f;   // constant-power pan at 0 (upper bound)
    const f32 ramp = 1.0f / (f32)BMF_MIXER_RAMP_FRAMES;

    // A full-scale DC voice: start and stop are ramps of center / RAMP per frame.
    bmf_mixer_init(m);
    bmf_mixer_render(m, out, 100);
    bmf_mixer_play_desc dc = mixer_test_desc(mixer_test_dc, 4800, 1, 48000, 1.0f, 0.0f, 1);
    u32 h = bmf_mixer_play(m, &dc);
    bmf_mixer_render(m, out + 2 * 100, 1000);
    bmf_check(t, bmf_fabsf(out[2 * 1099] - 0.70709f) < 1e-4f && bmf_fabsf(out[2 * 1099 + 1] - 0.70709f) < 1e-4f, __FILE__, __LINE__, "DC at pan 0 settles at 0.707 per side");
    bmf_mixer_stop(m, h);
    bmf_mixer_render(m, out + 2 * 1100, 1000);
    mixer_test_check_delta(t, mixer_test_max_delta(out, 0, 2100, 0), center * ramp * 1.001f, __LINE__, "DC start and stop");
    bmf_check(t, out[2 * 1100 + 2 * BMF_MIXER_RAMP_FRAMES] == 0.0f && out[2 * 2099] == 0.0f, __FILE__, __LINE__, "silent after the fade-out");
    bmf_check(t, m->stats.voices_playing == 0 && m->stats.voices_fading == 0, __FILE__, __LINE__, "the stopped voice freed its slot");

    // A 440 Hz cosine starting at its peak and stopped mid-wave: the signal's own slope plus the ramp.
    bmf_mixer_init(m);
    bmf_mixer_render(m, out, 100);
    bmf_mixer_play_desc sine = mixer_test_desc(mixer_test_sine440, 48000, 1, 48000, 0.7f, -1.0f, 1);
    h = bmf_mixer_play(m, &sine);
    bmf_mixer_render(m, out + 2 * 100, 1037);
    bmf_mixer_stop(m, h);
    bmf_mixer_render(m, out + 2 * 1137, 500);
    f32 slope = 6.2832f * 440.0f / 48000.0f;
    mixer_test_check_delta(t, mixer_test_max_delta(out, 0, 1637, 0), 0.7f * (slope + ramp) * 1.001f, __LINE__, "sine start and stop");

    // Gain and pan changes ramp.
    bmf_mixer_init(m);
    dc.loop = 1;
    h = bmf_mixer_play(m, &dc);
    bmf_mixer_render(m, out, 500);
    bmf_mixer_set_param(m, h, BMF_MIXER_PARAM_GAIN, 0.2f);
    bmf_mixer_set_param(m, h, BMF_MIXER_PARAM_PAN, 1.0f);
    bmf_mixer_render(m, out + 2 * 500, 500);
    f32 changed = mixer_test_max_delta(out, 400, 1000, 0);
    f32 changed_right = mixer_test_max_delta(out, 400, 1000, 1);
    mixer_test_check_delta(t, changed > changed_right ? changed : changed_right, center * ramp * 1.001f, __LINE__, "gain and pan change");
    bmf_check(t, out[2 * 999] < 1e-6f && bmf_fabsf(out[2 * 999 + 1] - 0.2f) < 1e-4f, __FILE__, __LINE__, "gain 0.2 at pan 1 ends left 0, right 0.2");

    // Bus gains ramp (sfx bus off and on again, master halved).
    bmf_mixer_init(m);
    dc.gain = 1.0f;
    dc.pan = 0.0f;
    bmf_mixer_play(m, &dc);
    bmf_mixer_render(m, out, 300);
    bmf_mixer_set_bus_gain(m, BMF_MIXER_BUS_SFX, 0.0f);
    bmf_mixer_render(m, out + 2 * 300, 300);
    bmf_check(t, out[2 * 599] == 0.0f, __FILE__, __LINE__, "sfx bus gain 0 silences the voice");
    bmf_mixer_set_bus_gain(m, BMF_MIXER_BUS_SFX, 1.0f);
    bmf_mixer_set_bus_gain(m, BMF_MIXER_BUS_MASTER, 0.5f);
    bmf_mixer_render(m, out + 2 * 600, 300);
    mixer_test_check_delta(t, mixer_test_max_delta(out, 200, 900, 0), center * ramp * 1.001f, __LINE__, "bus gain changes");
    bmf_check(t, bmf_fabsf(out[2 * 899] - 0.5f * 0.70709f) < 1e-4f, __FILE__, __LINE__, "master 0.5 halves the level");

    // A steal: 64 quiet voices, then a 65th: the stolen voice fades out while the new one fades in.
    bmf_mixer_init(m);
    dc.gain = 0.01f;
    for (i32 i = 0; i < 64; i++) bmf_mixer_play(m, &dc);
    bmf_mixer_render(m, out, 500);
    bmf_mixer_play(m, &dc);
    bmf_mixer_render(m, out + 2 * 500, 500);
    mixer_test_check_delta(t, mixer_test_max_delta(out, 499, 1000, 0), 2.0f * 0.01f * center * ramp * 1.01f, __LINE__, "voice steal");
    bmf_check(t, m->stats.voices_stolen == 1 && bmf_fabsf(out[2 * 999] - 64.0f * 0.01f * 0.70709f) < 1e-4f, __FILE__, __LINE__, "the steal keeps 64 voices at the same level");
}

// ---------------------------------------------------------------- resampling

static void test_mixer_resampler(bmf_test* t) {
    mixer_test_sounds();
    bmf_mixer* m = &mixer_test_a;
    f32* out = mixer_test_out_a;
    const f32 scale = 1.0f / 32768.0f;

    // 24 kHz at pitch 1: step 1/2. Even frames are source samples, odd frames exact midpoints.
    bmf_mixer_init(m);
    bmf_mixer_play_desc d = mixer_test_desc(mixer_test_sine1k, 24000, 1, 24000, 0.5f, -1.0f, 0);
    bmf_mixer_play(m, &d);
    bmf_mixer_render(m, out, 4800);
    i32 wrong = 0;
    for (i32 n = BMF_MIXER_RAMP_FRAMES; n < 4800; n++) {
        f32 a = (f32)mixer_test_sine1k[n / 2], b = (f32)mixer_test_sine1k[n / 2 + 1];
        f32 expected = ((n & 1) ? (a + (b - a) * 0.5f) : a) * scale * 0.5f;
        if (out[2 * n] != expected || out[2 * n + 1] != 0.0f) wrong++;
    }
    bmf_check_eq_i64(t, wrong, 0, __FILE__, __LINE__, "24 kHz source: exact samples and midpoints, right channel silent at pan -1");

    // Pitch 3 at 48 kHz: frame n is source frame 3n (wrapping when looping).
    bmf_mixer_init(m);
    d = mixer_test_desc(mixer_test_sine440, 48000, 1, 48000, 0.5f, -1.0f, 1);
    d.pitch = 3.0f;
    bmf_mixer_play(m, &d);
    bmf_mixer_render(m, out, 20000);
    wrong = 0;
    for (i32 n = BMF_MIXER_RAMP_FRAMES; n < 20000; n++) {
        if (out[2 * n] != (f32)mixer_test_sine440[(3 * n) % 48000] * scale * 0.5f) wrong++;
    }
    bmf_check_eq_i64(t, wrong, 0, __FILE__, __LINE__, "pitch 3 reads every third source frame, wrapping at the loop end");

    // 44.1 kHz one-cycle table looping: 441 Hz, seamless at the loop point.
    bmf_mixer_init(m);
    d = mixer_test_desc(mixer_test_cycle, 100, 1, 44100, 0.5f, -1.0f, 1);
    bmf_mixer_play(m, &d);
    bmf_mixer_render(m, out, 48000);
    i32 crossings = 0;
    for (i32 n = 1; n < 48000; n++) {
        if (out[2 * (n - 1)] < 0.0f && out[2 * n] >= 0.0f) crossings++;
    }
    bmf_check(t, crossings >= 440 && crossings <= 441, __FILE__, __LINE__, "a 100-frame cycle at 44.1 kHz loops at 441 Hz");
    f32 slope = 6.2832f * 441.0f / 48000.0f;
    mixer_test_check_delta(t, mixer_test_max_delta(out, BMF_MIXER_RAMP_FRAMES, 48000, 0), 0.5f * slope * 1.02f, __LINE__, "loop point");

    // Stereo keeps its channels apart (balance pan 0 = both sides at full gain).
    bmf_mixer_init(m);
    d = mixer_test_desc(mixer_test_stereo, 22050, 2, 22050, 0.5f, 0.0f, 0);
    bmf_mixer_play(m, &d);
    bmf_mixer_render(m, out, 4800);
    f32 left_peak = 0.0f, right_peak = 0.0f;
    for (i32 n = 0; n < 4800; n++) {
        if (bmf_fabsf(out[2 * n]) > left_peak) left_peak = bmf_fabsf(out[2 * n]);
        if (bmf_fabsf(out[2 * n + 1]) > right_peak) right_peak = bmf_fabsf(out[2 * n + 1]);
    }
    bmf_check(t, left_peak > 0.49f && left_peak <= 0.5f && right_peak == 0.0f, __FILE__, __LINE__, "stereo: left 300 Hz at 0.5, right silent");

    // A non-looping voice ends after its last frame and frees its slot.
    bmf_mixer_init(m);
    d = mixer_test_desc(mixer_test_dc, 4800, 1, 48000, 0.5f, -1.0f, 0);
    bmf_mixer_play(m, &d);
    bmf_mixer_render(m, out, 6000);
    bmf_check(t, out[2 * 4799] == 32767.0f * scale * 0.5f && out[2 * 4800] == 0.0f && out[2 * 5999] == 0.0f, __FILE__, __LINE__, "4800 source frames play 4800 output frames");
    bmf_check(t, m->stats.voices_playing == 0, __FILE__, __LINE__, "the ended voice freed its slot");

    // A pitch change applies at once.
    bmf_mixer_init(m);
    d = mixer_test_desc(mixer_test_sine1k, 24000, 1, 24000, 0.5f, -1.0f, 1);
    u32 h = bmf_mixer_play(m, &d);
    bmf_mixer_set_param(m, h, BMF_MIXER_PARAM_PITCH, 2.0f);
    bmf_mixer_render(m, out, 1000);
    bmf_check(t, mixer_test_voice(m, h) && mixer_test_voice(m, h)->position == ((u64)1000 << 32), __FILE__, __LINE__, "pitch 2 on a 24 kHz source advances one source frame per output frame");
}

// ---------------------------------------------------------------- stealing

static void test_mixer_stealing(bmf_test* t) {
    mixer_test_sounds();
    bmf_mixer* m = &mixer_test_a;
    f32* out = mixer_test_out_a;
    bmf_mixer_play_desc d = mixer_test_desc(mixer_test_dc, 4800, 1, 48000, 0.001f, 0.0f, 1);

    bmf_mixer_init(m);
    u32 handles[64];
    for (i32 i = 0; i < 64; i++) {
        d.priority = i == 10 ? -1 : 0;
        handles[i] = bmf_mixer_play(m, &d);
    }
    bmf_mixer_render(m, out, 10);
    d.priority = 0;
    u32 extra = bmf_mixer_play(m, &d);
    bmf_mixer_render(m, out, 10);
    bmf_check(t, mixer_test_voice(m, handles[10])->stopping && !mixer_test_voice(m, handles[0])->stopping, __FILE__, __LINE__, "the lowest priority is stolen first, even when not the oldest");
    bmf_mixer_play(m, &d);
    bmf_mixer_render(m, out, 10);
    bmf_check(t, mixer_test_voice(m, handles[0])->stopping && !mixer_test_voice(m, handles[1])->stopping, __FILE__, __LINE__, "then the oldest among equal priorities");
    d.priority = -5;
    u32 low = bmf_mixer_play(m, &d);
    bmf_mixer_render(m, out, 10);
    bmf_check(t, low != 0 && mixer_test_voice(m, low) == 0 && m->stats.plays_dropped == 1, __FILE__, __LINE__, "a play below every playing priority is dropped");
    bmf_check(t, mixer_test_voice(m, extra) && !mixer_test_voice(m, extra)->stopping, __FILE__, __LINE__, "the new voices play");
    bmf_check(t, m->stats.voices_playing == 64, __FILE__, __LINE__, "64 voices play");

    // Tails: 16 steals in one batch fill the 16 extra slots; the 17th cuts the quietest tail.
    bmf_mixer_init(m);
    d.priority = 0;
    for (i32 i = 0; i < 64; i++) bmf_mixer_play(m, &d);
    bmf_mixer_render(m, out, 200);
    for (i32 i = 0; i < 16; i++) bmf_mixer_play(m, &d);
    bmf_mixer_render(m, out, 1);
    bmf_check(t, m->stats.voices_playing == 64 && m->stats.voices_fading == 16 && m->stats.tails_cut == 0, __FILE__, __LINE__, "16 stolen voices fade in the tail slots");
    bmf_mixer_play(m, &d);
    bmf_mixer_render(m, out, 1);
    bmf_check(t, m->stats.voices_playing == 64 && m->stats.voices_fading == 16 && m->stats.tails_cut == 1, __FILE__, __LINE__, "a 17th steal cuts one tail");
    bmf_mixer_render(m, out, BMF_MIXER_RAMP_FRAMES);
    bmf_check(t, m->stats.voices_fading == 0 && m->stats.voices_stolen == 17, __FILE__, __LINE__, "the tails end after the ramp");
}

// ---------------------------------------------------------------- command ring

static struct {
    bmf_mixer* mixer;
    i32 stop;
    i64 renders;
} mixer_test_thread;

static void mixer_test_audio_thread(void* user) {
    (void)user;
    f32 buffer[2 * 64];
    while (!bmf_atomic_load_i32(&mixer_test_thread.stop)) {
        bmf_mixer_render(mixer_test_thread.mixer, buffer, 64);
        mixer_test_thread.renders++;
    }
}

static void test_mixer_command_ring(bmf_test* t) {
    mixer_test_sounds();
    bmf_mixer* m = &mixer_test_a;
    f32* out = mixer_test_out_a;

    bmf_mixer_init(m);
    i32 accepted = 0;
    for (i32 i = 0; i < BMF_MIXER_COMMAND_CAPACITY; i++) accepted += bmf_mixer_set_bus_gain(m, BMF_MIXER_BUS_SFX, 0.5f);
    bmf_check_eq_i64(t, accepted, BMF_MIXER_COMMAND_CAPACITY, __FILE__, __LINE__, "the ring takes its capacity");
    bmf_mixer_play_desc d = mixer_test_desc(mixer_test_dc, 64, 1, 48000, 0.001f, 0.0f, 0);
    bmf_check(t, bmf_mixer_play(m, &d) == 0 && !bmf_mixer_stop(m, 1) && m->stats.commands_dropped == 2, __FILE__, __LINE__, "a full ring refuses and counts");
    bmf_mixer_render(m, out, 0);
    bmf_check(t, m->command_read == m->command_written && bmf_mixer_play(m, &d) == 1 && bmf_mixer_play(m, &d) == 2, __FILE__, __LINE__, "a render empties the ring; handles count from 1");

    // A real audio thread renders while the main thread pushes 200 000 commands.
    bmf_mixer_init(m);
    mixer_test_thread.mixer = m;
    mixer_test_thread.stop = 0;
    mixer_test_thread.renders = 0;
    bmf_thread thread = bmf_platform_thread_start(mixer_test_audio_thread, 0, 64 * 1024, "bmf test audio");
    i64 plays = 0, refused = 0;
    u32 last = 0;
    b32 handles_ok = 1;
    for (i32 i = 0; i < 200000; i++) {
        u32 h;
        b32 ok;
        if (i % 4 == 3) {
            ok = bmf_mixer_stop(m, last);
            h = last;
        } else {
            h = bmf_mixer_play(m, &d);
            ok = h != 0;
            if (ok) {
                if (h != last + 1) handles_ok = 0;
                last = h;
                plays++;
            }
        }
        if (!ok) {
            refused++;
            i--;   // retry the same command
            bmf_cpu_pause();
        }
    }
    bmf_atomic_store_i32(&mixer_test_thread.stop, 1);
    bmf_platform_thread_join(&thread);
    bmf_mixer_render(m, out, 0);
    bmf_check_eq_i64(t, m->stats.plays, plays, __FILE__, __LINE__, "every accepted play was applied exactly once");
    bmf_check_eq_i64(t, m->stats.commands_dropped, refused, __FILE__, __LINE__, "every refusal was counted");
    bmf_check(t, handles_ok && m->command_read == m->command_written, __FILE__, __LINE__, "handles are consecutive; the ring is empty");
    char note[160];
    bmf_fmt_buf(note, (i32)sizeof note, "threaded: %li plays, %li renders, %li refusals (ring full)", plays, mixer_test_thread.renders, refused);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- soft clipper

static void test_mixer_soft_clip(bmf_test* t) {
    mixer_test_sounds();
    i64 clipped = 0;
    f32 previous = mixer_soft_clip(-8.0f, &clipped);
    b32 monotonic = 1, bounded = 1, odd = 1, identity = 1;
    for (i32 i = -7999; i <= 8000; i++) {
        f32 x = (f32)i * 0.001f;
        f32 y = mixer_soft_clip(x, &clipped);
        if (y < previous) monotonic = 0;
        if (!(y > -1.0f && y < 1.0f)) bounded = 0;
        if (mixer_soft_clip(-x, &clipped) != -y) odd = 0;
        if (bmf_fabsf(x) <= BMF_MIXER_CLIP_KNEE && y != x) identity = 0;
        previous = y;
    }
    bmf_check(t, monotonic && bounded && odd && identity, __FILE__, __LINE__, "the clipper is monotonic, odd, in (-1, 1) and the identity up to the knee");
    f32 h = 1e-3f;
    f32 slope = (mixer_soft_clip(BMF_MIXER_CLIP_KNEE + h, &clipped) - BMF_MIXER_CLIP_KNEE) / h;
    bmf_check(t, slope > 0.99f && slope <= 1.0f, __FILE__, __LINE__, "slope 1 just above the knee (no kink)");
    bmf_check(t, mixer_soft_clip(100.0f, &clipped) > 0.99f, __FILE__, __LINE__, "large inputs approach 1");

    // 8 full-scale DC voices sum to 5.66 per side: the output stays below 1.
    bmf_mixer* m = &mixer_test_a;
    bmf_mixer_init(m);
    bmf_mixer_play_desc d = mixer_test_desc(mixer_test_dc, 4800, 1, 48000, 1.0f, 0.0f, 1);
    for (i32 i = 0; i < 8; i++) bmf_mixer_play(m, &d);
    bmf_mixer_render(m, mixer_test_out_a, 1000);
    f32 level = mixer_test_out_a[2 * 999];
    bmf_check(t, level > 0.95f && level < 1.0f && m->stats.samples_clipped > 0, __FILE__, __LINE__, "an overloaded mix is soft clipped below 1");
}

// ---------------------------------------------------------------- cost

// 64 looping voices (mono and stereo, resampled) for 1 s of output, in 480-frame calls (10 ms).
static void test_mixer_cost(bmf_test* t) {
    mixer_test_sounds();
    bmf_mixer* m = &mixer_test_a;
    bmf_mixer_init(m);
    for (i32 i = 0; i < 64; i++) {
        bmf_mixer_play_desc d = (i & 1) ? mixer_test_desc(mixer_test_noise, 4410, 2, 44100, 0.01f, 0.0f, 1)
                                        : mixer_test_desc(mixer_test_sine1k, 24000, 1, 24000, 0.01f, 0.5f, 1);
        d.pitch = 0.75f + (f32)i * 0.01f;
        bmf_mixer_play(m, &d);
    }
    i64 start = bmf_platform_time_ns();
    for (i32 call = 0; call < 100; call++) bmf_mixer_render(m, mixer_test_out_a + 2 * 480 * call, 480);
    i64 elapsed = bmf_platform_time_ns() - start;
    bmf_check(t, m->stats.voices_playing == 64, __FILE__, __LINE__, "64 voices play");
    char note[160];
    bmf_fmt_buf(note, (i32)sizeof note, "64 voices, 1 s of audio in 10 ms calls: %.3f ms (%.1f us per call)", (f64)elapsed / 1e6, (f64)elapsed / 1e3 / 100.0);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- delay (task B-05)
// A play with delay_frames is silent for exactly that many frames and then equals the same play
// without a delay shifted by them, bit for bit, whatever the render call sizes (1, 100, 300 frames:
// the delay crosses mixer blocks); a stop before it starts frees the voice at once; delays of 0
// and of a whole number of blocks.
static void test_mixer_delay(bmf_test* t) {
    mixer_test_sounds();
    static const i32 delays[4] = { 0, 1000, 256, 40000 };
    static const i32 chunks[3] = { 1, 100, 300 };
    enum { FRAMES = 48000 };   // the test output buffers
    for (i32 k = 0; k < 4; k++) {
        i32 delay = delays[k];
        bmf_mixer_init(&mixer_test_a);
        bmf_mixer_play_desc plain = mixer_test_desc(mixer_test_sine1k, 24000, 1, 24000, 0.8f, -0.3f, 0);
        bmf_mixer_play(&mixer_test_a, &plain);
        bmf_mixer_render(&mixer_test_a, mixer_test_out_a, FRAMES);
        for (i32 c = 0; c < 3; c++) {
            bmf_mixer_init(&mixer_test_b);
            bmf_mixer_play_desc delayed = plain;
            delayed.delay_frames = delay;
            u32 handle = bmf_mixer_play(&mixer_test_b, &delayed);
            for (i32 done = 0; done < FRAMES; done += chunks[c]) {
                i32 n = FRAMES - done < chunks[c] ? FRAMES - done : chunks[c];
                bmf_mixer_render(&mixer_test_b, mixer_test_out_b + 2 * done, n);
                if (done == 0 && delay > 0)
                    bmf_check(t, mixer_test_b.stats.voices_playing == 1 && mixer_test_voice(&mixer_test_b, handle) != 0, __FILE__, __LINE__,
                              "a delayed voice holds its slot");
            }
            i32 silent = 1, shifted = 1;
            for (i32 i = 0; i < 2 * delay && i < 2 * FRAMES; i++) if (mixer_test_out_b[i] != 0.0f) silent = 0;
            for (i32 i = 2 * delay; i < 2 * FRAMES; i++)
                if (bmf_f32_bits(mixer_test_out_b[i]) != bmf_f32_bits(mixer_test_out_a[i - 2 * delay])) shifted = 0;
            char what[120];
            bmf_fmt_buf(what, (i32)sizeof what, "delay %i, calls of %i frames: silent first, then the plain play shifted, bit for bit", delay, chunks[c]);
            bmf_check(t, silent && shifted, __FILE__, __LINE__, what);
        }
    }
    // Stopped while waiting: gone at the next render, nothing ever sounds.
    bmf_mixer_init(&mixer_test_b);
    bmf_mixer_play_desc delayed = mixer_test_desc(mixer_test_dc, 4800, 1, 48000, 1.0f, 0.0f, 0);
    delayed.delay_frames = 2000;
    u32 handle = bmf_mixer_play(&mixer_test_b, &delayed);
    bmf_mixer_render(&mixer_test_b, mixer_test_out_b, 500);
    bmf_mixer_stop(&mixer_test_b, handle);
    bmf_mixer_render(&mixer_test_b, mixer_test_out_b + 1000, 4000);
    f32 peak = 0.0f;
    for (i32 i = 0; i < 2 * 4500; i++) if (bmf_fabsf(mixer_test_out_b[i]) > peak) peak = bmf_fabsf(mixer_test_out_b[i]);
    bmf_check(t, peak == 0.0f && mixer_test_b.stats.voices_playing == 0 && mixer_test_b.stats.voices_fading == 0, __FILE__, __LINE__,
              "stopped before its start: freed, silent");
}
