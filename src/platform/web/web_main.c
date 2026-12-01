// web_main.c: the runtime's entry on the web (task 1B-40). The game is always compiled into the
// module (no DLLs on the web). The page (bmf_web.js) instantiates the module, calls
// bmf_web_start once, then bmf_web_frame once per animation frame while it returns -1.
// A return value >= 0 is the exit code of the run (the native process exit code): 0 after a
// normal quit, 1 after a startup error (one {"event":"error",...} line on stdout first).

static b32 web_main_running;

// Parses the arguments (the page's URL query, SPEC §11.1 flags), resolves the game and runs
// everything before the frame loop. Returns -1 when frames should run, else the exit code.
__attribute__((export_name("bmf_web_start"))) i32 bmf_web_start(void);
i32 bmf_web_start(void) {
    bmf_platform_init();
    bmf_platform_args args = bmf_platform_get_args();
    char error[BMF_CORE_ERROR_MAX];
    bmf_core_options options;
    if (bmf_core_parse_args(args.count, args.values, &options, error, (i32)sizeof error) != BMF_OK) {
        bmf_core_print_error("bad_args", error);
        bmf_platform_flush(BMF_STREAM_STDOUT);
        return 1;
    }
    if (options.help) {   // ?help: the text on the console (and the dev server's stdout)
        bmf_core_print_help();
        bmf_platform_flush(BMF_STREAM_STDOUT);
        return 0;
    }
    const bmf_game_desc* game = bmf_game();
    if (!game) {
        bmf_core_print_error("game_missing", "bmf_game() returned 0");
        bmf_platform_flush(BMF_STREAM_STDOUT);
        return 1;
    }
    bmf_job_init(0);   // one thread on web Phase 1 (D-29): parallel work runs inline
    i32 code = bmf_core_run_begin(game, &options);
    if (code >= 0) bmf_job_shutdown();
    web_main_running = code < 0;
    bmf_platform_flush(BMF_STREAM_STDOUT);
    bmf_platform_flush(BMF_STREAM_STDERR);
    return code;
}

// One frame. Returns -1 while the run goes on, then (once) the exit code.
__attribute__((export_name("bmf_web_frame"))) i32 bmf_web_frame(void);
i32 bmf_web_frame(void) {
    BMF_ASSERT(web_main_running && "bmf_web_frame: after bmf_web_start returned -1, until a frame returned the exit code");
    i32 code = -1;
    b32 more = bmf_core_frame();
    web_audio_pump();   // the frame's sounds are in the mixer's queue: render ahead now
    if (!more) {
        code = bmf_core_run_end();
        bmf_job_shutdown();
        web_main_running = 0;
    }
    bmf_platform_flush(BMF_STREAM_STDOUT);
    bmf_platform_flush(BMF_STREAM_STDERR);
    return code;
}

// Renders audio ahead between frames too (task 1B-43): the page calls it from a 10 ms timer, so
// a frame loop that stalls (a slow frame, a busy browser) does not starve the AudioWorklet. Main
// thread, like the frames: the mixer's producer and consumer never run at once.
__attribute__((export_name("bmf_web_audio_pump"))) void bmf_web_audio_pump(void);
void bmf_web_audio_pump(void) {
    if (web_main_running) web_audio_pump();
}

// ---------------------------------------------------------------- control protocol input (task 1B-45)
// The page passes the request bytes it gets from the dev server (`serve --control`): it writes
// them into the buffer at bmf_web_input_buffer() and calls bmf_web_input(length), which returns
// how many it took (the rest when the queue has room again, after the next frame). Without
// --control (or in a build without the protocol) the bytes are dropped.
enum { WEB_INPUT_CAPACITY = 64 * 1024 };
static char web_requests[WEB_INPUT_CAPACITY];

__attribute__((export_name("bmf_web_input_buffer"))) char* bmf_web_input_buffer(void);
char* bmf_web_input_buffer(void) { return web_requests; }

__attribute__((export_name("bmf_web_input_capacity"))) i32 bmf_web_input_capacity(void);
i32 bmf_web_input_capacity(void) { return WEB_INPUT_CAPACITY; }

__attribute__((export_name("bmf_web_input"))) i32 bmf_web_input(i32 length);
i32 bmf_web_input(i32 length) {
    BMF_ASSERT(length >= 0 && length <= WEB_INPUT_CAPACITY);
#if BMF_PROTOCOL_ENABLED
    if (bmf_protocol_started()) return bmf_protocol_feed(web_requests, length);
#endif
    return length;
}

// The end of the input (the agent closed the server's stdin): the run quits once it gets there.
// Returns 0 when the queue is full (call again after the next frame).
__attribute__((export_name("bmf_web_input_end"))) i32 bmf_web_input_end(void);
i32 bmf_web_input_end(void) {
#if BMF_PROTOCOL_ENABLED
    if (bmf_protocol_started()) return bmf_protocol_feed_end();
#endif
    return 1;
}
