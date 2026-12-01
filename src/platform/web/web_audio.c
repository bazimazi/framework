// web_audio.c: the audio device on the web (task 1B-43). Contracts in platform.h ("audio device").
//
// The browser's audio thread runs an AudioWorklet (bmf_web.js) that plays chunks the main thread
// posts to it. There is no platform audio thread here: web_audio_pump, called once per frame by
// web_main.c and from a 10 ms page timer (bmf_web_audio_pump: frames can stall), renders the mixer (desc.render) on the main thread until about 40 ms of audio is
// queued ahead of what the worklet has played, in chunks of at most BMF_AUDIO_MAX_CALLBACK_FRAMES,
// and posts each chunk (bmf_js_audio_push: one copy into a transferable Float32Array). The worklet
// counts an underrun for every 128-frame render quantum it cannot fill once playing has started.
//
// While the AudioContext is not running (headless runs, `null_device`, or a browser that waits for
// the first user gesture before it lets a page play sound) the stream is in null mode: the mixer
// is rendered in real time from the clock and the output discarded, so the producer side behaves
// the same as on a device (platform.h). The page resumes the context on the first pointer or key
// press; the stream then switches to WEB mode by itself.

BMF_WEB_IMPORT(bmf_js_audio_status) void bmf_js_audio_status(i32* out);   // running, queued frames, underruns, sample rate
BMF_WEB_IMPORT(bmf_js_audio_push) void bmf_js_audio_push(const f32* samples, i32 frame_count);

enum {
    WEB_AUDIO_LEAD_FRAMES = 1920,           // 40 ms at 48 kHz queued ahead of the worklet
    WEB_AUDIO_CATCH_UP_LIMIT = 12000,       // null mode: after a stall (hidden tab) skip ahead rather than render more than 250 ms
};

static struct {
    b32 open;
    bmf_audio_desc desc;
    bmf_audio_stats stats;
    i64 null_start_ns;          // null mode: clock origin and frames rendered since then
    i64 null_frames;
    i64 last_pump_ns;
    f32 chunk[BMF_AUDIO_MAX_CALLBACK_FRAMES * 2];
} web_audio;

void bmf_platform_audio_open(const bmf_audio_desc* desc) {
    BMF_ASSERT(desc && desc->render && !web_audio.open && "bmf_platform_audio_open: one stream at a time");
    bmf_memset(&web_audio.stats, 0, sizeof web_audio.stats);
    web_audio.desc = *desc;
    web_audio.open = 1;
    web_audio.null_start_ns = bmf_platform_time_ns();
    web_audio.null_frames = 0;
    web_audio.last_pump_ns = 0;
    web_audio.stats.mode = BMF_AUDIO_MODE_NULL;
    web_audio.stats.period_frames = BMF_AUDIO_TARGET_PERIOD_FRAMES;
}

void bmf_platform_audio_close(void) { web_audio.open = 0; }

bmf_audio_stats bmf_platform_audio_stats(void) {
    bmf_audio_stats none;
    bmf_memset(&none, 0, sizeof none);
    return web_audio.open ? web_audio.stats : none;
}

void bmf_platform_audio_reopen(void) {}

static void web_audio_render(i32 frames, b32 post) {
    i64 start = bmf_platform_time_ns();
    web_audio.desc.render(web_audio.desc.user, web_audio.chunk, frames);
    i64 took = bmf_platform_time_ns() - start;
    if (took > web_audio.stats.render_max_ns) web_audio.stats.render_max_ns = took;
    web_audio.stats.frames_rendered += frames;
    if (post) bmf_js_audio_push(web_audio.chunk, frames);
}

// Once per frame (web_main.c): keeps the worklet ~40 ms ahead, or renders in real time and
// discards (null mode). O(frames rendered).
static void web_audio_pump(void) {
    if (!web_audio.open) return;
    i64 now = bmf_platform_time_ns();
    if (web_audio.last_pump_ns) {
        i64 gap = now - web_audio.last_pump_ns;
        if (gap > web_audio.stats.wake_max_ns) web_audio.stats.wake_max_ns = gap;
    }
    web_audio.last_pump_ns = now;
    web_audio.stats.wakes++;
    i32 status[4] = { 0, 0, 0, 0 };
    if (!web_audio.desc.null_device) bmf_js_audio_status(status);
    b32 running = status[0] != 0;
    if (running) {
        if (web_audio.stats.mode != BMF_AUDIO_MODE_WEB) {
            web_audio.stats.mode = BMF_AUDIO_MODE_WEB;
            web_audio.stats.opens++;
            web_audio.stats.last_open_ns = now;
            web_audio.stats.device_rate = status[3];
            web_audio.stats.device_channels = 2;
            web_audio.stats.period_frames = 128;                      // the Web Audio render quantum
            web_audio.stats.buffer_frames = WEB_AUDIO_LEAD_FRAMES;
        }
        web_audio.stats.underruns = status[2];
        i32 queued = status[1];
        while (queued < WEB_AUDIO_LEAD_FRAMES) {
            i32 frames = WEB_AUDIO_LEAD_FRAMES - queued;
            if (frames > BMF_AUDIO_MAX_CALLBACK_FRAMES) frames = BMF_AUDIO_MAX_CALLBACK_FRAMES;
            web_audio_render(frames, 1);
            queued += frames;
        }
        return;
    }
    // Null mode: real time from the clock, output discarded.
    if (web_audio.stats.mode == BMF_AUDIO_MODE_WEB) {   // the context stopped running (suspended)
        web_audio.stats.mode = BMF_AUDIO_MODE_NULL;
        web_audio.null_start_ns = now;
        web_audio.null_frames = 0;
    }
    if (!web_audio.desc.null_device) web_audio.stats.open_failures += web_audio.stats.wakes == 1;
    i64 due = (now - web_audio.null_start_ns) / 1000 * BMF_AUDIO_SAMPLE_RATE / 1000000;
    if (due - web_audio.null_frames > WEB_AUDIO_CATCH_UP_LIMIT) web_audio.null_frames = due - WEB_AUDIO_CATCH_UP_LIMIT;
    while (web_audio.null_frames < due) {
        i64 frames = due - web_audio.null_frames;
        if (frames > BMF_AUDIO_MAX_CALLBACK_FRAMES) frames = BMF_AUDIO_MAX_CALLBACK_FRAMES;
        web_audio_render((i32)frames, 0);
        web_audio.null_frames += frames;
    }
}
