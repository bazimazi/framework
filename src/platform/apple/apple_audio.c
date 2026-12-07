// apple_audio.c: the audio device of platform.h on macOS and iOS (task 3-44, SPEC §14.2). Contract
// in platform.h; the behaviour matches win32_audio.c, linux_audio.c and android_audio.c (null
// device, retries, the stall and reopen rules, stats, the `audio` protocol command's fields).
//
// CoreAudio through AudioToolbox's C functions with hand-written declarations below (no SDK
// headers, R1; the symbols are in apple_imports.txt, referenced weak so a missing one is the null
// device, never a launch that dyld refuses): one output AudioUnit (kAudioUnitType_Output, Apple's;
// the default output unit on macOS, which follows the system's default device, RemoteIO on iOS),
// fed f32 interleaved stereo at 48 kHz on its input scope (the unit's own converter takes it to the
// device's rate and channels), with our render callback. The unit calls the callback on its own
// real-time I/O thread, which we did not create: the callback saves that thread's FPU control
// (FPCR on arm64, MXCSR on x86_64; bmf_fpu_save), sets bmf's (bmf_fpu_setup, D-37 rule 10) for
// the render and puts the caller's back before it returns (bmf_fpu_restore), the pair PipeWire's
// and AAudio's callbacks use too. It renders straight into the unit's buffer in chunks of at most
// BMF_AUDIO_MAX_CALLBACK_FRAMES (the unit asks for up to 4096 frames at once on a locked iPhone).
//
// One audio thread of ours (bmf_platform_thread_start: the FPU mode set) owns the unit: it makes,
// initializes, starts, stops and disposes it, and keeps the null pace while no unit plays (the
// render callback in real time into a scratch buffer, discarded), so the mixer's producer side
// always behaves the same. A started unit counts as open at its first render callback; until then
// (at most APPLE_AUDIO_START_MS) the null pace goes on, and the render lock hands the mixer over
// exactly once (the callback never waits for the lock: if our thread holds it for its last null
// chunk, the callback plays silence that once). The unit is closed and made again, on our thread,
// when:
//   - macOS: the system's default output device changed (a CoreAudio property listener on
//     kAudioHardwarePropertyDefaultOutputDevice). The listener runs on a CoreAudio thread, where
//     the unit must not be disposed: it only records the change and wakes our thread.
//   - iOS: AVAudioSession reports a route change (headphones, AirPlay, Bluetooth; ios_main.c's
//     notification observer calls bmf_platform_audio_reopen),
//   - no render callback came for BMF_AUDIO_STALL_MS,
//   - bmf_platform_audio_reopen is called.
// Without the AudioToolbox functions, or while no unit opens, the null pace plays and an open is
// tried again every BMF_AUDIO_RETRY_MS (as on every platform).
// Underruns: CoreAudio has no xrun counter for an output unit; the callback's AudioTimeStamp
// carries the stream's sample position, which advances by exactly the frames of the previous
// callback unless the device played a gap (an overload, a late callback): a sample time beyond
// the previous one plus its frames (and half a frame of rounding) is one underrun
// (apple_audio_is_underrun). Wakes are render callbacks after the first; wake_max_ns the longest
// gap between two; period_frames the frames of the last callback, buffer_frames the unit's
// MaximumFramesPerSlice (the most it may ask for at once).
// iOS: the audio session's category is AVAudioSessionCategoryAmbient (mixes with other apps'
// audio and follows the silent switch, as games do by default) and it is activated before each
// open, through apple_objc.h on our thread. While the app is not active (ios_main.c: resigned,
// in the background) or AVAudioSession reports an interruption (a call, an alarm, Siri), the unit
// is closed and nothing renders (the game does not tick either; music resumes where it stopped);
// when both end a unit opens at once. macOS keeps playing while minimized (as win32 and Linux).
//
// The rules (apple_audio_step with the time as an argument, the render callback, the listener,
// the open and close through the apple_audio_api table) compile into every test runner and run
// there against a fake AudioUnit and a fake clock (tests/test_apple.c, "apple.audio_*"); the
// thread, the weak imports and the platform.h functions compile for macOS and iOS only.

enum {
    APPLE_AUDIO_START_MS = 500,          // a started unit with no render callback by then counts as no device
    APPLE_AUDIO_PAUSED_WAIT_MS = 1000,   // the thread's wait while paused (woken at once by a change)
    APPLE_AUDIO_REASON_MAX = 192,
    APPLE_AUDIO_MAX_FRAMES_PER_SLICE = 4096,   // asked for (the unit's default on macOS is 1156 or 4096 frames, 4096 on a locked iPhone)
};

// ---------------------------------------------------------------- CoreAudio declarations
// From the AudioToolbox and CoreAudio ABIs (AudioUnit/AUComponent.h, AudioUnitProperties.h,
// CoreAudioTypes.h, AudioHardware.h; values as documented, checked by hand: docs/decisions.md
// 2026-12-06 "task 3-44"). OSStatus is a 32-bit signed integer; four-character codes are the
// big-endian bytes of their text as a u32 ('auou' = 0x61756F75).
typedef struct apple_audio_component_opaque* apple_audio_component;   // AudioComponent
typedef struct apple_audio_unit_opaque* apple_audio_unit;             // AudioComponentInstance / AudioUnit
typedef struct apple_audio_component_desc {   // AudioComponentDescription, 20 bytes
    u32 type, subtype, manufacturer, flags, flags_mask;
} apple_audio_component_desc;
typedef struct apple_audio_stream_format {    // AudioStreamBasicDescription, 40 bytes
    f64 sample_rate;
    u32 format_id, format_flags, bytes_per_packet, frames_per_packet, bytes_per_frame, channels_per_frame, bits_per_channel, reserved;
} apple_audio_stream_format;
typedef struct apple_audio_smpte_time {       // SMPTETime, 24 bytes
    i16 subframes, subframe_divisor;
    u32 counter, type, flags;
    i16 hours, minutes, seconds, frames;
} apple_audio_smpte_time;
typedef struct apple_audio_timestamp {        // AudioTimeStamp, 64 bytes
    f64 sample_time;
    u64 host_time;
    f64 rate_scalar;
    u64 word_clock_time;
    apple_audio_smpte_time smpte;
    u32 flags, reserved;
} apple_audio_timestamp;
typedef struct apple_audio_buffer { u32 channels, byte_size; void* data; } apple_audio_buffer;   // AudioBuffer, 16 bytes
typedef struct apple_audio_buffer_list { u32 count; apple_audio_buffer buffers[2]; } apple_audio_buffer_list;   // AudioBufferList (variable; [1] in the header)
typedef i32 (*apple_audio_render_proc)(void* user, u32* action_flags, const apple_audio_timestamp* time, u32 bus, u32 frames, apple_audio_buffer_list* data);   // AURenderCallback
typedef struct apple_audio_render_callback { apple_audio_render_proc proc; void* user; } apple_audio_render_callback;   // AURenderCallbackStruct, 16 bytes
typedef struct apple_audio_property_address { u32 selector, scope, element; } apple_audio_property_address;   // AudioObjectPropertyAddress, 12 bytes
typedef i32 (*apple_audio_listener_proc)(u32 object, u32 address_count, const apple_audio_property_address* addresses, void* user);   // AudioObjectPropertyListenerProc
_Static_assert(sizeof(apple_audio_component_desc) == 20 && sizeof(apple_audio_stream_format) == 40 && sizeof(apple_audio_smpte_time) == 24 &&
               sizeof(apple_audio_timestamp) == 64 && sizeof(apple_audio_buffer) == 16 && __builtin_offsetof(apple_audio_buffer_list, buffers) == 8 &&
               sizeof(apple_audio_render_callback) == 16 && sizeof(apple_audio_property_address) == 12, "CoreAudio struct layouts (LP64)");

enum {
    APPLE_AU_TYPE_OUTPUT = 0x61756F75,             // kAudioUnitType_Output 'auou'
    APPLE_AU_SUBTYPE_DEFAULT_OUTPUT = 0x64656620,  // kAudioUnitSubType_DefaultOutput 'def ' (macOS)
    APPLE_AU_SUBTYPE_REMOTE_IO = 0x72696F63,       // kAudioUnitSubType_RemoteIO 'rioc' (iOS)
    APPLE_AU_MANUFACTURER_APPLE = 0x6170706C,      // kAudioUnitManufacturer_Apple 'appl'
    APPLE_AU_PROPERTY_STREAM_FORMAT = 8,           // kAudioUnitProperty_StreamFormat
    APPLE_AU_PROPERTY_MAX_FRAMES_PER_SLICE = 14,   // kAudioUnitProperty_MaximumFramesPerSlice (u32)
    APPLE_AU_PROPERTY_SET_RENDER_CALLBACK = 23,    // kAudioUnitProperty_SetRenderCallback
    APPLE_AU_SCOPE_GLOBAL = 0, APPLE_AU_SCOPE_INPUT = 1, APPLE_AU_SCOPE_OUTPUT = 2,   // kAudioUnitScope_*
    APPLE_AUDIO_FORMAT_LINEAR_PCM = 0x6C70636D,    // kAudioFormatLinearPCM 'lpcm'
    APPLE_AUDIO_FLAG_FLOAT = 1, APPLE_AUDIO_FLAG_PACKED = 8, APPLE_AUDIO_FLAG_NON_INTERLEAVED = 32,   // kAudioFormatFlagIsFloat, IsPacked, IsNonInterleaved
    APPLE_AUDIO_TIMESTAMP_SAMPLE_TIME_VALID = 1,   // kAudioTimeStampSampleTimeValid
    APPLE_AU_RENDER_OUTPUT_IS_SILENCE = 16,        // kAudioUnitRenderAction_OutputIsSilence
    APPLE_AUDIO_SYSTEM_OBJECT = 1,                 // kAudioObjectSystemObject
    APPLE_AUDIO_DEFAULT_OUTPUT_DEVICE = 0x644F7574,// kAudioHardwarePropertyDefaultOutputDevice 'dOut'
    APPLE_AUDIO_SCOPE_GLOBAL = 0x676C6F62,         // kAudioObjectPropertyScopeGlobal 'glob'
    APPLE_AUDIO_ELEMENT_MAIN = 0,                  // kAudioObjectPropertyElementMain
};

// The CoreAudio functions the backend calls (Apple: AudioToolbox's and CoreAudio's own; the
// tests: fakes). add_listener / remove_listener are macOS's (0 on iOS); session_setup is iOS's
// AVAudioSession step (0 on macOS), returning 0 with `failure` filled when it failed.
typedef struct apple_audio_api {
    apple_audio_component (*find_next)(apple_audio_component after, const apple_audio_component_desc* desc);   // AudioComponentFindNext
    i32 (*instance_new)(apple_audio_component component, apple_audio_unit* out);                             // AudioComponentInstanceNew
    i32 (*instance_dispose)(apple_audio_unit unit);                                                          // AudioComponentInstanceDispose
    i32 (*initialize)(apple_audio_unit unit);                                                                // AudioUnitInitialize
    i32 (*uninitialize)(apple_audio_unit unit);                                                              // AudioUnitUninitialize
    i32 (*set_property)(apple_audio_unit unit, u32 id, u32 scope, u32 element, const void* data, u32 size);  // AudioUnitSetProperty
    i32 (*get_property)(apple_audio_unit unit, u32 id, u32 scope, u32 element, void* data, u32* size);       // AudioUnitGetProperty
    i32 (*start)(apple_audio_unit unit);                                                                     // AudioOutputUnitStart
    i32 (*stop)(apple_audio_unit unit);                                                                      // AudioOutputUnitStop
    i32 (*add_listener)(u32 object, const apple_audio_property_address* address, apple_audio_listener_proc listener, void* user);      // AudioObjectAddPropertyListener (macOS)
    i32 (*remove_listener)(u32 object, const apple_audio_property_address* address, apple_audio_listener_proc listener, void* user);   // AudioObjectRemovePropertyListener (macOS)
    b32 (*session_setup)(char* failure, i32 capacity);                                                       // iOS: AVAudioSession category and activation
} apple_audio_api;

typedef enum apple_audio_device {
    APPLE_AUDIO_NONE = 0,      // the null pace (an open is tried every BMF_AUDIO_RETRY_MS)
    APPLE_AUDIO_PENDING = 1,   // a unit started, no render callback yet: still the null pace
    APPLE_AUDIO_OPEN = 2,      // the render callback renders
    APPLE_AUDIO_PAUSED = 3,    // iOS: the app is not active or the session is interrupted: no unit, nothing renders
} apple_audio_device;

// ---------------------------------------------------------------- state
static struct {
    apple_audio_api api;      // AudioToolbox's functions (Apple), or a test's fakes
    b32 loaded;               // every required function present
    b32 ios;                  // RemoteIO and the session (iOS), else the default output unit (macOS)
    bmf_thread thread;
    bmf_audio_desc desc;
    i32 wake_word;            // atomic futex word: bumped by close, reopen, pause changes and the listener
    i32 stop_requested;       // atomic
    i32 reopen_requested;     // atomic
    i32 device_changed;       // atomic: the default-output-device listener ran (macOS)
    i32 paused_requested;     // atomic: 1 while the iOS app is not active (apple_audio_set_paused)
    i32 interrupted;          // atomic: 1 during an AVAudioSession interruption (apple_audio_set_interrupted)
    i32 render_lock;          // atomic: 1 while desc.render runs (our null pace or the render callback)
    b32 listening;            // the listener is registered (macOS, between open and close)
    // Device state (our thread; the callback reads the fields marked).
    apple_audio_device device;
    apple_audio_unit unit;
    i64 start_ns;             // when the current unit was started (PENDING)
    i64 next_attempt_ns;      // the next open attempt while NONE (0: now)
    i32 device_rate;          // the unit's output-scope format (the device side), for the stats
    i32 device_channels;
    i32 max_frames;           // MaximumFramesPerSlice as the unit took it
    i32 started;              // atomic: the render callback rendered once (it owns the render callback from then on)
    i64 last_callback_ns;     // atomic: written by the render callback
    i64 last_wake_ns;         // callback only: the previous callback (0: none since the start)
    f64 last_sample_time;     // callback only: the previous callback's sample time (-1: none)
    i32 last_frames;          // callback only: the previous callback's frame count
    i64 callbacks;            // callback only: since the start (the close log line)
    i64 null_start_ns;        // the null pace: frames due = elapsed time * 48 kHz
    i64 null_frames;
    b32 failure_logged;       // one warning per bmf_platform_audio_open while no unit opens
    char failure[APPLE_AUDIO_REASON_MAX];   // why the last attempt or unit failed (our thread)
    // Stats: atomic stores and adds, read by any thread.
    i32 stat_mode, stat_device_rate, stat_device_channels, stat_period_frames, stat_buffer_frames;
    i64 stat_frames_rendered, stat_wakes, stat_underruns, stat_opens, stat_open_failures, stat_last_open_ns;
    i64 stat_wake_max_ns, stat_render_max_ns;
    f32 scratch[2 * BMF_AUDIO_MAX_CALLBACK_FRAMES];   // the null pace's and the non-interleaved callback's
} apple_audio;

static void apple_audio_stat_max(i64* stat, i64 value) {
    if (value > bmf_atomic_load_i64(stat)) bmf_atomic_store_i64(stat, value);
}

static void apple_audio_wake(void) {
    bmf_atomic_add_i32(&apple_audio.wake_word, 1);
    bmf_platform_futex_wake_all(&apple_audio.wake_word);
}

// The stream format we hand the unit's input scope: 48 kHz, f32, packed, interleaved stereo. O(1).
static apple_audio_stream_format apple_audio_client_format(void) {
    apple_audio_stream_format f;
    bmf_memset(&f, 0, sizeof f);
    f.sample_rate = (f64)BMF_AUDIO_SAMPLE_RATE;
    f.format_id = APPLE_AUDIO_FORMAT_LINEAR_PCM;
    f.format_flags = APPLE_AUDIO_FLAG_FLOAT | APPLE_AUDIO_FLAG_PACKED;
    f.bytes_per_packet = 8;
    f.frames_per_packet = 1;
    f.bytes_per_frame = 8;
    f.channels_per_frame = 2;
    f.bits_per_channel = 32;
    return f;
}

// The output unit to look for: Apple's default output (macOS) or RemoteIO (iOS). O(1).
static apple_audio_component_desc apple_audio_component_for(b32 ios) {
    apple_audio_component_desc d = { APPLE_AU_TYPE_OUTPUT, ios ? (u32)APPLE_AU_SUBTYPE_REMOTE_IO : (u32)APPLE_AU_SUBTYPE_DEFAULT_OUTPUT, APPLE_AU_MANUFACTURER_APPLE, 0, 0 };
    return d;
}

// Whether a render callback shows a gap the device played: its sample time (valid) is beyond the
// previous callback's plus that callback's frames, by more than half a frame of rounding. The
// first callback after a start (previous_frames 0) is never one. O(1).
static b32 apple_audio_is_underrun(b32 valid, f64 sample_time, f64 previous_sample_time, i32 previous_frames) {
    if (!valid || previous_frames <= 0 || previous_sample_time < 0.0) return 0;
    return sample_time - (previous_sample_time + (f64)previous_frames) > 0.5;
}

// An OSStatus as text: its four characters when they are printable (most CoreAudio errors are
// four-character codes, e.g. '!dev'), else the number. O(1).
static void apple_audio_status_text(i32 status, char* out, i32 capacity) {
    u32 v = (u32)status;
    char c[4] = { (char)(v >> 24), (char)(v >> 16), (char)(v >> 8), (char)v };
    b32 printable = 1;
    for (i32 i = 0; i < 4; i++) printable &= c[i] >= 32 && c[i] < 127;
    if (printable) bmf_fmt_buf(out, capacity, "'%c%c%c%c' (%i)", c[0], c[1], c[2], c[3], status);
    else bmf_fmt_buf(out, capacity, "%i", status);
}

// ---------------------------------------------------------------- rendering
// Calls the render callback for frame_count frames into out (interleaved stereo f32) in chunks of
// at most BMF_AUDIO_MAX_CALLBACK_FRAMES. The caller holds the render lock or is the only renderer.
static void apple_audio_render(f32* out, i32 frame_count) {
    for (i32 done = 0; done < frame_count;) {
        i32 count = frame_count - done < BMF_AUDIO_MAX_CALLBACK_FRAMES ? frame_count - done : BMF_AUDIO_MAX_CALLBACK_FRAMES;
        i64 start = bmf_platform_time_ns();
        apple_audio.desc.render(apple_audio.desc.user, out + (i64)done * 2, count);
        apple_audio_stat_max(&apple_audio.stat_render_max_ns, bmf_platform_time_ns() - start);
        done += count;
    }
    bmf_atomic_add_i64(&apple_audio.stat_frames_rendered, frame_count);
}

// Fills the unit's buffers with frame_count frames: one interleaved stereo buffer (what we asked
// for) is rendered straight in; two mono buffers (a non-interleaved stream) through scratch;
// anything else is silence. Returns 1 when it rendered.
static b32 apple_audio_render_into(apple_audio_buffer_list* data, i32 frame_count) {
    u64 need = (u64)frame_count * 8;
    if (data->count >= 1 && data->buffers[0].channels == 2 && data->buffers[0].data && data->buffers[0].byte_size >= need) {
        apple_audio_render((f32*)data->buffers[0].data, frame_count);
        return 1;
    }
    if (data->count == 2 && data->buffers[0].channels == 1 && data->buffers[1].channels == 1 && data->buffers[0].data && data->buffers[1].data &&
        data->buffers[0].byte_size >= need / 2 && data->buffers[1].byte_size >= need / 2) {
        f32* left = (f32*)data->buffers[0].data;
        f32* right = (f32*)data->buffers[1].data;
        for (i32 done = 0; done < frame_count;) {
            i32 count = frame_count - done < BMF_AUDIO_MAX_CALLBACK_FRAMES ? frame_count - done : BMF_AUDIO_MAX_CALLBACK_FRAMES;
            apple_audio_render(apple_audio.scratch, count);
            for (i32 i = 0; i < count; i++) { left[done + i] = apple_audio.scratch[2 * i]; right[done + i] = apple_audio.scratch[2 * i + 1]; }
            done += count;
        }
        return 1;
    }
    return 0;
}

// Zeroes every buffer of the list (silence).
static void apple_audio_silence(apple_audio_buffer_list* data) {
    u32 count = data->count < 2 ? data->count : 2;
    for (u32 b = 0; b < count; b++) if (data->buffers[b].data) bmf_memset(data->buffers[b].data, 0, (i64)data->buffers[b].byte_size);
}

// The render callback (AURenderCallback), on the unit's real-time I/O thread (never waits): the
// FPU control is bmf's while it renders and the caller's again when it returns. Until the
// hand-over (the first time it gets the render lock) and whenever our thread holds the lock, it
// plays silence. `used`: apple_build disassembles it in every slice (save, set, restore).
__attribute__((used)) static i32 apple_audio_on_render(void* user, u32* action_flags, const apple_audio_timestamp* time, u32 bus, u32 frames, apple_audio_buffer_list* data) {
    (void)user;
    (void)bus;
    u64 saved_fpu = bmf_fpu_save();   // the unit's thread: ours only while we render
    bmf_fpu_setup();
    i64 now = bmf_platform_time_ns();
    // Before the render: a first callback still rendering (it may take long) must not look like a
    // stall to our thread, which sees `started` set before the render begins.
    bmf_atomic_store_i64(&apple_audio.last_callback_ns, now);
    i32 frame_count = frames <= 0x7FFFFFFFu ? (i32)frames : 0;
    b32 valid = time && (time->flags & APPLE_AUDIO_TIMESTAMP_SAMPLE_TIME_VALID);
    if (bmf_atomic_load_i32(&apple_audio.started)) {
        bmf_atomic_add_i64(&apple_audio.stat_wakes, 1);
        apple_audio_stat_max(&apple_audio.stat_wake_max_ns, now - apple_audio.last_wake_ns);
        if (apple_audio_is_underrun(valid, valid ? time->sample_time : 0.0, apple_audio.last_sample_time, apple_audio.last_frames))
            bmf_atomic_add_i64(&apple_audio.stat_underruns, 1);
    }
    apple_audio.last_wake_ns = now;
    apple_audio.last_sample_time = valid ? time->sample_time : -1.0;
    apple_audio.last_frames = frame_count;
    apple_audio.callbacks++;
    b32 rendered = 0;
    if (data && frame_count > 0 && bmf_atomic_cas_i32(&apple_audio.render_lock, 0, 1)) {
        bmf_atomic_store_i32(&apple_audio.started, 1);
        rendered = apple_audio_render_into(data, frame_count);
        bmf_atomic_store_i32(&apple_audio.render_lock, 0);
        bmf_atomic_store_i32(&apple_audio.stat_period_frames, frame_count);
    }
    if (!rendered && data) {   // our thread is inside its last null chunk (only at the hand-over), or buffers we cannot fill: silence
        apple_audio_silence(data);
        if (action_flags) *action_flags |= APPLE_AU_RENDER_OUTPUT_IS_SILENCE;
    }
    bmf_fpu_restore(saved_fpu);
    return 0;
}

// The default-output-device listener (macOS), on a CoreAudio thread: the unit must not be disposed
// here, so it records the change and wakes our thread, which reopens.
static i32 apple_audio_on_device_change(u32 object, u32 address_count, const apple_audio_property_address* addresses, void* user) {
    (void)object;
    (void)address_count;
    (void)addresses;
    (void)user;
    bmf_atomic_store_i32(&apple_audio.device_changed, 1);
    apple_audio_wake();
    return 0;
}

// Null mode bookkeeping: what the stats show while no unit plays (as win32_audio_enter_null).
static void apple_audio_enter_null(i64 now) {
    apple_audio.null_start_ns = now;
    apple_audio.null_frames = 0;
    bmf_atomic_store_i32(&apple_audio.stat_mode, BMF_AUDIO_MODE_NULL);
    bmf_atomic_store_i32(&apple_audio.stat_device_rate, 0);
    bmf_atomic_store_i32(&apple_audio.stat_device_channels, 0);
    bmf_atomic_store_i32(&apple_audio.stat_period_frames, BMF_AUDIO_TARGET_PERIOD_FRAMES);
    bmf_atomic_store_i32(&apple_audio.stat_buffer_frames, 0);
    bmf_atomic_store_i64(&apple_audio.stat_last_open_ns, 0);
}

// The null pace: renders what is due since null_start_ns (at most 100 ms of catch-up, as win32) in
// chunks into scratch and discards it. While a unit is pending, each chunk takes the render lock
// and the pace stops for good once the render callback has rendered.
static void apple_audio_null_step(i64 now) {
    i64 due = (now - apple_audio.null_start_ns) * BMF_AUDIO_SAMPLE_RATE / 1000000000 - apple_audio.null_frames;
    if (due > 10 * BMF_AUDIO_TARGET_PERIOD_FRAMES) {   // the thread was held up: skip ahead instead of a burst
        apple_audio.null_frames += due - 10 * BMF_AUDIO_TARGET_PERIOD_FRAMES;
        due = 10 * BMF_AUDIO_TARGET_PERIOD_FRAMES;
    }
    while (due > 0 && !bmf_atomic_load_i32(&apple_audio.stop_requested)) {
        i32 chunk = due < BMF_AUDIO_MAX_CALLBACK_FRAMES ? (i32)due : BMF_AUDIO_MAX_CALLBACK_FRAMES;
        while (!bmf_atomic_cas_i32(&apple_audio.render_lock, 0, 1)) bmf_cpu_pause();   // held for one callback at most
        b32 handed_over = bmf_atomic_load_i32(&apple_audio.started);
        if (!handed_over) apple_audio_render(apple_audio.scratch, chunk);
        bmf_atomic_store_i32(&apple_audio.render_lock, 0);
        if (handed_over) return;
        apple_audio.null_frames += chunk;
        due -= chunk;
    }
}

// ---------------------------------------------------------------- the unit
// Stops, uninitializes and disposes the unit (AudioOutputUnitStop returns once no render callback
// runs). Our thread.
static void apple_audio_device_close(void) {
    if (apple_audio.unit) {
        apple_audio.api.stop(apple_audio.unit);
        apple_audio.api.uninitialize(apple_audio.unit);
        apple_audio.api.instance_dispose(apple_audio.unit);
        if (apple_audio.device == APPLE_AUDIO_OPEN)
            bmf_log(BMF_LOG_INFO, "audio: CoreAudio unit closed (%li render callbacks, render max %li us, underruns %li)", apple_audio.callbacks,
                    bmf_atomic_load_i64(&apple_audio.stat_render_max_ns) / 1000, bmf_atomic_load_i64(&apple_audio.stat_underruns));
    }
    apple_audio.unit = 0;
    bmf_atomic_store_i32(&apple_audio.started, 0);
    apple_audio.device = APPLE_AUDIO_NONE;
}

// A step of the open that failed: `failure` names it with the OSStatus, the unit is disposed.
static b32 apple_audio_open_failed(apple_audio_unit unit, const char* step, i32 status) {
    char code[48];
    apple_audio_status_text(status, code, (i32)sizeof code);
    bmf_fmt_buf(apple_audio.failure, (i32)sizeof apple_audio.failure, "%s: %s", step, code);
    if (unit) apple_audio.api.instance_dispose(unit);
    return 0;
}

// Makes, configures, initializes and starts the output unit. Returns 1 when it started (PENDING
// until its first render callback); 0 with `failure` set and nothing left open. Our thread.
static b32 apple_audio_device_open(i64 now) {
    const apple_audio_api* api = &apple_audio.api;
    if (api->session_setup && !api->session_setup(apple_audio.failure, (i32)sizeof apple_audio.failure))
        bmf_log(BMF_LOG_WARN, "audio: AVAudioSession: %s (opening RemoteIO anyway)", apple_audio.failure);
    apple_audio_component_desc wanted = apple_audio_component_for(apple_audio.ios);
    apple_audio_component component = api->find_next(0, &wanted);
    if (!component) {
        bmf_fmt_buf(apple_audio.failure, (i32)sizeof apple_audio.failure, "AudioComponentFindNext: no %s unit", apple_audio.ios ? "RemoteIO" : "default output");
        return 0;
    }
    apple_audio_unit unit = 0;
    i32 status = api->instance_new(component, &unit);
    if (status != 0 || !unit) return apple_audio_open_failed(0, "AudioComponentInstanceNew", status);
    apple_audio_stream_format format = apple_audio_client_format();
    status = api->set_property(unit, APPLE_AU_PROPERTY_STREAM_FORMAT, APPLE_AU_SCOPE_INPUT, 0, &format, (u32)sizeof format);
    if (status != 0) return apple_audio_open_failed(unit, "AudioUnitSetProperty(StreamFormat, input)", status);
    apple_audio_render_callback callback = { apple_audio_on_render, 0 };
    status = api->set_property(unit, APPLE_AU_PROPERTY_SET_RENDER_CALLBACK, APPLE_AU_SCOPE_INPUT, 0, &callback, (u32)sizeof callback);
    if (status != 0) return apple_audio_open_failed(unit, "AudioUnitSetProperty(SetRenderCallback)", status);
    u32 max_frames = APPLE_AUDIO_MAX_FRAMES_PER_SLICE;
    api->set_property(unit, APPLE_AU_PROPERTY_MAX_FRAMES_PER_SLICE, APPLE_AU_SCOPE_GLOBAL, 0, &max_frames, (u32)sizeof max_frames);   // a refusal keeps the unit's own
    status = api->initialize(unit);
    if (status != 0) return apple_audio_open_failed(unit, "AudioUnitInitialize", status);
    apple_audio_stream_format device;
    bmf_memset(&device, 0, sizeof device);
    u32 size = (u32)sizeof device;
    if (api->get_property(unit, APPLE_AU_PROPERTY_STREAM_FORMAT, APPLE_AU_SCOPE_OUTPUT, 0, &device, &size) != 0) bmf_memset(&device, 0, sizeof device);
    size = (u32)sizeof max_frames;
    if (api->get_property(unit, APPLE_AU_PROPERTY_MAX_FRAMES_PER_SLICE, APPLE_AU_SCOPE_GLOBAL, 0, &max_frames, &size) != 0) max_frames = 0;
    // The callback reads these from the start on.
    apple_audio.unit = unit;
    apple_audio.device_rate = device.sample_rate > 0.0 && device.sample_rate < 1.0e6 ? (i32)device.sample_rate : 0;   // stats only (no simulation rule applies)
    apple_audio.device_channels = (i32)(device.channels_per_frame <= 64 ? device.channels_per_frame : 0);
    apple_audio.max_frames = (i32)(max_frames <= 65536 ? max_frames : 0);
    apple_audio.last_wake_ns = 0;
    apple_audio.last_sample_time = -1.0;
    apple_audio.last_frames = 0;
    apple_audio.callbacks = 0;
    bmf_atomic_store_i32(&apple_audio.started, 0);
    bmf_atomic_store_i64(&apple_audio.last_callback_ns, 0);
    status = api->start(unit);
    if (status != 0) {
        api->uninitialize(unit);
        apple_audio.unit = 0;
        return apple_audio_open_failed(unit, "AudioOutputUnitStart", status);
    }
    apple_audio.device = APPLE_AUDIO_PENDING;
    apple_audio.start_ns = now;
    return 1;
}

// A failed attempt (or a unit that never called back): counted, retried after BMF_AUDIO_RETRY_MS,
// logged once per bmf_platform_audio_open (from our thread: the log ring only).
static void apple_audio_attempt_failed(i64 now) {
    bmf_atomic_add_i64(&apple_audio.stat_open_failures, 1);
    apple_audio.next_attempt_ns = now + (i64)BMF_AUDIO_RETRY_MS * 1000000;
    if (!apple_audio.failure_logged) {
        apple_audio.failure_logged = 1;
        bmf_log(BMF_LOG_WARN, "audio: no CoreAudio unit, so the null stream (retried every %i ms): %s", BMF_AUDIO_RETRY_MS, apple_audio.failure);
    }
}

// One round of our thread at time `now`: the pause, reopen and device-change requests, an open
// attempt, the hand-over, the stall check and the null pace. Returns how long to wait (ns) before
// the next round (a request wakes the thread earlier). Pure apart from the CoreAudio calls
// (apple_audio.api) and the render callback: the unit tests drive it with a fake unit and clock.
static i64 apple_audio_step(i64 now) {
    i64 period_ns = (i64)BMF_AUDIO_TARGET_PERIOD_FRAMES * 1000000000 / BMF_AUDIO_SAMPLE_RATE;
    b32 paused = bmf_atomic_load_i32(&apple_audio.paused_requested) != 0 || bmf_atomic_load_i32(&apple_audio.interrupted) != 0;
    if (paused) {
        if (apple_audio.device != APPLE_AUDIO_PAUSED) {
            apple_audio_device_close();
            apple_audio_enter_null(now);
            apple_audio.device = APPLE_AUDIO_PAUSED;
        }
        return (i64)APPLE_AUDIO_PAUSED_WAIT_MS * 1000000;
    }
    if (apple_audio.device == APPLE_AUDIO_PAUSED) {   // active again, the interruption over: a unit at once
        apple_audio.device = APPLE_AUDIO_NONE;
        apple_audio_enter_null(now);
        apple_audio.next_attempt_ns = 0;
    }
    b32 changed = bmf_atomic_exchange_i32(&apple_audio.device_changed, 0) != 0;
    b32 reopen = bmf_atomic_exchange_i32(&apple_audio.reopen_requested, 0) != 0;
    if ((changed || reopen) && apple_audio.device != APPLE_AUDIO_NONE) {
        if (changed) bmf_log(BMF_LOG_INFO, "audio: the default output device changed: reopening");
        apple_audio_device_close();
        apple_audio_enter_null(now);
    }
    if (changed || reopen) apple_audio.next_attempt_ns = 0;
    if (apple_audio.device == APPLE_AUDIO_NONE && !apple_audio.desc.null_device && apple_audio.loaded && now >= apple_audio.next_attempt_ns) {
        if (!apple_audio_device_open(now)) apple_audio_attempt_failed(now);
    }
    if (apple_audio.device == APPLE_AUDIO_PENDING) {
        if (!bmf_atomic_load_i32(&apple_audio.started)) apple_audio_null_step(now);
        if (bmf_atomic_load_i32(&apple_audio.started)) {   // the first render callback ran: the unit is open
            apple_audio.device = APPLE_AUDIO_OPEN;
            apple_audio.failure_logged = 0;
            bmf_atomic_store_i32(&apple_audio.stat_mode, BMF_AUDIO_MODE_COREAUDIO);
            bmf_atomic_store_i32(&apple_audio.stat_device_rate, apple_audio.device_rate);
            bmf_atomic_store_i32(&apple_audio.stat_device_channels, apple_audio.device_channels);
            bmf_atomic_store_i32(&apple_audio.stat_buffer_frames, apple_audio.max_frames);
            bmf_atomic_store_i64(&apple_audio.stat_wake_max_ns, 0);
            bmf_atomic_store_i64(&apple_audio.stat_last_open_ns, now);
            bmf_atomic_add_i64(&apple_audio.stat_opens, 1);
            bmf_log(BMF_LOG_INFO, "audio: CoreAudio %s unit open: device %i Hz, %i channels, first callback %i frames, at most %i",
                    apple_audio.ios ? "RemoteIO" : "default output", apple_audio.device_rate, apple_audio.device_channels,
                    bmf_atomic_load_i32(&apple_audio.stat_period_frames), apple_audio.max_frames);
        } else if (now - apple_audio.start_ns > (i64)APPLE_AUDIO_START_MS * 1000000) {
            bmf_fmt_buf(apple_audio.failure, (i32)sizeof apple_audio.failure, "CoreAudio: no render callback within %i ms of the start", APPLE_AUDIO_START_MS);
            apple_audio_device_close();
            apple_audio_enter_null(now);
            apple_audio_attempt_failed(now);
            return period_ns;
        } else {
            return period_ns;
        }
    }
    if (apple_audio.device == APPLE_AUDIO_OPEN) {
        i64 silent_ns = now - bmf_atomic_load_i64(&apple_audio.last_callback_ns);
        if (silent_ns > (i64)BMF_AUDIO_STALL_MS * 1000000) {   // a stall: reopen now
            bmf_log(BMF_LOG_INFO, "audio: no CoreAudio render callback for %li ms: reopening", silent_ns / 1000000);
            apple_audio_device_close();
            apple_audio_enter_null(now);
            apple_audio.next_attempt_ns = 0;
            return 0;
        }
        return (i64)BMF_AUDIO_STALL_MS * 1000000 / 4;
    }
    apple_audio_null_step(now);
    return period_ns;
}

// Resets the stream state and the stats for a new stream (bmf_platform_audio_open; the tests).
static void apple_audio_reset(const bmf_audio_desc* desc, i64 now) {
    apple_audio.desc = *desc;
    apple_audio.device = APPLE_AUDIO_NONE;
    apple_audio.unit = 0;
    apple_audio.next_attempt_ns = 0;
    apple_audio.failure_logged = 0;
    apple_audio.failure[0] = 0;
    apple_audio.last_sample_time = -1.0;
    apple_audio.last_frames = 0;
    bmf_atomic_store_i32(&apple_audio.stop_requested, 0);
    bmf_atomic_store_i32(&apple_audio.reopen_requested, 0);
    bmf_atomic_store_i32(&apple_audio.device_changed, 0);
    bmf_atomic_store_i32(&apple_audio.render_lock, 0);
    bmf_atomic_store_i32(&apple_audio.started, 0);
    bmf_atomic_store_i64(&apple_audio.stat_frames_rendered, 0);
    bmf_atomic_store_i64(&apple_audio.stat_wakes, 0);
    bmf_atomic_store_i64(&apple_audio.stat_underruns, 0);
    bmf_atomic_store_i64(&apple_audio.stat_opens, 0);
    bmf_atomic_store_i64(&apple_audio.stat_open_failures, 0);
    bmf_atomic_store_i64(&apple_audio.stat_wake_max_ns, 0);
    bmf_atomic_store_i64(&apple_audio.stat_render_max_ns, 0);
    apple_audio_enter_null(now);
}

static bmf_audio_stats apple_audio_stats(void) {
    bmf_audio_stats stats;
    stats.mode = (bmf_audio_mode)bmf_atomic_load_i32(&apple_audio.stat_mode);
    stats.device_rate = bmf_atomic_load_i32(&apple_audio.stat_device_rate);
    stats.device_channels = bmf_atomic_load_i32(&apple_audio.stat_device_channels);
    stats.period_frames = bmf_atomic_load_i32(&apple_audio.stat_period_frames);
    stats.buffer_frames = bmf_atomic_load_i32(&apple_audio.stat_buffer_frames);
    stats.frames_rendered = bmf_atomic_load_i64(&apple_audio.stat_frames_rendered);
    stats.wakes = bmf_atomic_load_i64(&apple_audio.stat_wakes);
    stats.underruns = bmf_atomic_load_i64(&apple_audio.stat_underruns);
    stats.opens = bmf_atomic_load_i64(&apple_audio.stat_opens);
    stats.open_failures = bmf_atomic_load_i64(&apple_audio.stat_open_failures);
    stats.last_open_ns = bmf_atomic_load_i64(&apple_audio.stat_last_open_ns);
    stats.wake_max_ns = bmf_atomic_load_i64(&apple_audio.stat_wake_max_ns);
    stats.render_max_ns = bmf_atomic_load_i64(&apple_audio.stat_render_max_ns);
    return stats;
}

#if BMF_OS_IOS || defined(BMF_BUILD_TESTS)   // iOS's lifecycle (ios_main.c, task 3-45); macOS never pauses its stream
// iOS (ios_main.c): the app is not active (1) or active again (0); an AVAudioSession interruption
// began (1) or ended (0). Either one pauses the stream. Any thread. O(1).
static void apple_audio_set_paused(b32 paused) {
    if (bmf_atomic_exchange_i32(&apple_audio.paused_requested, paused ? 1 : 0) != (paused ? 1 : 0)) apple_audio_wake();
}
static void apple_audio_set_interrupted(b32 interrupted) {
    if (bmf_atomic_exchange_i32(&apple_audio.interrupted, interrupted ? 1 : 0) != (interrupted ? 1 : 0)) apple_audio_wake();
}
#endif

#if BMF_OS_MACOS || BMF_OS_IOS
// ---------------------------------------------------------------- AudioToolbox and CoreAudio (Apple)
// Weak references (apple_imports.txt lists them): 0 at run time when the system lacks one, then
// the stream is the null device.
extern apple_audio_component AudioComponentFindNext(apple_audio_component after, const apple_audio_component_desc* desc) __attribute__((weak_import));
extern i32 AudioComponentInstanceNew(apple_audio_component component, apple_audio_unit* out) __attribute__((weak_import));
extern i32 AudioComponentInstanceDispose(apple_audio_unit unit) __attribute__((weak_import));
extern i32 AudioUnitInitialize(apple_audio_unit unit) __attribute__((weak_import));
extern i32 AudioUnitUninitialize(apple_audio_unit unit) __attribute__((weak_import));
extern i32 AudioUnitSetProperty(apple_audio_unit unit, u32 id, u32 scope, u32 element, const void* data, u32 size) __attribute__((weak_import));
extern i32 AudioUnitGetProperty(apple_audio_unit unit, u32 id, u32 scope, u32 element, void* data, u32* size) __attribute__((weak_import));
extern i32 AudioOutputUnitStart(apple_audio_unit unit) __attribute__((weak_import));
extern i32 AudioOutputUnitStop(apple_audio_unit unit) __attribute__((weak_import));
#if BMF_OS_MACOS
extern i32 AudioObjectAddPropertyListener(u32 object, const apple_audio_property_address* address, apple_audio_listener_proc listener, void* user) __attribute__((weak_import));
extern i32 AudioObjectRemovePropertyListener(u32 object, const apple_audio_property_address* address, apple_audio_listener_proc listener, void* user) __attribute__((weak_import));
#endif

#if BMF_OS_IOS
// AVAudioSession on our thread (inside an autorelease pool): the category Ambient (its NSString
// constant's value is its own name, as for every AVAudioSessionCategory*) and the activation.
static b32 apple_audio_session_setup(char* failure, i32 capacity) {
    void* pool = apple_objc_pool_push();
    b32 ok = 0;
    apple_id session = apple_objc_class(APPLE_CLASS_AVAudioSession) ? apple_msg_id(apple_objc_class(APPLE_CLASS_AVAudioSession), apple_objc_sel(APPLE_SEL_sharedInstance)) : 0;
    if (!session) {
        bmf_fmt_buf(failure, capacity, "no AVAudioSession (AVFoundation not loaded)");
    } else {
        apple_id category = apple_msg_id_cstr(apple_objc_class(APPLE_CLASS_NSString), apple_objc_sel(APPLE_SEL_stringWithUTF8String_), "AVAudioSessionCategoryAmbient");
        b32 category_ok = apple_msg_bool_id_ptr(session, apple_objc_sel(APPLE_SEL_setCategory_error_), category, 0) != 0;
        b32 active_ok = apple_msg_bool_bool_ptr(session, apple_objc_sel(APPLE_SEL_setActive_error_), 1, 0) != 0;
        ok = category_ok && active_ok;
        if (!ok) bmf_fmt_buf(failure, capacity, "%s refused", !category_ok ? "setCategory:AVAudioSessionCategoryAmbient" : "setActive:YES");
    }
    apple_objc_pool_pop(pool);
    return ok;
}
#endif

// ---------------------------------------------------------------- the thread (Apple)
static void apple_audio_thread(void* user) {
    (void)user;
    while (!bmf_atomic_load_i32(&apple_audio.stop_requested)) {
        i32 seen = bmf_atomic_load_i32(&apple_audio.wake_word);
        i64 wait_ns = apple_audio_step(bmf_platform_time_ns());
        if (wait_ns <= 0 || bmf_atomic_load_i32(&apple_audio.stop_requested)) continue;
        apple_futex_wait_timeout(&apple_audio.wake_word, seen, wait_ns);
    }
    apple_audio_device_close();
}

// Fills the table from the weak references once (main thread). Logs one warning when a required
// function is missing: such streams are the null device.
static void apple_audio_probe(void) {
    static b32 probed;
    if (probed) return;
    probed = 1;
    apple_audio_api* api = &apple_audio.api;
    api->find_next = AudioComponentFindNext;
    api->instance_new = AudioComponentInstanceNew;
    api->instance_dispose = AudioComponentInstanceDispose;
    api->initialize = AudioUnitInitialize;
    api->uninitialize = AudioUnitUninitialize;
    api->set_property = AudioUnitSetProperty;
    api->get_property = AudioUnitGetProperty;
    api->start = AudioOutputUnitStart;
    api->stop = AudioOutputUnitStop;
#if BMF_OS_MACOS
    api->add_listener = AudioObjectAddPropertyListener;
    api->remove_listener = AudioObjectRemovePropertyListener;
#else
    api->session_setup = apple_audio_session_setup;
    apple_audio.ios = 1;
#endif
    apple_audio.loaded = api->find_next && api->instance_new && api->instance_dispose && api->initialize && api->uninitialize &&
                         api->set_property && api->get_property && api->start && api->stop;
    if (!apple_audio.loaded) bmf_log(BMF_LOG_WARN, "audio: AudioToolbox's output unit functions are missing, so the stream is the null device (silent)");
}

// ---------------------------------------------------------------- platform.h
static const apple_audio_property_address APPLE_AUDIO_DEFAULT_OUTPUT_ADDRESS = { APPLE_AUDIO_DEFAULT_OUTPUT_DEVICE, APPLE_AUDIO_SCOPE_GLOBAL, APPLE_AUDIO_ELEMENT_MAIN };

void bmf_platform_audio_open(const bmf_audio_desc* desc) {
    BMF_ASSERT(bmf_platform_is_main_thread() && desc && desc->render);
    BMF_ASSERT(!apple_audio.thread.handle && "bmf_platform_audio_open: a stream is already open");
    if (!desc->null_device) apple_audio_probe();
    apple_audio_reset(desc, bmf_platform_time_ns());
    if (!desc->null_device && apple_audio.loaded && apple_audio.api.add_listener)
        apple_audio.listening = apple_audio.api.add_listener(APPLE_AUDIO_SYSTEM_OBJECT, &APPLE_AUDIO_DEFAULT_OUTPUT_ADDRESS, apple_audio_on_device_change, 0) == 0;
    apple_audio.thread = bmf_platform_thread_start(apple_audio_thread, 0, 256 * 1024, "bmf audio");
}

void bmf_platform_audio_close(void) {
    BMF_ASSERT(bmf_platform_is_main_thread());
    if (!apple_audio.thread.handle) return;
    if (apple_audio.listening) apple_audio.api.remove_listener(APPLE_AUDIO_SYSTEM_OBJECT, &APPLE_AUDIO_DEFAULT_OUTPUT_ADDRESS, apple_audio_on_device_change, 0);
    apple_audio.listening = 0;
    bmf_atomic_store_i32(&apple_audio.stop_requested, 1);
    apple_audio_wake();
    bmf_platform_thread_join(&apple_audio.thread);
    bmf_audio_desc none;
    bmf_memset(&none, 0, sizeof none);
    apple_audio_reset(&none, 0);
    bmf_atomic_store_i32(&apple_audio.stat_mode, BMF_AUDIO_MODE_CLOSED);
    bmf_atomic_store_i32(&apple_audio.stat_period_frames, 0);
}

bmf_audio_stats bmf_platform_audio_stats(void) { return apple_audio_stats(); }

void bmf_platform_audio_reopen(void) {
    bmf_atomic_store_i32(&apple_audio.reopen_requested, 1);
    apple_audio_wake();
}
#endif // BMF_OS_MACOS || BMF_OS_IOS
