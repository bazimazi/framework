// core.c: the game model and the engine loop (task 1A-23). See core.h for the contracts and
// src/core/README.md for invariants and data layout.

// ---------------------------------------------------------------- state
typedef enum core_phase { CORE_PHASE_NONE = 0, CORE_PHASE_INIT = 1, CORE_PHASE_TICK = 2, CORE_PHASE_DRAW = 3, CORE_PHASE_PRESENT = 4 } core_phase;

enum { CORE_NS_PER_SECOND = 1000000000 };

typedef struct core_sfx_event {
    u32 sound;
    f32 volume;
    f32 pan;
    f32 pitch;
    bmf_mixer_bus bus;
    i32 delay_frames;   // bmf_sfx_play_delayed (task B-05), 0 otherwise
} core_sfx_event;

static f32 core_bus_volume[2] = { 1.0f, 1.0f };   // bmf_sfx_set_bus_volume, by bmf_sfx_bus

static struct {
    b32 running;
    bmf_game_desc game;          // copy of the running game's description
    bmf_core_options options;
    bmf_memory memory;
    void* state;
    bmf_ctx ctx;
    core_phase phase;
    i64 tick;                    // ticks completed since init (cx->tick outside tick)
    i64 accumulator;             // real time owed to the simulation, in ns x tick_rate
    bmf_core_stats stats;
    // The engine's copy of the action table, so input never points into an unloaded game DLL.
    bmf_action actions[BMF_INPUT_MAX_ACTIONS];
    char action_names[BMF_INPUT_MAX_ACTIONS][BMF_ACTION_NAME_MAX + 1];
    i32 action_count;
    // Simulation-to-presentation events of the current tick.
    core_sfx_event sfx[BMF_CORE_MAX_SFX_PER_TICK];
    i32 sfx_count;
    // Audio (bmf_core_audio_open): sounds bound to ids, played through the mixer while open.
    bmf_mixer_sound sounds[BMF_CORE_MAX_SOUNDS];
    u8 sound_bound[BMF_CORE_MAX_SOUNDS];   // 1: set by bmf_sfx_bind (not an asset sound)
    b32 audio_open;
    // Display (bmf_core_display_open).
    b32 display_open;
    b32 window_open;
    bmf_draw2d_view view;
    bmf_gpu_texture offscreen;   // headless render target
    b32 resize_pending;
    bmf_window_size pending_size;
    b32 suspended;
    b32 quit;
    i64 last_frame_ns;           // 0 = the next frame starts the clock
    // The presentation block (bmf_game_desc.present_size, task 2-01): its own pages, so native
    // debug builds can make it inaccessible during tick.
    u8* present;
    i64 present_reserved;        // bytes reserved and committed (granule multiple)
    // Generated textures (bmf_tex_gen_*, task 1B-61): a batch around each init, its pages here.
    bmf_arena texgen_arena;
    b32 texgen_batch;            // an ended batch exists (released before the next init)
    // The input of the tick running (or that ran last) and its second record (task B-21a): the
    // bmf_mouse_* / bmf_input_focused / _pressed_binding calls read the aux of this `in`.
    bmf_input tick_input;
    bmf_input_aux tick_aux;
    b32 platform_capture;        // the window was asked to capture the mouse (bmf_platform_mouse_capture(1))
    b32 cursor_hidden;           // bmf_mouse_show_cursor(0)
} core;

static bmf_mixer core_mixer;   // 80 KB, its own 64-byte separated counters; audio thread renders it

// ---------------------------------------------------------------- validation
bmf_err bmf_core_check_game(const bmf_game_desc* game, char* error, i32 error_capacity) {
    BMF_ASSERT(error && error_capacity > 0);
    error[0] = 0;
    if (!game) {
        bmf_fmt_buf(error, error_capacity, "game: no description (bmf_game() returned 0)");
        return BMF_ERR_INVALID;
    }
    if (game->api_version != BMF_API_VERSION) {
        bmf_fmt_buf(error, error_capacity, "game: api_version %u, but the runtime is %u (rebuild the game against this bmf.h)",
                    game->api_version, (u32)BMF_API_VERSION);
        return BMF_ERR_INVALID;
    }
    i32 name_length = game->name ? bmf_cstr_len(game->name) : 0;
    if (name_length < 1 || name_length > BMF_CORE_NAME_MAX) {
        bmf_fmt_buf(error, error_capacity, "game: name must be 1..%i bytes", BMF_CORE_NAME_MAX);
        return BMF_ERR_INVALID;
    }
    const char* name = game->name;
    if (game->state_size < 1 || game->state_size > BMF_CORE_MAX_STATE_SIZE) {
        bmf_fmt_buf(error, error_capacity, "game \"%s\": state_size %i out of range 1..%i", name, game->state_size, BMF_CORE_MAX_STATE_SIZE);
        return BMF_ERR_INVALID;
    }
    if (game->tick_rate != 0 && (game->tick_rate < BMF_CORE_MIN_TICK_RATE || game->tick_rate > BMF_CORE_MAX_TICK_RATE)) {
        bmf_fmt_buf(error, error_capacity, "game \"%s\": tick_rate %i out of range %i..%i (0 = %i)",
                    name, game->tick_rate, BMF_CORE_MIN_TICK_RATE, BMF_CORE_MAX_TICK_RATE, BMF_CORE_DEFAULT_TICK_RATE);
        return BMF_ERR_INVALID;
    }
    const i64 memory_sizes[4] = { game->memory.permanent, game->memory.level, game->memory.frame, game->memory.scratch };
    const char* const memory_names[4] = { "permanent", "level", "frame", "scratch" };
    for (i32 i = 0; i < 4; i++) {
        if (memory_sizes[i] < 0 || memory_sizes[i] > (4ll << 30)) {
            bmf_fmt_buf(error, error_capacity, "game \"%s\": memory.%s = %li out of range 0..4 GiB (0 = default)", name, memory_names[i], memory_sizes[i]);
            return BMF_ERR_INVALID;
        }
    }
    const char* missing = !game->init ? "init" : !game->tick ? "tick" : !game->draw ? "draw" : 0;
    if (missing) {
        bmf_fmt_buf(error, error_capacity, "game \"%s\": the %s callback is required", name, missing);
        return BMF_ERR_INVALID;
    }
    if (game->present_size < 0 || game->present_size > BMF_CORE_MAX_STATE_SIZE || (game->present_size > 0) != (game->present != 0) ||
        (game->present_size == 0 && game->present_field_count != 0)) {
        bmf_fmt_buf(error, error_capacity, "game \"%s\": present_size %i: 0..%i, with a present callback exactly when it is > 0 (and no present fields without a block)",
                    name, game->present_size, BMF_CORE_MAX_STATE_SIZE);
        return BMF_ERR_INVALID;
    }
    if (game->present_size > 0) {
        char present_error[BMF_CORE_ERROR_MAX];
        if (bmf_reflect_check_fields(game->present_fields, game->present_field_count, game->present_size, present_error, (i32)sizeof present_error) != BMF_OK) {
            bmf_fmt_buf(error, error_capacity, "game \"%s\": present_fields: %s", name, present_error);
            return BMF_ERR_INVALID;
        }
    }

    if (game->memory.max_draw_instances < 0 || game->memory.max_draw_instances > BMF_GPU_MAX_BUFFER_SIZE / (i32)sizeof(bmf_draw_instance)) {
        bmf_fmt_buf(error, error_capacity, "game \"%s\": memory.max_draw_instances %i: 0 (default %i) or 1..%i", name, game->memory.max_draw_instances,
                    (i32)BMF_DRAW2D_DEFAULT_MAX_INSTANCES, BMF_GPU_MAX_BUFFER_SIZE / (i32)sizeof(bmf_draw_instance));
        return BMF_ERR_INVALID;
    }

    char field_error[BMF_CORE_ERROR_MAX];
    if (bmf_reflect_check_fields(game->fields, game->field_count, game->state_size, field_error, (i32)sizeof field_error) != BMF_OK) {
        bmf_fmt_buf(error, error_capacity, "game \"%s\": %s", name, field_error);
        return BMF_ERR_INVALID;
    }
#if BMF_DEBUG
    // SPEC §8.4: the declared layout hash must match the field table (debug builds compute it).
    u64 layout_hash = bmf_fields_hash(game->fields, game->field_count);
    if (game->state_layout_hash != layout_hash) {
        bmf_fmt_buf(error, error_capacity, "game \"%s\": state_layout_hash 0x%lx does not match the field table: set it to 0x%lx",
                    name, game->state_layout_hash, layout_hash);
        return BMF_ERR_INVALID;
    }
#endif

    char input_error[BMF_CORE_ERROR_MAX];
    if (bmf_input_check_actions(game->actions, game->action_count, input_error, (i32)sizeof input_error) != BMF_OK) {
        bmf_fmt_buf(error, error_capacity, "game \"%s\": %s", name, input_error);
        return BMF_ERR_INVALID;
    }
    if (game->zone_name_count < 0 || game->zone_name_count > BMF_ZONE_COUNT - BMF_ZONE_GAME_FIRST || (game->zone_name_count > 0 && !game->zone_names)) {
        bmf_fmt_buf(error, error_capacity, "game \"%s\": zone_name_count %i: 0..%i names (zones BMF_ZONE_GAME_FIRST + i)",
                    name, game->zone_name_count, (i32)(BMF_ZONE_COUNT - BMF_ZONE_GAME_FIRST));
        return BMF_ERR_INVALID;
    }
    for (i32 i = 0; i < game->zone_name_count; i++) {
        i32 length = game->zone_names[i] ? bmf_cstr_len(game->zone_names[i]) : 0;
        if (length < 1 || length > 63) {
            bmf_fmt_buf(error, error_capacity, "game \"%s\": zone_names[%i]: 1..63 bytes", name, i);
            return BMF_ERR_INVALID;
        }
    }
    return BMF_OK;
}

// ---------------------------------------------------------------- arguments
// Every flag (SPEC §11.1) with its value placeholder and a one-line description, in the order
// --help prints them (task 1B-64). An unknown argument's error lists the same names.
typedef struct core_flag {
    const char* name;
    const char* value;         // "" for a switch
    const char* description;
} core_flag;

static const core_flag CORE_FLAGS[] = {
    { "--headless", "", "no window: offscreen target (D3D11 WARP), ticks as fast as possible" },
    { "--control", "[socket]", "control protocol on stdin/stdout, starts paused (one request per line; `help` lists the commands); with socket: on the abstract Unix socket @bmf.<game> (Linux, Android; build android-control) or the loopback TCP port 47000..47999 of bmf.<game> (macOS, iOS; test --ios-bridge)" },
    { "--gpu", "NAME", "GPU backend: d3d11, vulkan (Linux, Android; win64 debug and --agent builds), metal (macOS, iOS), webgpu or null (default: the platform's)" },
    { "--window", "NAME", "Linux window system: x11, wayland or auto (default: Wayland when WAYLAND_DISPLAY is set, else X11)" },
    { "--no-gpu", "", "null GPU backend (D-38, = --gpu null): simulation only, the fastest tests" },
    { "--hardware-gpu", "", "with --headless: the hardware GPU instead of WARP (WARP when there is none; goldens are WARP images)" },
    { "--replay", "FILE", "play a .bmfr replay (made by `record` or the golden tests)" },
    { "--verify", "", "with --replay: check every recorded state hash (exit code 1 on a mismatch)" },
    { "--profile", "", "with --replay (not --control or --verify): print the profile of the whole run when it ends" },
    { "--seed", "N", "game seed, 0..9223372036854775807 (default 0)" },
    { "--tick-rate", "N", "simulation ticks per second, 30..240 (default: the game's)" },
    { "--scale", "X", "real-time speed of the windowed loop, 0.01..100 (default 1)" },
    { "--size", "WxH", "window client size or headless target in logical pixels, 16..8192 each (default 1280x720)" },
    { "--jobs", "N", "worker threads, 0..7 (default: cores - 1, at most 7); results never depend on it" },
    { "--save", "FILE", "the game's save file (default: save/<game>.sav next to the exe; none when headless or replaying)" },
    { "--utc-day", "YYYYMMDD", "the date bmf_utc_day gives the game (default: today; 0 when headless)" },
    { "--simd", "MODE", "baseline: hot kernels never use AVX2; auto (default): AVX2 where the CPU and OS have it; results never depend on it" },
    { "--help", "", "print this list and exit with code 0 (other arguments are ignored)" },
};

void bmf_core_print_help(void) {
    char text[4096];
    i32 length = bmf_fmt_buf(text, (i32)sizeof text, "usage: game.exe [flags] (on the web: the page URL's query, e.g. ?headless&seed=7)\n");
    for (i32 f = 0; f < (i32)(sizeof CORE_FLAGS / sizeof CORE_FLAGS[0]); f++) {
        const core_flag* flag = &CORE_FLAGS[f];
        char name[32];
        i32 name_length = bmf_fmt_buf(name, (i32)sizeof name, flag->value[0] ? "%s %s" : "%s", flag->name, flag->value);
        // Two spaces, the name padded to 20 columns, the description.
        length += bmf_fmt_buf(text + length, (i32)sizeof text - length, "  %s", name);
        for (i32 pad = name_length; pad < 20 && length < (i32)sizeof text - 1; pad++) text[length++] = ' ';
        length += bmf_fmt_buf(text + length, (i32)sizeof text - length, "%s\n", flag->description);
    }
    BMF_ASSERT(length < (i32)sizeof text - 1 && "bmf_core_print_help: text buffer too small");
    bmf_platform_write(BMF_STREAM_STDOUT, text, length);
}

bmf_err bmf_core_parse_args(i32 count, const char* const* values, bmf_core_options* out, char* error, i32 error_capacity) {
    BMF_ASSERT(out && error && error_capacity > 0);
    bmf_memset(out, 0, sizeof *out);
    out->time_scale = 1.0f;
    out->jobs = -1;
    error[0] = 0;
    // --help anywhere wins over everything else, malformed flags included.
    for (i32 i = 1; i < count; i++) {
        if (bmf_cstr_eq(values[i], "--help")) { out->help = 1; return BMF_OK; }
    }
    for (i32 i = 1; i < count; i++) {
        const char* flag = values[i];
        if (bmf_cstr_eq(flag, "--headless")) { out->headless = 1; continue; }
        if (bmf_cstr_eq(flag, "--control")) {
            out->control = 1;
            if (i + 1 < count && bmf_cstr_eq(values[i + 1], "socket")) { out->control_socket = 1; i++; }   // task 3-35
            continue;
        }
        if (bmf_cstr_eq(flag, "--no-gpu")) { out->gpu = BMF_CORE_GPU_NULL; continue; }
        if (bmf_cstr_eq(flag, "--hardware-gpu")) { out->hardware_gpu = 1; continue; }
        if (bmf_cstr_eq(flag, "--verify")) { out->verify = 1; continue; }
        if (bmf_cstr_eq(flag, "--profile")) { out->profile = 1; continue; }
        b32 takes_value = bmf_cstr_eq(flag, "--replay") || bmf_cstr_eq(flag, "--seed") ||
                          bmf_cstr_eq(flag, "--tick-rate") || bmf_cstr_eq(flag, "--scale") || bmf_cstr_eq(flag, "--size") ||
                          bmf_cstr_eq(flag, "--jobs") || bmf_cstr_eq(flag, "--save") || bmf_cstr_eq(flag, "--utc-day") ||
                          bmf_cstr_eq(flag, "--simd") || bmf_cstr_eq(flag, "--gpu") || bmf_cstr_eq(flag, "--window");
        if (!takes_value) {
            char names[512];
            i32 names_length = 0;
            for (i32 f = 0; f < (i32)(sizeof CORE_FLAGS / sizeof CORE_FLAGS[0]); f++) {
                names_length += bmf_fmt_buf(names + names_length, (i32)sizeof names - names_length, CORE_FLAGS[f].value[0] ? "%s%s %s" : "%s%s",
                                            f ? " " : "", CORE_FLAGS[f].name, CORE_FLAGS[f].value);
            }
            bmf_fmt_buf(error, error_capacity, "unknown argument \"%s\" (flags: %s; --help describes them)", flag, names);
            return BMF_ERR_INVALID;
        }
        if (i + 1 >= count) {
            bmf_fmt_buf(error, error_capacity, "%s needs a value", flag);
            return BMF_ERR_INVALID;
        }
        const char* value = values[++i];
        bmf_str text = bmf_str_from_cstr(value);
        if (bmf_cstr_eq(flag, "--replay")) {
            if (!value[0]) { bmf_fmt_buf(error, error_capacity, "--replay needs a file name"); return BMF_ERR_INVALID; }
            out->replay_path = value;
        } else if (bmf_cstr_eq(flag, "--seed")) {
            i64 seed = 0;
            if (bmf_parse_i64(text, &seed) != BMF_OK || seed < 0) {
                bmf_fmt_buf(error, error_capacity, "--seed \"%s\": expected an integer 0..9223372036854775807", value);
                return BMF_ERR_INVALID;
            }
            out->seed = (u64)seed;
        } else if (bmf_cstr_eq(flag, "--tick-rate")) {
            i32 rate = 0;
            if (bmf_parse_i32(text, &rate) != BMF_OK || rate < BMF_CORE_MIN_TICK_RATE || rate > BMF_CORE_MAX_TICK_RATE) {
                bmf_fmt_buf(error, error_capacity, "--tick-rate \"%s\": expected an integer %i..%i", value, BMF_CORE_MIN_TICK_RATE, BMF_CORE_MAX_TICK_RATE);
                return BMF_ERR_INVALID;
            }
            out->tick_rate = rate;
        } else if (bmf_cstr_eq(flag, "--save")) {
            if (!value[0]) { bmf_fmt_buf(error, error_capacity, "--save needs a file name"); return BMF_ERR_INVALID; }
            out->save_path = value;
        } else if (bmf_cstr_eq(flag, "--utc-day")) {
            i32 day = 0;
            if (bmf_parse_i32(text, &day) != BMF_OK || day < 19700101 || day > 99991231 || day / 100 % 100 < 1 || day / 100 % 100 > 12 || day % 100 < 1 || day % 100 > 31) {
                bmf_fmt_buf(error, error_capacity, "--utc-day \"%s\": expected a date YYYYMMDD (e.g. 20261201)", value);
                return BMF_ERR_INVALID;
            }
            out->utc_day = day;
        } else if (bmf_cstr_eq(flag, "--jobs")) {
            i32 jobs = 0;
            if (bmf_parse_i32(text, &jobs) != BMF_OK || jobs < 0 || jobs > BMF_JOB_MAX_WORKERS) {
                bmf_fmt_buf(error, error_capacity, "--jobs \"%s\": expected an integer 0..%i (worker threads; 0 = none)", value, BMF_JOB_MAX_WORKERS);
                return BMF_ERR_INVALID;
            }
            out->jobs = jobs;
        } else if (bmf_cstr_eq(flag, "--gpu")) {
            static const char* const names[6] = { 0, "null", "d3d11", "vulkan", "webgpu", "metal" };   // by bmf_core_gpu
            out->gpu = BMF_CORE_GPU_DEFAULT;
            for (i32 g = 1; g < 6; g++)
                if (bmf_cstr_eq(value, names[g])) out->gpu = (bmf_core_gpu)g;
            if (out->gpu == BMF_CORE_GPU_DEFAULT) {
                bmf_fmt_buf(error, error_capacity, "--gpu \"%s\": expected d3d11, vulkan, metal, webgpu or null", value);
                return BMF_ERR_INVALID;
            }
        } else if (bmf_cstr_eq(flag, "--window")) {
            if (bmf_cstr_eq(value, "auto")) out->window_system = BMF_WINDOW_SYSTEM_DEFAULT;
            else if (BMF_OS_LINUX && bmf_cstr_eq(value, "x11")) out->window_system = BMF_WINDOW_SYSTEM_X11;
            else if (BMF_OS_LINUX && bmf_cstr_eq(value, "wayland")) out->window_system = BMF_WINDOW_SYSTEM_WAYLAND;
            else {
                bmf_fmt_buf(error, error_capacity, BMF_OS_LINUX ? "--window \"%s\": expected x11, wayland or auto" : "--window \"%s\": only auto here (x11 and wayland are Linux window systems)", value);
                return BMF_ERR_INVALID;
            }
        } else if (bmf_cstr_eq(flag, "--simd")) {
            if (!bmf_cstr_eq(value, "baseline") && !bmf_cstr_eq(value, "auto")) {
                bmf_fmt_buf(error, error_capacity, "--simd \"%s\": expected baseline or auto", value);
                return BMF_ERR_INVALID;
            }
            out->simd_baseline = bmf_cstr_eq(value, "baseline");
        } else if (bmf_cstr_eq(flag, "--size")) {
            i32 x = bmf_str_find_byte(text, 'x', 0);
            i32 w = 0, h = 0;
            if (x < 0 || bmf_parse_i32(bmf_str_slice(text, 0, x), &w) != BMF_OK || bmf_parse_i32(bmf_str_slice(text, x + 1, text.len), &h) != BMF_OK ||
                w < 16 || h < 16 || w > 8192 || h > 8192) {
                bmf_fmt_buf(error, error_capacity, "--size \"%s\": expected WxH, each 16..8192 (e.g. 1280x720)", value);
                return BMF_ERR_INVALID;
            }
            out->width = w;
            out->height = h;
        } else {
            f32 scale = 0.0f;
            if (bmf_parse_f32(text, &scale) != BMF_OK || !(scale >= 0.01f && scale <= 100.0f)) {
                bmf_fmt_buf(error, error_capacity, "--scale \"%s\": expected a number 0.01..100", value);
                return BMF_ERR_INVALID;
            }
            out->time_scale = scale;
        }
    }
    if (out->verify && !out->replay_path) {
        bmf_fmt_buf(error, error_capacity, "--verify needs --replay FILE");
        return BMF_ERR_INVALID;
    }
    if (out->hardware_gpu && !out->headless) {
        bmf_fmt_buf(error, error_capacity, "--hardware-gpu needs --headless (a window always uses the hardware GPU)");
        return BMF_ERR_INVALID;
    }
    if (out->profile && (!out->replay_path || out->control || out->verify)) {
        bmf_fmt_buf(error, error_capacity, "--profile needs --replay FILE, without --control and --verify (it profiles the frames of a replay run)");
        return BMF_ERR_INVALID;
    }
    return BMF_OK;
}

// ---------------------------------------------------------------- actions copy
static b32 core_actions_equal(const bmf_action* actions, i32 action_count) {
    if (action_count != core.action_count) return 0;
    for (i32 a = 0; a < action_count; a++) {
        if (!bmf_cstr_eq(actions[a].name, core.actions[a].name) || actions[a].type != core.actions[a].type) return 0;
        if (bmf_memcmp(actions[a].bindings, core.actions[a].bindings, sizeof core.actions[a].bindings) != 0) return 0;
    }
    return 1;
}

// Copies a validated table into the engine and restarts input with the copy.
static void core_actions_install(const bmf_action* actions, i32 action_count) {
    core.action_count = action_count;
    for (i32 a = 0; a < action_count; a++) {
        core.actions[a] = actions[a];
        i32 length = bmf_cstr_len(actions[a].name);   // 1..BMF_ACTION_NAME_MAX (checked)
        bmf_memcpy(core.action_names[a], actions[a].name, length);
        core.action_names[a][length] = 0;
        core.actions[a].name = core.action_names[a];
    }
    char error[BMF_CORE_ERROR_MAX];
    bmf_err err = bmf_input_init(core.actions, core.action_count, error, (i32)sizeof error);
    BMF_ASSERT(err == BMF_OK && "core_actions_install: the table was checked before");
    (void)err;
    if (core.view.dpi_scale > 0.0f) bmf_input_set_view(core.view);
}

// ---------------------------------------------------------------- start and stop
static i32 core_effective_tick_rate(const bmf_game_desc* game) {
    if (core.options.tick_rate) return core.options.tick_rate;
    return game->tick_rate ? game->tick_rate : BMF_CORE_DEFAULT_TICK_RATE;
}

static void core_set_tick_rate(i32 tick_rate) {
    if (core.ctx.tick_rate != tick_rate) core.accumulator = 0;
    core.ctx.tick_rate = tick_rate;
    core.ctx.dt = 1.0f / (f32)tick_rate;   // real division (R2): the same bits on every target
}

static void core_deliver_events(void) {
    for (i32 i = 0; i < core.sfx_count; i++) {
        const core_sfx_event* e = &core.sfx[i];
        if (!core.audio_open || e->sound >= BMF_CORE_MAX_SOUNDS || core.sounds[e->sound].frame_count == 0) {
            core.stats.sfx_silent++;
            continue;
        }
        bmf_mixer_play_desc play;
        bmf_memset(&play, 0, sizeof play);
        play.sound = core.sounds[e->sound];
        play.gain = e->volume;
        play.pan = e->pan;
        play.pitch = e->pitch;
        play.bus = e->bus;
        play.delay_frames = e->delay_frames;
        bmf_mixer_play(&core_mixer, &play);   // a full ring is counted by the mixer (commands_dropped)
    }
    core.stats.sfx_played += core.sfx_count;
    core.sfx_count = 0;
}

// The presentation block for the current game: (re)reserved when it must grow (address space;
// a smaller earlier range stays unused), committed and zeroed. Returns 0 when it cannot be made.
static b32 core_present_make(void) {
    i64 size = core.game.present_size;
    if (size == 0) return 1;
    i64 rounded = (size + BMF_PAGE_GRANULE - 1) / BMF_PAGE_GRANULE * BMF_PAGE_GRANULE;
    if (rounded > core.present_reserved) {
        u8* base = (u8*)bmf_platform_reserve(rounded + BMF_PAGE_GRANULE);   // plus a guard granule
        if (!base || !bmf_platform_commit(base, rounded)) return 0;
        core.present = base;
        core.present_reserved = rounded;
    }
    bmf_memset(core.present, 0, core.present_reserved);
    return 1;
}

// The presentation step once outside a tick (friction of 2-01): after init, a reset and a loaded
// state (replay start, snapshot), so a run that init starts is seen by `present` at once, not one
// tick late. The block is zeroed first and the input is empty, so the result depends only on the
// state: a replay that loads its start state gets the block its recording had.
static void core_present_reset(void) {
    if (!core.game.present_size) return;
    static const bmf_input no_input;
    bmf_memset(core.present, 0, core.game.present_size);
    core_phase previous = core.phase;
    core.phase = CORE_PHASE_PRESENT;
    core.ctx.present = core.present;
    core.game.present(&core.ctx, core.state, core.present, &no_input);
    core.ctx.present = 0;
    core.phase = previous;
}

// Zeroes a fresh state block of the game's size and runs init, inside a batch of generated
// textures (bmf_tex_gen_atlas_add works only there): the previous batch is released first, the
// new one ends after init with its textures when the display is open (else they are created when
// it opens). Its pages live on core.texgen_arena (address space reserved once, committed on use).
static void core_init_state(void) {
    bmf_arena_reset(&core.memory.game_state);
    core.state = bmf_arena_push_zero(&core.memory.game_state, core.game.state_size, 64);
    if (!core_present_make()) bmf_panic("core: the presentation block could not be reserved");
    core.tick = 0;
    core.ctx.tick = 0;
    core.accumulator = 0;
    if (core.texgen_batch) bmf_tex_gen_atlas_release();
    core.texgen_batch = 0;
    if (!core.texgen_arena.base) {
        i64 reserve = (i64)BMF_CORE_TEXGEN_RESERVE;
        bmf_arena_init(&core.texgen_arena, "texgen", (u8*)bmf_platform_reserve(reserve + BMF_PAGE_GRANULE), reserve);
    }
    bmf_arena_reset(&core.texgen_arena);
    bmf_tex_gen_atlas_begin(&core.texgen_arena, BMF_CORE_TEXGEN_PAGE_SIZE);
    core.phase = CORE_PHASE_INIT;
    core.game.init(&core.ctx, core.state, core.ctx.seed);
    core.phase = CORE_PHASE_NONE;
    bmf_tex_gen_atlas_end(core.display_open);
    core.texgen_batch = 1;
    core_present_reset();
    core_deliver_events();
}

bmf_err bmf_core_start(const bmf_game_desc* game, const bmf_core_options* options, char* error, i32 error_capacity) {
    BMF_ASSERT(options && error && error_capacity > 0);
    bmf_core_stop();
    bmf_err err = bmf_core_check_game(game, error, error_capacity);
    if (err != BMF_OK) return err;
    core.options = *options;
    if (core.options.time_scale <= 0.0f) core.options.time_scale = 1.0f;
    core_bus_volume[0] = core_bus_volume[1] = 1.0f;   // per run (init sets them from the game's settings)
    if (core.audio_open) {
        bmf_mixer_set_bus_gain(&core_mixer, BMF_MIXER_BUS_SFX, 1.0f);
        bmf_mixer_set_bus_gain(&core_mixer, BMF_MIXER_BUS_MUSIC, 1.0f);
    }
    i64 reserve = options->state_reserve > game->state_size ? options->state_reserve : game->state_size;
    if (!bmf_memory_init(&core.memory, &game->memory, reserve)) {
        bmf_fmt_buf(error, error_capacity, "game \"%s\": could not reserve address space for the arenas (memory budget too large?)", game->name);
        return BMF_ERR_IO;
    }
    core.game = *game;
    core.ctx.seed = options->seed;
    core.ctx.level = &core.memory.level;
    core.ctx.frame = &core.memory.frame;
    core.ctx.tick_rate = 0;
    core_set_tick_rate(core_effective_tick_rate(game));
    core_actions_install(game->actions, game->action_count);
    core.running = 1;
    core_init_state();
#if BMF_PROTOCOL_ENABLED
    bmf_snap_clear();             // snapshots belong to one run
    bmf_profile_begin();          // zones, frames, counter calibration (src/debug/profile.h)
    bmf_log_clear();
    bmf_crash_begin();            // crash dumps of this game (src/debug/crash.h)
    bmf_replay_session_begin();   // always-on session recording (crash dumps, SPEC §11.4)
#endif
    return BMF_OK;
}

void bmf_core_stop(void) {
    core.running = 0;
    core.state = 0;
    core.phase = CORE_PHASE_NONE;
    core.tick = 0;
    core.accumulator = 0;
    core.sfx_count = 0;
    core.action_count = 0;
    bmf_memset(&core.ctx, 0, sizeof core.ctx);
    bmf_memset(&core.stats, 0, sizeof core.stats);
    bmf_memset(&core.game, 0, sizeof core.game);
}

bmf_ctx* bmf_core_ctx(void) { return &core.ctx; }
void* bmf_core_state(void) { return core.state; }
const bmf_game_desc* bmf_core_game(void) { return &core.game; }

bmf_memory* bmf_core_memory(void) { return &core.memory; }

b32 bmf_core_running(void) { return core.running; }

const char* bmf_core_phase_name(void) {
    return core.phase == CORE_PHASE_INIT ? "init" : core.phase == CORE_PHASE_TICK ? "tick" : core.phase == CORE_PHASE_DRAW ? "draw" : "none";
}

u64 bmf_core_state_hash(void) {
    BMF_ASSERT(core.running);
#if BMF_DEBUG
    {
        // D-37 rule 11: the debug state hash pass asserts on NaN/Inf in reflected floats (their
        // bit patterns are not deterministic on wasm). The protocol's `hash` checks first and
        // reports instead (snap.h).
        bmf_reflect r = { core.game.fields, core.game.field_count, (u8*)core.state, core.game.state_size, &core.tick };
        char path[BMF_FIELD_NAME_MAX + 32];
        if (bmf_reflect_find_nonfinite(&r, path, (i32)sizeof path)) {
            static char message[256];   // static, not on the stack: the fatal hook keeps the pointer
            bmf_fmt_buf(message, (i32)sizeof message, "NaN or Inf in the state: '%s' at tick %li (D-37 rule 11)", path, core.tick);
            bmf_assert_fail(__FILE__, __LINE__, message);
        }
    }
#endif
    bmf_hasher h;
    bmf_hasher_init(&h, 0);
    u64 tick = (u64)core.tick;
    u8 bytes[8];
    for (i32 i = 0; i < 8; i++) bytes[i] = (u8)(tick >> (8 * i));
    bmf_hasher_update(&h, bytes, 8);
    bmf_hasher_update(&h, core.state, core.game.state_size);
    return bmf_hasher_final(&h);
}

void bmf_core_restart(void) {
    BMF_ASSERT(core.running && core.phase == CORE_PHASE_NONE && "bmf_core_restart: between ticks");
    i64 tick = core.tick;
    bmf_arena_reset(&core.memory.level);   // init binds its sounds again (same bytes at the same places)
    core_init_state();                     // zeroed state, init (cx->tick 0), textures, presentation block
    core.tick = tick;
    core.ctx.tick = tick;
    core.last_frame_ns = 0;
    core_present_reset();                  // at the run's tick, as a replay's restart record rebuilds it
    core.stats.restarts++;
}

void bmf_core_present_rebuild(void) {
    BMF_ASSERT(core.running);
    core_present_reset();
}

void bmf_core_load_state(const void* state, i64 tick) {
    BMF_ASSERT(core.running && tick >= 0);
    bmf_memcpy(core.state, state, core.game.state_size);
    core.tick = tick;
    core.ctx.tick = tick;
    core.accumulator = 0;
    core.last_frame_ns = 0;
    core_present_reset();   // a snapshot then restores its own copy of the block
}

#ifndef BMF_BUILD_ID
#define BMF_BUILD_ID 0ull
#endif


bmf_reflect bmf_core_reflect(void) {
    BMF_ASSERT(core.running);
    bmf_reflect r = { core.game.fields, core.game.field_count, (u8*)core.state, core.game.state_size, &core.tick };
    return r;
}

bmf_reflect bmf_core_reflect_present(void) {
    BMF_ASSERT(core.running);
    bmf_reflect r = { core.game.present_fields, core.game.present_field_count, core.present, core.game.present_size, 0 };   // `tick` belongs to the state
    return r;
}

bmf_reflect bmf_core_reflect_for(bmf_str path, b32* out_present) {
    bmf_reflect state = bmf_core_reflect();
    *out_present = 0;
    if (core.game.present_size == 0) return state;
    bmf_reflect_target target;
    char detail[64];
    if (bmf_reflect_resolve(&state, path, &target, detail, (i32)sizeof detail) != BMF_REFLECT_UNKNOWN_PATH) return state;
    bmf_reflect present = bmf_core_reflect_present();
    if (bmf_reflect_resolve(&present, path, &target, detail, (i32)sizeof detail) == BMF_REFLECT_UNKNOWN_PATH) return state;   // unknown in both: the state's error
    *out_present = 1;
    return present;
}

void* bmf_core_present(void) { return core.game.present_size ? core.present : 0; }
bmf_core_stats bmf_core_get_stats(void) { return core.stats; }

// ---------------------------------------------------------------- ticking
static void core_tick_once(void) {
    BMF_ASSERT(bmf_fpu_check() && "core: the FPU control state changed (D-37 rule 10)");
    bmf_input* in = &core.tick_input;
    bmf_input_aux* aux = &core.tick_aux;
#if BMF_PROTOCOL_ENABLED
    if (!bmf_replay_next_input(in, aux)) {   // a playing replay supplies both records
        bmf_input_sample_tick(in);
        bmf_input_sample_aux(aux);
    }
    bmf_zone_begin(BMF_ZONE_DEBUG_HOOKS);
    bmf_replay_record_input(in, aux);
    bmf_zone_end(BMF_ZONE_DEBUG_HOOKS);
#else
    bmf_input_sample_tick(in);
    bmf_input_sample_aux(aux);
#endif
    core.ctx.tick = core.tick;
    core.phase = CORE_PHASE_TICK;
    core.ctx.present = 0;   // tick has no pointer to the presentation block
#if BMF_DEBUG && !BMF_OS_WEB
    if (core.game.present_size) bmf_platform_protect(core.present, core.present_reserved, 0);   // a read in tick crashes
#endif
    bmf_zone_begin(BMF_ZONE_TICK);
    core.game.tick(&core.ctx, core.state, in);
    bmf_zone_end(BMF_ZONE_TICK);   // also catches a zone the game left open (nesting error)
#if BMF_DEBUG && !BMF_OS_WEB
    if (core.game.present_size) bmf_platform_protect(core.present, core.present_reserved, 1);
#endif
    if (core.game.present_size) {
        // The presentation step sees the new state and the same input (task 2-01).
        core.phase = CORE_PHASE_PRESENT;
        core.ctx.present = core.present;
        core.game.present(&core.ctx, core.state, core.present, in);
        core.ctx.present = 0;
    }
    core.phase = CORE_PHASE_NONE;
    core.tick++;
    core.ctx.tick = core.tick;
    core.stats.ticks++;
    core_deliver_events();
#if BMF_PROTOCOL_ENABLED
    bmf_zone_begin(BMF_ZONE_DEBUG_HOOKS);
    bmf_replay_after_tick();
    bmf_protocol_after_tick();
    bmf_zone_end(BMF_ZONE_DEBUG_HOOKS);
#endif
}

i32 bmf_core_step(i32 count) {
    BMF_ASSERT(core.running && count >= 0);
    for (i32 i = 0; i < count; i++) core_tick_once();
    return count;
}

i32 bmf_core_advance(i64 elapsed_ns) {
    BMF_ASSERT(core.running);
    if (elapsed_ns < 0) elapsed_ns = 0;
    if (elapsed_ns > CORE_NS_PER_SECOND) elapsed_ns = CORE_NS_PER_SECOND;
    // Presentation-side time (the scale is not simulation state): f64, then truncation.
    if (core.options.time_scale != 1.0f) elapsed_ns = (i64)((f64)elapsed_ns * (f64)core.options.time_scale);
    core.accumulator += elapsed_ns * (i64)core.ctx.tick_rate;
    i32 ran = 0;
    while (core.accumulator >= CORE_NS_PER_SECOND && ran < BMF_CORE_MAX_STEPS_PER_FRAME) {
        core_tick_once();
        core.accumulator -= CORE_NS_PER_SECOND;
        ran++;
    }
    if (core.accumulator >= CORE_NS_PER_SECOND) {
        core.stats.ticks_dropped += core.accumulator / CORE_NS_PER_SECOND;
        core.accumulator %= CORE_NS_PER_SECOND;
    }
    return ran;
}

f32 bmf_core_alpha(void) {
    f32 alpha = (f32)((f64)core.accumulator / (f64)CORE_NS_PER_SECOND);
    return alpha < 1.0f ? alpha : 0.99999994f;   // f32 rounding of 0.999999999 gives 1.0
}

// ---------------------------------------------------------------- mouse capture, focus, rebinding (task B-21a)
// The second record of `in`: only the bmf_input the engine gave tick and present has one.
static const bmf_input_aux* core_aux_of(const bmf_input* in) {
    BMF_ASSERT(in == &core.tick_input && "bmf_mouse_delta/_captured, bmf_input_focused/_pressed_binding: pass the `in` that tick or present got (a copy has no second record)");
    (void)in;
    return &core.tick_aux;
}

bmf_v2 bmf_mouse_delta(const bmf_input* in) {
    const bmf_input_aux* aux = core_aux_of(in);
    // i32 to f32, then a power-of-two division: exact below 2^24 / 256 counts, the same bits everywhere.
    return bmf_v2_make((f32)aux->mouse_dx / (f32)BMF_INPUT_MOTION_SCALE, (f32)aux->mouse_dy / (f32)BMF_INPUT_MOTION_SCALE);
}
b32 bmf_mouse_captured(const bmf_input* in) { return (core_aux_of(in)->flags & BMF_INPUT_AUX_CAPTURED) != 0; }
b32 bmf_input_focused(const bmf_input* in) { return (core_aux_of(in)->flags & BMF_INPUT_AUX_UNFOCUSED) == 0; }
u16 bmf_input_pressed_binding(const bmf_input* in) { return core_aux_of(in)->pressed_binding; }

void bmf_mouse_capture(b32 capture) {
    capture = capture != 0;
#if BMF_PROTOCOL_ENABLED
    if (bmf_replay_playing()) return;   // the recording carries the platform's answers
#endif
    if (!bmf_input_capture_request(capture)) return;   // no change, or unfocused
    if (core.window_open) {
        core.platform_capture = capture;
        bmf_platform_mouse_capture(capture);
        return;
    }
    // No window (--headless, tests): the request is answered at once, as a platform would.
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = capture ? BMF_EVENT_MOUSE_CAPTURED : BMF_EVENT_MOUSE_RELEASED;
    bmf_input_event(&event);
}

void bmf_mouse_show_cursor(b32 show) {
    b32 hidden = show == 0;
    if (hidden == core.cursor_hidden) return;
    core.cursor_hidden = hidden;
    if (core.window_open) bmf_platform_mouse_show_cursor(!hidden);
}

void bmf_sfx_play(bmf_ctx* cx, u32 sound, f32 volume, f32 pan) {
    BMF_ASSERT(cx == &core.ctx && "bmf_sfx_play: cx is not the engine's context");
    BMF_ASSERT((core.phase == CORE_PHASE_TICK || core.phase == CORE_PHASE_INIT) && "bmf_sfx_play: only in init and tick");
    BMF_ASSERT(volume >= 0.0f && volume <= 1.0f && "bmf_sfx_play: volume must be 0..1");
    BMF_ASSERT(pan >= -1.0f && pan <= 1.0f && "bmf_sfx_play: pan must be -1..1");
    (void)cx;
    if (core.sfx_count >= BMF_CORE_MAX_SFX_PER_TICK) {
        core.stats.sfx_dropped++;
        return;
    }
    core_sfx_event* e = &core.sfx[core.sfx_count++];
    e->sound = sound;
    e->volume = volume;
    e->pan = pan;
    e->pitch = 1.0f;
    e->bus = BMF_MIXER_BUS_SFX;
    e->delay_frames = 0;
}

void bmf_sfx_play_ex(bmf_ctx* cx, u32 sound, f32 volume, f32 pan, f32 pitch, bmf_sfx_bus bus) {
    BMF_ASSERT(pitch >= 0.25f && pitch <= 4.0f && "bmf_sfx_play_ex: pitch must be 0.25..4");
    BMF_ASSERT((bus == BMF_SFX_BUS_SFX || bus == BMF_SFX_BUS_MUSIC) && "bmf_sfx_play_ex: bus");
    i32 before = core.sfx_count;
    bmf_sfx_play(cx, sound, volume, pan);
    if (core.sfx_count == before) return;   // dropped (the per-tick limit)
    core.sfx[before].pitch = pitch;
    core.sfx[before].bus = bus == BMF_SFX_BUS_MUSIC ? BMF_MIXER_BUS_MUSIC : BMF_MIXER_BUS_SFX;
}

// Task B-05: the delay in whole output frames (round(delay x 48000)), carried to the mixer play.
void bmf_sfx_play_delayed(bmf_ctx* cx, u32 sound, f32 volume, f32 pan, f32 pitch, bmf_sfx_bus bus, f32 delay) {
    BMF_ASSERT(delay >= 0.0f && delay <= 2.0f && "bmf_sfx_play_delayed: delay must be 0..2 s");
    i32 before = core.sfx_count;
    bmf_sfx_play_ex(cx, sound, volume, pan, pitch, bus);
    if (core.sfx_count == before) return;   // dropped (the per-tick limit)
    f32 frames = bmf_floorf(bmf_clampf(delay, 0.0f, 2.0f) * (f32)BMF_MIXER_SAMPLE_RATE + 0.5f);
    core.sfx[before].delay_frames = bmf_f32_to_i32(frames);
}

void bmf_sfx_set_bus_volume(bmf_sfx_bus bus, f32 volume) {
    BMF_ASSERT((bus == BMF_SFX_BUS_SFX || bus == BMF_SFX_BUS_MUSIC) && "bmf_sfx_set_bus_volume: bus");
    BMF_ASSERT(volume >= 0.0f && volume <= 1.0f && "bmf_sfx_set_bus_volume: volume must be 0..1");
    if (core_bus_volume[bus] == volume) return;
    core_bus_volume[bus] = volume;
    if (core.audio_open) bmf_mixer_set_bus_gain(&core_mixer, bus == BMF_SFX_BUS_MUSIC ? BMF_MIXER_BUS_MUSIC : BMF_MIXER_BUS_SFX, volume);
}

// ---------------------------------------------------------------- audio
bmf_mixer_sound bmf_core_sound_get(u32 id) {
    bmf_mixer_sound none = { 0, 0, 0, 0, 0 };
    return id < BMF_CORE_MAX_SOUNDS ? core.sounds[id] : none;
}

void bmf_core_sound_set(u32 id, bmf_mixer_sound sound) {
    BMF_ASSERT(id < BMF_CORE_MAX_SOUNDS && "bmf_core_sound_set: id out of range");
    BMF_ASSERT((sound.frame_count == 0 || ((sound.samples != 0) != (sound.adpcm != 0) && (sound.channel_count == 1 || sound.channel_count == 2) && sound.sample_rate > 0)) &&
               "bmf_core_sound_set: not a valid mixer sound");
    core.sounds[id] = sound;
    core.sound_bound[id] = 0;
}

b32 bmf_core_sound_is_bound(u32 id) { return id < BMF_CORE_MAX_SOUNDS && core.sound_bound[id]; }

// ---------------------------------------------------------------- save and date (bmf.h, task 1B-51)
// Saves are off in headless and replay runs unless --save names a file (see bmf.h).
static b32 core_save_enabled(void) {
    if (core.options.save_path) return 1;
    return !core.options.headless && !core.options.replay_path;
}

i32 bmf_save_read(bmf_ctx* cx, void* out, i32 capacity) {
    BMF_ASSERT(cx == &core.ctx && "bmf_save_read: cx is not the engine's context");
    BMF_ASSERT(core.phase == CORE_PHASE_INIT && "bmf_save_read: only in init");
    BMF_ASSERT(out && capacity > 0 && "bmf_save_read: out and capacity > 0");
    if (!core_save_enabled()) return 0;
    if (core.options.save_path) {
        bmf_file_map map;
        if (bmf_platform_file_map(core.options.save_path, &map) != BMF_OK) return 0;
        i64 size = map.size;
        if (size > capacity) { bmf_platform_file_unmap(&map); return -1; }
        bmf_memcpy(out, map.data, size);
        bmf_platform_file_unmap(&map);
        return (i32)size;
    }
    return bmf_platform_store_read(core.game.name, out, capacity);
}

void bmf_save_write(bmf_ctx* cx, const void* data, i32 size) {
    BMF_ASSERT(cx == &core.ctx && "bmf_save_write: cx is not the engine's context");
    BMF_ASSERT(data && size >= 1 && size <= BMF_SAVE_MAX_SIZE && "bmf_save_write: 1..BMF_SAVE_MAX_SIZE bytes");
    b32 skip = !core_save_enabled();
#if BMF_PROTOCOL_ENABLED
    skip = skip || bmf_replay_playing();
#endif
    if (skip) { core.stats.saves_skipped++; return; }
    b32 ok = core.options.save_path ? bmf_platform_file_write_atomic(core.options.save_path, data, size) == BMF_OK
                                    : bmf_platform_store_write(core.game.name, data, size);
    if (ok) { core.stats.saves_written++; return; }
    core.stats.saves_failed++;
    bmf_log(BMF_LOG_WARN, "bmf_save_write: the save could not be written (%i bytes)", size);
}

// Days since 1970-01-01 to YYYYMMDD (proleptic Gregorian, H. Hinnant's civil_from_days).
static i32 core_civil_day(i64 days) {
    i64 z = days + 719468;
    i64 era = (z >= 0 ? z : z - 146096) / 146097;
    i64 doe = z - era * 146097;
    i64 yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    i64 y = yoe + era * 400;
    i64 doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    i64 mp = (5 * doy + 2) / 153;
    i64 d = doy - (153 * mp + 2) / 5 + 1;
    i64 m = mp < 10 ? mp + 3 : mp - 9;
    if (m <= 2) y++;
    return (i32)(y * 10000 + m * 100 + d);
}

i32 bmf_utc_day(bmf_ctx* cx) {
    BMF_ASSERT(cx == &core.ctx && "bmf_utc_day: cx is not the engine's context");
    BMF_ASSERT(core.phase == CORE_PHASE_INIT && "bmf_utc_day: only in init");
    if (core.options.utc_day) return core.options.utc_day;
    if (core.options.headless) return 0;
    i64 ns = bmf_platform_utc_ns();
    i64 days = ns / 86400000000000ll - (ns < 0 && ns % 86400000000000ll ? 1 : 0);
    return core_civil_day(days);
}

i32 bmf_core_civil_day(i64 days) { return core_civil_day(days); }

i32 bmf_sfx_bind(bmf_ctx* cx, u32 sound, const bmf_sfx_desc* desc) {
    BMF_ASSERT(cx == &core.ctx && "bmf_sfx_bind: cx is not the engine's context");
    BMF_ASSERT(core.phase == CORE_PHASE_INIT && "bmf_sfx_bind: only in init (load time)");
    BMF_ASSERT(desc && "bmf_sfx_bind: desc is null");
    BMF_ASSERT(sound >= 1 && sound < BMF_SFX_MAX_SOUNDS && "bmf_sfx_bind: sound id must be 1..BMF_SFX_MAX_SOUNDS-1");
    BMF_ASSERT((core.sounds[sound].frame_count == 0 || core.sound_bound[sound]) &&
               "bmf_sfx_bind: the id holds an asset sound (bind ids from BMF_ASSET_COUNT up)");
    bmf_mixer_sound baked = bmf_sfx_bake(desc, cx->level);
    bmf_core_sound_set(sound, baked);
    core.sound_bound[sound] = 1;
    return baked.frame_count;
}

static void core_audio_render(void* user, f32* out, i32 frame_count) {
    bmf_mixer_render((bmf_mixer*)user, out, frame_count);
}

void bmf_core_audio_open(b32 null_device) {
    BMF_ASSERT(!core.audio_open && "bmf_core_audio_open: already open");
    bmf_mixer_init(&core_mixer);
    // Bus volumes set before the stream opened (a fresh mixer starts every bus at 1).
    if (core_bus_volume[BMF_SFX_BUS_SFX] != 1.0f) bmf_mixer_set_bus_gain(&core_mixer, BMF_MIXER_BUS_SFX, core_bus_volume[BMF_SFX_BUS_SFX]);
    if (core_bus_volume[BMF_SFX_BUS_MUSIC] != 1.0f) bmf_mixer_set_bus_gain(&core_mixer, BMF_MIXER_BUS_MUSIC, core_bus_volume[BMF_SFX_BUS_MUSIC]);
    bmf_audio_desc desc = { core_audio_render, &core_mixer, null_device };
    bmf_platform_audio_open(&desc);
    core.audio_open = 1;
}

void bmf_core_audio_close(void) {
    if (!core.audio_open) return;
    bmf_platform_audio_close();
    core.audio_open = 0;
}

bmf_mixer* bmf_core_audio_mixer(void) { return &core_mixer; }

// ---------------------------------------------------------------- drawing
// The view in logical pixels; zero before a display is open.
static bmf_v2 core_view_size(void) {
    if (core.view.dpi_scale <= 0.0f) return bmf_v2_make(0.0f, 0.0f);
    return bmf_v2_make((f32)core.view.width / core.view.dpi_scale, (f32)core.view.height / core.view.dpi_scale);
}

void bmf_core_set_view(bmf_draw2d_view view) {
    BMF_ASSERT(view.width >= 0 && view.height >= 0 && view.dpi_scale > 0.0f);
    core.view = view;
    core.ctx.view_size = core_view_size();
    bmf_input_set_view(view);
}

bmf_draw2d_view bmf_core_view(void) { return core.view; }

void bmf_core_draw(f32 alpha) {
    BMF_ASSERT(core.running);
    core.ctx.view_size = core_view_size();
    core.phase = CORE_PHASE_DRAW;
    core.ctx.present = core.game.present_size ? core.present : 0;
    bmf_zone_begin(BMF_ZONE_DRAW);
    core.game.draw(&core.ctx, core.state, alpha);
    bmf_zone_end(BMF_ZONE_DRAW);
    core.ctx.present = 0;
#if BMF_PROTOCOL_ENABLED
    bmf_protocol_after_draw();   // the `phys draw on` overlay
#endif
    core.phase = CORE_PHASE_NONE;
}

// ---------------------------------------------------------------- hot reload swap
bmf_core_swap_result bmf_core_swap_game(const bmf_game_desc* game, char* error, i32 error_capacity) {
    BMF_ASSERT(core.running && error && error_capacity > 0);
    if (bmf_core_check_game(game, error, error_capacity) != BMF_OK) return BMF_CORE_SWAP_REJECTED;
    if (game->state_size > core.memory.game_state.reserved) {
        bmf_fmt_buf(error, error_capacity, "game \"%s\": state_size %i exceeds the reserve of %li bytes (restart the game)",
                    game->name, game->state_size, core.memory.game_state.reserved);
        return BMF_CORE_SWAP_REJECTED;
    }
    b32 keep = game->state_size == core.game.state_size && game->state_layout_hash == core.game.state_layout_hash;
    b32 keep_present = game->present_size == core.game.present_size &&
                       bmf_fields_hash(game->present_fields, game->present_field_count) == bmf_fields_hash(core.game.present_fields, core.game.present_field_count);
    core.game = *game;
    if (keep && !keep_present && !core_present_make()) bmf_panic("core: the presentation block could not be reserved");
    if (keep && !keep_present) core_present_reset();   // a new block layout: rebuilt from the kept state
    core_set_tick_rate(core_effective_tick_rate(game));
    if (!core_actions_equal(game->actions, game->action_count)) core_actions_install(game->actions, game->action_count);
    core.stats.reloads++;
    if (!keep) {
        core.stats.resets++;
        core_init_state();
    }
#if BMF_PROTOCOL_ENABLED
    bmf_replay_on_state_replaced("hot reload", "the game was hot-reloaded during the recording");   // recordings of the old code end here
#endif
    return keep ? BMF_CORE_SWAP_KEPT : BMF_CORE_SWAP_RESET;
}

// ---------------------------------------------------------------- output
static void core_write_line(bmf_json_writer* w, char* line) {
    line[w->len] = '\n';
    bmf_platform_write(BMF_STREAM_STDOUT, line, w->len + 1);
}

void bmf_core_print_error(const char* code, const char* detail) {
    char line[BMF_CORE_ERROR_MAX * 2 + 128];
    bmf_json_writer w;
    bmf_json_init(&w, line, (i32)sizeof line - 1);
    bmf_json_object_begin(&w);
    bmf_json_key(&w, "event"); bmf_json_string(&w, "error");
    bmf_json_key(&w, "error"); bmf_json_string(&w, code);
    bmf_json_key(&w, "detail"); bmf_json_string(&w, detail);
    bmf_json_object_end(&w);
    core_write_line(&w, line);
}

// ---------------------------------------------------------------- game DLL (native debug)
#if defined(BMF_GAME_LINK_DLL)
// Linux (task 3-22b) never unloads a library (docs/decisions.md 2026-12-05) and dlopen of a path
// that is loaded already returns that library, so every load there uses a new name: game_<n>.so
// with n counting the loads; the previous copy's file is deleted after a swap (its mapping stays).
// Windows alternates game_0.dll and game_1.dll and unloads the old one. When a copy's name cannot
// be written (task 3-91: a debug game.exe of the same folder still has it loaded, or an on-access
// scanner holds the file it just saw loaded past the platform's 63 ms rename retry; 3-90 lost two
// golden shots to "cannot write game_0.dll" with no game.exe left), the load takes the next free
// name of that copy instead: game_2.dll, game_4.dll, ... for copy 0 and game_3.dll, game_5.dll,
// ... for copy 1 (CORE_DLL_SPARE_NAMES each), so a fallback never touches the loaded copy. Every
// load tries the first name again first; spare files are left in the folder (they are copies).
enum { CORE_DLL_SPARE_NAMES = 8 };
#if BMF_OS_LINUX
static const char CORE_DLL_SOURCE[] = "game.so";
#else
static const char CORE_DLL_SOURCE[] = "game.dll";
#endif

static struct {
    char source_path[BMF_PLATFORM_PATH_MAX * 3];      // <exe dir>game.dll (game.so), written by the build
    char copy_paths[2][BMF_PLATFORM_PATH_MAX * 3];    // <exe dir>game_0.dll, game_1.dll (Linux: game_<loads>.so)
    char dir[BMF_PLATFORM_PATH_MAX * 3];              // <exe dir>
    i32 loads;                                        // copies loaded so far (names the Linux copies)
    i32 current;                                      // index of the loaded copy
    bmf_library library;
    u64 game_build_id;                                // bmf_game_build_id() of the loaded copy
    bmf_file_watch watch;
    b32 change_pending;
    i64 change_seen_ns;
} core_dll;

// Copies game.dll to copy `index`, loads it and calls bmf_game(). On failure nothing stays loaded.
static const bmf_game_desc* core_dll_load(i32 index, bmf_library* out_library, u64* out_build_id, char* error, i32 error_capacity) {
#if BMF_OS_LINUX
    bmf_fmt_buf(core_dll.copy_paths[index], (i32)sizeof core_dll.copy_paths[index], "%sgame_%i.so", core_dll.dir, core_dll.loads);
#endif
    core_dll.loads++;
    bmf_file_map map;
    bmf_err err = bmf_platform_file_map(core_dll.source_path, &map);
    if (err != BMF_OK) {
        bmf_fmt_buf(error, error_capacity, "cannot read %s (%s)", core_dll.source_path, err == BMF_ERR_NOT_FOUND ? "not found" : "locked or unreadable");
        return 0;
    }
#if !BMF_OS_LINUX
    bmf_fmt_buf(core_dll.copy_paths[index], (i32)sizeof core_dll.copy_paths[index], "%sgame_%i.dll", core_dll.dir, index);
#endif
    err = bmf_platform_file_write_atomic(core_dll.copy_paths[index], map.data, map.size);
#if !BMF_OS_LINUX
    for (i32 spare = 1; err != BMF_OK && spare <= CORE_DLL_SPARE_NAMES; spare++) {   // the next free name of this copy
        bmf_fmt_buf(core_dll.copy_paths[index], (i32)sizeof core_dll.copy_paths[index], "%sgame_%i.dll", core_dll.dir, index + 2 * spare);
        err = bmf_platform_file_write_atomic(core_dll.copy_paths[index], map.data, map.size);
    }
#endif
    bmf_platform_file_unmap(&map);
    if (err != BMF_OK) {
#if BMF_OS_LINUX
        bmf_fmt_buf(error, error_capacity, "cannot write %s (folder not writable?)", core_dll.copy_paths[index]);
#else
        bmf_fmt_buf(error, error_capacity, "cannot write %sgame_%i.dll nor its %i spare names up to game_%i.dll (other debug game.exe runs of this folder, or files held open by a scanner?)",
                    core_dll.dir, index, CORE_DLL_SPARE_NAMES, index + 2 * CORE_DLL_SPARE_NAMES);
#endif
        return 0;
    }
    bmf_library library = bmf_platform_library_load(core_dll.copy_paths[index]);
    if (!library) {
        bmf_fmt_buf(error, error_capacity, "cannot load %s (incomplete file, or built against another game.exe)", core_dll.copy_paths[index]);
        return 0;
    }
    typedef const bmf_game_desc* (*game_fn)(void);
    game_fn fn = (game_fn)bmf_platform_library_symbol(library, "bmf_game");
    const bmf_game_desc* game = fn ? fn() : 0;
    if (!game) {
        bmf_platform_library_unload(library);
        bmf_fmt_buf(error, error_capacity, fn ? "bmf_game() in %s returned 0" : "%s exports no bmf_game", core_dll.copy_paths[index]);
        return 0;
    }
    typedef u64 (*build_id_fn)(void);
    build_id_fn id = (build_id_fn)bmf_platform_library_symbol(library, "bmf_game_build_id");
    *out_build_id = id ? id() : 0;   // written into the DLL's generated root by build.c
    *out_library = library;
    return game;
}

const bmf_game_desc* bmf_core_dll_open(char* error, i32 error_capacity) {
    char dir[BMF_PLATFORM_PATH_MAX * 3];
    i32 n = bmf_platform_exe_dir(dir, (i32)sizeof dir - 16);
    if (n <= 0) {
        bmf_fmt_buf(error, error_capacity, "cannot find the folder of the exe");
        return 0;
    }
    bmf_fmt_buf(core_dll.dir, (i32)sizeof core_dll.dir, "%s", dir);
    bmf_fmt_buf(core_dll.source_path, (i32)sizeof core_dll.source_path, "%s%s", dir, CORE_DLL_SOURCE);
    bmf_fmt_buf(core_dll.copy_paths[0], (i32)sizeof core_dll.copy_paths[0], "%sgame_0.dll", dir);
    bmf_fmt_buf(core_dll.copy_paths[1], (i32)sizeof core_dll.copy_paths[1], "%sgame_1.dll", dir);
    bmf_platform_file_watch_init(&core_dll.watch, core_dll.source_path, bmf_platform_time_ns());
    core_dll.current = 0;
    core_dll.change_pending = 0;
    return core_dll_load(0, &core_dll.library, &core_dll.game_build_id, error, error_capacity);
}

// Loads game.dll into the other copy and swaps it in; prints the reload line. `since_ns`: when the
// change was seen (for the "ms" field).
static bmf_core_swap_result core_dll_reload_now(i64 since_ns, char* error, i32 error_capacity) {
    char line[BMF_CORE_ERROR_MAX * 2 + 128];
    bmf_json_writer w;
    bmf_json_init(&w, line, (i32)sizeof line - 1);
    bmf_json_object_begin(&w);
    bmf_json_key(&w, "event"); bmf_json_string(&w, "reload");
    i32 next = core_dll.current ^ 1;
    bmf_library library = 0;
    u64 build_id = 0;
    const bmf_game_desc* game = core_dll_load(next, &library, &build_id, error, error_capacity);
    u64 old_build_id = core_dll.game_build_id;
    core_dll.game_build_id = build_id;   // the swap (recordings restart) sees the new id
    if (!game) core_dll.game_build_id = old_build_id;
    bmf_core_swap_result result = game ? bmf_core_swap_game(game, error, error_capacity) : BMF_CORE_SWAP_REJECTED;
    if (result == BMF_CORE_SWAP_REJECTED) {
        if (library) bmf_platform_library_unload(library);
        if (BMF_OS_LINUX) bmf_platform_file_delete(core_dll.copy_paths[next]);   // stays loaded, unused (never unloaded)
        core_dll.game_build_id = old_build_id;
        bmf_json_key(&w, "state"); bmf_json_string(&w, "rejected");
        bmf_json_key(&w, "detail"); bmf_json_string(&w, error);
    } else {
        bmf_platform_library_unload(core_dll.library);
        if (BMF_OS_LINUX) bmf_platform_file_delete(core_dll.copy_paths[core_dll.current]);   // the old copy's mapping stays
        core_dll.library = library;
        core_dll.current = next;
        bmf_json_key(&w, "state"); bmf_json_string(&w, result == BMF_CORE_SWAP_KEPT ? "kept" : "reset");
        bmf_json_key(&w, "tick"); bmf_json_i64(&w, core.tick);
        bmf_json_key(&w, "ms"); bmf_json_i64(&w, (bmf_platform_time_ns() - since_ns) / 1000000);
    }
    bmf_json_object_end(&w);
    core_write_line(&w, line);
    return result;
}

// Reloads once game.dll changed and then stayed unchanged for one poll interval (the linker has
// finished writing it).
static void core_dll_poll(i64 now_ns) {
    b32 checked = now_ns >= core_dll.watch.next_check_ns;
    if (bmf_platform_file_watch_poll(&core_dll.watch, now_ns)) {
        if (!core_dll.change_pending) core_dll.change_seen_ns = now_ns;
        core_dll.change_pending = 1;
        return;
    }
    if (!checked || !core_dll.change_pending || core_dll.watch.last.size < 0) return;
    core_dll.change_pending = 0;
    char error[BMF_CORE_ERROR_MAX];
    core_dll_reload_now(core_dll.change_seen_ns, error, (i32)sizeof error);
}

bmf_core_swap_result bmf_core_dll_reload(char* error, i32 error_capacity) {
    BMF_ASSERT(core.running && error && error_capacity > 0);
    error[0] = 0;
    core_dll.change_pending = 0;
    return core_dll_reload_now(bmf_platform_time_ns(), error, error_capacity);
}
#endif

u64 bmf_core_build_id(void) {
#if defined(BMF_GAME_LINK_DLL)
    u64 ids[2] = { (u64)BMF_BUILD_ID, core_dll.game_build_id };
    return bmf_hash(ids, (i64)sizeof ids, 0);
#else
    return (u64)BMF_BUILD_ID;
#endif
}

// ---------------------------------------------------------------- display and frame loop
// The GPU backend of a run (task 3-10): the explicit --gpu choice, else the platform's.
static bmf_gpu_backend core_gpu_backend(bmf_core_gpu gpu) {
    switch (gpu) {
    case BMF_CORE_GPU_NULL: return BMF_GPU_BACKEND_NULL;
    case BMF_CORE_GPU_D3D11: return BMF_GPU_BACKEND_D3D11;
    case BMF_CORE_GPU_VULKAN: return BMF_GPU_BACKEND_VULKAN;
    case BMF_CORE_GPU_WEBGPU: return BMF_GPU_BACKEND_WEBGPU;
    case BMF_CORE_GPU_METAL: return BMF_GPU_BACKEND_METAL;
    case BMF_CORE_GPU_DEFAULT: break;
    }
    return BMF_OS_WEB ? BMF_GPU_BACKEND_WEBGPU : BMF_OS_WINDOWS ? BMF_GPU_BACKEND_D3D11 : BMF_OS_LINUX || BMF_OS_ANDROID ? BMF_GPU_BACKEND_VULKAN : BMF_OS_MACOS || BMF_OS_IOS ? BMF_GPU_BACKEND_METAL : BMF_GPU_BACKEND_NULL;   // Android: task 3-33; Apple: 3-43
}

bmf_err bmf_core_display_open(char* error, i32 error_capacity) {
    BMF_ASSERT(core.running && !core.display_open);
    error[0] = 0;
    i32 width = core.options.width > 0 ? core.options.width : BMF_CORE_DEFAULT_WIDTH;
    i32 height = core.options.height > 0 ? core.options.height : BMF_CORE_DEFAULT_HEIGHT;
    bmf_window_size size = { width, height, 1.0f };
    if (!core.options.headless) {
        bmf_window_desc window = { core.game.name, width, height, 0, (bmf_window_system)core.options.window_system };
        if (!bmf_platform_window_open(&window)) {
            const char* why = bmf_platform_window_failure();
            bmf_fmt_buf(error, error_capacity, why[0] ? "the window could not be opened: %s" : "the window could not be opened", why);
            return BMF_ERR_IO;
        }
        core.window_open = 1;
        size = bmf_platform_window_size();
        if (core.cursor_hidden) bmf_platform_mouse_show_cursor(0);   // asked for before the window existed
    }
    bmf_gpu_desc gpu;
    bmf_memset(&gpu, 0, sizeof gpu);
    gpu.backend = core_gpu_backend(core.options.gpu);
    gpu.window = core.window_open ? bmf_platform_window_native() : 0;
    gpu.surface_width = size.width > 0 ? size.width : 1;
    gpu.surface_height = size.height > 0 ? size.height : 1;
    gpu.software = core.options.headless && !core.options.hardware_gpu;   // --hardware-gpu (task 2-06): hardware first, WARP (a CPU device) as the fallback
    gpu.vsync = !core.options.headless;
    gpu.debug_layer = BMF_DEBUG;
    gpu.timing = BMF_PROTOCOL_ENABLED;   // GPU pass times for `profile` (task 2-40): debug and BMF_AGENT builds
    if (bmf_gpu_init(&gpu) != BMF_OK) {
        if (core.options.gpu != BMF_CORE_GPU_DEFAULT) {   // an explicit --gpu backend never falls back (task 3-10)
            bmf_fmt_buf(error, error_capacity, "--gpu %s: %s", bmf_gpu_backend_name(gpu.backend), bmf_gpu_unavailable_reason());
            if (core.window_open) bmf_platform_window_close();
            core.window_open = 0;
            return BMF_ERR_UNSUPPORTED;
        }
        // The default backend could not start (Linux or Android without a usable Vulkan device): say
        // why, since a phone shows no picture then (task 3-33).
        bmf_log(BMF_LOG_WARN, "gpu: %s unavailable, the null backend instead: %s", bmf_gpu_backend_name(gpu.backend), bmf_gpu_unavailable_reason());
        gpu.backend = BMF_GPU_BACKEND_NULL;
        bmf_gpu_init(&gpu);   // the null backend always starts
    }
    bmf_draw2d_desc draw;
    bmf_memset(&draw, 0, sizeof draw);
    draw.max_instances = core.game.memory.max_draw_instances;   // 0 = the default (task 2-05)
    bmf_draw2d_init(&draw);
    bmf_tex_gen_atlas_upload();   // the textures generated in init (it ran before the display opened)
    if (core.options.headless) {
        bmf_gpu_texture_desc target;
        bmf_memset(&target, 0, sizeof target);
        target.format = bmf_gpu_surface_format();
        target.usage = BMF_GPU_TEXTURE_RENDER_TARGET | BMF_GPU_TEXTURE_COPY_SRC;
        target.width = size.width;
        target.height = size.height;
        target.label = "core.offscreen";
        core.offscreen = bmf_gpu_texture_create(&target);
    }
    bmf_draw2d_view view = { size.width, size.height, size.dpi_scale > 0.0f ? size.dpi_scale : 1.0f };
    bmf_core_set_view(view);
    core.display_open = 1;
    core.resize_pending = 0;
    core.suspended = 0;
    core.quit = 0;
    core.last_frame_ns = 0;
    return BMF_OK;
}

void bmf_core_display_close(void) {
    if (!core.display_open) return;
    if (core.offscreen.id) bmf_gpu_texture_destroy(core.offscreen);
    core.offscreen.id = 0;
    bmf_tex_gen_atlas_unload();   // the batch stays: a display opened again uploads it again
    bmf_draw2d_shutdown();
    bmf_gpu_shutdown();
    if (core.window_open) bmf_platform_window_close();
    core.window_open = 0;
    core.display_open = 0;
    core.platform_capture = 0;   // the window took its capture with it
}

// Platform events of this frame: window state for the engine, everything for input.
static void core_pump_events(void) {
    bmf_platform_poll_events();
    bmf_event event;
    while (bmf_platform_event_pop(&event)) {
        switch (event.type) {
        case BMF_EVENT_CLOSE_REQUESTED: core.quit = 1; break;
        case BMF_EVENT_RESIZED: core.resize_pending = 1; core.pending_size = event.size; break;
        case BMF_EVENT_SUSPENDED: core.suspended = 1; break;
        case BMF_EVENT_RESUMED: core.suspended = 0; core.last_frame_ns = 0; break;
        default: break;
        }
        bmf_input_event(&event);
    }
    // A capture the input dropped (focus lost, the platform's or the protocol's release) is let
    // go at the platform too, so a later request reaches it again (task B-21a).
    if (core.platform_capture && !bmf_input_capture_requested()) {
        core.platform_capture = 0;
        if (core.window_open) bmf_platform_mouse_capture(0);
    }
    if (core.window_open) {
        bmf_gamepad pads[BMF_GAMEPAD_MAX];
        for (i32 i = 0; i < BMF_GAMEPAD_MAX; i++) bmf_platform_gamepad_get(i, &pads[i]);
        bmf_input_set_gamepads(pads, BMF_GAMEPAD_MAX);
    }
}

// The end of every rendered frame after the game's draw: one pass to the surface (or the headless
// offscreen target) with the draw2d flush, end of the GPU frame, the frame arena reset, counters.
static void core_frame_finish(i64 frame_start) {
    bmf_gpu_pass_desc pass;
    bmf_memset(&pass, 0, sizeof pass);
    pass.color = core.options.headless ? core.offscreen : bmf_gpu_surface();
    pass.color_load = BMF_GPU_LOAD_CLEAR;
    pass.clear_color = bmf_draw2d_clear_color();   // the game's bmf_draw_set_clear_color, else the default
    pass.label = "core.frame";
    bmf_zone_begin(BMF_ZONE_DRAW2D_FLUSH);
    bmf_draw2d_flush_targets();   // the game's render targets, each in a pass before the frame's (task B-01)
    bmf_gpu_begin_pass(&pass);
    bmf_draw2d_flush(core.view.width, core.view.height, bmf_gpu_surface_format());
    bmf_zone_end(BMF_ZONE_DRAW2D_FLUSH);
    bmf_gpu_end_pass();
    bmf_zone_begin(BMF_ZONE_GPU_END_FRAME);
    bmf_gpu_end_frame();
    bmf_zone_end(BMF_ZONE_GPU_END_FRAME);
    bmf_arena_reset(&core.memory.frame);
    core.stats.frames++;
#if BMF_TOOLS_ENABLED
    bmf_profile_frame(bmf_platform_time_ns() - frame_start);   // the frame's work, without the sleeps below
#else
    (void)frame_start;
#endif
}

// `profile N` in control mode (task 2-05): N ticks with a rendered frame after each, so the draw
// zones are measured as in a replay run.
i32 bmf_core_step_frames(i32 count) {
    BMF_ASSERT(core.running && core.display_open && count >= 0);
    for (i32 i = 0; i < count; i++) {
        i64 frame_start = bmf_platform_time_ns();
        bmf_draw2d_begin_frame(&core.memory.frame, core.view);
        bmf_gpu_begin_frame();
        core_tick_once();
        bmf_core_draw(bmf_core_alpha());
        core_frame_finish(frame_start);
    }
    return count;
}

b32 bmf_core_frame(void) {
    BMF_ASSERT(core.running && core.display_open);
#if defined(BMF_GAME_LINK_DLL)
    core_dll_poll(bmf_platform_time_ns());
#endif
    if (core.resize_pending) {   // outside the GPU frame (bmf_gpu_surface_resize rule)
        core.resize_pending = 0;
        bmf_window_size size = core.pending_size;
        if (size.width > 0 && size.height > 0) {
            bmf_gpu_surface_resize(size.width, size.height);
            bmf_draw2d_view view = { size.width, size.height, size.dpi_scale > 0.0f ? size.dpi_scale : 1.0f };
            bmf_core_set_view(view);
        }
    }
    b32 protocol_running = 0;
#if BMF_PROTOCOL_ENABLED
    // Requests run outside the GPU frame: `step` ticks and `shot` renders a frame of its own.
    if (core.options.control) {
        bmf_protocol_poll(core.options.headless && !bmf_protocol_running());
        if (core.quit) return 0;
        protocol_running = bmf_protocol_running();
        if (!protocol_running) core.last_frame_ns = 0;   // `run` later starts the clock fresh
        if (bmf_protocol_profiling()) {   // a spread web `profile N` (task 2-06): its frames only
            core_pump_events();
            return !core.quit;
        }
    }
#endif
    if (core.suspended || core.view.width <= 0 || core.view.height <= 0) {
        core_pump_events();
        bmf_platform_sleep_ns(16000000);
        return !core.quit;
    }

    i64 frame_start = bmf_platform_time_ns();
    bmf_draw2d_begin_frame(&core.memory.frame, core.view);
    b32 surface_usable = bmf_gpu_begin_frame();   // D3D11 windowed: waits for the swapchain here
    core_pump_events();
    if (core.options.control) {
        if (protocol_running) {
            i64 now = bmf_platform_time_ns();
            i64 elapsed = core.last_frame_ns ? now - core.last_frame_ns : 0;
            core.last_frame_ns = now;
            bmf_core_advance(elapsed);
        }
    } else if (core.options.headless) {
        bmf_core_step(1);
    } else {
        i64 now = bmf_platform_time_ns();
        i64 elapsed = core.last_frame_ns ? now - core.last_frame_ns : 0;
        core.last_frame_ns = now;
        bmf_core_advance(elapsed);
    }
    bmf_core_draw(core.options.headless && !core.options.control ? 0.0f : bmf_core_alpha());
#if BMF_PROTOCOL_ENABLED
    if (core.options.replay_path && !core.options.control && !bmf_replay_playing()) core.quit = 1;   // --replay ends with the recording
#endif

    core_frame_finish(frame_start);
    // An occluded window (covered, locked session) presents nothing and begin_frame does not
    // wait then: sleep instead of spinning. The clock still runs, so ticks keep real time.
    // The null backend in a window (--gpu null, or no Vulkan device on Linux) presents nothing either.
    if ((!surface_usable || bmf_gpu_backend_active() == BMF_GPU_BACKEND_NULL) && core.window_open) bmf_platform_sleep_ns(16000000);
    if (protocol_running && core.options.headless) bmf_platform_sleep_ns(1000000);   // real time without vsync
    return !core.quit;
}

static struct {
    b32 active;
    bmf_gpu_texture target;
    b32 temporary;
} core_capture;

bmf_err bmf_core_capture_begin(i32 width, i32 height) {
    BMF_ASSERT(core.running && core.display_open && width > 0 && height > 0 && !core_capture.active);
    if (bmf_gpu_backend_active() == BMF_GPU_BACKEND_NULL) return BMF_ERR_UNSUPPORTED;
    bmf_draw2d_view saved = core.view;
    b32 same_size = width == core.view.width && height == core.view.height;
    bmf_draw2d_view view = { width, height, same_size ? core.view.dpi_scale : 1.0f };
    bmf_gpu_texture target = { 0 };
    // A windowed shot of the view's size (task 3-27) is the frame presented to the window: rendered
    // into the surface, read back before end_frame presents it, where the backend can read its
    // surface (bmf_gpu_surface_readable: Vulkan). Otherwise, or when the window cannot be shown
    // this frame (minimized, a resize not applied yet), an offscreen render as headless.
    b32 window_shot = core.window_open && same_size && bmf_gpu_surface_readable();
    if (window_shot && !bmf_gpu_begin_frame()) {
        bmf_gpu_end_frame();
        window_shot = 0;
    }
    b32 temporary = !window_shot && !(same_size && core.offscreen.id);
    if (window_shot) {
        target = bmf_gpu_surface();
    } else if (temporary) {
        bmf_gpu_texture_desc desc;
        bmf_memset(&desc, 0, sizeof desc);
        desc.format = bmf_gpu_surface_format();
        desc.usage = BMF_GPU_TEXTURE_RENDER_TARGET | BMF_GPU_TEXTURE_COPY_SRC;
        desc.width = width;
        desc.height = height;
        desc.label = "core.capture";
        target = bmf_gpu_texture_create(&desc);
    } else {
        target = core.offscreen;
    }
    core.view = view;   // what bmf_core_draw gives the game as ctx.view_size
    bmf_draw2d_begin_frame(&core.memory.frame, view);
    if (!window_shot) bmf_gpu_begin_frame();
    bmf_core_draw(bmf_core_alpha());
    bmf_gpu_pass_desc pass;
    bmf_memset(&pass, 0, sizeof pass);
    pass.color = target;
    pass.color_load = BMF_GPU_LOAD_CLEAR;
    pass.clear_color = bmf_draw2d_clear_color();   // the game's bmf_draw_set_clear_color, else the default
    pass.label = "core.capture";
    bmf_draw2d_flush_targets();   // render targets first (task B-01)
    bmf_gpu_begin_pass(&pass);
    bmf_draw2d_flush(width, height, bmf_gpu_surface_format());
    bmf_gpu_end_pass();
    bmf_err err = bmf_gpu_texture_read_begin(target);
    bmf_gpu_end_frame();
    bmf_arena_reset(&core.memory.frame);
    core.view = saved;
    core.ctx.view_size = core_view_size();
    if (err != BMF_OK) {
        if (temporary) bmf_gpu_texture_destroy(target);
        return err;
    }
    core_capture.active = 1;
    core_capture.target = target;
    core_capture.temporary = temporary;
    return BMF_OK;
}

bmf_err bmf_core_capture_end(u8* pixels, i64 capacity) {
    BMF_ASSERT(core_capture.active && "bmf_core_capture_end: no capture in flight (bmf_core_capture_begin)");
    bmf_err err = bmf_gpu_texture_read_end(pixels, capacity);
    if (err == BMF_ERR_PENDING) return err;
    if (core_capture.temporary) bmf_gpu_texture_destroy(core_capture.target);
    core_capture.active = 0;
    return err;
}

bmf_err bmf_core_capture(i32 width, i32 height, u8* pixels, i64 capacity) {
    BMF_ASSERT(!BMF_OS_WEB && "bmf_core_capture: the web reads back asynchronously (use bmf_core_capture_begin/_end across frames)");
    BMF_ASSERT(capacity >= (i64)width * height * 4);
    bmf_err err = bmf_core_capture_begin(width, height);
    if (err != BMF_OK) return err;
    do { err = bmf_core_capture_end(pixels, capacity); } while (err == BMF_ERR_PENDING);   // D3D11: at once
    return err;
}

b32 bmf_core_display_is_open(void) { return core.display_open; }
void bmf_core_request_quit(void) { core.quit = 1; }
b32 bmf_core_quit_requested(void) { return core.quit; }

// ---------------------------------------------------------------- the run
// The job workers (--jobs) live for the whole run; results never depend on their number.
// Native runs loop here; the web calls the three parts itself, one frame per animation frame.
i32 bmf_core_run(const bmf_game_desc* game, const bmf_core_options* options) {
    bmf_job_init(options->jobs);
    i32 code = bmf_core_run_begin(game, options);
    if (code < 0) {
        while (bmf_core_frame()) {}
        code = bmf_core_run_end();
    }
    bmf_job_shutdown();
    return code;
}

i32 bmf_core_run_begin(const bmf_game_desc* game, const bmf_core_options* options) {
    char error[BMF_CORE_ERROR_MAX];
    bmf_cpu_init(options->simd_baseline);   // the kernels' path (task 2-50): before any of them runs
    if ((options->control || options->replay_path) && !BMF_PROTOCOL_ENABLED) {
        bmf_core_print_error("not_supported", options->control ? "--control needs a debug build or a release build with BMF_AGENT=1"
                                                                : "--replay needs a debug build or a release build with BMF_AGENT=1");
        return 1;
    }
    // An explicit --gpu backend this build does not have stops the run before anything starts
    // (task 3-10; one that is compiled but cannot start stops it at bmf_core_display_open).
    bmf_gpu_backend backend = core_gpu_backend(options->gpu);
    if (options->gpu != BMF_CORE_GPU_DEFAULT && bmf_gpu_backend_missing(backend)) {
        bmf_fmt_buf(error, (i32)sizeof error, "--gpu %s: %s", bmf_gpu_backend_name(backend), bmf_gpu_backend_missing(backend));
        bmf_core_print_error("gpu_backend_unavailable", error);
        return 1;
    }
    bmf_core_options run_options = *options;
#if BMF_PROTOCOL_ENABLED
    if (options->replay_path) {
        // The run starts with the recording's seed and tick rate, then loads its start state.
        bmf_replay_header header;
        if (bmf_replay_peek(options->replay_path, &header, error, (i32)sizeof error) != BMF_OK) {
            bmf_core_print_error("replay_failed", error);
            return 1;
        }
        run_options.seed = header.seed;
        run_options.tick_rate = header.tick_rate;
    }
#endif
    options = &run_options;
    bmf_err err = bmf_core_start(game, options, error, (i32)sizeof error);
    if (err != BMF_OK) {
        bmf_core_print_error(err == BMF_ERR_IO ? "out_of_memory" : "invalid_game", error);
        return 1;
    }
#if BMF_PROTOCOL_ENABLED
    // --control socket (task 3-35): listening before the window opens, so a client that connects
    // early gets the start line (and an error line) the moment it comes.
    if (options->control_socket) {
        char socket_name[128];
        bmf_fmt_buf(socket_name, (i32)sizeof socket_name, "bmf.%s", core.game.name);
        if (bmf_platform_control_socket_open(socket_name, error, (i32)sizeof error) != BMF_OK) {
            bmf_core_print_error("control_socket_failed", error);
            return 1;
        }
    }
#endif
#if BMF_PROTOCOL_ENABLED
    if (options->replay_path && options->verify && !options->control) {
        // Verification needs no display: every tick as fast as possible, then the verdict.
        if (bmf_replay_play_begin(options->replay_path, 1, error, (i32)sizeof error) != BMF_OK) {
            bmf_core_print_error("replay_failed", error);
            return 1;
        }
        while (bmf_replay_playing()) bmf_core_step(1);
        bmf_platform_flush(BMF_STREAM_STDOUT);
        return bmf_replay_verified() ? 0 : 1;
    }
#endif
    err = bmf_core_display_open(error, (i32)sizeof error);
    if (err != BMF_OK) {
        bmf_core_print_error(err == BMF_ERR_UNSUPPORTED ? "gpu_backend_unavailable" : "window_failed", error);
        return 1;
    }
#if BMF_PROTOCOL_ENABLED
    // With --control the replay is loaded and the protocol's steps consume it (verified with --verify).
    if (options->replay_path && bmf_replay_play_begin(options->replay_path, options->verify, error, (i32)sizeof error) != BMF_OK) {
        bmf_core_print_error("replay_failed", error);
        return 1;
    }
#endif
    bmf_core_audio_open(core.options.headless);   // headless: the null device (agents hear nothing)
    // The game's baked assets, when there are any: <exe folder>/game.pak (1B-32); in an Android APK
    // its stored assets/game.pak, viewed through AAssetManager (task 3-32a). A damaged pak stops the
    // run (a silent fallback would hide it).
    bmf_file_map apk_pak = { 0, 0 };
#if BMF_OS_ANDROID
    apk_pak = bmf_android_pak();
#endif
    char pak_path[BMF_PLATFORM_PATH_MAX];
#if BMF_OS_MACOS || BMF_OS_IOS
    i32 exe_dir_length = bmf_apple_resource_dir(pak_path, (i32)sizeof pak_path - 16);   // a macOS bundle's Contents/Resources (task 3-42)
#else
    i32 exe_dir_length = apk_pak.data ? 0 : bmf_platform_exe_dir(pak_path, (i32)sizeof pak_path - 16);
#endif
    bmf_file_info pak_info;
    if (exe_dir_length > 0) bmf_memcpy(pak_path + exe_dir_length, "game.pak", 9);
    b32 pak_failed = 0;
    if (apk_pak.data) {
        char reason[BMF_CORE_ERROR_MAX];
        pak_failed = bmf_asset_open_memory(apk_pak.data, apk_pak.size, 1, reason, (i32)sizeof reason) != BMF_OK;
        if (pak_failed) bmf_fmt_buf(error, (i32)sizeof error, "assets/game.pak (APK): %s", reason);
    } else if (exe_dir_length > 0 && bmf_platform_file_info(pak_path, &pak_info) == BMF_OK) {
        pak_failed = bmf_asset_open_file(pak_path, 1, error, (i32)sizeof error) != BMF_OK;
    }
    if (pak_failed) {
        bmf_core_audio_close();
        bmf_core_print_error("pak_invalid", error);
        bmf_core_display_close();
        return 1;
    }
    char line[512];
    bmf_json_writer w;
    bmf_json_init(&w, line, (i32)sizeof line - 1);
    bmf_json_object_begin(&w);
    bmf_json_key(&w, "event"); bmf_json_string(&w, "start");
    bmf_json_key(&w, "game"); bmf_json_string(&w, core.game.name);
    bmf_json_key(&w, "tick_rate"); bmf_json_i64(&w, core.ctx.tick_rate);
    bmf_json_key(&w, "seed"); bmf_json_u64(&w, core.ctx.seed);
    bmf_json_key(&w, "mode"); bmf_json_string(&w, core.options.headless ? "headless" : "windowed");
    if (core.window_open) { bmf_json_key(&w, "window"); bmf_json_string(&w, bmf_platform_window_system()); }   // win32, x11, wayland, web (task 3-24)
    bmf_json_key(&w, "gpu"); bmf_json_string(&w, bmf_gpu_backend_name(bmf_gpu_backend_active()));
    bmf_json_key(&w, "software"); bmf_json_i64(&w, bmf_gpu_adapter_software() ? 1 : 0);
    bmf_json_key(&w, "assets"); bmf_json_i64(&w, bmf_asset_count());
#if defined(BMF_GAME_LINK_DLL)
    bmf_json_key(&w, "link"); bmf_json_string(&w, "dll");
#else
    bmf_json_key(&w, "link"); bmf_json_string(&w, "static");
#endif
    bmf_json_object_end(&w);
    core_write_line(&w, line);
    bmf_platform_flush(BMF_STREAM_STDOUT);
#if BMF_PROTOCOL_ENABLED
    if (core.options.control) {
        bmf_log_set_echo(1);   // log messages as {"event":"log",...} lines on stderr
        bmf_protocol_start();
    }
#endif
    return -1;
}

i32 bmf_core_run_end(void) {
    char line[512];
    bmf_json_writer w;
#if BMF_PROTOCOL_ENABLED
    bmf_protocol_end();
    if (core.options.profile) {
        // The profile of the whole run (zones, frames, draw stats) as one line (perf budgets, 1A-42).
        static char profile_line[32 * 1024];
        bmf_json_init(&w, profile_line, (i32)sizeof profile_line - 1);
        bmf_json_object_begin(&w);
        bmf_json_key(&w, "event"); bmf_json_string(&w, "profile");
        bmf_json_key(&w, "ticks"); bmf_json_i64(&w, core.stats.ticks);
        bmf_profile_write_report(&w);
        bmf_profile_gpu_end_window();   // natively waits for the last frames' GPU times; the web reports them as pending
        bmf_profile_write_gpu(&w);
        bmf_json_object_end(&w);
        core_write_line(&w, profile_line);
    }
#endif

    bmf_json_init(&w, line, (i32)sizeof line - 1);
    bmf_json_object_begin(&w);
    bmf_json_key(&w, "event"); bmf_json_string(&w, "quit");
    bmf_json_key(&w, "tick"); bmf_json_i64(&w, core.tick);
    bmf_json_key(&w, "frames"); bmf_json_i64(&w, core.stats.frames);
    bmf_json_object_end(&w);
    core_write_line(&w, line);
    bmf_platform_control_socket_close();   // --control socket: the client sees the end after the quit line (task 3-35)
    bmf_core_audio_close();   // voices may play pak sounds: stop them before the pak goes
    bmf_asset_close();
    bmf_core_display_close();
    return 0;
}
