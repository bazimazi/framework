// test_profile_zones.c: the engine's sub-zones (task 2-06) inside bmf_phys_step and the draw2d
// flush. Uses the solver test world (tests/physics/test_phys_solver.c) and the draw2d null-backend
// helpers (tests/test_draw2d.c), so it is included after both.

// The number after `"key":` inside the object of zone `zone` in `report`; -1 if absent.
static f64 profile_zones_number(const char* report, const char* zone, const char* key) {
    char pattern[64];
    bmf_fmt_buf(pattern, (i32)sizeof pattern, "\"%s\":{", zone);
    bmf_str text = bmf_str_from_cstr(report);
    i32 at = bmf_str_find(text, bmf_str_from_cstr(pattern), 0);
    if (at < 0) return -1.0;
    bmf_fmt_buf(pattern, (i32)sizeof pattern, "\"%s\":", key);
    i32 k = bmf_str_find(text, bmf_str_from_cstr(pattern), at);
    if (k < 0) return -1.0;
    i32 start = k + bmf_cstr_len(pattern), end = start;
    while (end < text.len && text.ptr[end] != ',' && text.ptr[end] != '}') end++;
    f32 value = -1.0f;
    if (bmf_parse_f32(bmf_str_slice(text, start, end), &value) != BMF_OK) return -1.0;
    return (f64)value;
}

// ---------------------------------------------------------------- profile.engine_zones
// 10 steps of 40 discs falling onto a floor (every part of the step runs: pairs, contacts,
// islands, the solver, continuous collision, the sleep check) and 3 frames of 2D draws, each
// flushed once: every phys_* zone has 10 calls, every draw2d_* zone 3, the parts add up to no more
// than the zone around them, and every zone is closed. The note has the cost of one zone (a
// begin/end pair) in this build.
static void test_profile_engine_zones(bmf_test* t) {
    bmf_profile_begin();
    bmf_phys_world* w = solver_test_init();
    solver_test_box(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(0.0f, -1.0f), 0.0f, 20.0f, 1.0f, 0.6f, 0.0f);
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
    sd.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.25f);
    for (i32 i = 0; i < 40; i++) {
        bd.position = bmf_v2_make(-5.0f + (f32)(i % 20) * 0.55f, 0.3f + (f32)(i / 20) * 0.6f);
        bmf_phys_shape_create(w, bmf_phys_body_create(w, &bd), &sd);
    }
    for (i32 step = 0; step < 10; step++) bmf_phys_step(w, 1.0f / 60.0f);

    draw2d_test_init_null(0);
    bmf_gpu_texture target = draw2d_test_target(64, 64);
    for (i32 frame = 0; frame < 3; frame++) {
        draw2d_test_begin_frame_pixels();
        bmf_gpu_begin_frame();
        draw2d_test_begin_pass(target, (bmf_v4){ 0.0f, 0.0f, 0.0f, 1.0f });
        for (i32 i = 0; i < 100; i++) bmf_draw_rect(i % 4, bmf_v2_make((f32)(i % 10) * 6.0f, (f32)(i / 10) * 6.0f), bmf_v2_make(4.0f, 4.0f), 0.0f, 0xFFFFFFFFu);
        bmf_draw2d_flush(64, 64, BMF_GPU_FORMAT_RGBA8_UNORM);
        bmf_gpu_end_pass();
        bmf_gpu_end_frame();
    }
    bmf_gpu_texture_destroy(target);
    draw2d_test_shutdown();

    static char report[16384];
    bmf_json_writer jw;
    bmf_json_init(&jw, report, (i32)sizeof report - 1);
    bmf_json_object_begin(&jw);
    bmf_profile_write_report(&jw);
    bmf_json_object_end(&jw);
    report[jw.len] = 0;

    static const char* const phys_parts[] = { "phys_broadphase", "phys_narrowphase", "phys_islands", "phys_solver", "phys_toi", "phys_sleep" };
    static const char* const draw_parts[] = { "draw2d_sort", "draw2d_gather", "draw2d_upload", "draw2d_batch" };
    char message[256];
    bmf_check(t, profile_zones_number(report, "phys_step", "calls") == 10.0, __FILE__, __LINE__, report);
    f64 parts_total = 0.0;
    for (i32 i = 0; i < 6; i++) {
        f64 calls = profile_zones_number(report, phys_parts[i], "calls");
        bmf_fmt_buf(message, (i32)sizeof message, "%s: %f calls (10 expected)", phys_parts[i], calls);
        bmf_check(t, calls == 10.0, __FILE__, __LINE__, message);
        parts_total += calls * profile_zones_number(report, phys_parts[i], "mean_us");
    }
    f64 step_total = 10.0 * profile_zones_number(report, "phys_step", "mean_us");
    bmf_fmt_buf(message, (i32)sizeof message, "physics parts %f us within the step's %f us", parts_total, step_total);
    bmf_check(t, parts_total > 0.0 && parts_total <= step_total * 1.0001, __FILE__, __LINE__, message);
    for (i32 i = 0; i < 4; i++) {
        f64 calls = profile_zones_number(report, draw_parts[i], "calls");
        bmf_fmt_buf(message, (i32)sizeof message, "%s: %f calls (3 expected)", draw_parts[i], calls);
        bmf_check(t, calls == 3.0, __FILE__, __LINE__, message);
    }
    bmf_check(t, bmf_profile_depth() == 0, __FILE__, __LINE__, "every zone closed");

    // The cost of one zone in this build: 100 000 begin/end pairs.
    i64 start = bmf_platform_time_ns();
    for (i32 i = 0; i < 100000; i++) { bmf_zone_begin(BMF_ZONE_GAME_FIRST); bmf_zone_end(BMF_ZONE_GAME_FIRST); }
    i64 ns = bmf_platform_time_ns() - start;
    bmf_fmt_buf(message, (i32)sizeof message, "one zone (begin + end): %f ns in this build; physics step %f us, parts %f us",
                (f64)ns / 100000.0, step_total / 10.0, parts_total / 10.0);
    bmf_test_note(t, message);
    bmf_profile_begin();
}
