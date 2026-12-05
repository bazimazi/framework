// profile.c: the profiler and the memory report (task 1A-36), GPU pass times (task 2-40).
// Contracts in profile.h and bmf.h ("Profiling and logging"), invariants in src/debug/README.md.

static const char* const PROFILE_ENGINE_ZONE_NAMES[BMF_ZONE_ENGINE_COUNT] = {
    "tick", "draw", "draw2d_flush", "gpu_end_frame", "debug_hooks",
    "phys_step", "phys_broadphase", "phys_narrowphase", "phys_islands", "phys_solver", "phys_toi", "phys_sleep",   // task 2-06
    "draw2d_sort", "draw2d_gather", "draw2d_upload", "draw2d_batch",
};

static struct {
    u64 counter_origin;                       // counter and clock at bmf_profile_begin (calibration)
    i64 ns_origin;
    i32 depth;
    i32 open_zone[BMF_PROFILE_MAX_DEPTH];
    u64 open_start[BMF_PROFILE_MAX_DEPTH];
    i64 calls[BMF_ZONE_COUNT];                // in the window
    u64 total[BMF_ZONE_COUNT];                // counter ticks, in the window
    u64 max[BMF_ZONE_COUNT];
    i32 sample_next[BMF_ZONE_COUNT];
    i64 frames;                               // in the window
    i32 frame_next;
    i32 instances_max;                        // most draw2d instances in one frame of the window
    i64 nesting_errors;
} profile;

// GPU pass times of the window (task 2-40), from bmf_gpu_timing_pop: per distinct pass label.
static struct {
    u64 first_frame;                          // GPU frames numbered > first_frame and <= last_frame
    u64 last_frame;                           // are in the window (~0 while it is open)
    i64 frames;                               // frames of the window whose result came back valid
    i64 invalid;                              // frames of the window whose result came back invalid
    u64 dropped_start;                        // the GPU's dropped count when the window started and
    u64 dropped_end;                          // when it was closed (a frame is dropped as it begins)
    i32 pass_count;                           // distinct labels so far
    const char* names[BMF_PROFILE_GPU_PASSES];
    i64 calls[BMF_PROFILE_GPU_PASSES];
    u64 total_ns[BMF_PROFILE_GPU_PASSES];
    u64 max_ns[BMF_PROFILE_GPU_PASSES];
    i32 sample_next[BMF_PROFILE_GPU_PASSES];
} profile_gpu;

static u64 profile_gpu_samples[BMF_PROFILE_GPU_PASSES][BMF_PROFILE_SAMPLES];   // ns per pass (ring)
static u64 profile_samples[BMF_ZONE_COUNT][BMF_PROFILE_SAMPLES];   // counter ticks per call (ring)
static u64 profile_frame_ns[BMF_PROFILE_SAMPLES];                  // ns per frame (ring)
static u64 profile_sort_keys[BMF_PROFILE_SAMPLES], profile_sort_tmp[BMF_PROFILE_SAMPLES];
static char profile_message[256];                                  // nesting errors (static: the fatal hook keeps it)

static inline u64 profile_now(void) {
#if BMF_ARCH_X64
    return __builtin_ia32_rdtsc();
#else
    return (u64)bmf_platform_time_ns();
#endif
}

static const char* profile_zone_name(i32 zone, char* buffer, i32 capacity) {
    if (zone >= 0 && zone < BMF_ZONE_ENGINE_COUNT) return PROFILE_ENGINE_ZONE_NAMES[zone];
    i32 game_index = zone - BMF_ZONE_GAME_FIRST;
    if (game_index >= 0 && bmf_core_running()) {
        const bmf_game_desc* game = bmf_core_game();
        if (game_index < game->zone_name_count) return game->zone_names[game_index];
        bmf_fmt_buf(buffer, capacity, "game.%i", game_index);
        return buffer;
    }
    bmf_fmt_buf(buffer, capacity, "zone.%i", zone);
    return buffer;
}

void bmf_profile_begin(void) {
    profile.counter_origin = profile_now();
    profile.ns_origin = bmf_platform_time_ns();
    profile.depth = 0;
    profile.nesting_errors = 0;
    bmf_profile_window_reset();
}

void bmf_profile_window_reset(void) {
    for (i32 z = 0; z < BMF_ZONE_COUNT; z++) {
        profile.calls[z] = 0;
        profile.total[z] = 0;
        profile.max[z] = 0;
        profile.sample_next[z] = 0;
    }
    profile.frames = 0;
    profile.frame_next = 0;
    profile.instances_max = 0;
    // The GPU window starts after the last frame that has ended; results of earlier frames that
    // come back later are not part of it.
    bmf_memset(&profile_gpu, 0, sizeof profile_gpu);
    profile_gpu.last_frame = ~0ull;
    if (bmf_core_display_is_open()) {
        profile_gpu.first_frame = bmf_gpu_get_stats().frames;
        profile_gpu.dropped_start = bmf_gpu_timing_get_info().dropped;
    }
}

// Takes every GPU result that is back (bmf_gpu_timing_pop, in frame order) and adds the frames of
// the window to the per-pass stats. Never waits.
static void profile_gpu_collect(void) {
    if (!bmf_core_display_is_open()) return;
    bmf_gpu_timing_frame result;
    while (bmf_gpu_timing_pop(&result)) {
        if (result.frame <= profile_gpu.first_frame || result.frame > profile_gpu.last_frame) continue;
        if (result.invalid) {
            profile_gpu.invalid++;
            continue;
        }
        profile_gpu.frames++;
        for (i32 p = 0; p < result.pass_count; p++) {
            const char* name = result.labels[p] ? result.labels[p] : "unnamed";
            i32 index = 0;
            while (index < profile_gpu.pass_count && !bmf_cstr_eq(profile_gpu.names[index], name)) index++;
            if (index == profile_gpu.pass_count) {
                if (profile_gpu.pass_count == BMF_PROFILE_GPU_PASSES) {   // more labels than slots: the last one collects the rest
                    index = BMF_PROFILE_GPU_PASSES - 1;
                    profile_gpu.names[index] = "other";
                } else {
                    profile_gpu.names[index] = name;
                    profile_gpu.pass_count++;
                }
            }
            u64 ns = result.pass_ns[p];
            profile_gpu.calls[index]++;
            profile_gpu.total_ns[index] += ns;
            if (ns > profile_gpu.max_ns[index]) profile_gpu.max_ns[index] = ns;
            profile_gpu_samples[index][profile_gpu.sample_next[index]] = ns;
            profile_gpu.sample_next[index] = (profile_gpu.sample_next[index] + 1) % BMF_PROFILE_SAMPLES;
        }
    }
}

i32 bmf_profile_gpu_end_window(void) {
    if (!bmf_core_display_is_open()) return 0;
    u64 now = bmf_gpu_get_stats().frames;
    if (profile_gpu.last_frame > now) {
        profile_gpu.last_frame = now;
        profile_gpu.dropped_end = bmf_gpu_timing_get_info().dropped;
    }
    // Outside the frame loop: natively this waits (up to 1 s) for the window's last frames; the
    // web cannot wait here (its results come back between animation frames).
    i32 pending = bmf_gpu_timing_finish(profile_gpu.last_frame, 1000000000ll);
    profile_gpu_collect();
    return pending;
}

i32 bmf_profile_gpu_pending(void) {
    if (!bmf_core_display_is_open()) return 0;
    profile_gpu_collect();
    return bmf_gpu_timing_pending(profile_gpu.last_frame);
}

// A nesting error: debug builds stop with both names; agent release builds count it.
static void profile_nesting_error(const char* what, i32 zone) {
    profile.nesting_errors++;
#if BMF_DEBUG
    char name[32], open_name[32];
    const char* open = profile.depth > 0 ? profile_zone_name(profile.open_zone[profile.depth - 1], open_name, (i32)sizeof open_name) : 0;
    if (open) bmf_fmt_buf(profile_message, (i32)sizeof profile_message, "%s(%s): the innermost open zone is %s (zones must nest)", what, profile_zone_name(zone, name, (i32)sizeof name), open);
    else bmf_fmt_buf(profile_message, (i32)sizeof profile_message, "%s(%s): %s", what, profile_zone_name(zone, name, (i32)sizeof name),
                     profile.depth >= BMF_PROFILE_MAX_DEPTH ? "more than 32 zones open" : "no zone is open");
    bmf_assert_fail(__FILE__, __LINE__, profile_message);
#else
    (void)what;
    (void)zone;
#endif
}

void bmf_profile_zone_begin(i32 zone) {
    BMF_ASSERT(zone >= 0 && zone < BMF_ZONE_COUNT);
    if (profile.depth >= BMF_PROFILE_MAX_DEPTH) { profile_nesting_error("bmf_zone_begin", zone); return; }
    profile.open_zone[profile.depth] = zone;
    profile.open_start[profile.depth] = profile_now();
    profile.depth++;
}

void bmf_profile_zone_end(i32 zone) {
    u64 now = profile_now();
    BMF_ASSERT(zone >= 0 && zone < BMF_ZONE_COUNT);
    if (profile.depth == 0 || profile.open_zone[profile.depth - 1] != zone) {
        profile_nesting_error("bmf_zone_end", zone);   // debug builds stop here
        // Release with BMF_AGENT: close the zones opened inside `zone` (not timed), if it is open.
        i32 at = profile.depth - 1;
        while (at >= 0 && profile.open_zone[at] != zone) at--;
        if (at < 0) return;
        profile.depth = at + 1;
    }
    profile.depth--;
    u64 cycles = now - profile.open_start[profile.depth];
    profile.calls[zone]++;
    profile.total[zone] += cycles;
    if (cycles > profile.max[zone]) profile.max[zone] = cycles;
    profile_samples[zone][profile.sample_next[zone]] = cycles;
    profile.sample_next[zone] = (profile.sample_next[zone] + 1) % BMF_PROFILE_SAMPLES;
}

void bmf_profile_frame(i64 ns) {
    profile_gpu_collect();   // GPU results of earlier frames that are back (task 2-40)
    profile.frames++;
    i32 instances = bmf_draw2d_get_stats().frame_instances;   // the frame's draw2d instances (sizing max_draw_instances)
    if (instances > profile.instances_max) profile.instances_max = instances;
    profile_frame_ns[profile.frame_next] = (u64)(ns > 0 ? ns : 0);
    profile.frame_next = (profile.frame_next + 1) % BMF_PROFILE_SAMPLES;
}

i32 bmf_profile_depth(void) { return profile.depth; }
i64 bmf_profile_nesting_errors(void) { return profile.nesting_errors; }

// Counter ticks per second, measured against the clock since bmf_profile_begin (at least 10 ms).
static f64 profile_counter_hz(void) {
#if BMF_ARCH_X64
    i64 elapsed = bmf_platform_time_ns() - profile.ns_origin;
    while (elapsed < 10000000) elapsed = bmf_platform_time_ns() - profile.ns_origin;   // once per process at most
    u64 counter = profile_now();
    elapsed = bmf_platform_time_ns() - profile.ns_origin;
    return (f64)(counter - profile.counter_origin) * 1e9 / (f64)elapsed;
#else
    return 1e9;
#endif
}

// p50 / p99 (nearest rank) of n values copied into the sort buffers. n >= 1.
static void profile_percentiles(i32 n, u64* p50, u64* p99) {
    bmf_sort_u64(profile_sort_keys, 0, n, profile_sort_tmp, 0);
    *p50 = profile_sort_keys[(n - 1) * 50 / 100];
    *p99 = profile_sort_keys[(n - 1) * 99 / 100];
}

void bmf_profile_write_report(bmf_json_writer* w) {
    f64 hz = profile_counter_hz();
    f64 us_per_count = 1e6 / hz;
    bmf_json_key(w, "zones");
    bmf_json_object_begin(w);
    for (i32 z = 0; z < BMF_ZONE_COUNT; z++) {
        if (profile.calls[z] == 0) continue;
        i32 n = profile.calls[z] < BMF_PROFILE_SAMPLES ? (i32)profile.calls[z] : BMF_PROFILE_SAMPLES;
        for (i32 i = 0; i < n; i++) profile_sort_keys[i] = profile_samples[z][i];
        u64 p50, p99;
        profile_percentiles(n, &p50, &p99);
        char name_buffer[32];
        bmf_json_key(w, profile_zone_name(z, name_buffer, (i32)sizeof name_buffer));
        bmf_json_object_begin(w);
        bmf_json_key(w, "calls"); bmf_json_i64(w, profile.calls[z]);
        bmf_json_key(w, "mean_us"); bmf_json_f32(w, (f32)((f64)profile.total[z] / (f64)profile.calls[z] * us_per_count));
        bmf_json_key(w, "p50_us"); bmf_json_f32(w, (f32)((f64)p50 * us_per_count));
        bmf_json_key(w, "p99_us"); bmf_json_f32(w, (f32)((f64)p99 * us_per_count));
        bmf_json_key(w, "max_us"); bmf_json_f32(w, (f32)((f64)profile.max[z] * us_per_count));
        bmf_json_object_end(w);
    }
    bmf_json_object_end(w);
    bmf_json_key(w, "frames"); bmf_json_i64(w, profile.frames);
    if (profile.frames > 0) {
        i32 n = profile.frames < BMF_PROFILE_SAMPLES ? (i32)profile.frames : BMF_PROFILE_SAMPLES;
        u64 sum = 0, max = 0;
        for (i32 i = 0; i < n; i++) {
            profile_sort_keys[i] = profile_frame_ns[i];
            sum += profile_frame_ns[i];
            if (profile_frame_ns[i] > max) max = profile_frame_ns[i];
        }
        u64 p50, p99;
        profile_percentiles(n, &p50, &p99);
        bmf_json_key(w, "frame_ms");
        bmf_json_object_begin(w);
        bmf_json_key(w, "mean"); bmf_json_f32(w, (f32)((f64)sum / (f64)n / 1e6));
        bmf_json_key(w, "p50"); bmf_json_f32(w, (f32)((f64)p50 / 1e6));
        bmf_json_key(w, "p99"); bmf_json_f32(w, (f32)((f64)p99 / 1e6));
        bmf_json_key(w, "max"); bmf_json_f32(w, (f32)((f64)max / 1e6));
        bmf_json_object_end(w);
    }
    bmf_draw2d_stats stats = bmf_draw2d_get_stats();
    bmf_json_key(w, "draw_calls"); bmf_json_i64(w, stats.batches);
    bmf_json_key(w, "instances"); bmf_json_i64(w, stats.instances);
    bmf_json_key(w, "instances_max"); bmf_json_i64(w, profile.instances_max);   // most in one frame of the window (2-05)
    bmf_json_key(w, "nesting_errors"); bmf_json_i64(w, profile.nesting_errors);
    bmf_json_key(w, "counter_hz"); bmf_json_i64(w, (i64)hz);
    bmf_json_key(w, "simd"); bmf_json_string(w, bmf_cpu_path_name());   // the dispatched kernels' path (task 2-50, --simd)
}

void bmf_profile_write_gpu(bmf_json_writer* w) {
    bmf_json_key(w, "gpu");
    bmf_json_object_begin(w);
    if (!bmf_core_display_is_open()) {
        bmf_json_key(w, "status"); bmf_json_string(w, "unavailable");
        bmf_json_key(w, "reason"); bmf_json_string(w, "no display: the GPU is not running");
        bmf_json_object_end(w);
        return;
    }
    profile_gpu_collect();
    bmf_gpu_backend backend = bmf_gpu_backend_active();
    bmf_gpu_timing_info info = bmf_gpu_timing_get_info();
    bmf_json_key(w, "status"); bmf_json_string(w, info.available ? "ok" : "unavailable");
    bmf_json_key(w, "backend"); bmf_json_string(w, backend == BMF_GPU_BACKEND_D3D11 ? "d3d11" : backend == BMF_GPU_BACKEND_WEBGPU ? "webgpu" : "null");
    if (!info.available) {
        bmf_json_key(w, "reason"); bmf_json_string(w, info.reason);
        bmf_json_object_end(w);
        return;
    }
    bmf_json_key(w, "adapter"); bmf_json_string(w, info.adapter);
    bmf_json_key(w, "software"); bmf_json_i64(w, info.software ? 1 : 0);
    bmf_json_key(w, "frames"); bmf_json_i64(w, profile_gpu.frames);
    u64 dropped_end = profile_gpu.last_frame == ~0ull ? info.dropped : profile_gpu.dropped_end;
    bmf_json_key(w, "dropped"); bmf_json_u64(w, dropped_end - profile_gpu.dropped_start);
    bmf_json_key(w, "invalid"); bmf_json_i64(w, profile_gpu.invalid);
    bmf_json_key(w, "pending"); bmf_json_i64(w, bmf_gpu_timing_pending(profile_gpu.last_frame));
    bmf_json_key(w, "passes");
    bmf_json_object_begin(w);
    for (i32 i = 0; i < profile_gpu.pass_count; i++) {
        i32 n = profile_gpu.calls[i] < BMF_PROFILE_SAMPLES ? (i32)profile_gpu.calls[i] : BMF_PROFILE_SAMPLES;
        for (i32 k = 0; k < n; k++) profile_sort_keys[k] = profile_gpu_samples[i][k];
        u64 p50, p99;
        profile_percentiles(n, &p50, &p99);
        bmf_json_key(w, profile_gpu.names[i]);
        bmf_json_object_begin(w);
        bmf_json_key(w, "calls"); bmf_json_i64(w, profile_gpu.calls[i]);
        bmf_json_key(w, "mean_us"); bmf_json_f32(w, (f32)((f64)profile_gpu.total_ns[i] / (f64)profile_gpu.calls[i] / 1000.0));
        bmf_json_key(w, "p50_us"); bmf_json_f32(w, (f32)((f64)p50 / 1000.0));
        bmf_json_key(w, "p99_us"); bmf_json_f32(w, (f32)((f64)p99 / 1000.0));
        bmf_json_key(w, "max_us"); bmf_json_f32(w, (f32)((f64)profile_gpu.max_ns[i] / 1000.0));
        bmf_json_object_end(w);
    }
    bmf_json_object_end(w);
    bmf_json_object_end(w);
}

static void profile_write_arena(bmf_json_writer* w, const char* name, const bmf_arena* a) {
    bmf_json_object_begin(w);
    bmf_json_key(w, "name"); bmf_json_string(w, name);
    bmf_json_key(w, "reserved"); bmf_json_i64(w, a->reserved);
    bmf_json_key(w, "committed"); bmf_json_i64(w, a->committed);
    bmf_json_key(w, "used"); bmf_json_i64(w, a->used);
    bmf_json_key(w, "high_water"); bmf_json_i64(w, a->high_water);
    bmf_json_object_end(w);
}

void bmf_profile_write_mem(bmf_json_writer* w) {
    bmf_memory* m = bmf_core_memory();
    bmf_json_key(w, "arenas");
    bmf_json_array_begin(w);
    profile_write_arena(w, "permanent", &m->permanent);
    profile_write_arena(w, "game_state", &m->game_state);
    profile_write_arena(w, "level", &m->level);
    profile_write_arena(w, "frame", &m->frame);
    profile_write_arena(w, "scratch.0", &m->scratch[0]);
    profile_write_arena(w, "scratch.1", &m->scratch[1]);
    const bmf_arena* arenas[32];
    const char* names[32];
    i32 count = bmf_replay_arenas(arenas, names, 32);
    count += bmf_snap_arenas(arenas + count, names + count, 32 - count);
    for (i32 i = 0; i < count; i++) profile_write_arena(w, names[i], arenas[i]);
    bmf_json_array_end(w);
    bmf_core_stats c = bmf_core_get_stats();   // bmf_save_write outcomes (the game never sees them)
    bmf_json_key(w, "saves");
    bmf_json_object_begin(w);
    bmf_json_key(w, "written"); bmf_json_i64(w, c.saves_written);
    bmf_json_key(w, "skipped"); bmf_json_i64(w, c.saves_skipped);
    bmf_json_key(w, "failed"); bmf_json_i64(w, c.saves_failed);
    bmf_json_object_end(w);
}
