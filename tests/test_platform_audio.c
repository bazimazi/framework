// test_platform_audio.c: the audio device (task 1B-22): channel conversion, the null device, the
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
