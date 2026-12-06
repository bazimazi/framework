// linux_audio.c: the audio device on Linux (task 3-28, SPEC §14.2). Contract in platform.h; the
// behaviour matches win32_audio.c (null device, retries, stall and reopen rules, stats).
//
// One audio thread of ours (bmf_platform_thread_start: MXCSR or FPCR set, alternate signal
// stack) owns the stream. Opening the default output tries, in order:
//   1. PipeWire: libpipewire-0.3.so.0 by dlopen (hand-written declarations below; no headers,
//      R1). A pw_stream (pw_stream_new_simple) on a pw_thread_loop, AUTOCONNECT | MAP_BUFFERS |
//      RT_PROCESS, media.role Game, node.latency 480/48000, and one EnumFormat: F32LE, 48 kHz,
//      stereo (FL, FR), written by our own SPA POD writer (linux_spa_audio_format; SPA's POD
//      builder is inline header code, not used: R1). PipeWire converts to the device. The process
//      callback runs on PipeWire's data thread, which we did not create: it saves that thread's
//      FPU control (MXCSR on x86_64, FPCR on arm64: bmf_fpu_save), sets bmf's (bmf_fpu_setup) for
//      the render and puts PipeWire's value back (bmf_fpu_restore; task 3-36a: the pair AAudio's
//      callback uses). The stream counts as open at its first process callback; until then (at
//      most LINUX_AUDIO_START_MS) our thread keeps the null pace, so the render callback never
//      pauses, and a render lock hands the mixer over exactly once.
//   2. ALSA: libasound.so.2 by dlopen. The "default" PCM, non-blocking, f32 LE 48 kHz stereo
//      interleaved (soft resampling on), a period near 480 frames (10 ms), a buffer near three
//      periods, written from our thread (snd_pcm_wait, snd_pcm_avail_update, snd_pcm_writei).
//   3. Null: no usable device. The callback runs in real time into a scratch buffer, and the
//      default device is tried again every BMF_AUDIO_RETRY_MS (as win32).
// The environment variable BMF_AUDIO_BACKEND=pipewire or =alsa limits the attempts to that one
// (owner checks of each path on a desktop that has both); unset or any other value: both, in order.
// Reopen triggers: a PipeWire stream error or disconnect, an ALSA error other than an underrun
// (device gone: -ENODEV, -EBADFD, -EIO, a suspend -ESTRPIPE, ...), no progress for
// BMF_AUDIO_STALL_MS, and bmf_platform_audio_reopen. A default-device change needs no
// notification here: PipeWire's session manager moves an autoconnected stream, and ALSA's
// "default" on a desktop is the PipeWire or PulseAudio plugin, which follows the server.
// Underruns: linux_audio_alsa_outcome (ALSA: -EPIPE) and linux_audio_pipewire_is_underrun.
// The libraries are looked up once per process on the main thread (bmf_platform_audio_open of a
// stream that may use a device) and never unloaded (A-16: no dlclose). With neither, the open
// logs one warning naming both reasons, and the stream is the null device.

enum {
    LINUX_AUDIO_START_MS = 500,      // a PipeWire stream not asking for data by then counts as no device
    LINUX_AUDIO_ALSA_PERIODS = 3,    // ALSA buffer: three periods (30 ms)
    LINUX_AUDIO_HW_PARAMS_BYTES = 4096,
    LINUX_AUDIO_REASON_MAX = 192,
};

typedef enum linux_audio_backend {
    LINUX_AUDIO_BACKEND_NONE = 0,       // the null pace
    LINUX_AUDIO_BACKEND_PIPEWIRE = 1,   // pending until pw_started, then open
    LINUX_AUDIO_BACKEND_ALSA = 2,
} linux_audio_backend;

// ---------------------------------------------------------------- PipeWire declarations
// From PipeWire's ABI (0.3.x and 1.x, LP64): spa/buffer/buffer.h, pipewire/stream.h,
// pipewire/thread-loop.h, pipewire/properties.h. Only what is used.
typedef struct linux_spa_chunk { u32 offset; u32 size; i32 stride; i32 flags; } linux_spa_chunk;
typedef struct linux_spa_data {
    u32 type;
    u32 flags;
    i64 fd;
    u32 map_offset;
    u32 max_size;          // bytes
    void* data;            // mapped (PW_STREAM_FLAG_MAP_BUFFERS)
    linux_spa_chunk* chunk;
} linux_spa_data;
typedef struct linux_spa_buffer { u32 meta_count; u32 data_count; void* metas; linux_spa_data* datas; } linux_spa_buffer;
typedef struct linux_pw_buffer {
    linux_spa_buffer* buffer;
    void* user_data;
    u64 size;
    u64 requested;         // since 0.3.49: frames the graph asks for this cycle (playback)
} linux_pw_buffer;
typedef struct linux_pw_stream_events {
    u32 version;           // LINUX_PW_VERSION_STREAM_EVENTS
    void (*destroy)(void* data);
    void (*state_changed)(void* data, i32 old_state, i32 state, const char* error);
    void (*control_info)(void* data, u32 id, const void* control);
    void (*io_changed)(void* data, u32 id, void* area, u32 size);
    void (*param_changed)(void* data, u32 id, const void* param);
    void (*add_buffer)(void* data, linux_pw_buffer* buffer);
    void (*remove_buffer)(void* data, linux_pw_buffer* buffer);
    void (*process)(void* data);
    void (*drained)(void* data);
    void (*command)(void* data, const void* command);   // version 1
    void (*trigger_done)(void* data);                    // version 2
} linux_pw_stream_events;
_Static_assert(sizeof(linux_spa_chunk) == 16 && sizeof(linux_spa_data) == 40 && offsetof(linux_spa_data, max_size) == 20 &&
               offsetof(linux_spa_data, data) == 24 && offsetof(linux_spa_data, chunk) == 32, "spa_data layout (LP64)");
_Static_assert(sizeof(linux_spa_buffer) == 24 && offsetof(linux_spa_buffer, datas) == 16, "spa_buffer layout (LP64)");
_Static_assert(offsetof(linux_pw_buffer, requested) == 24, "pw_buffer layout (LP64)");
_Static_assert(offsetof(linux_pw_stream_events, state_changed) == 16 && offsetof(linux_pw_stream_events, process) == 64 &&
               sizeof(linux_pw_stream_events) == 96, "pw_stream_events layout (LP64)");

enum {
    LINUX_PW_VERSION_STREAM_EVENTS = 2,
    LINUX_PW_STREAM_STATE_ERROR = -1, LINUX_PW_STREAM_STATE_UNCONNECTED = 0, LINUX_PW_STREAM_STATE_CONNECTING = 1,
    LINUX_PW_STREAM_STATE_PAUSED = 2, LINUX_PW_STREAM_STATE_STREAMING = 3,
    LINUX_PW_STREAM_FLAG_AUTOCONNECT = 1 << 0, LINUX_PW_STREAM_FLAG_MAP_BUFFERS = 1 << 2, LINUX_PW_STREAM_FLAG_RT_PROCESS = 1 << 4,
    LINUX_SPA_DIRECTION_OUTPUT = 1,
};
#define LINUX_PW_ID_ANY 0xFFFFFFFFu

// SPA POD (spa/pod/pod.h, spa/param/format.h, spa/param/audio/raw.h). Every POD is a header
// {u32 body size, u32 type} and a body padded to 8 bytes; an object body is {u32 object type,
// u32 param id} and then properties {u32 key, u32 flags, POD value}.
enum {
    LINUX_SPA_TYPE_Id = 3, LINUX_SPA_TYPE_Int = 4, LINUX_SPA_TYPE_Array = 13, LINUX_SPA_TYPE_Object = 15,
    LINUX_SPA_TYPE_OBJECT_Format = 0x40003,
    LINUX_SPA_PARAM_EnumFormat = 3,
    LINUX_SPA_FORMAT_mediaType = 1, LINUX_SPA_FORMAT_mediaSubtype = 2,
    LINUX_SPA_FORMAT_AUDIO_format = 0x10001, LINUX_SPA_FORMAT_AUDIO_rate = 0x10003,
    LINUX_SPA_FORMAT_AUDIO_channels = 0x10004, LINUX_SPA_FORMAT_AUDIO_position = 0x10005,
    LINUX_SPA_MEDIA_TYPE_audio = 1, LINUX_SPA_MEDIA_SUBTYPE_raw = 1,
    LINUX_SPA_AUDIO_FORMAT_F32_LE = 0x11B,
    LINUX_SPA_AUDIO_CHANNEL_FL = 3, LINUX_SPA_AUDIO_CHANNEL_FR = 4,
    LINUX_SPA_AUDIO_FORMAT_POD_WORDS = 42,   // 168 bytes
};

// Writes the stream's one EnumFormat object, exactly what SPA's spa_format_audio_raw_build gives
// for {F32_LE, 48000 Hz, 2 channels, FL FR}: mediaType audio, mediaSubtype raw, format, rate,
// channels (Id and Int values: 16-byte PODs, 4 bytes of value and 4 of padding), position (an
// Array of Id: child header {4, Id} and the two positions). Returns the size in bytes (168). O(1).
static i32 linux_spa_audio_format(u32 words[LINUX_SPA_AUDIO_FORMAT_POD_WORDS]) {
    i32 n = 0;
    words[n++] = 0;   // the object's body size, written at the end
    words[n++] = LINUX_SPA_TYPE_Object;
    words[n++] = LINUX_SPA_TYPE_OBJECT_Format;
    words[n++] = LINUX_SPA_PARAM_EnumFormat;
    static const u32 scalars[5][3] = {   // {key, value type, value}
        { LINUX_SPA_FORMAT_mediaType, LINUX_SPA_TYPE_Id, LINUX_SPA_MEDIA_TYPE_audio },
        { LINUX_SPA_FORMAT_mediaSubtype, LINUX_SPA_TYPE_Id, LINUX_SPA_MEDIA_SUBTYPE_raw },
        { LINUX_SPA_FORMAT_AUDIO_format, LINUX_SPA_TYPE_Id, LINUX_SPA_AUDIO_FORMAT_F32_LE },
        { LINUX_SPA_FORMAT_AUDIO_rate, LINUX_SPA_TYPE_Int, BMF_AUDIO_SAMPLE_RATE },
        { LINUX_SPA_FORMAT_AUDIO_channels, LINUX_SPA_TYPE_Int, 2 },
    };
    for (i32 i = 0; i < 5; i++) {
        words[n++] = scalars[i][0];
        words[n++] = 0;   // property flags
        words[n++] = 4;   // value size
        words[n++] = scalars[i][1];
        words[n++] = scalars[i][2];
        words[n++] = 0;   // padding to 8 bytes
    }
    words[n++] = LINUX_SPA_FORMAT_AUDIO_position;
    words[n++] = 0;
    words[n++] = 16;   // array body: the child header (8) and two Ids (8)
    words[n++] = LINUX_SPA_TYPE_Array;
    words[n++] = 4;    // child size
    words[n++] = LINUX_SPA_TYPE_Id;
    words[n++] = LINUX_SPA_AUDIO_CHANNEL_FL;
    words[n++] = LINUX_SPA_AUDIO_CHANNEL_FR;
    BMF_ASSERT(n == LINUX_SPA_AUDIO_FORMAT_POD_WORDS);
    words[0] = (u32)(n - 2) * 4;
    return n * 4;
}

// ---------------------------------------------------------------- ALSA declarations
// From alsa-lib's ABI (libasound.so.2, LP64: snd_pcm_uframes_t is unsigned long, snd_pcm_sframes_t
// long). dlsym gives each symbol's default version, the current signatures.
enum {
    LINUX_SND_PCM_STREAM_PLAYBACK = 0,
    LINUX_SND_PCM_NONBLOCK = 1,
    LINUX_SND_PCM_ACCESS_RW_INTERLEAVED = 3,
    LINUX_SND_PCM_FORMAT_FLOAT_LE = 14,
};

static struct {
    // PipeWire
    void (*pw_init)(i32* argc, char*** argv);
    const char* (*pw_get_library_version)(void);
    void* (*pw_thread_loop_new)(const char* name, const void* props);
    void (*pw_thread_loop_destroy)(void* loop);
    i32 (*pw_thread_loop_start)(void* loop);
    void (*pw_thread_loop_stop)(void* loop);
    void* (*pw_thread_loop_get_loop)(void* loop);
    void* (*pw_properties_new)(const char* key, ...);
    void* (*pw_stream_new_simple)(void* loop, const char* name, void* props, const linux_pw_stream_events* events, void* data);
    void (*pw_stream_destroy)(void* stream);
    i32 (*pw_stream_connect)(void* stream, i32 direction, u32 target_id, u32 flags, const void** params, u32 param_count);
    linux_pw_buffer* (*pw_stream_dequeue_buffer)(void* stream);
    i32 (*pw_stream_queue_buffer)(void* stream, linux_pw_buffer* buffer);
    // ALSA
    i32 (*snd_pcm_open)(void** pcm, const char* name, i32 stream, i32 mode);
    i32 (*snd_pcm_close)(void* pcm);
    u64 (*snd_pcm_hw_params_sizeof)(void);
    i32 (*snd_pcm_hw_params_any)(void* pcm, void* params);
    i32 (*snd_pcm_hw_params_set_access)(void* pcm, void* params, i32 access);
    i32 (*snd_pcm_hw_params_set_format)(void* pcm, void* params, i32 format);
    i32 (*snd_pcm_hw_params_set_channels)(void* pcm, void* params, u32 channels);
    i32 (*snd_pcm_hw_params_set_rate_resample)(void* pcm, void* params, u32 enable);
    i32 (*snd_pcm_hw_params_set_rate)(void* pcm, void* params, u32 rate, i32 dir);
    i32 (*snd_pcm_hw_params_set_period_size_near)(void* pcm, void* params, u64* frames, i32* dir);
    i32 (*snd_pcm_hw_params_set_buffer_size_near)(void* pcm, void* params, u64* frames);
    i32 (*snd_pcm_hw_params)(void* pcm, void* params);
    i32 (*snd_pcm_hw_params_get_period_size)(const void* params, u64* frames, i32* dir);
    i32 (*snd_pcm_hw_params_get_buffer_size)(const void* params, u64* frames);
    i32 (*snd_pcm_wait)(void* pcm, i32 timeout_ms);
    i64 (*snd_pcm_avail_update)(void* pcm);
    i64 (*snd_pcm_writei)(void* pcm, const void* buffer, u64 frames);
    i32 (*snd_pcm_recover)(void* pcm, i32 error, i32 silent);
    const char* (*snd_strerror)(i32 error);
} linux_audio_api;

// ---------------------------------------------------------------- state
static struct {
    bmf_thread thread;
    bmf_audio_desc desc;
    i32 wake_word;            // atomic futex word: bumped by close and reopen, so the thread wakes at once
    i32 stop_requested;       // atomic
    i32 reopen_requested;     // atomic
    i32 render_lock;          // atomic: 1 while desc.render runs (our null pace or PipeWire's process callback)
    // Libraries: looked up once per process (main thread), never unloaded.
    b32 probed;
    b32 allow_pipewire, allow_alsa;              // BMF_AUDIO_BACKEND
    b32 pipewire_loaded, alsa_loaded;            // every symbol found
    b32 pipewire_initialized;                    // pw_init called (audio thread)
    b32 pipewire_has_requested;                  // pw_buffer.requested exists (0.3.49 or newer)
    char pipewire_error[LINUX_AUDIO_REASON_MAX];
    char alsa_error[LINUX_AUDIO_REASON_MAX];
    // Device state: audio thread, except the fields marked for PipeWire's threads.
    linux_audio_backend backend;
    void* pw_loop;
    void* pw_stream;          // also read by the process callback (set before the loop starts)
    i64 pw_connect_ns;
    b32 pw_counted_open;
    i32 pw_state;             // atomic: the last state_changed (PipeWire's loop thread)
    i32 pw_started;           // atomic: the process callback rendered once (it owns the render callback from then on)
    i64 pw_last_process_ns;   // atomic: written by the process callback
    i64 pw_last_wake_ns;      // process callback only
    i32 pw_quantum;           // process callback only: frames given at the previous wake
    char pw_error[128];       // state_changed's error text, written before pw_state
    void* alsa_pcm;
    i32 alsa_period_frames, alsa_buffer_frames;
    i32 alsa_pending_offset, alsa_pending_count;   // rendered frames in scratch that snd_pcm_writei has not taken yet
    b32 alsa_filled_once;     // underrun wakes count only after the first fill
    i64 alsa_last_progress_ns, alsa_last_wake_ns;
    i64 null_start_ns;        // null mode pacing: frames due = elapsed time * 48 kHz
    i64 null_frames;
    char failure[LINUX_AUDIO_REASON_MAX];   // why the last attempt or stream failed (audio thread)
    // Stats: atomic stores and adds, read by any thread.
    i32 stat_mode, stat_device_rate, stat_device_channels, stat_period_frames, stat_buffer_frames;
    i64 stat_frames_rendered, stat_wakes, stat_underruns, stat_opens, stat_open_failures, stat_last_open_ns;
    i64 stat_wake_max_ns, stat_render_max_ns;
    f32 scratch[2 * BMF_AUDIO_MAX_CALLBACK_FRAMES];
    _Alignas(16) u8 alsa_hw_params[LINUX_AUDIO_HW_PARAMS_BYTES];   // snd_pcm_hw_params_t (alsa-lib 1.2: 608 bytes)
} linux_audio;

static void linux_audio_stat_max(i64* stat, i64 value) {
    if (value > bmf_atomic_load_i64(stat)) bmf_atomic_store_i64(stat, value);
}

// ---------------------------------------------------------------- rules (unit-tested)
typedef enum linux_alsa_outcome {
    LINUX_ALSA_OK = 0,        // frames (>= 0)
    LINUX_ALSA_RETRY = 1,     // -EAGAIN, -EINTR: nothing happened, try again
    LINUX_ALSA_UNDERRUN = 2,  // -EPIPE: the device ran dry (an audible gap): counted, snd_pcm_recover, go on
    LINUX_ALSA_REOPEN = 3,    // anything else (-ENODEV, -EBADFD, -EIO, -ESTRPIPE suspend, ...): close and reopen
} linux_alsa_outcome;

// What an ALSA return value means for the stream (snd_pcm_wait, _avail_update, _writei). A suspend
// (-ESTRPIPE) reopens instead of snd_pcm_recover's resume loop, which sleeps whole seconds. O(1).
static linux_alsa_outcome linux_audio_alsa_outcome(i64 result) {
    if (result >= 0) return LINUX_ALSA_OK;
    if (result == -LINUX_EAGAIN || result == -LINUX_EINTR) return LINUX_ALSA_RETRY;
    if (result == -LINUX_EPIPE) return LINUX_ALSA_UNDERRUN;
    return LINUX_ALSA_REOPEN;
}

// Whether a PipeWire process callback shows a gap in what the graph got from this stream: no
// buffer (or no mapped memory) to fill, so the graph played nothing from us this cycle, or a wake
// later than the previous quantum plus half a quantum of scheduling tolerance, so a cycle passed
// without our data (win32_audio_is_underrun's rule for a buffer of one period). quantum_frames is
// what the previous wake gave (48 kHz frames; 0: unknown), gap_ns the time since the previous
// wake (0: the first wake after a start). O(1).
static b32 linux_audio_pipewire_is_underrun(b32 got_buffer, i32 quantum_frames, i64 gap_ns) {
    if (!got_buffer) return 1;
    if (quantum_frames <= 0 || gap_ns <= 0) return 0;
    i64 quantum_ns = (i64)quantum_frames * 1000000000 / BMF_AUDIO_SAMPLE_RATE;
    return gap_ns > quantum_ns + quantum_ns / 2;
}

// ---------------------------------------------------------------- rendering
// Calls the render callback for frame_count frames into out (interleaved stereo f32) in chunks of
// at most BMF_AUDIO_MAX_CALLBACK_FRAMES. The caller holds the render lock or is the only renderer.
static void linux_audio_render(f32* out, i32 frame_count) {
    for (i32 done = 0; done < frame_count;) {
        i32 count = frame_count - done < BMF_AUDIO_MAX_CALLBACK_FRAMES ? frame_count - done : BMF_AUDIO_MAX_CALLBACK_FRAMES;
        i64 start = bmf_platform_time_ns();
        linux_audio.desc.render(linux_audio.desc.user, out + (i64)done * 2, count);
        linux_audio_stat_max(&linux_audio.stat_render_max_ns, bmf_platform_time_ns() - start);
        done += count;
    }
    bmf_atomic_add_i64(&linux_audio.stat_frames_rendered, frame_count);
}

// Null mode bookkeeping: what the stats show while no device is open (as win32_audio_enter_null).
static void linux_audio_enter_null(void) {
    linux_audio.null_start_ns = bmf_platform_time_ns();
    linux_audio.null_frames = 0;
    bmf_atomic_store_i32(&linux_audio.stat_mode, BMF_AUDIO_MODE_NULL);
    bmf_atomic_store_i32(&linux_audio.stat_device_rate, 0);
    bmf_atomic_store_i32(&linux_audio.stat_device_channels, 0);
    bmf_atomic_store_i32(&linux_audio.stat_period_frames, BMF_AUDIO_TARGET_PERIOD_FRAMES);
    bmf_atomic_store_i32(&linux_audio.stat_buffer_frames, 0);
    bmf_atomic_store_i64(&linux_audio.stat_last_open_ns, 0);
}

// The null pace: renders what is due since null_start_ns (at most 100 ms of catch-up, as win32) in
// chunks into scratch and discards it. While a PipeWire stream is pending, each chunk takes the
// render lock and stops for good once the process callback has rendered.
static void linux_audio_null_step(void) {
    i64 due = (bmf_platform_time_ns() - linux_audio.null_start_ns) * BMF_AUDIO_SAMPLE_RATE / 1000000000 - linux_audio.null_frames;
    if (due > 10 * BMF_AUDIO_TARGET_PERIOD_FRAMES) {   // the thread was held up: skip ahead instead of a burst
        linux_audio.null_frames += due - 10 * BMF_AUDIO_TARGET_PERIOD_FRAMES;
        due = 10 * BMF_AUDIO_TARGET_PERIOD_FRAMES;
    }
    while (due > 0 && !bmf_atomic_load_i32(&linux_audio.stop_requested)) {
        i32 chunk = due < BMF_AUDIO_MAX_CALLBACK_FRAMES ? (i32)due : BMF_AUDIO_MAX_CALLBACK_FRAMES;
        while (!bmf_atomic_cas_i32(&linux_audio.render_lock, 0, 1)) bmf_cpu_pause();   // held for one callback at most
        b32 handed_over = bmf_atomic_load_i32(&linux_audio.pw_started);
        if (!handed_over) linux_audio_render(linux_audio.scratch, chunk);
        bmf_atomic_store_i32(&linux_audio.render_lock, 0);
        if (handed_over) return;
        linux_audio.null_frames += chunk;
        due -= chunk;
    }
}

// Sleeps until the timeout or a close/reopen request (whichever comes first).
static void linux_audio_wait(i32 seen_wake_word, i64 timeout_ns) {
    linux_timespec timeout = { timeout_ns / 1000000000, timeout_ns % 1000000000 };
    linux_syscall4(LINUX_SYS_futex, (i64)&linux_audio.wake_word, LINUX_FUTEX_WAIT_PRIVATE, seen_wake_word, (i64)&timeout);
}

// ---------------------------------------------------------------- PipeWire stream
// Runs on PipeWire's loop thread. The error text is written before the state is published.
static void linux_pw_on_state_changed(void* data, i32 old_state, i32 state, const char* error) {
    (void)data;
    (void)old_state;
    if (state == LINUX_PW_STREAM_STATE_ERROR)
        bmf_fmt_buf(linux_audio.pw_error, (i32)sizeof linux_audio.pw_error, "%s", error ? error : "unknown error");
    bmf_atomic_store_i32(&linux_audio.pw_state, state);
}

// One graph cycle, on PipeWire's data thread (RT_PROCESS): fill the buffer the graph asks for.
static void linux_pw_on_process(void* data) {
    (void)data;
    u64 saved_fpu = bmf_fpu_save();   // PipeWire's thread (MXCSR on x86_64, FPCR on arm64): ours only while we render
    bmf_fpu_setup();
    i64 now = bmf_platform_time_ns();
    linux_pw_buffer* buffer = linux_audio_api.pw_stream_dequeue_buffer(linux_audio.pw_stream);
    linux_spa_data* plane = buffer && buffer->buffer && buffer->buffer->data_count > 0 ? &buffer->buffer->datas[0] : 0;
    f32* out = plane && plane->chunk ? (f32*)plane->data : 0;
    i32 capacity = out ? (i32)(plane->max_size / 8) : 0;
    i32 frames = BMF_AUDIO_TARGET_PERIOD_FRAMES;   // without `requested` (before 0.3.49): node.latency's quantum
    if (linux_audio.pipewire_has_requested && buffer && buffer->requested > 0)
        frames = buffer->requested < (u64)capacity ? (i32)buffer->requested : capacity;
    if (frames > capacity) frames = capacity;
    i64 gap_ns = linux_audio.pw_last_wake_ns ? now - linux_audio.pw_last_wake_ns : 0;
    if (bmf_atomic_load_i32(&linux_audio.pw_started)) {
        bmf_atomic_add_i64(&linux_audio.stat_wakes, 1);
        if (linux_audio_pipewire_is_underrun(out && frames > 0, linux_audio.pw_quantum, gap_ns))
            bmf_atomic_add_i64(&linux_audio.stat_underruns, 1);
        linux_audio_stat_max(&linux_audio.stat_wake_max_ns, gap_ns);
    }
    linux_audio.pw_last_wake_ns = now;
    if (out && frames > 0) {
        if (bmf_atomic_cas_i32(&linux_audio.render_lock, 0, 1)) {   // never wait on a real-time thread
            bmf_atomic_store_i32(&linux_audio.pw_started, 1);
            linux_audio_render(out, frames);
            bmf_atomic_store_i32(&linux_audio.render_lock, 0);
        } else {   // our thread is inside its last null chunk (only at the hand-over): silence this cycle
            bmf_memset(out, 0, (i64)frames * 8);
        }
        plane->chunk->offset = 0;
        plane->chunk->stride = 8;
        plane->chunk->size = (u32)frames * 8;
        linux_audio.pw_quantum = frames;
        bmf_atomic_store_i32(&linux_audio.stat_period_frames, frames);
        bmf_atomic_store_i32(&linux_audio.stat_buffer_frames, capacity);
    }
    if (buffer) linux_audio_api.pw_stream_queue_buffer(linux_audio.pw_stream, buffer);
    bmf_atomic_store_i64(&linux_audio.pw_last_process_ns, now);
    bmf_fpu_restore(saved_fpu);
}

static const linux_pw_stream_events LINUX_PW_EVENTS = {
    LINUX_PW_VERSION_STREAM_EVENTS, 0, linux_pw_on_state_changed, 0, 0, 0, 0, 0, linux_pw_on_process, 0, 0, 0,
};

static void linux_pw_close(void) {
    if (linux_audio.pw_loop) linux_audio_api.pw_thread_loop_stop(linux_audio.pw_loop);
    if (linux_audio.pw_stream) linux_audio_api.pw_stream_destroy(linux_audio.pw_stream);   // no process callback after this
    if (linux_audio.pw_loop) linux_audio_api.pw_thread_loop_destroy(linux_audio.pw_loop);
    linux_audio.pw_loop = 0;
    linux_audio.pw_stream = 0;
    bmf_atomic_store_i32(&linux_audio.pw_started, 0);
}

// Connects a playback stream (asynchronous: it is open at its first process callback). Returns 0
// (nothing left behind) when PipeWire refuses at once, e.g. no daemon.
static b32 linux_pw_open(void) {
    if (!linux_audio.pipewire_initialized) {
        linux_audio_api.pw_init(0, 0);
        linux_audio.pipewire_initialized = 1;
    }
    linux_audio.pw_error[0] = 0;
    bmf_atomic_store_i32(&linux_audio.pw_state, LINUX_PW_STREAM_STATE_CONNECTING);
    bmf_atomic_store_i32(&linux_audio.pw_started, 0);
    bmf_atomic_store_i64(&linux_audio.pw_last_process_ns, 0);
    linux_audio.pw_counted_open = 0;
    linux_audio.pw_last_wake_ns = 0;
    linux_audio.pw_quantum = 0;
    void* loop = linux_audio_api.pw_thread_loop_new("bmf-pipewire", 0);
    if (!loop) {
        bmf_fmt_buf(linux_audio.failure, (i32)sizeof linux_audio.failure, "PipeWire: pw_thread_loop_new failed");
        return 0;
    }
    void* properties = linux_audio_api.pw_properties_new("media.type", "Audio", "media.category", "Playback", "media.role", "Game",
                                                         "node.latency", "480/48000", (const char*)0);
    void* stream = linux_audio_api.pw_stream_new_simple(linux_audio_api.pw_thread_loop_get_loop(loop), "bmf", properties, &LINUX_PW_EVENTS, 0);
    if (!stream) {   // no daemon: the context could not connect
        linux_audio_api.pw_thread_loop_destroy(loop);
        bmf_fmt_buf(linux_audio.failure, (i32)sizeof linux_audio.failure, "PipeWire: pw_stream_new_simple failed (no PipeWire daemon?)");
        return 0;
    }
    u64 pod[LINUX_SPA_AUDIO_FORMAT_POD_WORDS / 2];   // 8-byte aligned, as PODs must be
    linux_spa_audio_format((u32*)pod);
    const void* params[1] = { pod };
    linux_audio.pw_stream = stream;   // before the loop runs: the callbacks read it
    i32 connected = linux_audio_api.pw_stream_connect(stream, LINUX_SPA_DIRECTION_OUTPUT, LINUX_PW_ID_ANY,
                                                      LINUX_PW_STREAM_FLAG_AUTOCONNECT | LINUX_PW_STREAM_FLAG_MAP_BUFFERS | LINUX_PW_STREAM_FLAG_RT_PROCESS,
                                                      params, 1);
    i32 started = connected >= 0 ? linux_audio_api.pw_thread_loop_start(loop) : -1;
    if (connected < 0 || started < 0) {
        linux_audio_api.pw_stream_destroy(stream);
        linux_audio_api.pw_thread_loop_destroy(loop);
        linux_audio.pw_stream = 0;
        bmf_fmt_buf(linux_audio.failure, (i32)sizeof linux_audio.failure, "PipeWire: pw_stream_connect %i, pw_thread_loop_start %i", connected, started);
        return 0;
    }
    linux_audio.pw_loop = loop;
    linux_audio.pw_connect_ns = bmf_platform_time_ns();
    linux_audio.backend = LINUX_AUDIO_BACKEND_PIPEWIRE;
    return 1;
}

// ---------------------------------------------------------------- ALSA stream
static void linux_alsa_close(void) {
    if (linux_audio.alsa_pcm) linux_audio_api.snd_pcm_close(linux_audio.alsa_pcm);
    linux_audio.alsa_pcm = 0;
    linux_audio.alsa_pending_count = 0;
    linux_audio.alsa_filled_once = 0;
}

static void linux_alsa_failure(const char* step, i64 result) {
    bmf_fmt_buf(linux_audio.failure, (i32)sizeof linux_audio.failure, "ALSA: %s: %s (%li)", step,
                linux_audio_api.snd_strerror((i32)result), result);
}

// Opens "default" for f32 48 kHz stereo with a period near 480 frames. Returns 0 (closed) when the
// device refuses any of it.
static b32 linux_alsa_open(void) {
    void* pcm = 0;
    i32 result = linux_audio_api.snd_pcm_open(&pcm, "default", LINUX_SND_PCM_STREAM_PLAYBACK, LINUX_SND_PCM_NONBLOCK);
    if (result < 0) {
        linux_alsa_failure("snd_pcm_open(default)", result);
        return 0;
    }
    if (linux_audio_api.snd_pcm_hw_params_sizeof() > sizeof linux_audio.alsa_hw_params) {
        linux_audio_api.snd_pcm_close(pcm);
        bmf_fmt_buf(linux_audio.failure, (i32)sizeof linux_audio.failure, "ALSA: snd_pcm_hw_params_t is %li bytes (room for %i)",
                    (i64)linux_audio_api.snd_pcm_hw_params_sizeof(), (i32)sizeof linux_audio.alsa_hw_params);
        return 0;
    }
    void* params = linux_audio.alsa_hw_params;
    bmf_memset(params, 0, sizeof linux_audio.alsa_hw_params);
    u64 period = BMF_AUDIO_TARGET_PERIOD_FRAMES;
    u64 buffer = 0;
    i32 dir = 0;
    const char* step = 0;   // the first step that failed
    if (!step && (result = linux_audio_api.snd_pcm_hw_params_any(pcm, params)) < 0) step = "hw_params_any";
    if (!step && (result = linux_audio_api.snd_pcm_hw_params_set_access(pcm, params, LINUX_SND_PCM_ACCESS_RW_INTERLEAVED)) < 0) step = "access RW_INTERLEAVED";
    if (!step && (result = linux_audio_api.snd_pcm_hw_params_set_format(pcm, params, LINUX_SND_PCM_FORMAT_FLOAT_LE)) < 0) step = "format FLOAT_LE";
    if (!step && (result = linux_audio_api.snd_pcm_hw_params_set_channels(pcm, params, 2)) < 0) step = "2 channels";
    if (!step && (result = linux_audio_api.snd_pcm_hw_params_set_rate_resample(pcm, params, 1)) < 0) step = "rate_resample";
    if (!step && (result = linux_audio_api.snd_pcm_hw_params_set_rate(pcm, params, BMF_AUDIO_SAMPLE_RATE, 0)) < 0) step = "rate 48000";
    if (!step && (result = linux_audio_api.snd_pcm_hw_params_set_period_size_near(pcm, params, &period, &dir)) < 0) step = "period near 480";
    buffer = period * LINUX_AUDIO_ALSA_PERIODS;
    if (!step && (result = linux_audio_api.snd_pcm_hw_params_set_buffer_size_near(pcm, params, &buffer)) < 0) step = "buffer near 3 periods";
    if (!step && (result = linux_audio_api.snd_pcm_hw_params(pcm, params)) < 0) step = "hw_params";
    if (!step && (result = linux_audio_api.snd_pcm_hw_params_get_period_size(params, &period, &dir)) < 0) step = "get_period_size";
    if (!step && (result = linux_audio_api.snd_pcm_hw_params_get_buffer_size(params, &buffer)) < 0) step = "get_buffer_size";
    if (!step && (period == 0 || buffer < period || buffer > (1u << 20))) {
        step = "period and buffer sizes";
        result = -LINUX_EINVAL;
    }
    if (step) {
        linux_audio_api.snd_pcm_close(pcm);
        linux_alsa_failure(step, result);
        return 0;
    }
    i64 now = bmf_platform_time_ns();
    linux_audio.alsa_pcm = pcm;
    linux_audio.alsa_period_frames = (i32)period;
    linux_audio.alsa_buffer_frames = (i32)buffer;
    linux_audio.alsa_pending_offset = 0;
    linux_audio.alsa_pending_count = 0;
    linux_audio.alsa_filled_once = 0;
    linux_audio.alsa_last_progress_ns = now;
    linux_audio.alsa_last_wake_ns = 0;
    linux_audio.backend = LINUX_AUDIO_BACKEND_ALSA;
    bmf_atomic_store_i32(&linux_audio.stat_mode, BMF_AUDIO_MODE_ALSA);
    bmf_atomic_store_i32(&linux_audio.stat_device_rate, BMF_AUDIO_SAMPLE_RATE);
    bmf_atomic_store_i32(&linux_audio.stat_device_channels, 2);
    bmf_atomic_store_i32(&linux_audio.stat_period_frames, (i32)period);
    bmf_atomic_store_i32(&linux_audio.stat_buffer_frames, (i32)buffer);
    bmf_atomic_store_i64(&linux_audio.stat_wake_max_ns, 0);
    bmf_atomic_store_i64(&linux_audio.stat_last_open_ns, now);
    bmf_atomic_add_i64(&linux_audio.stat_opens, 1);
    return 1;
}

// Acts on a negative ALSA result: counts and recovers an underrun; returns 0 when the stream must
// be reopened (failure says why).
static b32 linux_alsa_handle(const char* step, i64 result) {
    linux_alsa_outcome outcome = linux_audio_alsa_outcome(result);
    if (outcome == LINUX_ALSA_OK || outcome == LINUX_ALSA_RETRY) return 1;
    if (outcome == LINUX_ALSA_UNDERRUN) {
        bmf_atomic_add_i64(&linux_audio.stat_underruns, 1);
        i32 recovered = linux_audio_api.snd_pcm_recover(linux_audio.alsa_pcm, (i32)result, 1);
        if (recovered >= 0) return 1;
        linux_alsa_failure("snd_pcm_recover after an underrun", recovered);
        return 0;
    }
    linux_alsa_failure(step, result);
    return 0;
}

// One round: wait up to two periods for room, then fill all of it (the first round fills the whole
// buffer, which starts the stream). Returns 0 when the device is lost or stalled (the caller reopens).
static b32 linux_alsa_step(void) {
    i32 wait_ms = 2 * linux_audio.alsa_period_frames * 1000 / BMF_AUDIO_SAMPLE_RATE;
    i32 waited = linux_audio_api.snd_pcm_wait(linux_audio.alsa_pcm, wait_ms < 5 ? 5 : wait_ms);
    if (waited < 0) return linux_alsa_handle("snd_pcm_wait", waited);
    i64 available = linux_audio_api.snd_pcm_avail_update(linux_audio.alsa_pcm);
    if (available < 0) return linux_alsa_handle("snd_pcm_avail_update", available);
    i64 now = bmf_platform_time_ns();
    if (available == 0) {
        if (now - linux_audio.alsa_last_progress_ns <= (i64)BMF_AUDIO_STALL_MS * 1000000) return 1;
        bmf_fmt_buf(linux_audio.failure, (i32)sizeof linux_audio.failure, "ALSA: no room for %i ms (stalled)", BMF_AUDIO_STALL_MS);
        return 0;
    }
    if (linux_audio.alsa_filled_once) {
        bmf_atomic_add_i64(&linux_audio.stat_wakes, 1);
        linux_audio_stat_max(&linux_audio.stat_wake_max_ns, now - linux_audio.alsa_last_wake_ns);
    }
    linux_audio.alsa_last_wake_ns = now;
    while (available > 0 && !bmf_atomic_load_i32(&linux_audio.stop_requested)) {
        if (linux_audio.alsa_pending_count == 0) {
            i32 count = available < BMF_AUDIO_MAX_CALLBACK_FRAMES ? (i32)available : BMF_AUDIO_MAX_CALLBACK_FRAMES;
            linux_audio_render(linux_audio.scratch, count);
            linux_audio.alsa_pending_offset = 0;
            linux_audio.alsa_pending_count = count;
        }
        i64 written = linux_audio_api.snd_pcm_writei(linux_audio.alsa_pcm, linux_audio.scratch + (i64)linux_audio.alsa_pending_offset * 2,
                                                     (u64)linux_audio.alsa_pending_count);
        if (written < 0) {
            if (linux_audio_alsa_outcome(written) == LINUX_ALSA_RETRY) break;
            return linux_alsa_handle("snd_pcm_writei", written);   // after an underrun the pending frames go out next round
        }
        if (written == 0) break;
        if (written > linux_audio.alsa_pending_count) written = linux_audio.alsa_pending_count;
        linux_audio.alsa_pending_offset += (i32)written;
        linux_audio.alsa_pending_count -= (i32)written;
        available -= written;
        linux_audio.alsa_last_progress_ns = now;
    }
    linux_audio.alsa_filled_once = 1;
    return 1;
}

// ---------------------------------------------------------------- device
static void linux_audio_device_close(void) {
    if (linux_audio.backend == LINUX_AUDIO_BACKEND_PIPEWIRE) linux_pw_close();
    if (linux_audio.backend == LINUX_AUDIO_BACKEND_ALSA) linux_alsa_close();
    linux_audio.backend = LINUX_AUDIO_BACKEND_NONE;
}

// One attempt at the default output: PipeWire (pending until its first process callback) unless
// try_pipewire is 0 (it just failed), else ALSA. Returns 1 when a backend is open or pending.
static b32 linux_audio_device_open(b32 try_pipewire) {
    if (try_pipewire && linux_audio.allow_pipewire && linux_audio.pipewire_loaded && linux_pw_open()) return 1;
    if (linux_audio.allow_alsa && linux_audio.alsa_loaded && linux_alsa_open()) return 1;
    if (!linux_audio.pipewire_loaded && !linux_audio.alsa_loaded)
        bmf_fmt_buf(linux_audio.failure, (i32)sizeof linux_audio.failure, "no output library (PipeWire: %s; ALSA: %s)",
                    linux_audio.pipewire_error, linux_audio.alsa_error);
    return 0;
}

// ---------------------------------------------------------------- the audio thread
static void linux_audio_thread(void* user) {
    (void)user;
    linux_audio_enter_null();
    i64 next_attempt_ns = 0;   // device open attempts (0: now)
    b32 failure_logged = 0;    // one warning per stream when a library is there but no device opens
    while (!bmf_atomic_load_i32(&linux_audio.stop_requested)) {
        i32 seen = bmf_atomic_load_i32(&linux_audio.wake_word);
        if (bmf_atomic_exchange_i32(&linux_audio.reopen_requested, 0)) {
            if (linux_audio.backend != LINUX_AUDIO_BACKEND_NONE) {
                linux_audio_device_close();
                linux_audio_enter_null();
            }
            next_attempt_ns = 0;
        }
        i64 now = bmf_platform_time_ns();
        if (linux_audio.backend == LINUX_AUDIO_BACKEND_NONE && !linux_audio.desc.null_device && now >= next_attempt_ns) {
            if (!linux_audio_device_open(1)) {
                bmf_atomic_add_i64(&linux_audio.stat_open_failures, 1);
                next_attempt_ns = now + (i64)BMF_AUDIO_RETRY_MS * 1000000;
                if (!failure_logged && (linux_audio.pipewire_loaded || linux_audio.alsa_loaded)) {   // the audio thread: the log ring only
                    failure_logged = 1;
                    bmf_log(BMF_LOG_WARN, "audio: no output device, so the null stream (retried every %i ms): %s", BMF_AUDIO_RETRY_MS, linux_audio.failure);
                }
            }
        }
        if (linux_audio.backend == LINUX_AUDIO_BACKEND_PIPEWIRE && !bmf_atomic_load_i32(&linux_audio.pw_started)) {
            // Pending: keep the null pace until the first process callback, at most LINUX_AUDIO_START_MS.
            linux_audio_null_step();
            i32 state = bmf_atomic_load_i32(&linux_audio.pw_state);
            if (!bmf_atomic_load_i32(&linux_audio.pw_started) &&
                (state == LINUX_PW_STREAM_STATE_ERROR || now - linux_audio.pw_connect_ns > (i64)LINUX_AUDIO_START_MS * 1000000)) {
                if (state == LINUX_PW_STREAM_STATE_ERROR)
                    bmf_fmt_buf(linux_audio.failure, (i32)sizeof linux_audio.failure, "PipeWire: stream error: %s", linux_audio.pw_error);
                else
                    bmf_fmt_buf(linux_audio.failure, (i32)sizeof linux_audio.failure, "PipeWire: no process callback within %i ms (state %i: no sink?)",
                                LINUX_AUDIO_START_MS, state);
                linux_audio_device_close();
                linux_audio_enter_null();
                if (!linux_audio_device_open(0)) {   // ALSA in the same attempt
                    bmf_atomic_add_i64(&linux_audio.stat_open_failures, 1);
                    next_attempt_ns = now + (i64)BMF_AUDIO_RETRY_MS * 1000000;
                    if (!failure_logged) {
                        failure_logged = 1;
                        bmf_log(BMF_LOG_WARN, "audio: no output device, so the null stream (retried every %i ms): %s", BMF_AUDIO_RETRY_MS, linux_audio.failure);
                    }
                }
                continue;
            }
            linux_audio_wait(seen, (i64)BMF_AUDIO_TARGET_PERIOD_FRAMES * 1000000000 / BMF_AUDIO_SAMPLE_RATE);
        } else if (linux_audio.backend == LINUX_AUDIO_BACKEND_PIPEWIRE) {
            if (!linux_audio.pw_counted_open) {   // the first process callback ran: the stream is open
                linux_audio.pw_counted_open = 1;
                bmf_atomic_store_i32(&linux_audio.stat_mode, BMF_AUDIO_MODE_PIPEWIRE);
                bmf_atomic_store_i32(&linux_audio.stat_device_rate, BMF_AUDIO_SAMPLE_RATE);   // the stream's format; PipeWire converts
                bmf_atomic_store_i32(&linux_audio.stat_device_channels, 2);
                bmf_atomic_store_i64(&linux_audio.stat_wake_max_ns, 0);
                bmf_atomic_store_i64(&linux_audio.stat_last_open_ns, now);
                bmf_atomic_add_i64(&linux_audio.stat_opens, 1);
            }
            i32 state = bmf_atomic_load_i32(&linux_audio.pw_state);
            i64 silent_ns = now - bmf_atomic_load_i64(&linux_audio.pw_last_process_ns);
            if (state == LINUX_PW_STREAM_STATE_ERROR || state == LINUX_PW_STREAM_STATE_UNCONNECTED ||
                silent_ns > (i64)BMF_AUDIO_STALL_MS * 1000000) {   // an error, a disconnect or a stall: reopen now
                bmf_fmt_buf(linux_audio.failure, (i32)sizeof linux_audio.failure, "PipeWire: state %i (%s), %li ms since the last process callback",
                            state, linux_audio.pw_error, silent_ns / 1000000);
                linux_audio_device_close();
                linux_audio_enter_null();
                next_attempt_ns = 0;
                continue;
            }
            linux_audio_wait(seen, (i64)BMF_AUDIO_STALL_MS * 1000000 / 4);
        } else if (linux_audio.backend == LINUX_AUDIO_BACKEND_ALSA) {
            if (!linux_alsa_step()) {   // a lost device or a stall: reopen now
                linux_audio_device_close();
                linux_audio_enter_null();
                next_attempt_ns = 0;
            }
        } else {
            linux_audio_null_step();
            linux_audio_wait(seen, (i64)BMF_AUDIO_TARGET_PERIOD_FRAMES * 1000000000 / BMF_AUDIO_SAMPLE_RATE);
        }
    }
    linux_audio_device_close();
}

// ---------------------------------------------------------------- libraries
// Looks up libpipewire-0.3.so.0 and libasound.so.2 once per process (main thread). Logs one
// warning when neither can be used: such streams are the null device.
static void linux_audio_probe(void) {
    if (linux_audio.probed) return;
    linux_audio.probed = 1;
    const char* choice = linux_env("BMF_AUDIO_BACKEND");
    linux_audio.allow_pipewire = !choice || !bmf_cstr_eq(choice, "alsa");
    linux_audio.allow_alsa = !choice || !bmf_cstr_eq(choice, "pipewire");
    bmf_fmt_buf(linux_audio.pipewire_error, (i32)sizeof linux_audio.pipewire_error, "not tried (BMF_AUDIO_BACKEND)");
    bmf_fmt_buf(linux_audio.alsa_error, (i32)sizeof linux_audio.alsa_error, "not tried (BMF_AUDIO_BACKEND)");
    if (linux_audio.allow_pipewire) {
        bmf_library library = bmf_platform_library_load("libpipewire-0.3.so.0");
        if (!library) {
            const char* error = dlerror();
            bmf_fmt_buf(linux_audio.pipewire_error, (i32)sizeof linux_audio.pipewire_error, "%s", error ? error : "dlopen failed");
        } else {
            struct { void** slot; const char* name; } symbols[] = {
                { (void**)&linux_audio_api.pw_init, "pw_init" }, { (void**)&linux_audio_api.pw_get_library_version, "pw_get_library_version" },
                { (void**)&linux_audio_api.pw_thread_loop_new, "pw_thread_loop_new" }, { (void**)&linux_audio_api.pw_thread_loop_destroy, "pw_thread_loop_destroy" },
                { (void**)&linux_audio_api.pw_thread_loop_start, "pw_thread_loop_start" }, { (void**)&linux_audio_api.pw_thread_loop_stop, "pw_thread_loop_stop" },
                { (void**)&linux_audio_api.pw_thread_loop_get_loop, "pw_thread_loop_get_loop" }, { (void**)&linux_audio_api.pw_properties_new, "pw_properties_new" },
                { (void**)&linux_audio_api.pw_stream_new_simple, "pw_stream_new_simple" }, { (void**)&linux_audio_api.pw_stream_destroy, "pw_stream_destroy" },
                { (void**)&linux_audio_api.pw_stream_connect, "pw_stream_connect" }, { (void**)&linux_audio_api.pw_stream_dequeue_buffer, "pw_stream_dequeue_buffer" },
                { (void**)&linux_audio_api.pw_stream_queue_buffer, "pw_stream_queue_buffer" },
            };
            const char* missing = 0;
            for (i32 i = 0; i < (i32)(sizeof symbols / sizeof symbols[0]); i++) {
                *symbols[i].slot = bmf_platform_library_symbol(library, symbols[i].name);
                if (!*symbols[i].slot && !missing) missing = symbols[i].name;
            }
            if (missing) {
                bmf_fmt_buf(linux_audio.pipewire_error, (i32)sizeof linux_audio.pipewire_error, "libpipewire-0.3.so.0 has no %s", missing);
            } else {
                // pw_buffer.requested exists from 0.3.49 on: "major.minor.micro".
                const char* version = linux_audio_api.pw_get_library_version();
                i32 parts[3] = { 0, 0, 0 };
                for (i32 part = 0; version && *version && part < 3; version++) {
                    if (*version >= '0' && *version <= '9') parts[part] = parts[part] * 10 + (*version - '0');
                    else if (*version == '.') part++;
                    else break;
                }
                linux_audio.pipewire_has_requested = parts[0] > 0 || parts[1] > 3 || (parts[1] == 3 && parts[2] >= 49);
                linux_audio.pipewire_loaded = 1;
                linux_audio.pipewire_error[0] = 0;
            }
        }
    }
    if (linux_audio.allow_alsa) {
        bmf_library library = bmf_platform_library_load("libasound.so.2");
        if (!library) {
            const char* error = dlerror();
            bmf_fmt_buf(linux_audio.alsa_error, (i32)sizeof linux_audio.alsa_error, "%s", error ? error : "dlopen failed");
        } else {
            struct { void** slot; const char* name; } symbols[] = {
                { (void**)&linux_audio_api.snd_pcm_open, "snd_pcm_open" }, { (void**)&linux_audio_api.snd_pcm_close, "snd_pcm_close" },
                { (void**)&linux_audio_api.snd_pcm_hw_params_sizeof, "snd_pcm_hw_params_sizeof" },
                { (void**)&linux_audio_api.snd_pcm_hw_params_any, "snd_pcm_hw_params_any" },
                { (void**)&linux_audio_api.snd_pcm_hw_params_set_access, "snd_pcm_hw_params_set_access" },
                { (void**)&linux_audio_api.snd_pcm_hw_params_set_format, "snd_pcm_hw_params_set_format" },
                { (void**)&linux_audio_api.snd_pcm_hw_params_set_channels, "snd_pcm_hw_params_set_channels" },
                { (void**)&linux_audio_api.snd_pcm_hw_params_set_rate_resample, "snd_pcm_hw_params_set_rate_resample" },
                { (void**)&linux_audio_api.snd_pcm_hw_params_set_rate, "snd_pcm_hw_params_set_rate" },
                { (void**)&linux_audio_api.snd_pcm_hw_params_set_period_size_near, "snd_pcm_hw_params_set_period_size_near" },
                { (void**)&linux_audio_api.snd_pcm_hw_params_set_buffer_size_near, "snd_pcm_hw_params_set_buffer_size_near" },
                { (void**)&linux_audio_api.snd_pcm_hw_params, "snd_pcm_hw_params" },
                { (void**)&linux_audio_api.snd_pcm_hw_params_get_period_size, "snd_pcm_hw_params_get_period_size" },
                { (void**)&linux_audio_api.snd_pcm_hw_params_get_buffer_size, "snd_pcm_hw_params_get_buffer_size" },
                { (void**)&linux_audio_api.snd_pcm_wait, "snd_pcm_wait" }, { (void**)&linux_audio_api.snd_pcm_avail_update, "snd_pcm_avail_update" },
                { (void**)&linux_audio_api.snd_pcm_writei, "snd_pcm_writei" }, { (void**)&linux_audio_api.snd_pcm_recover, "snd_pcm_recover" },
                { (void**)&linux_audio_api.snd_strerror, "snd_strerror" },
            };
            const char* missing = 0;
            for (i32 i = 0; i < (i32)(sizeof symbols / sizeof symbols[0]); i++) {
                *symbols[i].slot = bmf_platform_library_symbol(library, symbols[i].name);
                if (!*symbols[i].slot && !missing) missing = symbols[i].name;
            }
            if (missing) {
                bmf_fmt_buf(linux_audio.alsa_error, (i32)sizeof linux_audio.alsa_error, "libasound.so.2 has no %s", missing);
            } else {
                linux_audio.alsa_loaded = 1;
                linux_audio.alsa_error[0] = 0;
            }
        }
    }
    if (!linux_audio.pipewire_loaded && !linux_audio.alsa_loaded)
        bmf_log(BMF_LOG_WARN, "audio: no output library, so the stream is the null device (silent): PipeWire: %s; ALSA: %s",
                linux_audio.pipewire_error, linux_audio.alsa_error);
}

// ---------------------------------------------------------------- platform.h
void bmf_platform_audio_open(const bmf_audio_desc* desc) {
    BMF_ASSERT(bmf_platform_is_main_thread() && desc && desc->render);
    BMF_ASSERT(!linux_audio.thread.handle && "bmf_platform_audio_open: a stream is already open");
    if (!desc->null_device) linux_audio_probe();
    linux_audio.desc = *desc;
    linux_audio.backend = LINUX_AUDIO_BACKEND_NONE;
    linux_audio.failure[0] = 0;
    bmf_atomic_store_i32(&linux_audio.stop_requested, 0);
    bmf_atomic_store_i32(&linux_audio.reopen_requested, 0);
    bmf_atomic_store_i32(&linux_audio.render_lock, 0);
    bmf_atomic_store_i32(&linux_audio.pw_started, 0);
    bmf_atomic_store_i32(&linux_audio.stat_mode, BMF_AUDIO_MODE_NULL);
    bmf_atomic_store_i64(&linux_audio.stat_frames_rendered, 0);
    bmf_atomic_store_i64(&linux_audio.stat_wakes, 0);
    bmf_atomic_store_i64(&linux_audio.stat_underruns, 0);
    bmf_atomic_store_i64(&linux_audio.stat_opens, 0);
    bmf_atomic_store_i64(&linux_audio.stat_open_failures, 0);
    bmf_atomic_store_i64(&linux_audio.stat_wake_max_ns, 0);
    bmf_atomic_store_i64(&linux_audio.stat_render_max_ns, 0);
    // The system libraries (PipeWire's setup, ALSA's plugins) run on this thread: 512 KiB of stack.
    linux_audio.thread = bmf_platform_thread_start(linux_audio_thread, 0, 512 * 1024, "bmf audio");
}

void bmf_platform_audio_close(void) {
    BMF_ASSERT(bmf_platform_is_main_thread());
    if (!linux_audio.thread.handle) return;
    bmf_atomic_store_i32(&linux_audio.stop_requested, 1);
    bmf_atomic_add_i32(&linux_audio.wake_word, 1);
    bmf_platform_futex_wake_all(&linux_audio.wake_word);
    bmf_platform_thread_join(&linux_audio.thread);
    bmf_atomic_store_i32(&linux_audio.stat_mode, BMF_AUDIO_MODE_CLOSED);
    bmf_atomic_store_i32(&linux_audio.stat_device_rate, 0);
    bmf_atomic_store_i32(&linux_audio.stat_device_channels, 0);
    bmf_atomic_store_i32(&linux_audio.stat_period_frames, 0);
    bmf_atomic_store_i32(&linux_audio.stat_buffer_frames, 0);
    bmf_atomic_store_i64(&linux_audio.stat_frames_rendered, 0);
    bmf_atomic_store_i64(&linux_audio.stat_wakes, 0);
    bmf_atomic_store_i64(&linux_audio.stat_underruns, 0);
    bmf_atomic_store_i64(&linux_audio.stat_opens, 0);
    bmf_atomic_store_i64(&linux_audio.stat_open_failures, 0);
    bmf_atomic_store_i64(&linux_audio.stat_last_open_ns, 0);
    bmf_atomic_store_i64(&linux_audio.stat_wake_max_ns, 0);
    bmf_atomic_store_i64(&linux_audio.stat_render_max_ns, 0);
}

bmf_audio_stats bmf_platform_audio_stats(void) {
    bmf_audio_stats stats;
    stats.mode = (bmf_audio_mode)bmf_atomic_load_i32(&linux_audio.stat_mode);
    stats.device_rate = bmf_atomic_load_i32(&linux_audio.stat_device_rate);
    stats.device_channels = bmf_atomic_load_i32(&linux_audio.stat_device_channels);
    stats.period_frames = bmf_atomic_load_i32(&linux_audio.stat_period_frames);
    stats.buffer_frames = bmf_atomic_load_i32(&linux_audio.stat_buffer_frames);
    stats.frames_rendered = bmf_atomic_load_i64(&linux_audio.stat_frames_rendered);
    stats.wakes = bmf_atomic_load_i64(&linux_audio.stat_wakes);
    stats.underruns = bmf_atomic_load_i64(&linux_audio.stat_underruns);
    stats.opens = bmf_atomic_load_i64(&linux_audio.stat_opens);
    stats.open_failures = bmf_atomic_load_i64(&linux_audio.stat_open_failures);
    stats.last_open_ns = bmf_atomic_load_i64(&linux_audio.stat_last_open_ns);
    stats.wake_max_ns = bmf_atomic_load_i64(&linux_audio.stat_wake_max_ns);
    stats.render_max_ns = bmf_atomic_load_i64(&linux_audio.stat_render_max_ns);
    return stats;
}

void bmf_platform_audio_reopen(void) {
    bmf_atomic_store_i32(&linux_audio.reopen_requested, 1);
    bmf_atomic_add_i32(&linux_audio.wake_word, 1);
    bmf_platform_futex_wake_all(&linux_audio.wake_word);
}
