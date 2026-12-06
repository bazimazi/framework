// test_platform_audio.c: the audio device (task 1B-22; Linux 3-28): channel conversion, the null device, the
// real default device (skipped with a note when the machine has none) and device-change recovery.
// The 10-minute soak is not a unit test: `test.exe --audio-soak SECONDS` (test_audio_soak_main).
// The callbacks render silence: nothing is audible while the tests run.

typedef struct test_audio_counter {
    i64 calls;
    i64 frames;
    i32 max_frames;
    i32 bad_frames;    // calls outside 1..BMF_AUDIO_MAX_CALLBACK_FRAMES
    b32 wrong_thread;  // a call on the main thread
} test_audio_counter;

static void test_audio_count_render(void* user, f32* out, i32 frame_count) {
    test_audio_counter* counter = (test_audio_counter*)user;
    if (frame_count < 1 || frame_count > BMF_AUDIO_MAX_CALLBACK_FRAMES) counter->bad_frames++;
    if (bmf_platform_is_main_thread()) counter->wrong_thread = 1;
    if (frame_count > counter->max_frames) counter->max_frames = frame_count;
    for (i32 i = 0; i < 2 * frame_count; i++) out[i] = 0.0f;
    bmf_atomic_store_i64(&counter->frames, counter->frames + frame_count);
    bmf_atomic_store_i64(&counter->calls, counter->calls + 1);
}

// The WASAPI parts are win32's.
#if BMF_OS_WINDOWS
static void test_platform_audio_convert(bmf_test* t) {
    f32 stereo[6] = { 0.5f, -0.25f, 1.0f, 0.0f, -1.0f, -0.5f };
    f32 mono[3];
    win32_audio_convert(stereo, 3, mono, 1);
    bmf_check(t, mono[0] == 0.125f && mono[1] == 0.5f && mono[2] == -0.75f, __FILE__, __LINE__, "mono: (L + R) / 2");
    f32 two[6];
    win32_audio_convert(stereo, 3, two, 2);
    bmf_check_eq_mem(t, two, stereo, sizeof two, __FILE__, __LINE__, "stereo: copied");
    f32 six[18];
    for (i32 i = 0; i < 18; i++) six[i] = 9.0f;
    win32_audio_convert(stereo, 3, six, 6);
    b32 six_ok = 1;
    for (i32 frame = 0; frame < 3; frame++) {
        six_ok &= six[frame * 6 + 0] == stereo[frame * 2] && six[frame * 6 + 1] == stereo[frame * 2 + 1];
        for (i32 c = 2; c < 6; c++) six_ok &= six[frame * 6 + c] == 0.0f;
    }
    bmf_check(t, six_ok, __FILE__, __LINE__, "5.1: L and R in front, the rest silent");

    WAVEFORMATEX plain = { (u16)WIN32_WAVE_FORMAT_IEEE_FLOAT, 2, 48000, 384000, 8, 32, 0 };
    bmf_check(t, win32_audio_format_is_f32(&plain), __FILE__, __LINE__, "IEEE_FLOAT 32 is f32");
    plain.wBitsPerSample = 64;
    bmf_check(t, !win32_audio_format_is_f32(&plain), __FILE__, __LINE__, "64-bit float is not");
    WAVEFORMATEXTENSIBLE extensible;
    bmf_memset(&extensible, 0, sizeof extensible);
    extensible.Format.wFormatTag = (u16)WIN32_WAVE_FORMAT_EXTENSIBLE;
    extensible.Format.wBitsPerSample = 32;
    extensible.Format.cbSize = 22;
    extensible.SubFormat = WIN32_KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    bmf_check(t, win32_audio_format_is_f32(&extensible.Format), __FILE__, __LINE__, "extensible IEEE_FLOAT is f32");
    extensible.SubFormat = WIN32_KSDATAFORMAT_SUBTYPE_PCM;
    bmf_check(t, !win32_audio_format_is_f32(&extensible.Format), __FILE__, __LINE__, "extensible PCM 32 is not");
}

static void test_platform_audio_underrun_rule(bmf_test* t) {
    // Buffer of two or more periods: a normal wake finds about one period still queued.
    bmf_check(t, !win32_audio_is_underrun(480, 960, 480, 10000000), __FILE__, __LINE__, "2 periods: one queued");
    bmf_check(t, !win32_audio_is_underrun(1, 960, 480, 10000000), __FILE__, __LINE__, "2 periods: one frame queued");
    bmf_check(t, win32_audio_is_underrun(0, 960, 480, 10000000), __FILE__, __LINE__, "2 periods: empty");
    bmf_check(t, win32_audio_is_underrun(0, 1056, 480, 0), __FILE__, __LINE__, "2.2 periods: empty even on time");
    bmf_check(t, !win32_audio_is_underrun(576, 1056, 480, 40000000), __FILE__, __LINE__, "2.2 periods: queued, late wake (padding decides)");
    // Buffer below two periods: padding 0 is normal; only a wake later than the buffer lasts.
    bmf_check(t, !win32_audio_is_underrun(0, 480, 480, 10000000), __FILE__, __LINE__, "1 period: on time");
    bmf_check(t, !win32_audio_is_underrun(0, 480, 480, 15000000), __FILE__, __LINE__, "1 period: 15 ms (tolerance)");
    bmf_check(t, win32_audio_is_underrun(0, 480, 480, 15000001), __FILE__, __LINE__, "1 period: later than 1.5 periods");
    bmf_check(t, !win32_audio_is_underrun(0, 700, 480, 15000000), __FILE__, __LINE__, "1.46 periods: lasts one pass");
    bmf_check(t, win32_audio_is_underrun(0, 700, 480, 15000001), __FILE__, __LINE__, "1.46 periods: late");
    bmf_check(t, !win32_audio_is_underrun(0, 128, 128, 3999999), __FILE__, __LINE__, "128-frame period: 2.67 ms + tolerance");
    bmf_check(t, win32_audio_is_underrun(0, 128, 128, 4000001), __FILE__, __LINE__, "128-frame period: late");
    bmf_check(t, !win32_audio_is_underrun(0, 960, 0, 99000000), __FILE__, __LINE__, "no period known: never");
}

#endif

// The null device: win32 and Linux (linux_audio.c, task 3-28).
static void test_platform_audio_null_device(bmf_test* t) {
    static test_audio_counter counter;
    bmf_memset(&counter, 0, sizeof counter);
    bmf_audio_desc desc = { test_audio_count_render, &counter, 1 };
    bmf_platform_audio_open(&desc);
    // The thread's start (COM, MMCSS) takes up to tens of ms: measure the pace after it.
    bmf_platform_sleep_ns(50000000);
    bmf_audio_stats first = bmf_platform_audio_stats();
    i64 start = bmf_platform_time_ns();
    bmf_platform_sleep_ns(300000000);
    bmf_audio_stats stats = bmf_platform_audio_stats();
    i64 elapsed = bmf_platform_time_ns() - start;
    bmf_check(t, stats.mode == BMF_AUDIO_MODE_NULL && stats.opens == 0 && stats.open_failures == 0 && stats.wakes == 0,
              __FILE__, __LINE__, "null device: no device opened or tried");
    bmf_check(t, stats.period_frames == BMF_AUDIO_TARGET_PERIOD_FRAMES && stats.buffer_frames == 0 && stats.device_rate == 0,
              __FILE__, __LINE__, "null device: stats");
    // Real-time pace: everything due is rendered at each 10 ms wake, so each reading lags real
    // time by at most a wake plus scheduling slack.
    i64 expected = elapsed * BMF_AUDIO_SAMPLE_RATE / 1000000000;
    i64 rendered = stats.frames_rendered - first.frames_rendered;
    char message[160];
    bmf_fmt_buf(message, (i32)sizeof message, "null device renders in real time: %li frames in %li us (expected %li)",
                rendered, (i64)(elapsed / 1000), expected);
    bmf_check(t, rendered >= expected - 3 * BMF_AUDIO_TARGET_PERIOD_FRAMES && rendered <= expected + 3 * BMF_AUDIO_TARGET_PERIOD_FRAMES,
              __FILE__, __LINE__, message);
    bmf_platform_audio_close();
    i64 frames_at_close = bmf_atomic_load_i64(&counter.frames);
    bmf_check(t, frames_at_close >= stats.frames_rendered, __FILE__, __LINE__, "callback counted every frame");
    bmf_check(t, counter.bad_frames == 0 && counter.max_frames <= BMF_AUDIO_MAX_CALLBACK_FRAMES && !counter.wrong_thread,
              __FILE__, __LINE__, "callback: 1..1024 frames, on the audio thread");
    bmf_platform_sleep_ns(30000000);
    bmf_check(t, bmf_atomic_load_i64(&counter.frames) == frames_at_close, __FILE__, __LINE__, "no callback after close");
    stats = bmf_platform_audio_stats();
    bmf_check(t, stats.mode == BMF_AUDIO_MODE_CLOSED && stats.frames_rendered == 0, __FILE__, __LINE__, "closed: stats zero");
    bmf_platform_audio_close();   // safe when closed
}

// Waits up to timeout_ms for the first device open attempt to finish. Returns 1 when a device opened.
static b32 test_audio_wait_open(i64 opens_before, i32 timeout_ms) {
    for (i32 waited = 0; waited < timeout_ms; waited += 5) {
        bmf_audio_stats stats = bmf_platform_audio_stats();
        if (stats.opens > opens_before) return 1;
        if (stats.opens == opens_before && stats.open_failures > 0 && opens_before == 0) return 0;
        bmf_platform_sleep_ns(5000000);
    }
    return 0;
}

#if BMF_OS_WINDOWS
static void test_platform_audio_device(bmf_test* t) {
    static test_audio_counter counter;
    bmf_memset(&counter, 0, sizeof counter);
    bmf_audio_desc desc = { test_audio_count_render, &counter, 0 };
    bmf_platform_audio_open(&desc);
    if (!test_audio_wait_open(0, 2000)) {
        // No device: the stream runs as the null device and retries every BMF_AUDIO_RETRY_MS, and
        // at once on a default-device notification.
        i64 start = bmf_platform_time_ns();
        bmf_audio_stats first = bmf_platform_audio_stats();
        bmf_check(t, first.mode == BMF_AUDIO_MODE_NULL && first.open_failures >= 1 && first.opens == 0, __FILE__, __LINE__, "no device: null mode after a failed open");
        bmf_platform_sleep_ns(1000000000);
        bmf_audio_stats later = bmf_platform_audio_stats();
        i64 retries = later.open_failures - first.open_failures;
        char message[160];
        bmf_fmt_buf(message, (i32)sizeof message, "no device: %li retries in 1 s (every 200 ms)", retries);
        bmf_check(t, retries >= 4 && retries <= 6, __FILE__, __LINE__, message);
        i64 expected = (bmf_platform_time_ns() - start) * BMF_AUDIO_SAMPLE_RATE / 1000000000;
        bmf_check(t, later.frames_rendered - first.frames_rendered >= expected - 4 * BMF_AUDIO_TARGET_PERIOD_FRAMES &&
                     later.frames_rendered - first.frames_rendered <= expected + 4 * BMF_AUDIO_TARGET_PERIOD_FRAMES,
                  __FILE__, __LINE__, "no device: the callback still runs in real time");
        // Right after a scheduled retry, a notification retries at once (the next one is 200 ms away);
        // a notification for another role does not.
        static const WCHAR added_device[] = u"{test}";
        for (i32 role = 0; role < 2; role++) {
            i64 failures = bmf_platform_audio_stats().open_failures;
            for (i32 waited = 0; waited < 400 && bmf_platform_audio_stats().open_failures == failures; waited++) bmf_platform_sleep_ns(1000000);
            failures = bmf_platform_audio_stats().open_failures;
            win32_audio_notify.lpVtbl->OnDefaultDeviceChanged(&win32_audio_notify, WIN32_eRender, role == 0 ? WIN32_eMultimedia : WIN32_eConsole, added_device);
            bmf_platform_sleep_ns(50000000);
            i64 after = bmf_platform_audio_stats().open_failures;
            if (role == 0) bmf_check(t, after == failures, __FILE__, __LINE__, "no device: a multimedia-role notification does not retry");
            else bmf_check(t, after > failures, __FILE__, __LINE__, "no device: a console-role notification retries at once");
        }
        bmf_platform_audio_close();
        bmf_check(t, counter.bad_frames == 0 && !counter.wrong_thread, __FILE__, __LINE__, "callback frame counts and thread");
        bmf_test_note(t, "no audio output device on this machine: the WASAPI stream checks were skipped; the null fallback and retry checks ran");
        return;
    }
    bmf_audio_stats opened = bmf_platform_audio_stats();
    // Warm up first: the device starts some tens of ms after the open (31 ms measured on a 44.1 kHz
    // device in shared mode), which is latency, not rate; the rate is checked between two snapshots.
    bmf_platform_sleep_ns(200000000);
    bmf_audio_stats warm = bmf_platform_audio_stats();
    i64 warm_ns = bmf_platform_time_ns();
    i64 start_latency_us = (warm_ns - opened.last_open_ns) / 1000 - warm.frames_rendered * 1000000 / BMF_AUDIO_SAMPLE_RATE;
    bmf_platform_sleep_ns(1000000000);
    bmf_audio_stats stats = bmf_platform_audio_stats();
    i64 elapsed = bmf_platform_time_ns() - warm_ns;
    i64 measured_period_us = stats.wakes > warm.wakes ? elapsed / 1000 / (stats.wakes - warm.wakes) : 0;
    bmf_check(t, stats.mode == BMF_AUDIO_MODE_LOW_LATENCY || stats.mode == BMF_AUDIO_MODE_SHARED, __FILE__, __LINE__, "a WASAPI stream");
    bmf_check(t, stats.opens == 1 && stats.buffer_frames >= stats.period_frames && stats.period_frames > 0, __FILE__, __LINE__, "one open, buffer >= period");
    bmf_check(t, stats.underruns == 0, __FILE__, __LINE__, "no underrun in 1 s");
    // After the warm-up the stream consumes 48 kHz in real time: within two periods plus the buffer.
    i64 expected = elapsed * BMF_AUDIO_SAMPLE_RATE / 1000000000;
    i64 rendered = stats.frames_rendered - warm.frames_rendered;
    char follow[200];
    bmf_fmt_buf(follow, (i32)sizeof follow, "frames rendered follow real time: %li rendered, %li expected in %li us (start latency %li us)",
                rendered, expected, elapsed / 1000, start_latency_us);
    bmf_check(t, rendered >= expected - stats.period_frames * 2 - stats.buffer_frames &&
                 rendered <= expected + stats.buffer_frames + stats.period_frames * 2,
              __FILE__, __LINE__, follow);
    bmf_check(t, start_latency_us < 200000, __FILE__, __LINE__, follow);   // the device starts within the warm-up
    if (stats.mode == BMF_AUDIO_MODE_LOW_LATENCY)
        bmf_check(t, stats.period_frames <= BMF_AUDIO_TARGET_PERIOD_FRAMES && measured_period_us <= 10500,
                  __FILE__, __LINE__, "low latency: period <= 10 ms, measured too");
    bmf_check(t, counter.bad_frames == 0 && !counter.wrong_thread, __FILE__, __LINE__, "callback frame counts and thread");

    // Device change: call the registered notification object exactly as the audio service does.
    i64 request = bmf_platform_time_ns();
    static const WCHAR other_device[] = u"{test}";
    win32_audio_notify.lpVtbl->OnDefaultDeviceChanged(&win32_audio_notify, WIN32_eRender, WIN32_eMultimedia, other_device);
    bmf_platform_sleep_ns(100000000);
    bmf_check(t, bmf_platform_audio_stats().opens == 1, __FILE__, __LINE__, "another role does not reopen");
    request = bmf_platform_time_ns();
    win32_audio_notify.lpVtbl->OnDefaultDeviceChanged(&win32_audio_notify, WIN32_eRender, WIN32_eConsole, other_device);
    b32 reopened = test_audio_wait_open(1, 1000);
    bmf_audio_stats after = bmf_platform_audio_stats();
    i64 recovery_us = (after.last_open_ns - request) / 1000;
    bmf_check(t, reopened && recovery_us > 0 && recovery_us < 1000000, __FILE__, __LINE__, "default device change: reopened within 1 s");
    i64 frames_reopened = after.frames_rendered;
    bmf_platform_sleep_ns(200000000);
    after = bmf_platform_audio_stats();
    bmf_check(t, after.frames_rendered > frames_reopened + 4800 && after.underruns == stats.underruns,
              __FILE__, __LINE__, "the reopened stream plays without underruns");
    bmf_platform_audio_close();

    char note[400];
    bmf_fmt_buf(note, (i32)sizeof note,
                "mode %s, device %i Hz %i ch, period %i frames (measured %li us over %li wakes), buffer %i, wake max %li us, render max %li us, underruns %li, reopen %li us",
                stats.mode == BMF_AUDIO_MODE_LOW_LATENCY ? "low_latency" : "shared", stats.device_rate, stats.device_channels,
                stats.period_frames, (i64)measured_period_us, (i64)stats.wakes, stats.buffer_frames,
                (i64)(stats.wake_max_ns / 1000), (i64)(stats.render_max_ns / 1000), (i64)stats.underruns,
                (i64)recovery_us);
    bmf_test_note(t, note);
}
#endif

// The Linux device (task 3-28, linux_audio.c): the PipeWire format POD, the two underrun rules,
// the ALSA write loop and the PipeWire process callback driven through stand-in library functions
// (the real libraries may be missing: WSL has neither), and the real default device.
#if BMF_OS_LINUX
static void test_platform_audio_spa_format(bmf_test* t) {
    // Hand-computed from SPA's POD layout (spa/pod/pod.h: a POD is {u32 body size, u32 type} and a
    // body padded to 8 bytes; an object body is {object type, param id} and then properties
    // {key, flags, value POD}) with the constants of spa/param/format.h, spa/param/audio/raw.h and
    // spa/utils/type.h. Little-endian words; 168 bytes.
    static const u32 expected[42] = {
        160, 15,                          // Object POD: 160-byte body, SPA_TYPE_Object
        0x40003, 3,                       // SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat
        1, 0, 4, 3, 1, 0,                 // SPA_FORMAT_mediaType: Id SPA_MEDIA_TYPE_audio (+ padding)
        2, 0, 4, 3, 1, 0,                 // SPA_FORMAT_mediaSubtype: Id SPA_MEDIA_SUBTYPE_raw
        0x10001, 0, 4, 3, 0x11B, 0,       // SPA_FORMAT_AUDIO_format: Id SPA_AUDIO_FORMAT_F32_LE (0x100 + 27)
        0x10003, 0, 4, 4, 48000, 0,       // SPA_FORMAT_AUDIO_rate: Int 48000
        0x10004, 0, 4, 4, 2, 0,           // SPA_FORMAT_AUDIO_channels: Int 2
        0x10005, 0, 16, 13, 4, 3, 3, 4,   // SPA_FORMAT_AUDIO_position: Array (child {4, Id}) FL (3), FR (4)
    };
    u64 storage[21];
    bmf_memset(storage, 0xEE, sizeof storage);
    i32 size = linux_spa_audio_format((u32*)storage);
    bmf_check(t, size == 168, __FILE__, __LINE__, "the EnumFormat POD is 168 bytes");
    bmf_check_eq_mem(t, storage, expected, sizeof expected, __FILE__, __LINE__, "the EnumFormat POD equals the hand-computed bytes");
    static const u8 first_bytes[8] = { 0xA0, 0, 0, 0, 0x0F, 0, 0, 0 };
    bmf_check_eq_mem(t, storage, first_bytes, sizeof first_bytes, __FILE__, __LINE__, "byte order: little-endian header");
}

static void test_platform_audio_linux_underrun_rule(bmf_test* t) {
    // ALSA: what a return value of snd_pcm_wait, _avail_update or _writei means.
    bmf_check(t, linux_audio_alsa_outcome(0) == LINUX_ALSA_OK && linux_audio_alsa_outcome(480) == LINUX_ALSA_OK, __FILE__, __LINE__, "frames: ok");
    bmf_check(t, linux_audio_alsa_outcome(-LINUX_EAGAIN) == LINUX_ALSA_RETRY, __FILE__, __LINE__, "-EAGAIN: retry");
    bmf_check(t, linux_audio_alsa_outcome(-LINUX_EINTR) == LINUX_ALSA_RETRY, __FILE__, __LINE__, "-EINTR: retry");
    bmf_check(t, linux_audio_alsa_outcome(-LINUX_EPIPE) == LINUX_ALSA_UNDERRUN, __FILE__, __LINE__, "-EPIPE: an underrun");
    bmf_check(t, linux_audio_alsa_outcome(-LINUX_ESTRPIPE) == LINUX_ALSA_REOPEN, __FILE__, __LINE__, "-ESTRPIPE (suspend): reopen");
    bmf_check(t, linux_audio_alsa_outcome(-LINUX_ENODEV) == LINUX_ALSA_REOPEN, __FILE__, __LINE__, "-ENODEV (unplugged): reopen");
    bmf_check(t, linux_audio_alsa_outcome(-LINUX_EBADFD) == LINUX_ALSA_REOPEN, __FILE__, __LINE__, "-EBADFD: reopen");
    bmf_check(t, linux_audio_alsa_outcome(-LINUX_EIO) == LINUX_ALSA_REOPEN, __FILE__, __LINE__, "-EIO: reopen");
    // PipeWire: a cycle without a buffer, or a wake later than the previous quantum plus half a quantum.
    bmf_check(t, linux_audio_pipewire_is_underrun(0, 480, 10000000), __FILE__, __LINE__, "pipewire: no buffer to fill");
    bmf_check(t, linux_audio_pipewire_is_underrun(0, 0, 0), __FILE__, __LINE__, "pipewire: no buffer, even at the first wake");
    bmf_check(t, !linux_audio_pipewire_is_underrun(1, 480, 10000000), __FILE__, __LINE__, "pipewire: 480 frames, on time");
    bmf_check(t, !linux_audio_pipewire_is_underrun(1, 480, 15000000), __FILE__, __LINE__, "pipewire: 480 frames, 15 ms (tolerance)");
    bmf_check(t, linux_audio_pipewire_is_underrun(1, 480, 15000001), __FILE__, __LINE__, "pipewire: 480 frames, later than 1.5 quanta");
    bmf_check(t, !linux_audio_pipewire_is_underrun(1, 1024, 31999999), __FILE__, __LINE__, "pipewire: 1024 frames (21 333 333 ns), 31 999 999 ns");
    bmf_check(t, linux_audio_pipewire_is_underrun(1, 1024, 32000000), __FILE__, __LINE__, "pipewire: 1024 frames, 32 ms: late");
    bmf_check(t, !linux_audio_pipewire_is_underrun(1, 0, 99000000), __FILE__, __LINE__, "pipewire: no quantum known yet: never");
    bmf_check(t, !linux_audio_pipewire_is_underrun(1, 480, 0), __FILE__, __LINE__, "pipewire: the first wake after a start");
}

// Stand-ins for libasound: scripted results, recorded arguments.
static struct {
    const char* name;
    i32 stream, mode, access, format, rate_resample, dir;
    u32 channels, rate;
    u64 period_asked, buffer_asked;
    i32 opens, closes, recovers, recover_error, waits;
    i32 wait_result;               // next snd_pcm_wait result
    i64 avail;                     // next snd_pcm_avail_update result
    i64 write_result;              // 0: accept everything; else returned once by the next snd_pcm_writei
    i64 frames_written;
    i64 max_write;
    i32 writes;
    f32 first_sample;              // of the last write
} test_alsa;
static i32 test_alsa_open(void** pcm, const char* name, i32 stream, i32 mode) {
    test_alsa.name = name; test_alsa.stream = stream; test_alsa.mode = mode; test_alsa.opens++;
    *pcm = &test_alsa;
    return 0;
}
static i32 test_alsa_close(void* pcm) { test_alsa.closes++; return 0; }
static u64 test_alsa_hw_params_sizeof(void) { return 608; }
static i32 test_alsa_hw_params_any(void* pcm, void* params) { return 0; }
static i32 test_alsa_set_access(void* pcm, void* params, i32 access) { test_alsa.access = access; return 0; }
static i32 test_alsa_set_format(void* pcm, void* params, i32 format) { test_alsa.format = format; return 0; }
static i32 test_alsa_set_channels(void* pcm, void* params, u32 channels) { test_alsa.channels = channels; return 0; }
static i32 test_alsa_set_rate_resample(void* pcm, void* params, u32 enable) { test_alsa.rate_resample = (i32)enable; return 0; }
static i32 test_alsa_set_rate(void* pcm, void* params, u32 rate, i32 dir) { test_alsa.rate = rate; return 0; }
static i32 test_alsa_set_period_near(void* pcm, void* params, u64* frames, i32* dir) { test_alsa.period_asked = *frames; *frames = 512; return 0; }
static i32 test_alsa_set_buffer_near(void* pcm, void* params, u64* frames) { test_alsa.buffer_asked = *frames; *frames = 1536; return 0; }
static i32 test_alsa_hw_params(void* pcm, void* params) { return 0; }
static i32 test_alsa_get_period(const void* params, u64* frames, i32* dir) { *frames = 512; return 0; }
static i32 test_alsa_get_buffer(const void* params, u64* frames) { *frames = 1536; return 0; }
static i32 test_alsa_wait(void* pcm, i32 timeout_ms) {
    test_alsa.waits++;
    i32 result = test_alsa.wait_result;
    test_alsa.wait_result = 1;
    return result;
}
static i64 test_alsa_avail(void* pcm) { return test_alsa.avail; }
static i64 test_alsa_writei(void* pcm, const void* buffer, u64 frames) {
    if (test_alsa.write_result) {
        i64 result = test_alsa.write_result;
        test_alsa.write_result = 0;
        return result;
    }
    i64 take = (i64)frames < test_alsa.avail ? (i64)frames : test_alsa.avail;
    if (take <= 0) return -LINUX_EAGAIN;
    test_alsa.avail -= take;
    test_alsa.frames_written += take;
    test_alsa.writes++;
    if ((i64)frames > test_alsa.max_write) test_alsa.max_write = (i64)frames;
    test_alsa.first_sample = ((const f32*)buffer)[0];
    return take;
}
static i32 test_alsa_recover(void* pcm, i32 error, i32 silent) { test_alsa.recovers++; test_alsa.recover_error = error; return 0; }
static const char* test_alsa_strerror(i32 error) { return "stand-in error"; }

// Renders frame numbers (as floats) so a test can see which frames went where.
static struct { i64 frames; i32 calls, max_frames, bad_frames; b32 fpu_ok; } test_audio_numbered;
static void test_audio_numbered_render(void* user, f32* out, i32 frame_count) {
    if (frame_count < 1 || frame_count > BMF_AUDIO_MAX_CALLBACK_FRAMES) test_audio_numbered.bad_frames++;
    if (frame_count > test_audio_numbered.max_frames) test_audio_numbered.max_frames = frame_count;
    if (!bmf_fpu_check()) test_audio_numbered.fpu_ok = 0;
    for (i32 i = 0; i < frame_count; i++) {
        out[2 * i] = (f32)(test_audio_numbered.frames + i);
        out[2 * i + 1] = 0.5f;
    }
    test_audio_numbered.frames += frame_count;
    test_audio_numbered.calls++;
}

static __typeof__(linux_audio) test_audio_saved_state;
static __typeof__(linux_audio_api) test_audio_saved_api;

static void test_platform_audio_alsa_stream(bmf_test* t) {
    BMF_ASSERT(!linux_audio.thread.handle);
    bmf_memcpy(&test_audio_saved_state, &linux_audio, sizeof linux_audio);
    bmf_memcpy(&test_audio_saved_api, &linux_audio_api, sizeof linux_audio_api);
    bmf_memset(&test_alsa, 0, sizeof test_alsa);
    bmf_memset(&test_audio_numbered, 0, sizeof test_audio_numbered);
    test_audio_numbered.fpu_ok = 1;
    linux_audio_api.snd_pcm_open = test_alsa_open;
    linux_audio_api.snd_pcm_close = test_alsa_close;
    linux_audio_api.snd_pcm_hw_params_sizeof = test_alsa_hw_params_sizeof;
    linux_audio_api.snd_pcm_hw_params_any = test_alsa_hw_params_any;
    linux_audio_api.snd_pcm_hw_params_set_access = test_alsa_set_access;
    linux_audio_api.snd_pcm_hw_params_set_format = test_alsa_set_format;
    linux_audio_api.snd_pcm_hw_params_set_channels = test_alsa_set_channels;
    linux_audio_api.snd_pcm_hw_params_set_rate_resample = test_alsa_set_rate_resample;
    linux_audio_api.snd_pcm_hw_params_set_rate = test_alsa_set_rate;
    linux_audio_api.snd_pcm_hw_params_set_period_size_near = test_alsa_set_period_near;
    linux_audio_api.snd_pcm_hw_params_set_buffer_size_near = test_alsa_set_buffer_near;
    linux_audio_api.snd_pcm_hw_params = test_alsa_hw_params;
    linux_audio_api.snd_pcm_hw_params_get_period_size = test_alsa_get_period;
    linux_audio_api.snd_pcm_hw_params_get_buffer_size = test_alsa_get_buffer;
    linux_audio_api.snd_pcm_wait = test_alsa_wait;
    linux_audio_api.snd_pcm_avail_update = test_alsa_avail;
    linux_audio_api.snd_pcm_writei = test_alsa_writei;
    linux_audio_api.snd_pcm_recover = test_alsa_recover;
    linux_audio_api.snd_strerror = test_alsa_strerror;
    linux_audio.desc.render = test_audio_numbered_render;
    linux_audio.desc.user = 0;
    linux_audio.stop_requested = 0;
    linux_audio.stat_underruns = linux_audio.stat_wakes = linux_audio.stat_opens = linux_audio.stat_frames_rendered = 0;
    test_alsa.wait_result = 1;

    b32 opened = linux_alsa_open();
    bmf_check(t, opened && test_alsa.opens == 1 && bmf_cstr_eq(test_alsa.name, "default") && test_alsa.stream == 0 && test_alsa.mode == 1,
              __FILE__, __LINE__, "open: \"default\", playback, non-blocking");
    bmf_check(t, test_alsa.access == 3 && test_alsa.format == 14 && test_alsa.channels == 2 && test_alsa.rate == 48000 && test_alsa.rate_resample == 1,
              __FILE__, __LINE__, "open: RW interleaved, FLOAT_LE, 2 channels, 48000 Hz, soft resampling");
    bmf_check(t, test_alsa.period_asked == 480 && test_alsa.buffer_asked == 3 * 512, __FILE__, __LINE__,
              "open: period near 480, buffer near 3 of the periods the device gave");
    bmf_audio_stats stats = bmf_platform_audio_stats();
    bmf_check(t, stats.mode == BMF_AUDIO_MODE_ALSA && stats.period_frames == 512 && stats.buffer_frames == 1536 && stats.opens == 1 &&
                 stats.device_rate == 48000 && stats.device_channels == 2,
              __FILE__, __LINE__, "open: stats (mode alsa, the device's period and buffer)");

    // First round: the whole buffer (1536 frames) in chunks of at most 1024; no wake counted yet.
    test_alsa.avail = 1536;
    bmf_check(t, linux_alsa_step() && test_alsa.frames_written == 1536 && test_alsa.max_write <= 1024 && test_audio_numbered.frames == 1536,
              __FILE__, __LINE__, "prefill: the whole buffer, chunks of <= 1024 frames");
    bmf_check(t, bmf_platform_audio_stats().wakes == 0 && bmf_platform_audio_stats().frames_rendered == 1536, __FILE__, __LINE__, "prefill: no wake counted");
    // A normal round: one period.
    test_alsa.avail = 512;
    bmf_check(t, linux_alsa_step() && test_alsa.frames_written == 2048 && bmf_platform_audio_stats().wakes == 1, __FILE__, __LINE__, "a period: written, one wake");
    // -EPIPE from writei: counted, recovered, and the rendered frames go out next round (none lost or repeated).
    test_alsa.avail = 512;
    test_alsa.write_result = -LINUX_EPIPE;
    b32 kept_going = linux_alsa_step();
    bmf_check(t, kept_going && bmf_platform_audio_stats().underruns == 1 && test_alsa.recovers == 1 && test_alsa.recover_error == -LINUX_EPIPE,
              __FILE__, __LINE__, "writei -EPIPE: one underrun, snd_pcm_recover(-EPIPE), the stream goes on");
    test_alsa.avail = 1536;
    bmf_check(t, linux_alsa_step() && test_alsa.frames_written == test_audio_numbered.frames && test_audio_numbered.frames == 2048 + 1536,
              __FILE__, __LINE__, "after the underrun: every rendered frame written once");
    // -EPIPE from snd_pcm_wait (the stream stopped in XRUN): counted and recovered too.
    test_alsa.wait_result = -LINUX_EPIPE;
    bmf_check(t, linux_alsa_step() && bmf_platform_audio_stats().underruns == 2 && test_alsa.recovers == 2, __FILE__, __LINE__, "wait -EPIPE: an underrun");
    // -EAGAIN from writei: nothing lost, retried later.
    test_alsa.avail = 512;
    test_alsa.write_result = -LINUX_EAGAIN;
    i64 rendered_before = test_audio_numbered.frames;
    bmf_check(t, linux_alsa_step() && bmf_platform_audio_stats().underruns == 2, __FILE__, __LINE__, "writei -EAGAIN: no underrun");
    test_alsa.avail = 512;
    bmf_check(t, linux_alsa_step() && test_alsa.frames_written == test_audio_numbered.frames && test_audio_numbered.frames == rendered_before + 512,
              __FILE__, __LINE__, "after -EAGAIN: the pending frames written, not rendered again");
    bmf_check(t, test_alsa.first_sample == (f32)(test_alsa.frames_written - 512), __FILE__, __LINE__, "frames go out in order");
    // No room for longer than BMF_AUDIO_STALL_MS: a stall (reopen).
    test_alsa.avail = 0;
    bmf_check(t, linux_alsa_step(), __FILE__, __LINE__, "no room for a moment: fine");
    linux_audio.alsa_last_progress_ns = bmf_platform_time_ns() - (i64)(BMF_AUDIO_STALL_MS + 10) * 1000000;
    bmf_check(t, !linux_alsa_step(), __FILE__, __LINE__, "no room for 210 ms: a stall, reopen");
    // A lost device: reopen, with the step and the error in the failure text.
    test_alsa.wait_result = -LINUX_ENODEV;
    bmf_check(t, !linux_alsa_step() && bmf_platform_audio_stats().underruns == 2, __FILE__, __LINE__, "wait -ENODEV: reopen, not an underrun");
    bmf_check(t, bmf_cstr_eq(linux_audio.failure, "ALSA: snd_pcm_wait: stand-in error (-19)"), __FILE__, __LINE__, linux_audio.failure);
    linux_alsa_close();
    bmf_check(t, test_alsa.closes == 1 && !linux_audio.alsa_pcm, __FILE__, __LINE__, "closed");
    bmf_check(t, test_audio_numbered.bad_frames == 0 && test_audio_numbered.fpu_ok, __FILE__, __LINE__, "callback: 1..1024 frames, MXCSR ours");

    bmf_memcpy(&linux_audio, &test_audio_saved_state, sizeof linux_audio);
    bmf_memcpy(&linux_audio_api, &test_audio_saved_api, sizeof linux_audio_api);
}

// Stand-ins for the two pw_stream buffer calls.
static struct {
    linux_pw_buffer buffer;
    linux_spa_buffer spa;
    linux_spa_data data;
    linux_spa_chunk chunk;
    b32 give_buffer;
    i32 dequeues, queues;
    f32 samples[2 * 4096];
} test_pw;
static linux_pw_buffer* test_pw_dequeue(void* stream) {
    test_pw.dequeues++;
    return test_pw.give_buffer ? &test_pw.buffer : 0;
}
static i32 test_pw_queue(void* stream, linux_pw_buffer* buffer) {
    test_pw.queues++;
    return 0;
}
static void test_pw_offer(u32 max_frames, u64 requested) {
    bmf_memset(&test_pw.chunk, 0, sizeof test_pw.chunk);
    test_pw.data.max_size = max_frames * 8;
    test_pw.data.data = test_pw.samples;
    test_pw.data.chunk = &test_pw.chunk;
    test_pw.spa.data_count = 1;
    test_pw.spa.datas = &test_pw.data;
    test_pw.buffer.buffer = &test_pw.spa;
    test_pw.buffer.requested = requested;
    test_pw.give_buffer = 1;
}

static void test_platform_audio_pipewire_process(bmf_test* t) {
    BMF_ASSERT(!linux_audio.thread.handle);
    bmf_memcpy(&test_audio_saved_state, &linux_audio, sizeof linux_audio);
    bmf_memcpy(&test_audio_saved_api, &linux_audio_api, sizeof linux_audio_api);
    bmf_memset(&test_pw, 0, sizeof test_pw);
    bmf_memset(&test_audio_numbered, 0, sizeof test_audio_numbered);
    test_audio_numbered.fpu_ok = 1;
    linux_audio_api.pw_stream_dequeue_buffer = test_pw_dequeue;
    linux_audio_api.pw_stream_queue_buffer = test_pw_queue;
    linux_audio.pw_stream = &test_pw;
    linux_audio.pipewire_has_requested = 1;
    linux_audio.desc.render = test_audio_numbered_render;
    linux_audio.render_lock = 0;
    linux_audio.pw_started = 0;
    linux_audio.pw_last_wake_ns = 0;
    linux_audio.pw_quantum = 0;
    linux_audio.stat_underruns = linux_audio.stat_wakes = linux_audio.stat_frames_rendered = 0;

    // PipeWire's data thread runs with its own FPU control (x86_64: flush-to-zero and
    // denormals-are-zero set, as a thread inheriting MXCSR 0x9FC0 would; arm64: FZ, DN and round
    // toward zero in FPCR): the callback renders with bmf's mode and puts PipeWire's back (task
    // 3-36a: bmf_fpu_save and bmf_fpu_restore, the pair AAudio's callback uses).
    u64 foreign_fpu = BMF_ARCH_ARM64 ? ((1ull << 24) | (1ull << 25) | (3ull << 22)) : 0x9FC0;
    u64 fpu_mask = BMF_ARCH_ARM64 ? (u64)BMF_FPCR_CONTROL_MASK : (0xFFFFu & ~(u64)BMF_MXCSR_STATUS_FLAGS);
    bmf_fpu_restore(foreign_fpu);
    test_pw_offer(8192, 480);
    linux_pw_on_process(0);
    u64 fpu_after = bmf_fpu_save();
    bmf_fpu_setup();
    bmf_check(t, (fpu_after & fpu_mask) == foreign_fpu && test_audio_numbered.fpu_ok, __FILE__, __LINE__,
              "bmf's FPU mode while rendering, PipeWire's (MXCSR 0x9FC0 or FPCR FZ|DN|RZ) restored after");
    bmf_check(t, test_audio_numbered.frames == 480 && test_pw.chunk.offset == 0 && test_pw.chunk.stride == 8 && test_pw.chunk.size == 480 * 8 &&
                 test_pw.queues == 1 && linux_audio.pw_started && !linux_audio.render_lock,
              __FILE__, __LINE__, "requested 480: 480 frames, chunk {0, 3840, 8}, queued, started, lock free");
    bmf_check(t, test_pw.samples[2 * 479] == 479.0f && test_pw.samples[2 * 479 + 1] == 0.5f, __FILE__, __LINE__, "rendered straight into the buffer");
    bmf_audio_stats stats = bmf_platform_audio_stats();
    bmf_check(t, stats.wakes == 0 && stats.underruns == 0 && stats.period_frames == 480 && stats.buffer_frames == 8192 && stats.frames_rendered == 480,
              __FILE__, __LINE__, "the first wake: no wake or underrun counted; period and buffer");
    // A bigger quantum: chunks of at most 1024 frames.
    test_pw_offer(8192, 2048);
    linux_pw_on_process(0);
    bmf_check(t, test_audio_numbered.frames == 480 + 2048 && test_audio_numbered.max_frames <= 1024 && test_pw.chunk.size == 2048 * 8,
              __FILE__, __LINE__, "requested 2048: two 1024-frame calls");
    bmf_check(t, bmf_platform_audio_stats().wakes == 1 && bmf_platform_audio_stats().underruns == 0, __FILE__, __LINE__, "one wake, on time");
    // requested above the buffer: the buffer's size. requested 0 or unknown (before 0.3.49): 480.
    test_pw_offer(256, 480);
    linux_pw_on_process(0);
    bmf_check(t, test_pw.chunk.size == 256 * 8, __FILE__, __LINE__, "requested 480 in a 256-frame buffer: 256 frames");
    test_pw_offer(8192, 0);
    linux_pw_on_process(0);
    bmf_check(t, test_pw.chunk.size == 480 * 8, __FILE__, __LINE__, "requested 0: 480 frames");
    linux_audio.pipewire_has_requested = 0;
    test_pw_offer(8192, 999);
    linux_pw_on_process(0);
    bmf_check(t, test_pw.chunk.size == 480 * 8, __FILE__, __LINE__, "no `requested` field (PipeWire < 0.3.49): 480 frames");
    linux_audio.pipewire_has_requested = 1;
    // No buffer: an underrun, nothing queued.
    i32 queues = test_pw.queues;
    test_pw.give_buffer = 0;
    linux_pw_on_process(0);
    bmf_check(t, bmf_platform_audio_stats().underruns == 1 && test_pw.queues == queues, __FILE__, __LINE__, "no buffer: an underrun, nothing queued");
    // A late wake (a cycle went by): an underrun.
    test_pw_offer(8192, 480);
    linux_audio.pw_quantum = 480;
    linux_audio.pw_last_wake_ns = bmf_platform_time_ns() - 30000000;
    linux_pw_on_process(0);
    bmf_check(t, bmf_platform_audio_stats().underruns == 2 && bmf_platform_audio_stats().wake_max_ns >= 30000000, __FILE__, __LINE__,
              "a wake 30 ms after a 10 ms quantum: an underrun, wake_max");
    // The hand-over: while our thread holds the render lock (its last null chunk), the callback
    // writes silence and does not take the stream over.
    linux_audio.pw_started = 0;
    linux_audio.render_lock = 1;
    i64 frames_before = test_audio_numbered.frames;
    test_pw.samples[0] = 7.0f;
    test_pw_offer(8192, 480);
    linux_pw_on_process(0);
    bmf_check(t, test_audio_numbered.frames == frames_before && test_pw.samples[0] == 0.0f && test_pw.chunk.size == 480 * 8 && !linux_audio.pw_started &&
                 linux_audio.render_lock == 1,
              __FILE__, __LINE__, "render lock held: silence, not started, the lock untouched");
    linux_audio.render_lock = 0;
    bmf_check(t, test_audio_numbered.bad_frames == 0, __FILE__, __LINE__, "callback: 1..1024 frames");

    bmf_memcpy(&linux_audio, &test_audio_saved_state, sizeof linux_audio);
    bmf_memcpy(&linux_audio_api, &test_audio_saved_api, sizeof linux_audio_api);
}

// The real default device: PipeWire, else ALSA, else the null stream with retries (WSL has no
// audio library at all; the test says which case ran).
static void test_platform_audio_linux_device(bmf_test* t) {
    static test_audio_counter counter;
    bmf_memset(&counter, 0, sizeof counter);
    bmf_audio_desc desc = { test_audio_count_render, &counter, 0 };
    bmf_platform_audio_open(&desc);
    if (!test_audio_wait_open(0, 2000)) {
        i64 start = bmf_platform_time_ns();
        bmf_audio_stats first = bmf_platform_audio_stats();
        bmf_check(t, first.mode == BMF_AUDIO_MODE_NULL && first.open_failures >= 1 && first.opens == 0, __FILE__, __LINE__, "no device: null mode after a failed open");
        bmf_platform_sleep_ns(1000000000);
        bmf_audio_stats later = bmf_platform_audio_stats();
        i64 retries = later.open_failures - first.open_failures;
        char message[200];
        bmf_fmt_buf(message, (i32)sizeof message, "no device: %li retries in 1 s (every 200 ms, or 700 ms when PipeWire connects but never starts)", retries);
        b32 pipewire_pending = linux_audio.pipewire_loaded && linux_audio.allow_pipewire;
        bmf_check(t, pipewire_pending ? retries >= 1 && retries <= 2 : retries >= 4 && retries <= 6, __FILE__, __LINE__, message);
        i64 expected = (bmf_platform_time_ns() - start) * BMF_AUDIO_SAMPLE_RATE / 1000000000;
        bmf_check(t, later.frames_rendered - first.frames_rendered >= expected - 4 * BMF_AUDIO_TARGET_PERIOD_FRAMES &&
                     later.frames_rendered - first.frames_rendered <= expected + 4 * BMF_AUDIO_TARGET_PERIOD_FRAMES,
                  __FILE__, __LINE__, "no device: the callback still runs in real time");
        // Right after a scheduled retry, bmf_platform_audio_reopen retries at once.
        i64 failures = bmf_platform_audio_stats().open_failures;
        for (i32 waited = 0; waited < 1000 && bmf_platform_audio_stats().open_failures == failures; waited++) bmf_platform_sleep_ns(1000000);
        failures = bmf_platform_audio_stats().open_failures;
        bmf_platform_audio_reopen();
        bmf_platform_sleep_ns(pipewire_pending ? 600000000 : 50000000);
        bmf_check(t, bmf_platform_audio_stats().open_failures > failures, __FILE__, __LINE__, "no device: bmf_platform_audio_reopen retries at once");
        bmf_platform_audio_close();
        i64 frames_at_close = bmf_atomic_load_i64(&counter.frames);
        bmf_platform_sleep_ns(30000000);
        bmf_check(t, bmf_atomic_load_i64(&counter.frames) == frames_at_close, __FILE__, __LINE__, "no callback after close");
        bmf_check(t, counter.bad_frames == 0 && !counter.wrong_thread, __FILE__, __LINE__, "callback frame counts and thread");
        char note[700];
        bmf_fmt_buf(note, (i32)sizeof note, "no audio output here, so the device checks were skipped (the null fallback and retries ran): PipeWire: %s; ALSA: %s; last attempt: %s",
                    linux_audio.pipewire_loaded ? "loaded" : linux_audio.pipewire_error, linux_audio.alsa_loaded ? "loaded" : linux_audio.alsa_error,
                    linux_audio.failure);
        bmf_test_note(t, note);
        return;
    }
    bmf_audio_stats opened = bmf_platform_audio_stats();
    bmf_platform_sleep_ns(200000000);   // warm up: the rate is checked between two snapshots
    bmf_audio_stats warm = bmf_platform_audio_stats();
    i64 warm_ns = bmf_platform_time_ns();
    i64 start_latency_us = (warm_ns - opened.last_open_ns) / 1000 - warm.frames_rendered * 1000000 / BMF_AUDIO_SAMPLE_RATE;
    bmf_platform_sleep_ns(1000000000);
    bmf_audio_stats stats = bmf_platform_audio_stats();
    i64 elapsed = bmf_platform_time_ns() - warm_ns;
    i64 measured_period_us = stats.wakes > warm.wakes ? elapsed / 1000 / (stats.wakes - warm.wakes) : 0;
    bmf_check(t, stats.mode == BMF_AUDIO_MODE_PIPEWIRE || stats.mode == BMF_AUDIO_MODE_ALSA, __FILE__, __LINE__, "a PipeWire or ALSA stream");
    bmf_check(t, stats.opens == 1 && stats.buffer_frames >= stats.period_frames && stats.period_frames > 0, __FILE__, __LINE__, "one open, buffer >= period");
    bmf_check(t, stats.underruns == 0, __FILE__, __LINE__, "no underrun in 1 s");
    i64 expected = elapsed * BMF_AUDIO_SAMPLE_RATE / 1000000000;
    i64 rendered = stats.frames_rendered - warm.frames_rendered;
    char follow[200];
    bmf_fmt_buf(follow, (i32)sizeof follow, "frames rendered follow real time: %li rendered, %li expected in %li us (start latency %li us)",
                rendered, expected, elapsed / 1000, start_latency_us);
    bmf_check(t, rendered >= expected - stats.period_frames * 2 - stats.buffer_frames &&
                 rendered <= expected + stats.buffer_frames + stats.period_frames * 2,
              __FILE__, __LINE__, follow);
    bmf_check(t, counter.bad_frames == 0 && !counter.wrong_thread, __FILE__, __LINE__, "callback frame counts and thread");
    i64 request = bmf_platform_time_ns();
    bmf_platform_audio_reopen();
    b32 reopened = test_audio_wait_open(1, 1500);
    bmf_audio_stats after = bmf_platform_audio_stats();
    i64 recovery_us = (after.last_open_ns - request) / 1000;
    bmf_check(t, reopened && recovery_us > 0 && recovery_us < 1000000, __FILE__, __LINE__, "reopen: open again within 1 s");
    i64 frames_reopened = after.frames_rendered;
    bmf_platform_sleep_ns(200000000);
    after = bmf_platform_audio_stats();
    bmf_check(t, after.frames_rendered > frames_reopened + 4800 && after.underruns == stats.underruns, __FILE__, __LINE__,
              "the reopened stream plays without underruns");
    bmf_platform_audio_close();
    i64 frames_at_close = bmf_atomic_load_i64(&counter.frames);
    bmf_platform_sleep_ns(30000000);
    bmf_check(t, bmf_atomic_load_i64(&counter.frames) == frames_at_close, __FILE__, __LINE__, "no callback after close");
    char note[400];
    bmf_fmt_buf(note, (i32)sizeof note,
                "mode %s, period %i frames (measured %li us over %li wakes), buffer %i, wake max %li us, render max %li us, underruns %li, reopen %li us",
                stats.mode == BMF_AUDIO_MODE_PIPEWIRE ? "pipewire" : "alsa", stats.period_frames, (i64)measured_period_us, (i64)stats.wakes,
                stats.buffer_frames, (i64)(stats.wake_max_ns / 1000), (i64)(stats.render_max_ns / 1000), (i64)stats.underruns, (i64)recovery_us);
    bmf_test_note(t, note);
}
#endif

// test.exe --audio-soak SECONDS: plays silence on the default device for SECONDS and prints a
// stats line every 10 s and a final {"audio_soak":...,"ok":B} line. ok when a device stayed open
// (one open) and no underrun was counted. Returns the exit code.
static i32 test_audio_soak_main(i32 seconds) {
    static test_audio_counter counter;
    bmf_audio_desc desc = { test_audio_count_render, &counter, 0 };
    bmf_platform_audio_open(&desc);
    b32 opened = test_audio_wait_open(0, 2000);
    i64 start = bmf_platform_time_ns();
    char line[512];
    bmf_audio_stats stats = bmf_platform_audio_stats();
    for (i32 elapsed = 0; opened && elapsed < seconds;) {
        i32 step = seconds - elapsed < 10 ? seconds - elapsed : 10;
        bmf_platform_sleep_ns((i64)step * 1000000000);
        elapsed += step;
        stats = bmf_platform_audio_stats();
        i32 length = bmf_fmt_buf(line, (i32)sizeof line,
                                 "{\"audio_soak\":\"progress\",\"seconds\":%i,\"frames\":%li,\"wakes\":%li,\"underruns\":%li,\"opens\":%li,\"wake_max_us\":%li,\"render_max_us\":%li}\n",
                                 elapsed, (i64)stats.frames_rendered, (i64)stats.wakes, (i64)stats.underruns,
                                 (i64)stats.opens, (i64)(stats.wake_max_ns / 1000), (i64)(stats.render_max_ns / 1000));
        bmf_platform_write(BMF_STREAM_STDOUT, line, length);
    }
    i64 total_ms = (bmf_platform_time_ns() - start) / 1000000;
    bmf_platform_audio_close();
    b32 ok = opened && stats.opens == 1 && stats.underruns == 0;
    i32 length = bmf_fmt_buf(line, (i32)sizeof line,
                             "{\"audio_soak\":\"done\",\"ok\":%i,\"device_opened\":%i,\"ms\":%li,\"mode\":%i,\"period_frames\":%i,\"buffer_frames\":%i,\"frames\":%li,\"underruns\":%li,\"opens\":%li}\n",
                             ok, opened, (i64)total_ms, (i32)stats.mode, stats.period_frames, stats.buffer_frames,
                             (i64)stats.frames_rendered, (i64)stats.underruns, (i64)stats.opens);
    bmf_platform_write(BMF_STREAM_STDOUT, line, length);
    bmf_platform_flush(BMF_STREAM_STDOUT);
    return ok ? 0 : 1;
}
