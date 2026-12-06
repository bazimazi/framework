// android_audio.c: the audio device of platform.h on Android (task 3-34, SPEC §14.2). Contract in
// platform.h; the behaviour matches win32_audio.c and linux_audio.c (null device, retries, stall
// and reopen rules, stats, the `audio` protocol command's fields).
//
// AAudio (libaaudio.so, API 26) by dlopen, with hand-written declarations below (no NDK headers,
// R1): one output stream, float stereo 48 kHz (AAudio converts to the device), the low-latency
// performance mode in the shared sharing mode, usage GAME where the system has setUsage (API 28),
// a buffer of two bursts. AAudio calls our data callback on its own real-time thread, which we
// did not create: the callback saves that thread's FPU control (FPCR on arm64, MXCSR on x86_64;
// bmf_fpu_save), sets bmf's (bmf_fpu_setup, D-37 rule 10) for the render and puts the caller's
// back before it returns (bmf_fpu_restore), the pair linux_audio.c's PipeWire callback uses too.
// It renders straight into AAudio's buffer in chunks of at most BMF_AUDIO_MAX_CALLBACK_FRAMES
// (through a scratch buffer when the stream came back as 16-bit or with another channel count).
//
// One audio thread of ours (bmf_platform_thread_start: FPCR set) owns the stream: it opens,
// starts, stops and closes it, and keeps the null pace while no stream plays (the render callback
// in real time into a scratch buffer, discarded) so the mixer's producer side always behaves the
// same. A stream counts as open at its first data callback; until then (at most
// ANDROID_AUDIO_START_MS) the null pace goes on, and the render lock hands the mixer over exactly
// once (the callback never waits for the lock: if our thread holds it for its last null chunk, the
// callback plays silence that once). The stream is closed and opened again, on our thread, when:
//   - AAudio's error callback reports an error (AAUDIO_ERROR_DISCONNECTED: headphones unplugged,
//     a Bluetooth device gone, the default route changed). The error callback runs on a thread of
//     AAudio's, where the stream must not be closed: it only records the error and wakes our thread.
//   - no data callback came for BMF_AUDIO_STALL_MS,
//   - bmf_platform_audio_reopen is called.
// Without libaaudio.so, or while no stream opens, the null pace plays and an open is tried again
// every BMF_AUDIO_RETRY_MS (as win32 and Linux).
// Underruns are AAudio's own count (AAudioStream_getXRunCount), read by our thread: the total is
// what earlier streams counted plus the current stream's count minus its count at open (each
// stream starts its own counter). Wakes are data callbacks; wake_max_ns the longest gap between two.
// The activity's lifecycle (android_main.c): while the activity does not run (paused, stopped,
// no window), the stream is closed and nothing renders (the game does not tick either; music
// resumes where it stopped); when it runs again a stream opens at once. The adb shell runner is
// headless (always the null device) and never pauses.
//
// The rules (android_audio_step, the callbacks, the open and close) are compiled into every test
// runner and run there against a fake AAudio (tests/test_android.c: android_audio_api holds the
// functions); the thread, dlopen and the platform.h functions are Android's only.

enum {
    ANDROID_AUDIO_START_MS = 500,          // a started stream with no data callback by then counts as no device
    ANDROID_AUDIO_PAUSED_WAIT_MS = 1000,   // the thread's wait while the activity does not run (woken at once by a change)
    ANDROID_AUDIO_REASON_MAX = 192,
};

// ---------------------------------------------------------------- AAudio declarations
// From AAudio's ABI (aaudio/AAudio.h, API 26 unless noted): every value is an int32_t, every
// function a plain C function of libaaudio.so. Only what is used.
typedef struct android_aaudio_stream android_aaudio_stream;     // AAudioStream (opaque)
typedef struct android_aaudio_builder android_aaudio_builder;   // AAudioStreamBuilder (opaque)
enum {
    ANDROID_AAUDIO_OK = 0,
    ANDROID_AAUDIO_ERROR_DISCONNECTED = -899,
    ANDROID_AAUDIO_DIRECTION_OUTPUT = 0,
    ANDROID_AAUDIO_FORMAT_PCM_I16 = 1, ANDROID_AAUDIO_FORMAT_PCM_FLOAT = 2,
    ANDROID_AAUDIO_SHARING_MODE_SHARED = 1,
    ANDROID_AAUDIO_PERFORMANCE_MODE_LOW_LATENCY = 12,
    ANDROID_AAUDIO_USAGE_GAME = 14,                          // API 28
    ANDROID_AAUDIO_CALLBACK_RESULT_CONTINUE = 0,
};
typedef i32 (*android_aaudio_data_fn)(android_aaudio_stream* stream, void* user, void* audio_data, i32 frame_count);
typedef void (*android_aaudio_error_fn)(android_aaudio_stream* stream, void* user, i32 error);

typedef struct android_aaudio_api {
    i32 (*create_builder)(android_aaudio_builder** builder);                                 // AAudio_createStreamBuilder
    void (*builder_set_direction)(android_aaudio_builder* builder, i32 direction);           // AAudioStreamBuilder_setDirection
    void (*builder_set_sample_rate)(android_aaudio_builder* builder, i32 rate);              // ..._setSampleRate
    void (*builder_set_channel_count)(android_aaudio_builder* builder, i32 channels);        // ..._setChannelCount
    void (*builder_set_format)(android_aaudio_builder* builder, i32 format);                 // ..._setFormat
    void (*builder_set_sharing_mode)(android_aaudio_builder* builder, i32 mode);             // ..._setSharingMode
    void (*builder_set_performance_mode)(android_aaudio_builder* builder, i32 mode);         // ..._setPerformanceMode
    void (*builder_set_usage)(android_aaudio_builder* builder, i32 usage);                   // ..._setUsage (API 28; 0 when absent)
    void (*builder_set_data_callback)(android_aaudio_builder* builder, android_aaudio_data_fn callback, void* user);
    void (*builder_set_error_callback)(android_aaudio_builder* builder, android_aaudio_error_fn callback, void* user);
    i32 (*builder_open_stream)(android_aaudio_builder* builder, android_aaudio_stream** stream);   // ..._openStream
    i32 (*builder_delete)(android_aaudio_builder* builder);                                  // ..._delete
    i32 (*stream_request_start)(android_aaudio_stream* stream);                             // AAudioStream_requestStart
    i32 (*stream_request_stop)(android_aaudio_stream* stream);                              // AAudioStream_requestStop
    i32 (*stream_close)(android_aaudio_stream* stream);                                     // AAudioStream_close
    i32 (*stream_get_sample_rate)(android_aaudio_stream* stream);
    i32 (*stream_get_channel_count)(android_aaudio_stream* stream);
    i32 (*stream_get_format)(android_aaudio_stream* stream);
    i32 (*stream_get_frames_per_burst)(android_aaudio_stream* stream);
    i32 (*stream_get_buffer_capacity)(android_aaudio_stream* stream);                       // ..._getBufferCapacityInFrames
    i32 (*stream_set_buffer_size)(android_aaudio_stream* stream, i32 frames);               // ..._setBufferSizeInFrames
    i32 (*stream_get_buffer_size)(android_aaudio_stream* stream);                           // ..._getBufferSizeInFrames
    i32 (*stream_get_xrun_count)(android_aaudio_stream* stream);                            // ..._getXRunCount
    i32 (*stream_get_performance_mode)(android_aaudio_stream* stream);
    const char* (*result_text)(i32 result);                                                 // AAudio_convertResultToText
} android_aaudio_api;

typedef enum android_audio_device {
    ANDROID_AUDIO_NONE = 0,      // the null pace (an open is tried every BMF_AUDIO_RETRY_MS)
    ANDROID_AUDIO_PENDING = 1,   // a stream started, no data callback yet: still the null pace
    ANDROID_AUDIO_OPEN = 2,      // the data callback renders
    ANDROID_AUDIO_PAUSED = 3,    // the activity does not run: no stream, nothing renders
} android_audio_device;

// ---------------------------------------------------------------- state
static struct {
    android_aaudio_api api;   // libaaudio.so's functions (Android), or a test's fakes
    b32 loaded;               // every required symbol found
    b32 probed;               // looked up (once per process, main thread)
    char load_error[ANDROID_AUDIO_REASON_MAX];
    bmf_thread thread;
    bmf_audio_desc desc;
    i32 wake_word;            // atomic futex word: bumped by close, reopen, pause changes and the error callback
    i32 stop_requested;       // atomic
    i32 reopen_requested;     // atomic
    i32 paused_requested;     // atomic: 1 while the activity does not run (android_audio_set_paused)
    i32 stream_error;         // atomic: the error callback's code (0: none since the last open)
    i32 render_lock;          // atomic: 1 while desc.render runs (our null pace or the data callback)
    // Device state (our thread; the callbacks read the fields marked).
    android_audio_device device;
    android_aaudio_stream* stream;
    i64 start_ns;             // when the current stream was started (PENDING)
    i64 next_attempt_ns;      // the next open attempt while NONE (0: now)
    i32 xrun_base;            // the current stream's getXRunCount at open
    i64 underruns_closed;     // underruns of the streams closed since bmf_platform_audio_open
    i32 stream_channels;      // the callbacks read these three (set before requestStart)
    i32 stream_format;
    b32 stream_direct;        // float stereo: render straight into AAudio's buffer
    i32 started;              // atomic: the data callback rendered once (it owns the render callback from then on)
    i64 last_callback_ns;     // atomic: written by the data callback
    i64 last_wake_ns;         // data callback only: the previous callback (0: none since the start)
    i64 callbacks;            // data callback only: since the start (the close log line)
    i64 null_start_ns;        // the null pace: frames due = elapsed time * 48 kHz
    i64 null_frames;
    b32 failure_logged;       // one warning per bmf_platform_audio_open while no stream opens
    char failure[ANDROID_AUDIO_REASON_MAX];   // why the last attempt or stream failed (our thread)
    // Stats: atomic stores and adds, read by any thread.
    i32 stat_mode, stat_device_rate, stat_device_channels, stat_period_frames, stat_buffer_frames;
    i64 stat_frames_rendered, stat_wakes, stat_underruns, stat_opens, stat_open_failures, stat_last_open_ns;
    i64 stat_wake_max_ns, stat_render_max_ns;
    f32 scratch[2 * BMF_AUDIO_MAX_CALLBACK_FRAMES];   // the null pace's and the converting callback's
} android_audio;

static void android_audio_stat_max(i64* stat, i64 value) {
    if (value > bmf_atomic_load_i64(stat)) bmf_atomic_store_i64(stat, value);
}

static void android_audio_wake(void) {
    bmf_atomic_add_i32(&android_audio.wake_word, 1);
    bmf_platform_futex_wake_all(&android_audio.wake_word);
}

// ---------------------------------------------------------------- rendering
// Calls the render callback for frame_count frames into out (interleaved stereo f32) in chunks of
// at most BMF_AUDIO_MAX_CALLBACK_FRAMES. The caller holds the render lock or is the only renderer.
static void android_audio_render(f32* out, i32 frame_count) {
    for (i32 done = 0; done < frame_count;) {
        i32 count = frame_count - done < BMF_AUDIO_MAX_CALLBACK_FRAMES ? frame_count - done : BMF_AUDIO_MAX_CALLBACK_FRAMES;
        i64 start = bmf_platform_time_ns();
        android_audio.desc.render(android_audio.desc.user, out + (i64)done * 2, count);
        android_audio_stat_max(&android_audio.stat_render_max_ns, bmf_platform_time_ns() - start);
        done += count;
    }
    bmf_atomic_add_i64(&android_audio.stat_frames_rendered, frame_count);
}

// Renders frame_count frames into a stream buffer of `channels` channels in `format` (float or
// 16-bit): straight in for float stereo, else through scratch, chunk by chunk (stereo to mono is
// the mean; beyond two channels the rest is silence).
static void android_audio_render_into(void* data, i32 frame_count) {
    if (android_audio.stream_direct) { android_audio_render((f32*)data, frame_count); return; }
    i32 channels = android_audio.stream_channels;
    for (i32 done = 0; done < frame_count;) {
        i32 count = frame_count - done < BMF_AUDIO_MAX_CALLBACK_FRAMES ? frame_count - done : BMF_AUDIO_MAX_CALLBACK_FRAMES;
        android_audio_render(android_audio.scratch, count);
        for (i32 i = 0; i < count; i++) {
            for (i32 c = 0; c < channels; c++) {
                f32 v = channels == 1 ? (android_audio.scratch[2 * i] + android_audio.scratch[2 * i + 1]) * 0.5f : c < 2 ? android_audio.scratch[2 * i + c] : 0.0f;
                i64 at = (i64)(done + i) * channels + c;
                if (android_audio.stream_format == ANDROID_AAUDIO_FORMAT_PCM_FLOAT) {
                    ((f32*)data)[at] = v;
                } else {
                    v = v > 1.0f ? 1.0f : v < -1.0f ? -1.0f : v;   // presentation only (no simulation rule applies)
                    ((i16*)data)[at] = (i16)(v * 32767.0f);
                }
            }
        }
        done += count;
    }
}

// The data callback, on AAudio's real-time thread (never waits): the FPU control is bmf's while it
// renders and the caller's again when it returns. Until the hand-over (the first time it gets the
// render lock) and whenever our thread holds the lock, it plays silence.
static i32 android_audio_on_data(android_aaudio_stream* stream, void* user, void* audio_data, i32 frame_count) {
    (void)stream;
    (void)user;
    u64 saved_fpu = bmf_fpu_save();   // AAudio's thread: ours only while we render
    bmf_fpu_setup();
    i64 now = bmf_platform_time_ns();
    // Before the render: a first callback still rendering (it may take long) must not look like a
    // stall to our thread, which sees `started` set before the render begins.
    bmf_atomic_store_i64(&android_audio.last_callback_ns, now);
    if (bmf_atomic_load_i32(&android_audio.started)) {
        bmf_atomic_add_i64(&android_audio.stat_wakes, 1);
        android_audio_stat_max(&android_audio.stat_wake_max_ns, now - android_audio.last_wake_ns);
    }
    android_audio.last_wake_ns = now;
    android_audio.callbacks++;
    if (frame_count > 0 && bmf_atomic_cas_i32(&android_audio.render_lock, 0, 1)) {
        bmf_atomic_store_i32(&android_audio.started, 1);
        android_audio_render_into(audio_data, frame_count);
        bmf_atomic_store_i32(&android_audio.render_lock, 0);
    } else if (frame_count > 0) {   // our thread is inside its last null chunk (only at the hand-over): silence this time
        i64 bytes = android_audio.stream_format == ANDROID_AAUDIO_FORMAT_PCM_FLOAT ? 4 : 2;
        bmf_memset(audio_data, 0, (i64)frame_count * android_audio.stream_channels * bytes);
    }
    bmf_fpu_restore(saved_fpu);
    return ANDROID_AAUDIO_CALLBACK_RESULT_CONTINUE;
}

// The error callback, on a thread of AAudio's: the stream must not be closed here, so it records
// the first error since the open and wakes our thread, which reopens.
static void android_audio_on_error(android_aaudio_stream* stream, void* user, i32 error) {
    (void)stream;
    (void)user;
    bmf_atomic_cas_i32(&android_audio.stream_error, 0, error != 0 ? error : -1);
    android_audio_wake();
}

// Null mode bookkeeping: what the stats show while no stream plays (as win32_audio_enter_null).
static void android_audio_enter_null(i64 now) {
    android_audio.null_start_ns = now;
    android_audio.null_frames = 0;
    bmf_atomic_store_i32(&android_audio.stat_mode, BMF_AUDIO_MODE_NULL);
    bmf_atomic_store_i32(&android_audio.stat_device_rate, 0);
    bmf_atomic_store_i32(&android_audio.stat_device_channels, 0);
    bmf_atomic_store_i32(&android_audio.stat_period_frames, BMF_AUDIO_TARGET_PERIOD_FRAMES);
    bmf_atomic_store_i32(&android_audio.stat_buffer_frames, 0);
    bmf_atomic_store_i64(&android_audio.stat_last_open_ns, 0);
}

// The null pace: renders what is due since null_start_ns (at most 100 ms of catch-up, as win32) in
// chunks into scratch and discards it. While a stream is pending, each chunk takes the render lock
// and the pace stops for good once the data callback has rendered.
static void android_audio_null_step(i64 now) {
    i64 due = (now - android_audio.null_start_ns) * BMF_AUDIO_SAMPLE_RATE / 1000000000 - android_audio.null_frames;
    if (due > 10 * BMF_AUDIO_TARGET_PERIOD_FRAMES) {   // the thread was held up: skip ahead instead of a burst
        android_audio.null_frames += due - 10 * BMF_AUDIO_TARGET_PERIOD_FRAMES;
        due = 10 * BMF_AUDIO_TARGET_PERIOD_FRAMES;
    }
    while (due > 0 && !bmf_atomic_load_i32(&android_audio.stop_requested)) {
        i32 chunk = due < BMF_AUDIO_MAX_CALLBACK_FRAMES ? (i32)due : BMF_AUDIO_MAX_CALLBACK_FRAMES;
        while (!bmf_atomic_cas_i32(&android_audio.render_lock, 0, 1)) bmf_cpu_pause();   // held for one callback at most
        b32 handed_over = bmf_atomic_load_i32(&android_audio.started);
        if (!handed_over) android_audio_render(android_audio.scratch, chunk);
        bmf_atomic_store_i32(&android_audio.render_lock, 0);
        if (handed_over) return;
        android_audio.null_frames += chunk;
        due -= chunk;
    }
}

// ---------------------------------------------------------------- the stream
// The total underruns: the closed streams' plus the current stream's count since its open.
static void android_audio_count_xruns(void) {
    i32 count = android_audio.api.stream_get_xrun_count(android_audio.stream);
    if (count < android_audio.xrun_base) count = android_audio.xrun_base;   // never negative (a counter that went back)
    bmf_atomic_store_i64(&android_audio.stat_underruns, android_audio.underruns_closed + (count - android_audio.xrun_base));
}

static const char* android_audio_result_text(i32 result) {
    const char* text = android_audio.api.result_text ? android_audio.api.result_text(result) : 0;
    return text ? text : "?";
}

// Stops and closes the stream (AAudioStream_close returns once no callback runs), keeping its
// underruns in the total. Our thread.
static void android_audio_device_close(void) {
    if (android_audio.stream) {
        android_audio_count_xruns();
        android_audio.underruns_closed = bmf_atomic_load_i64(&android_audio.stat_underruns);
        android_audio.api.stream_request_stop(android_audio.stream);
        android_audio.api.stream_close(android_audio.stream);
        if (android_audio.device == ANDROID_AUDIO_OPEN)
            bmf_log(BMF_LOG_INFO, "audio: AAudio stream closed (%li data callbacks, render max %li us, underruns %li)", android_audio.callbacks,
                    bmf_atomic_load_i64(&android_audio.stat_render_max_ns) / 1000, android_audio.underruns_closed);
    }
    android_audio.stream = 0;
    bmf_atomic_store_i32(&android_audio.started, 0);
    android_audio.device = ANDROID_AUDIO_NONE;
}

// Opens and starts a stream. Returns 1 when it started (PENDING until its first data callback);
// 0 with `failure` set and nothing left open. Our thread.
static b32 android_audio_device_open(i64 now) {
    const android_aaudio_api* api = &android_audio.api;
    android_aaudio_builder* builder = 0;
    i32 result = api->create_builder(&builder);
    if (result != ANDROID_AAUDIO_OK || !builder) {
        bmf_fmt_buf(android_audio.failure, (i32)sizeof android_audio.failure, "AAudio_createStreamBuilder: %s (%i)", android_audio_result_text(result), result);
        return 0;
    }
    api->builder_set_direction(builder, ANDROID_AAUDIO_DIRECTION_OUTPUT);
    api->builder_set_sample_rate(builder, BMF_AUDIO_SAMPLE_RATE);
    api->builder_set_channel_count(builder, 2);
    api->builder_set_format(builder, ANDROID_AAUDIO_FORMAT_PCM_FLOAT);
    api->builder_set_sharing_mode(builder, ANDROID_AAUDIO_SHARING_MODE_SHARED);
    api->builder_set_performance_mode(builder, ANDROID_AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    if (api->builder_set_usage) api->builder_set_usage(builder, ANDROID_AAUDIO_USAGE_GAME);
    api->builder_set_data_callback(builder, android_audio_on_data, 0);
    api->builder_set_error_callback(builder, android_audio_on_error, 0);
    android_aaudio_stream* stream = 0;
    result = api->builder_open_stream(builder, &stream);
    api->builder_delete(builder);
    if (result != ANDROID_AAUDIO_OK || !stream) {
        bmf_fmt_buf(android_audio.failure, (i32)sizeof android_audio.failure, "AAudioStreamBuilder_openStream: %s (%i)", android_audio_result_text(result), result);
        return 0;
    }
    i32 rate = api->stream_get_sample_rate(stream);
    i32 channels = api->stream_get_channel_count(stream);
    i32 format = api->stream_get_format(stream);
    if (rate != BMF_AUDIO_SAMPLE_RATE || channels < 1 || channels > 8 || (format != ANDROID_AAUDIO_FORMAT_PCM_FLOAT && format != ANDROID_AAUDIO_FORMAT_PCM_I16)) {
        api->stream_close(stream);
        bmf_fmt_buf(android_audio.failure, (i32)sizeof android_audio.failure, "AAudio gave %i Hz, %i channels, format %i (needs 48000 Hz, 1..8 channels, float or 16-bit)",
                    rate, channels, format);
        return 0;
    }
    i32 burst = api->stream_get_frames_per_burst(stream);
    i32 capacity = api->stream_get_buffer_capacity(stream);
    if (burst > 0) api->stream_set_buffer_size(stream, capacity > 0 && 2 * burst > capacity ? capacity : 2 * burst);   // double buffering
    // The callbacks read these from the start on.
    android_audio.stream = stream;
    android_audio.stream_channels = channels;
    android_audio.stream_format = format;
    android_audio.stream_direct = channels == 2 && format == ANDROID_AAUDIO_FORMAT_PCM_FLOAT;
    android_audio.xrun_base = api->stream_get_xrun_count(stream);
    if (android_audio.xrun_base < 0) android_audio.xrun_base = 0;
    android_audio.last_wake_ns = 0;
    android_audio.callbacks = 0;
    bmf_atomic_store_i32(&android_audio.started, 0);
    bmf_atomic_store_i32(&android_audio.stream_error, 0);
    bmf_atomic_store_i64(&android_audio.last_callback_ns, 0);
    result = api->stream_request_start(stream);
    if (result != ANDROID_AAUDIO_OK) {
        api->stream_close(stream);
        android_audio.stream = 0;
        bmf_fmt_buf(android_audio.failure, (i32)sizeof android_audio.failure, "AAudioStream_requestStart: %s (%i)", android_audio_result_text(result), result);
        return 0;
    }
    android_audio.device = ANDROID_AUDIO_PENDING;
    android_audio.start_ns = now;
    return 1;
}

// A failed attempt (or a stream that never called back): counted, retried after BMF_AUDIO_RETRY_MS,
// logged once per bmf_platform_audio_open (from our thread: the log ring only).
static void android_audio_attempt_failed(i64 now) {
    bmf_atomic_add_i64(&android_audio.stat_open_failures, 1);
    android_audio.next_attempt_ns = now + (i64)BMF_AUDIO_RETRY_MS * 1000000;
    if (!android_audio.failure_logged) {
        android_audio.failure_logged = 1;
        bmf_log(BMF_LOG_WARN, "audio: no AAudio stream, so the null stream (retried every %i ms): %s", BMF_AUDIO_RETRY_MS, android_audio.failure);
    }
}

// One round of our thread at time `now`: the pause, reopen and error requests, an open attempt, the
// hand-over, the stall check, the underrun count and the null pace. Returns how long to wait (ns)
// before the next round (a request wakes the thread earlier). Pure apart from the AAudio calls
// (android_audio.api) and the render callback: the unit tests drive it with a fake stream and clock.
static i64 android_audio_step(i64 now) {
    i64 period_ns = (i64)BMF_AUDIO_TARGET_PERIOD_FRAMES * 1000000000 / BMF_AUDIO_SAMPLE_RATE;
    b32 paused = bmf_atomic_load_i32(&android_audio.paused_requested) != 0;
    if (paused) {
        if (android_audio.device != ANDROID_AUDIO_PAUSED) {
            android_audio_device_close();
            android_audio_enter_null(now);
            android_audio.device = ANDROID_AUDIO_PAUSED;
        }
        return (i64)ANDROID_AUDIO_PAUSED_WAIT_MS * 1000000;
    }
    if (android_audio.device == ANDROID_AUDIO_PAUSED) {   // the activity runs again: a stream at once
        android_audio.device = ANDROID_AUDIO_NONE;
        android_audio_enter_null(now);
        android_audio.next_attempt_ns = 0;
    }
    i32 error = bmf_atomic_exchange_i32(&android_audio.stream_error, 0);
    b32 reopen = bmf_atomic_exchange_i32(&android_audio.reopen_requested, 0) != 0;
    if ((error != 0 || reopen) && android_audio.device != ANDROID_AUDIO_NONE) {
        if (error != 0) bmf_log(BMF_LOG_INFO, "audio: AAudio error callback: %s (%i): reopening", android_audio_result_text(error), error);
        android_audio_device_close();
        android_audio_enter_null(now);
    }
    if (error != 0 || reopen) android_audio.next_attempt_ns = 0;
    if (android_audio.device == ANDROID_AUDIO_NONE && !android_audio.desc.null_device && android_audio.loaded && now >= android_audio.next_attempt_ns) {
        if (!android_audio_device_open(now)) android_audio_attempt_failed(now);
    }
    if (android_audio.device == ANDROID_AUDIO_PENDING) {
        if (!bmf_atomic_load_i32(&android_audio.started)) android_audio_null_step(now);
        if (bmf_atomic_load_i32(&android_audio.started)) {   // the first data callback ran: the stream is open
            android_audio.device = ANDROID_AUDIO_OPEN;
            android_audio.failure_logged = 0;
            bmf_atomic_store_i32(&android_audio.stat_mode, BMF_AUDIO_MODE_AAUDIO);
            bmf_atomic_store_i32(&android_audio.stat_device_rate, android_audio.api.stream_get_sample_rate(android_audio.stream));
            bmf_atomic_store_i32(&android_audio.stat_device_channels, android_audio.stream_channels);
            bmf_atomic_store_i32(&android_audio.stat_period_frames, android_audio.api.stream_get_frames_per_burst(android_audio.stream));
            bmf_atomic_store_i32(&android_audio.stat_buffer_frames, android_audio.api.stream_get_buffer_size(android_audio.stream));
            bmf_atomic_store_i64(&android_audio.stat_wake_max_ns, 0);
            bmf_atomic_store_i64(&android_audio.stat_last_open_ns, now);
            bmf_atomic_add_i64(&android_audio.stat_opens, 1);
            bmf_log(BMF_LOG_INFO, "audio: AAudio stream open: %i Hz, %i channels, %s, burst %i, buffer %i frames, performance mode %i",
                    android_audio.api.stream_get_sample_rate(android_audio.stream), android_audio.stream_channels,
                    android_audio.stream_format == ANDROID_AAUDIO_FORMAT_PCM_FLOAT ? "float" : "16-bit",
                    android_audio.api.stream_get_frames_per_burst(android_audio.stream), android_audio.api.stream_get_buffer_size(android_audio.stream),
                    android_audio.api.stream_get_performance_mode(android_audio.stream));
        } else if (now - android_audio.start_ns > (i64)ANDROID_AUDIO_START_MS * 1000000) {
            bmf_fmt_buf(android_audio.failure, (i32)sizeof android_audio.failure, "AAudio: no data callback within %i ms of the start", ANDROID_AUDIO_START_MS);
            android_audio_device_close();
            android_audio_enter_null(now);
            android_audio_attempt_failed(now);
            return period_ns;
        } else {
            return period_ns;
        }
    }
    if (android_audio.device == ANDROID_AUDIO_OPEN) {
        android_audio_count_xruns();
        i64 silent_ns = now - bmf_atomic_load_i64(&android_audio.last_callback_ns);
        if (silent_ns > (i64)BMF_AUDIO_STALL_MS * 1000000) {   // a stall: reopen now
            bmf_log(BMF_LOG_INFO, "audio: no AAudio data callback for %li ms: reopening", silent_ns / 1000000);
            android_audio_device_close();
            android_audio_enter_null(now);
            android_audio.next_attempt_ns = 0;
            return 0;
        }
        return (i64)BMF_AUDIO_STALL_MS * 1000000 / 4;
    }
    android_audio_null_step(now);
    return period_ns;
}

// Resets the stream state and the stats for a new stream (bmf_platform_audio_open; the tests).
static void android_audio_reset(const bmf_audio_desc* desc, i64 now) {
    android_audio.desc = *desc;
    android_audio.device = ANDROID_AUDIO_NONE;
    android_audio.stream = 0;
    android_audio.next_attempt_ns = 0;
    android_audio.underruns_closed = 0;
    android_audio.failure_logged = 0;
    android_audio.failure[0] = 0;
    bmf_atomic_store_i32(&android_audio.stop_requested, 0);
    bmf_atomic_store_i32(&android_audio.reopen_requested, 0);
    bmf_atomic_store_i32(&android_audio.stream_error, 0);
    bmf_atomic_store_i32(&android_audio.render_lock, 0);
    bmf_atomic_store_i32(&android_audio.started, 0);
    bmf_atomic_store_i64(&android_audio.stat_frames_rendered, 0);
    bmf_atomic_store_i64(&android_audio.stat_wakes, 0);
    bmf_atomic_store_i64(&android_audio.stat_underruns, 0);
    bmf_atomic_store_i64(&android_audio.stat_opens, 0);
    bmf_atomic_store_i64(&android_audio.stat_open_failures, 0);
    bmf_atomic_store_i64(&android_audio.stat_wake_max_ns, 0);
    bmf_atomic_store_i64(&android_audio.stat_render_max_ns, 0);
    android_audio_enter_null(now);
}

static bmf_audio_stats android_audio_stats(void) {
    bmf_audio_stats stats;
    stats.mode = (bmf_audio_mode)bmf_atomic_load_i32(&android_audio.stat_mode);
    stats.device_rate = bmf_atomic_load_i32(&android_audio.stat_device_rate);
    stats.device_channels = bmf_atomic_load_i32(&android_audio.stat_device_channels);
    stats.period_frames = bmf_atomic_load_i32(&android_audio.stat_period_frames);
    stats.buffer_frames = bmf_atomic_load_i32(&android_audio.stat_buffer_frames);
    stats.frames_rendered = bmf_atomic_load_i64(&android_audio.stat_frames_rendered);
    stats.wakes = bmf_atomic_load_i64(&android_audio.stat_wakes);
    stats.underruns = bmf_atomic_load_i64(&android_audio.stat_underruns);
    stats.opens = bmf_atomic_load_i64(&android_audio.stat_opens);
    stats.open_failures = bmf_atomic_load_i64(&android_audio.stat_open_failures);
    stats.last_open_ns = bmf_atomic_load_i64(&android_audio.stat_last_open_ns);
    stats.wake_max_ns = bmf_atomic_load_i64(&android_audio.stat_wake_max_ns);
    stats.render_max_ns = bmf_atomic_load_i64(&android_audio.stat_render_max_ns);
    return stats;
}

#if defined(BMF_ANDROID_ACTIVITY) || defined(BMF_BUILD_TESTS)   // the adb shell runner never pauses
// The activity runs (0) or not (1): android_main.c after every lifecycle command, and at each
// engine start (paused until the first RESUMED). Any thread. O(1).
static void android_audio_set_paused(b32 paused) {
    if (bmf_atomic_exchange_i32(&android_audio.paused_requested, paused ? 1 : 0) != (paused ? 1 : 0)) android_audio_wake();
}
#endif

#if BMF_OS_ANDROID
// ---------------------------------------------------------------- the thread (Android)
static void android_audio_thread(void* user) {
    (void)user;
    while (!bmf_atomic_load_i32(&android_audio.stop_requested)) {
        i32 seen = bmf_atomic_load_i32(&android_audio.wake_word);
        i64 wait_ns = android_audio_step(bmf_platform_time_ns());
        if (wait_ns <= 0 || bmf_atomic_load_i32(&android_audio.stop_requested)) continue;
        linux_timespec timeout = { wait_ns / 1000000000, wait_ns % 1000000000 };
        linux_syscall4(LINUX_SYS_futex, (i64)&android_audio.wake_word, LINUX_FUTEX_WAIT_PRIVATE, seen, (i64)&timeout);
    }
    android_audio_device_close();
}

// Looks libaaudio.so up once per process (main thread) and never unloads it (A-16: no dlclose).
// Logs one warning when it cannot be used: such streams are the null device.
static void android_audio_probe(void) {
    if (android_audio.probed) return;
    android_audio.probed = 1;
    bmf_library library = bmf_platform_library_load("libaaudio.so");
    if (!library) {
        const char* error = dlerror();
        bmf_fmt_buf(android_audio.load_error, (i32)sizeof android_audio.load_error, "%s", error ? error : "dlopen(libaaudio.so) failed");
    } else {
        android_aaudio_api* api = &android_audio.api;
        struct { void** slot; const char* name; } symbols[] = {
            { (void**)&api->create_builder, "AAudio_createStreamBuilder" },
            { (void**)&api->builder_set_direction, "AAudioStreamBuilder_setDirection" },
            { (void**)&api->builder_set_sample_rate, "AAudioStreamBuilder_setSampleRate" },
            { (void**)&api->builder_set_channel_count, "AAudioStreamBuilder_setChannelCount" },
            { (void**)&api->builder_set_format, "AAudioStreamBuilder_setFormat" },
            { (void**)&api->builder_set_sharing_mode, "AAudioStreamBuilder_setSharingMode" },
            { (void**)&api->builder_set_performance_mode, "AAudioStreamBuilder_setPerformanceMode" },
            { (void**)&api->builder_set_data_callback, "AAudioStreamBuilder_setDataCallback" },
            { (void**)&api->builder_set_error_callback, "AAudioStreamBuilder_setErrorCallback" },
            { (void**)&api->builder_open_stream, "AAudioStreamBuilder_openStream" },
            { (void**)&api->builder_delete, "AAudioStreamBuilder_delete" },
            { (void**)&api->stream_request_start, "AAudioStream_requestStart" },
            { (void**)&api->stream_request_stop, "AAudioStream_requestStop" },
            { (void**)&api->stream_close, "AAudioStream_close" },
            { (void**)&api->stream_get_sample_rate, "AAudioStream_getSampleRate" },
            { (void**)&api->stream_get_channel_count, "AAudioStream_getChannelCount" },
            { (void**)&api->stream_get_format, "AAudioStream_getFormat" },
            { (void**)&api->stream_get_frames_per_burst, "AAudioStream_getFramesPerBurst" },
            { (void**)&api->stream_get_buffer_capacity, "AAudioStream_getBufferCapacityInFrames" },
            { (void**)&api->stream_set_buffer_size, "AAudioStream_setBufferSizeInFrames" },
            { (void**)&api->stream_get_buffer_size, "AAudioStream_getBufferSizeInFrames" },
            { (void**)&api->stream_get_xrun_count, "AAudioStream_getXRunCount" },
            { (void**)&api->stream_get_performance_mode, "AAudioStream_getPerformanceMode" },
            { (void**)&api->result_text, "AAudio_convertResultToText" },
        };
        const char* missing = 0;
        for (i32 i = 0; i < (i32)(sizeof symbols / sizeof symbols[0]); i++) {
            *symbols[i].slot = bmf_platform_library_symbol(library, symbols[i].name);
            if (!*symbols[i].slot && !missing) missing = symbols[i].name;
        }
        api->builder_set_usage = (void (*)(android_aaudio_builder*, i32))bmf_platform_library_symbol(library, "AAudioStreamBuilder_setUsage");   // API 28
        if (missing) bmf_fmt_buf(android_audio.load_error, (i32)sizeof android_audio.load_error, "libaaudio.so has no %s", missing);
        else android_audio.loaded = 1;
    }
    if (!android_audio.loaded) bmf_log(BMF_LOG_WARN, "audio: no AAudio, so the stream is the null device (silent): %s", android_audio.load_error);
}

// ---------------------------------------------------------------- platform.h
void bmf_platform_audio_open(const bmf_audio_desc* desc) {
    BMF_ASSERT(bmf_platform_is_main_thread() && desc && desc->render);
    BMF_ASSERT(!android_audio.thread.handle && "bmf_platform_audio_open: a stream is already open");
    if (!desc->null_device) android_audio_probe();
    android_audio_reset(desc, bmf_platform_time_ns());
    android_audio.thread = bmf_platform_thread_start(android_audio_thread, 0, 256 * 1024, "bmf audio");
}

void bmf_platform_audio_close(void) {
    BMF_ASSERT(bmf_platform_is_main_thread());
    if (!android_audio.thread.handle) return;
    bmf_atomic_store_i32(&android_audio.stop_requested, 1);
    android_audio_wake();
    bmf_platform_thread_join(&android_audio.thread);
    bmf_audio_desc none;
    bmf_memset(&none, 0, sizeof none);
    android_audio_reset(&none, 0);
    bmf_atomic_store_i32(&android_audio.stat_mode, BMF_AUDIO_MODE_CLOSED);
    bmf_atomic_store_i32(&android_audio.stat_period_frames, 0);
}

bmf_audio_stats bmf_platform_audio_stats(void) { return android_audio_stats(); }

void bmf_platform_audio_reopen(void) {
    bmf_atomic_store_i32(&android_audio.reopen_requested, 1);
    android_audio_wake();
}
#endif // BMF_OS_ANDROID
