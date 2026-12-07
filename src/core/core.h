// core.h: the game model and the engine loop (SPEC §8, D-20, D-21, D-32, D-39; task 1A-23).
//
// A game is a C module that exports bmf_game(), which returns a bmf_game_desc: its state size,
// tick rate, reflection fields, input actions and three callbacks (init, tick, draw). The engine
// owns everything else: memory, the fixed-step loop, input sampling, rendering and, in native
// debug builds, hot reload of the game DLL (SPEC §8.5).
//
// The game interface (bmf_game_desc, bmf_ctx, bmf_field, bmf_sfx_play, BMF_API_VERSION and the
// game limits) is public in bmf.h. This header is the engine interface, bmf_core_*: argument
// parsing, desc validation, start, the fixed-step clock, ticking, drawing, the frame loop, the
// game swap for hot reload and the audio stream that plays bmf_sfx_play events (task 1B-22).
//
// Thread rule for every function: main thread only.
#ifndef BMF_CORE_H
#define BMF_CORE_H

#include "../bmf.h"
#include "../base/base_memory.h"
#include "../draw2d/draw2d.h"
#include "../input/input.h"
#include "../debug/reflect.h"
#include "../audio/mixer.h"

enum {
    BMF_CORE_MAX_STEPS_PER_FRAME = 4,        // SPEC §8.3 max_steps_per_frame
    BMF_CORE_ERROR_MAX = 512,                // error buffers: one line, NUL-terminated
    BMF_CORE_DEFAULT_WIDTH = 1280,           // window client size / headless target, logical pixels
    BMF_CORE_DEFAULT_HEIGHT = 720,
    BMF_CORE_MAX_SOUNDS = BMF_SFX_MAX_SOUNDS, // sound ids 0..1023 (bmf_core_sound_set; bmf.h)
    BMF_CORE_TEXGEN_PAGE_SIZE = 1024,        // generated texture atlas pages (1B-61): 1024 x 1024 RGBA8
    BMF_CORE_TEXGEN_RESERVE = 72 << 20,      // address space for them: 16 pages of 4 MiB plus skylines
};

// The GPU backend a run asks for (--gpu NAME, task 3-10).
typedef enum bmf_core_gpu {
    BMF_CORE_GPU_DEFAULT = 0,  // the platform's: D3D11 on Windows (null when it cannot start), WebGPU on
                               // the web, Vulkan on Linux (task 3-27; null when it cannot start), Metal on
                               // macOS and iOS (task 3-43; null when it cannot start)
    BMF_CORE_GPU_NULL = 1,     // --gpu null, --no-gpu (D-38)
    BMF_CORE_GPU_D3D11 = 2,    // --gpu d3d11
    BMF_CORE_GPU_VULKAN = 3,   // --gpu vulkan (win64 debug and --agent builds, A-15; every Linux build, 3-27)
    BMF_CORE_GPU_WEBGPU = 4,   // --gpu webgpu
    BMF_CORE_GPU_METAL = 5,    // --gpu metal (macOS and iOS, task 3-43)
} bmf_core_gpu;

// Command-line options (SPEC §11.1). Zero is the default for every field except time_scale.
typedef struct bmf_core_options {
    b32 headless;              // --headless: no window; WARP (or null) offscreen target; ticks as fast as possible
    b32 control;               // --control: control protocol on stdin/stdout (src/debug/protocol.h); starts paused
    b32 control_socket;        // --control socket (tasks 3-35, 3-45a): the protocol on the abstract Unix socket @bmf.<game> (Linux, Android) or a loopback TCP port (macOS, iOS)
    bmf_core_gpu gpu;          // --gpu NAME (task 3-10) or --no-gpu (= --gpu null); an explicit backend
                               // that cannot start stops the run (gpu_backend_unavailable)
    const char* replay_path;   // --replay FILE (task 1A-33), or 0
    b32 verify;                // --verify (with --replay)
    b32 profile;               // --profile (with --replay, task 1A-42): when the replay ends, print the
                               // profile report of the whole run as one {"event":"profile",...} line
    u64 seed;                  // --seed N (0..2^63-1); default 0
    i32 tick_rate;             // --tick-rate N (30..240) overrides the game's; 0 = the game's
    f32 time_scale;            // --scale X (0.01..100): real-time speed of the windowed loop; default 1
    i32 width, height;         // --size WxH (16..8192 each): the headless target and the initial window
                               // client size; 0 = BMF_CORE_DEFAULT_WIDTH x BMF_CORE_DEFAULT_HEIGHT
    i32 jobs;                  // --jobs N (0..7): worker threads for parallel work (bmf_core_run); the parse
                               // default -1 = min(cores - 1, 7); 0 = inline. Results do not depend on it
    i64 state_reserve;         // address space for the state block (hot reload may grow the state
                               // up to this); 0 = state_size. Not a flag: set by the runtime entry
    b32 help;                  // --help (task 1B-64): the entry prints bmf_core_print_help and exits 0
    const char* save_path;     // --save FILE (1B-51): the save file in every run kind, or 0 (bmf_save_read)
    i32 utc_day;               // --utc-day YYYYMMDD (1B-51): bmf_utc_day's value; 0 = the clock (headless: 0)
    b32 simd_baseline;         // --simd baseline (task 2-50): every dispatched kernel on its baseline path
                               // (no AVX2 even when the CPU has it; results never depend on it); --simd auto = 0
    b32 hardware_gpu;          // --hardware-gpu (task 2-06, with --headless): the hardware D3D11 device
                               // instead of WARP (WARP when there is none)
    i32 window_system;         // --window auto|x11|wayland (task 3-25, Linux): a bmf_window_system; 0 = auto
} bmf_core_options;

// Parses the process arguments values[1..count) into *out (defaults first). Unknown flags,
// missing or malformed values and out-of-range numbers return BMF_ERR_INVALID with a one-line
// message in error[0..error_capacity) that lists the flag names. `--help` anywhere returns
// BMF_OK at once with only `help` set (the other arguments are not checked). Flags may come in
// any order; a repeated flag takes the last value. O(arguments).
bmf_err bmf_core_parse_args(i32 count, const char* const* values, bmf_core_options* out, char* error, i32 error_capacity);

// Prints the --help text on stdout: a usage line, then one line per flag (name, value
// placeholder, one-line description), plain text (not JSON). O(flags).
void bmf_core_print_help(void);

// Checks a game description against every rule of bmf_game_desc and bmf_field (api version,
// name, state size, tick rate, memory sizes, callbacks, the field table: names, uniqueness,
// types, counts, bounds, alignment, count fields) and the action table (bmf_input_init's rules,
// without changing the input module). Returns BMF_OK or BMF_ERR_INVALID with a one-line message
// naming the broken rule (and the field or action) in error[0..error_capacity). O(fields^2 + actions^2).
// The presentation block (bmf_game_desc.present_size, task 2-01): its reflection, the
// reflection a protocol path belongs to (the state's unless only the presentation block has
// that field; *out_present says which), and the block itself (0 without one). O(fields).
bmf_reflect bmf_core_reflect_present(void);
bmf_reflect bmf_core_reflect_for(bmf_str path, b32* out_present);
void* bmf_core_present(void);

bmf_err bmf_core_check_game(const bmf_game_desc* game, char* error, i32 error_capacity);

// Starts a game: validates it (bmf_core_check_game), reserves memory (bmf_memory_init with the
// game's budget and options->state_reserve), copies the action table and starts input with it,
// allocates the zeroed state block (64-byte aligned), and calls init(cx, state, seed). The
// renderer is not touched (see bmf_core_display_open). On failure returns BMF_ERR_INVALID (bad
// game) or BMF_ERR_IO (the OS refused the address-space reservation) with a message, and nothing
// is running. Calling it again restarts from scratch (tests). O(state_size).
bmf_err bmf_core_start(const bmf_game_desc* game, const bmf_core_options* options, char* error, i32 error_capacity);

// Ends the running game: forgets it (memory stays reserved; the process is about to end or a
// test starts the next one). O(1).
void bmf_core_stop(void);

// The running game's context and state block (tests, debug tools). O(1).
bmf_ctx* bmf_core_ctx(void);
void* bmf_core_state(void);
// The running game's description (a copy owned by the engine; its pointers point into the game's
// code, valid until the next reload). O(1).
const bmf_game_desc* bmf_core_game(void);

// The running game's memory (arenas; debug tools borrow the permanent arena with mark/pop). O(1).
bmf_memory* bmf_core_memory(void);

// 1 between bmf_core_start and bmf_core_stop. Any thread (crash reports). O(1).
b32 bmf_core_running(void);

// What the engine is doing right now: "init", "tick", "draw" (inside the game's callbacks) or
// "none". Any thread (crash reports). O(1).
const char* bmf_core_phase_name(void);

// Hash of the simulation: bmf_hasher (seed 0) over the tick count (8 bytes, little-endian) and then
// the whole state block. Replays checkpoint it; the protocol's `hash` reports it (src/debug/snap.h).
// Debug builds assert (D-37 rule 11) when a reflected f32/v2/v3/v4 element is NaN or Inf; the
// message names the first such path. O(state).
u64 bmf_core_state_hash(void);

// Replaces the state block with `state` (state_size bytes) and the tick count with `tick`
// (replays, snapshots). The real-time accumulator restarts. Recordings are not told: the caller
// reports the write (bmf_replay_note_state_write). O(state).
void bmf_core_load_state(const void* state, i64 tick);

// Starts the run again in place (the protocol's `restart`, task 2-06): the state block is zeroed
// and init runs as at start, with the same seed and flags (--utc-day; --save: init reads the save
// file again, so a save the run wrote comes back), the level arena reset first (init binds its
// sounds again), a new batch of generated textures, the presentation block rebuilt. The tick
// count goes on (init still sees cx->tick 0), so a recording stays one timeline: the caller
// records the new state (bmf_replay_note_restart). Input, snapshots and the audio stream are kept.
// Between ticks only. O(state + init).
void bmf_core_restart(void);

// Rebuilds the presentation block from the current state (zeroed, then `present` once with no
// input), as after a load: a replay's restart record. No-op without a block. O(present).
void bmf_core_present_rebuild(void);

// Id of the running build: the BMF_BUILD_ID build.c compiles in (a hash of the runtime's sources);
// in debug DLL builds combined with the loaded game DLL's own id (bmf_game_build_id). 0 when the
// binary was not built by build.c. O(1).
u64 bmf_core_build_id(void);

// Reflection over the running game's state block: its field table, the state, and the built-in
// `tick` path (ticks completed). Valid until the next start, stop or game swap. O(1).
bmf_reflect bmf_core_reflect(void);

// Runs exactly `count` ticks now: per tick, sample input (bmf_input_sample_tick), call tick,
// then deliver the tick's events, then the protocol's tick hook (bmf_protocol_after_tick, debug
// and BMF_AGENT builds). Used by headless runs and the control protocol (`step`).
// Returns `count`. O(count x tick cost).
i32 bmf_core_step(i32 count);

// `count` ticks, each followed by a rendered frame (draw, draw2d flush, GPU frame) like a frame of
// a --replay run; for `profile N` (task 2-05). The display must be open. Returns count. O(count frames).
i32 bmf_core_step_frames(i32 count);

// The fixed-step loop for real time (SPEC §8.3): adds `elapsed_ns` (clamped to 0..1 s, then
// multiplied by the time scale) to the accumulator and runs ticks while a whole tick is
// accumulated, at most BMF_CORE_MAX_STEPS_PER_FRAME. When that limit is hit with a tick or more
// still owed, the owed whole ticks are dropped (spiral-of-death protection, counted in
// bmf_core_stats.ticks_dropped) and only the fraction is kept. The accumulator is exact integer
// arithmetic (ns x tick_rate), so 60 frames of 1/60 s give exactly 60 ticks. Returns the ticks run.
i32 bmf_core_advance(i64 elapsed_ns);

// Interpolation factor for draw: accumulated time since the last tick in ticks, in [0, 1). O(1).
f32 bmf_core_alpha(void);

// Calls the game's draw(cx, state, alpha) between bmf_draw2d_begin_frame and the flush of the
// caller (bmf_core_frame does both). Sets cx->view_size from the current view first. O(draw).
void bmf_core_draw(f32 alpha);

// The view (render target size and DPI) for drawing and pointer mapping: updates draw2d's view
// for the next begin_frame, input's view and cx->view_size. O(1).
void bmf_core_set_view(bmf_draw2d_view view);
bmf_draw2d_view bmf_core_view(void);

typedef enum bmf_core_swap_result {
    BMF_CORE_SWAP_KEPT = 0,       // same state_size and state_layout_hash: the state block is kept
    BMF_CORE_SWAP_RESET = 1,      // layout changed: state zeroed, init called again with the same seed, tick 0
    BMF_CORE_SWAP_REJECTED = 2,   // the new game is invalid or its state does not fit the reserve:
                                  // the old game keeps running (message in error)
} bmf_core_swap_result;

// Replaces the running game's description with a newly loaded one (hot reload, SPEC §8.5). The
// action table is copied; when it differs from the old one, input restarts with it (rebinding is
// reset), otherwise input keeps its state. The tick rate follows the new game unless --tick-rate
// was given. O(state_size) on reset.
bmf_core_swap_result bmf_core_swap_game(const bmf_game_desc* game, char* error, i32 error_capacity);

typedef struct bmf_core_stats {
    i64 ticks;            // ticks run since start (not reset by a reload reset)
    i64 frames;           // frames drawn (bmf_core_frame)
    i64 ticks_dropped;    // ticks skipped by the spiral-of-death protection
    i64 sfx_played;       // bmf_sfx_play events delivered to the audio side (after each tick)
    i64 sfx_silent;       // delivered events not played: no audio stream open, or no sound bound to the id
    i64 sfx_dropped;      // events dropped: more than BMF_CORE_MAX_SFX_PER_TICK in one tick
    i64 saves_written;    // bmf_save_write calls that wrote the save
    i64 saves_skipped;    // calls while saves are off (headless or replay run without --save) or a replay plays
    i64 saves_failed;     // writes that failed (logged)
    i32 reloads;          // successful game swaps (kept + reset)
    i32 resets;           // swaps that reset the state
    i32 restarts;         // bmf_core_restart calls (the protocol's `restart`)
} bmf_core_stats;

bmf_core_stats bmf_core_get_stats(void);

// ---------------------------------------------------------------- audio (task 1B-22)
// bmf_sfx_play events are delivered after each tick: while the stream is open, an event whose id
// has a sound bound becomes a mixer play on the sfx bus (gain = volume, pan, pitch 1, priority 0,
// no loop); every other event is counted in stats.sfx_silent. The simulation never sees audio.

// Binds `sound` (16-bit samples or ADPCM blocks, any rate, mono or stereo; see bmf_mixer_sound) to sound id `id`
// (< BMF_CORE_MAX_SOUNDS); a sound with frame_count 0 unbinds it. Ids are chosen by whoever
// registers (the pak loader's asset ids, 1B-32; baked synth sounds). The samples must stay valid
// while bound and while a voice may still play them (until bmf_core_audio_close). Bindings last
// for the process (not reset by bmf_core_start). O(1).
void bmf_core_sound_set(u32 id, bmf_mixer_sound sound);
// 1 when id holds a sound baked by bmf_sfx_bind (bmf.h, task 1B-60); bmf_core_sound_set clears it.
// The pak loader refuses sound ids that are bound this way. O(1).
b32 bmf_core_sound_is_bound(u32 id);

// The sound under `id` (an asset sound or one baked by bmf_sfx_bind); frame_count 0 when there is
// none or id is out of range. For the protocol's `audio export` (task 2-05). O(1).
bmf_mixer_sound bmf_core_sound_get(u32 id);

// YYYYMMDD of the day `days` after 1970-01-01 (negative before), as bmf_utc_day computes it. For
// tests. O(1).
i32 bmf_core_civil_day(i64 days);

// Opens the audio stream (bmf_platform_audio_open) with a fresh mixer as its callback: the default
// device, or the null device when `null_device` (headless runs). bmf_core_run opens it for the run
// (null device with --headless) and closes it at the end. O(sizeof(bmf_mixer)) plus thread start.
void bmf_core_audio_open(b32 null_device);
// Closes the stream; later events are silent. Safe when closed. O(1) plus joining the audio thread.
void bmf_core_audio_close(void);
// The mixer the stream plays (stats, tests). Its producer side belongs to the core. O(1).
bmf_mixer* bmf_core_audio_mixer(void);

// ---------------------------------------------------------------- the run loop (runtime exe, web)
// Opens the display for the run: the window (unless headless) titled with the game name at
// BMF_CORE_DEFAULT_WIDTH x HEIGHT logical pixels, the GPU (options.gpu: by default D3D11 with the
// window, D3D11 WARP offscreen when headless, the null backend when D3D11 is unavailable; --gpu
// NAME that backend, --no-gpu the null one) and draw2d. Prints nothing; returns BMF_ERR_IO with a
// message when the window cannot open, BMF_ERR_UNSUPPORTED with the reason when an explicitly
// chosen backend cannot start (then nothing is open). Needs bmf_core_start first.
bmf_err bmf_core_display_open(char* error, i32 error_capacity);

// Releases what bmf_core_display_open made. O(GPU objects).
void bmf_core_display_close(void);

// One frame of the run loop: polls the game DLL for hot reload (DLL builds), applies a pending
// resize, starts the draw2d and GPU frame (D3D11 waits on the swapchain's frame-latency object
// here), pumps platform events into input, advances the fixed-step clock (windowed) or runs one
// tick (headless), draws and presents, and resets the frame arena. While the window is minimized
// it ticks nothing and sleeps 16 ms; on restore the clock restarts (no catch-up). An occluded
// window (covered, locked session) keeps ticking in real time but sleeps 16 ms per frame, since
// the swapchain does not pace it then.
// With --control (debug and BMF_AGENT builds) the frame first executes the queued protocol
// requests (bmf_protocol_poll; headless and paused, it blocks until a request arrives) and ticks
// only while the protocol is running (`run`, real time also when headless, with a 1 ms sleep per
// headless frame); paused, `step` is the only way time advances.
// Returns 0 when the run should end (the window was closed, or quit was requested). O(ticks + draw).
b32 bmf_core_frame(void);

// Renders the current state once, outside bmf_core_frame, into a width x height offscreen target
// (the headless target when that is the size of the current view, else a temporary one), and
// reads it back into `pixels` (width * height * 4 bytes, RGBA, rows top to bottom). The view the
// game's draw sees is the current one when width x height is its size, else width x height at DPI
// scale 1. A GPU frame of its own: presents nothing, changes no state; ctx.view_size is restored.
// Returns BMF_ERR_UNSUPPORTED on the null backend. Needs bmf_core_display_open; not inside a
// frame. O(draw + pixels).
bmf_err bmf_core_capture(i32 width, i32 height, u8* pixels, i64 capacity);

// bmf_core_capture in two parts, for backends that read back asynchronously (WebGPU, task 1B-42).
// _begin renders and starts the read (BMF_OK, or BMF_ERR_UNSUPPORTED on the null backend); _end
// returns BMF_ERR_PENDING until the pixels are back (call it again after later frames; outside a
// GPU frame), then BMF_OK with the pixels in `pixels` (width * height * 4 bytes). One capture at a
// time. bmf_core_capture is begin plus end until done, native only.
bmf_err bmf_core_capture_begin(i32 width, i32 height);
bmf_err bmf_core_capture_end(u8* pixels, i64 capacity);

// 1 between bmf_core_display_open and bmf_core_display_close. O(1).
b32 bmf_core_display_is_open(void);

// Makes the next bmf_core_frame return 0 (protocol `quit`, end of stdin). O(1).
void bmf_core_request_quit(void);

// 1 after bmf_core_request_quit or a closed window, until the next bmf_core_display_open. O(1).
b32 bmf_core_quit_requested(void);

// The whole run of the runtime exe after the game is resolved: an error line for options this
// build cannot serve (--replay until task 1A-33; --control in a release build without
// BMF_AGENT: not_supported), bmf_core_start, bmf_core_display_open, the audio stream
// (bmf_core_audio_open), the game's pak (<exe folder>/game.pak when present: bmf_asset_open_file;
// a damaged one is the pak_invalid error), the start line
//   {"event":"start","game":NAME,"tick_rate":N,"seed":N,"mode":"windowed"|"headless","gpu":"d3d11"|"vulkan"|"webgpu"|"null",
//    "software":0|1,"assets":N,"link":"dll"|"static"}
// (software: 1 on a software rasterizer, bmf_gpu_adapter_software; assets: the pak's asset count,
// 0 without a pak). An explicit --gpu backend that is not compiled into the build or cannot start
// stops the run before it with {"event":"error","error":"gpu_backend_unavailable",...}.
// then (with --control) bmf_protocol_start, then bmf_core_frame until it returns 0, then
// {"event":"quit","tick":T,"frames":F}. Failures
// print {"event":"error",...} (bmf_core_print_error). Returns the process exit code: 0 after a
// normal quit, 1 after an error.
i32 bmf_core_run(const bmf_game_desc* game, const bmf_core_options* options);

// bmf_core_run in parts, for hosts that own the frame loop (the web: one bmf_core_frame per
// animation frame). bmf_core_run_begin does everything before the loop and returns -1 when
// frames should run, or the exit code when the run is over already (an error, or --replay
// --verify). Then call bmf_core_frame until it returns 0, then bmf_core_run_end (the quit line,
// closing everything), which returns the exit code. The job workers are the caller's (bmf_job_init
// before, bmf_job_shutdown after). Main thread only.
i32 bmf_core_run_begin(const bmf_game_desc* game, const bmf_core_options* options);
i32 bmf_core_run_end(void);

// Writes {"event":"error","error":CODE,"detail":DETAIL} as one line to stdout (DETAIL JSON-escaped).
// Codes: bad_args, game_missing, invalid_game, out_of_memory, window_failed, not_implemented,
// not_supported, pak_invalid, gpu_backend_unavailable. O(length).
void bmf_core_print_error(const char* code, const char* detail);

#if defined(BMF_GAME_LINK_DLL)
// ---------------------------------------------------------------- game DLL (native debug, D-13, SPEC §8.5)
// Copies game.dll (next to the exe) to game_0.dll, loads the copy (so the linker can overwrite
// game.dll while it runs), calls its bmf_game() and starts watching game.dll. Returns the game,
// or 0 with a message (DLL missing or not loadable, no bmf_game symbol, bmf_game returned 0).
// bmf_core_frame then polls game.dll: a change that has been stable for one poll interval
// (BMF_FILE_WATCH_INTERVAL_MS) is copied to the other of game_0.dll / game_1.dll, loaded and
// swapped in (bmf_core_swap_game), the old copy is unloaded, and one line is printed:
//   {"event":"reload","state":"kept"|"reset","tick":T,"ms":M}      (M: from seeing the change to done)
//   {"event":"reload","state":"rejected","detail":MESSAGE}        (the old game keeps running)
// A copy that cannot be loaded yet (the linker still writing) is retried at the next change.
// Windows: a copy name that cannot be written (another debug run of the folder, a scanner) falls
// back to that copy's spare names, game_2.dll, game_4.dll, ... / game_3.dll, ... (task 3-91).
const bmf_game_desc* bmf_core_dll_open(char* error, i32 error_capacity);

// Reloads game.dll now, as a detected change would (protocol `reload`), and prints the same
// reload line. Returns the swap result; REJECTED with a message in error[0..error_capacity) when
// the DLL cannot be loaded or the game is refused (the old game keeps running). O(DLL size).
bmf_core_swap_result bmf_core_dll_reload(char* error, i32 error_capacity);
#endif

#endif // BMF_CORE_H
