// Tests for src/gpu/gpu.{h,c} on the null backend (task 1A-13, D-38): lifecycle, a full API
// usage pass with exact stats, handle staleness, and validation asserts (expected crashes).

// A fake native window: the null backend never touches it, but it makes the surface exist.
static void* const GPU_TEST_FAKE_WINDOW = (void*)(u64)0x1000;

static void gpu_test_init_null(i32 width, i32 height) {
    bmf_gpu_desc desc;
    bmf_memset(&desc, 0, sizeof desc);
    desc.backend = BMF_GPU_BACKEND_NULL;
    desc.window = width > 0 ? GPU_TEST_FAKE_WINDOW : 0;
    desc.surface_width = width;
    desc.surface_height = height;
    if (bmf_gpu_init(&desc) != BMF_OK) bmf_panic("gpu test: null backend init failed");
}

// One per-vertex stream (f32x2 position) and one per-instance stream (f32x4 rect + u8x4 color).
static bmf_gpu_pipeline_desc gpu_test_pipeline_desc(bmf_gpu_format color_format, bmf_gpu_format depth_format) {
    bmf_gpu_pipeline_desc d;
    bmf_memset(&d, 0, sizeof d);
    d.shader = 3;
    d.vertex_buffer_count = 2;
    d.vertex_buffers[0].stride = 8;
    d.vertex_buffers[0].step = BMF_GPU_STEP_VERTEX;
    d.vertex_buffers[0].attribute_count = 1;
    d.vertex_buffers[0].attributes[0] = (bmf_gpu_vertex_attribute){ BMF_GPU_VERTEX_F32X2, 0, 0 };
    d.vertex_buffers[1].stride = 20;
    d.vertex_buffers[1].step = BMF_GPU_STEP_INSTANCE;
    d.vertex_buffers[1].attribute_count = 2;
    d.vertex_buffers[1].attributes[0] = (bmf_gpu_vertex_attribute){ BMF_GPU_VERTEX_F32X4, 0, 1 };
    d.vertex_buffers[1].attributes[1] = (bmf_gpu_vertex_attribute){ BMF_GPU_VERTEX_U8X4_UNORM, 16, 2 };
    d.topology = BMF_GPU_TOPOLOGY_TRIANGLE_STRIP;
    d.blend = BMF_GPU_BLEND_PREMULTIPLIED;
    d.color_format = color_format;
    d.depth_format = depth_format;
    d.depth_test = depth_format != BMF_GPU_FORMAT_NONE;
    d.depth_write = depth_format != BMF_GPU_FORMAT_NONE;
    d.label = "test pipeline";
    return d;
}

static void test_gpu_null_lifecycle(bmf_test* t) {
    gpu_test_init_null(0, 0);
    bmf_check(t, bmf_gpu_backend_active() == BMF_GPU_BACKEND_NULL, __FILE__, __LINE__, "backend is null");
    bmf_check_eq_u64(t, bmf_gpu_surface().id, 0, __FILE__, __LINE__, "no window, no surface");
    bmf_check(t, bmf_gpu_surface_format() == BMF_GPU_FORMAT_BGRA8_UNORM, __FILE__, __LINE__, "surface format without a window");
    bmf_check(t, bmf_gpu_begin_frame() == 0, __FILE__, __LINE__, "no surface to present");
    bmf_gpu_end_frame();
    bmf_check_eq_u64(t, bmf_gpu_get_stats().frames, 1, __FILE__, __LINE__, "one frame counted");
    bmf_gpu_shutdown();

    // Restart with a window: the surface is a live RENDER_TARGET texture that tracks resizes.
    gpu_test_init_null(640, 360);
    bmf_gpu_texture surface = bmf_gpu_surface();
    bmf_check(t, surface.id != 0, __FILE__, __LINE__, "surface exists with a window");
    i32 w = 0, h = 0;
    bmf_gpu_texture_size(surface, &w, &h);
    bmf_check(t, w == 640 && h == 360, __FILE__, __LINE__, "surface size from init");
    bmf_gpu_surface_resize(1280, 720);
    bmf_gpu_texture_size(surface, &w, &h);
    bmf_check(t, w == 1280 && h == 720, __FILE__, __LINE__, "surface size after resize");
    bmf_check_eq_i64(t, bmf_gpu_get_stats().textures, 1, __FILE__, __LINE__, "the surface counts as a live texture");
    bmf_check_eq_u64(t, bmf_gpu_get_stats().frames, 0, __FILE__, __LINE__, "frame count restarts after shutdown");
    bmf_check(t, bmf_gpu_begin_frame() == 1, __FILE__, __LINE__, "surface will be presented");
    bmf_gpu_end_frame();
    bmf_gpu_shutdown();
}

static void test_gpu_null_api_usage(bmf_test* t) {
    gpu_test_init_null(320, 200);
    bmf_gpu_format surface_format = bmf_gpu_surface_format();

    // Resources of every kind.
    static const f32 quad[8] = { 0, 0, 1, 0, 0, 1, 1, 1 };
    bmf_gpu_buffer_desc vb = { BMF_GPU_BUFFER_VERTEX, (i32)sizeof quad, 0, quad, "quad" };
    bmf_gpu_buffer quad_buffer = bmf_gpu_buffer_create(&vb);
    bmf_gpu_buffer_desc ib = { BMF_GPU_BUFFER_VERTEX, 20 * 1000, 1, 0, "instances" };
    bmf_gpu_buffer instance_buffer = bmf_gpu_buffer_create(&ib);
    bmf_gpu_buffer_desc ub = { BMF_GPU_BUFFER_UNIFORM, 512, 1, 0, "camera" };
    bmf_gpu_buffer uniform_buffer = bmf_gpu_buffer_create(&ub);

    static u8 pixels[16 * 16 * 4];
    bmf_gpu_texture_desc atlas_desc = { BMF_GPU_FORMAT_RGBA8_UNORM_SRGB, BMF_GPU_TEXTURE_SAMPLED, 16, 16, pixels, "atlas" };
    bmf_gpu_texture atlas = bmf_gpu_texture_create(&atlas_desc);
    bmf_gpu_texture_desc target_desc = { surface_format, BMF_GPU_TEXTURE_RENDER_TARGET | BMF_GPU_TEXTURE_COPY_SRC | BMF_GPU_TEXTURE_SAMPLED, 64, 32, 0, "offscreen" };
    bmf_gpu_texture target = bmf_gpu_texture_create(&target_desc);
    bmf_gpu_texture_desc depth_desc = { BMF_GPU_FORMAT_DEPTH24_STENCIL8, BMF_GPU_TEXTURE_RENDER_TARGET, 64, 32, 0, "depth" };
    bmf_gpu_texture depth = bmf_gpu_texture_create(&depth_desc);
    bmf_gpu_sampler_desc sampler_desc = { BMF_GPU_FILTER_LINEAR, BMF_GPU_ADDRESS_CLAMP, "linear clamp" };
    bmf_gpu_sampler sampler = bmf_gpu_sampler_create(&sampler_desc);

    bmf_gpu_pipeline_desc pd = gpu_test_pipeline_desc(surface_format, BMF_GPU_FORMAT_NONE);
    bmf_gpu_pipeline pipeline = bmf_gpu_pipeline_create(&pd);
    bmf_gpu_pipeline_desc pd_depth = gpu_test_pipeline_desc(surface_format, BMF_GPU_FORMAT_DEPTH24_STENCIL8);
    bmf_gpu_pipeline pipeline_depth = bmf_gpu_pipeline_create(&pd_depth);
    pd.blend = BMF_GPU_BLEND_ADDITIVE;
    bmf_gpu_pipeline pipeline_additive = bmf_gpu_pipeline_create(&pd);

    bmf_gpu_bindset_desc bd;
    bmf_memset(&bd, 0, sizeof bd);
    bd.shader = 3;
    bd.uniforms[0] = (bmf_gpu_uniform_binding){ uniform_buffer, 0, 64 };
    bd.textures[0] = atlas;
    bd.samplers[0] = sampler;
    bmf_gpu_bindset bindset_a = bmf_gpu_bindset_create(&bd);
    bd.uniforms[0].offset = 256;   // second camera slot
    bmf_gpu_bindset bindset_b = bmf_gpu_bindset_create(&bd);
    bd.textures[0] = target;       // sampling the offscreen target in a later pass
    bmf_gpu_bindset bindset_target = bmf_gpu_bindset_create(&bd);

    bmf_gpu_stats s = bmf_gpu_get_stats();
    bmf_check(t, s.buffers == 3 && s.textures == 4 && s.samplers == 1 && s.pipelines == 3 && s.bindsets == 3,
              __FILE__, __LINE__, "live counts after creation (textures include the surface)");

    // Frame 1: an offscreen pass with depth, then the surface pass sampling the offscreen target.
    for (i32 frame = 0; frame < 2; frame++) {
        b32 presented = bmf_gpu_begin_frame();
        bmf_check(t, presented, __FILE__, __LINE__, "surface presentable");
        static u8 camera[512];
        bmf_gpu_buffer_write(uniform_buffer, 0, camera, 64);
        bmf_gpu_buffer_write(uniform_buffer, 256, camera, 64);   // increasing ranges: allowed
        static u8 instances[20 * 1000];
        bmf_gpu_buffer_write(instance_buffer, 0, instances, 20 * 600);

        bmf_gpu_pass_desc offscreen = { target, depth, BMF_GPU_LOAD_CLEAR, { 0, 0, 0, 1 }, BMF_GPU_LOAD_CLEAR, 1.0f, "offscreen" };
        bmf_gpu_begin_pass(&offscreen);
        bmf_gpu_draw_desc draw = { pipeline_depth, bindset_a, { quad_buffer, instance_buffer }, { 0, 0 }, 4, 100, 0, 0, { 0 } };
        bmf_gpu_draw(&draw);
        bmf_gpu_end_pass();

        // Writes may continue inside the frame, after earlier ranges (ring-style append).
        bmf_gpu_buffer_write(instance_buffer, 20 * 600, instances, 20 * 400);

        bmf_gpu_pass_desc to_surface = { bmf_gpu_surface(), { 0 }, BMF_GPU_LOAD_CLEAR, { 0.1f, 0.2f, 0.3f, 1 }, BMF_GPU_LOAD_CLEAR, 0, "surface" };
        bmf_gpu_begin_pass(&to_surface);
        bmf_gpu_draw_desc d1 = { pipeline, bindset_a, { quad_buffer, instance_buffer }, { 0, 0 }, 4, 300, 0, 0, { 0 } };
        bmf_gpu_draw(&d1);
        bmf_gpu_draw_desc d2 = { pipeline, bindset_b, { quad_buffer, instance_buffer }, { 0, 0 }, 4, 200, 0, 300, { 0 } };   // bindset change only
        bmf_gpu_draw(&d2);
        bmf_gpu_draw_desc d3 = { pipeline_additive, bindset_b, { quad_buffer, instance_buffer }, { 0, 0 }, 4, 99, 0, 500, { 0 } };   // pipeline change only
        bmf_gpu_draw(&d3);
        bmf_gpu_draw_desc d4 = { pipeline_additive, bindset_target, { quad_buffer, instance_buffer }, { 0, 20 * 999 }, 4, 1, 0, 0, { 0 } };   // last element exactly fits
        bmf_gpu_draw(&d4);
        bmf_gpu_draw_desc skipped = { pipeline, bindset_a, { quad_buffer, instance_buffer }, { 0, 0 }, 4, 0, 0, 0, { 0 } };
        bmf_gpu_draw(&skipped);
        bmf_gpu_end_pass();
        bmf_gpu_end_frame();

        s = bmf_gpu_get_stats();
        bmf_check_eq_u64(t, s.frames, (u64)frame + 1, __FILE__, __LINE__, "frames");
        bmf_check_eq_i64(t, s.passes, 2, __FILE__, __LINE__, "passes");
        bmf_check_eq_i64(t, s.draws, 5, __FILE__, __LINE__, "draws (the zero-instance draw is skipped)");
        bmf_check_eq_i64(t, s.pipeline_changes, 3, __FILE__, __LINE__, "pipeline changes (first draw of each pass counts)");
        bmf_check_eq_i64(t, s.bindset_changes, 4, __FILE__, __LINE__, "bind set changes");
        bmf_check_eq_i64(t, s.instances, 100 + 300 + 200 + 99 + 1, __FILE__, __LINE__, "instances");
        bmf_check_eq_i64(t, s.vertices, 4 * (100 + 300 + 200 + 99 + 1), __FILE__, __LINE__, "vertices");
        bmf_check_eq_i64(t, s.bytes_written, 64 + 64 + 20 * 1000, __FILE__, __LINE__, "bytes written");
    }

    // An empty frame resets the per-frame counters.
    bmf_gpu_begin_frame();
    bmf_gpu_end_frame();
    s = bmf_gpu_get_stats();
    bmf_check(t, s.frames == 3 && s.passes == 0 && s.draws == 0 && s.bytes_written == 0, __FILE__, __LINE__, "empty frame stats");

    // The next frame may write the same ranges again (a new write period).
    bmf_gpu_begin_frame();
    static u8 again[64];
    bmf_gpu_buffer_write(uniform_buffer, 0, again, 64);
    bmf_gpu_end_frame();

    // Readback: validated, then unsupported on the null backend (D-38: shot reports no_gpu).
    bmf_check(t, bmf_gpu_texture_read_begin(target) == BMF_ERR_UNSUPPORTED, __FILE__, __LINE__, "null backend cannot read back");

    // Destroy: handles go stale, slots are reused with a new generation, counts drop to the surface.
    bmf_gpu_bindset_destroy(bindset_a);
    bmf_gpu_bindset_destroy(bindset_b);
    bmf_gpu_bindset_destroy(bindset_target);
    bmf_gpu_pipeline_destroy(pipeline);
    bmf_gpu_pipeline_destroy(pipeline_depth);
    bmf_gpu_pipeline_destroy(pipeline_additive);
    bmf_gpu_sampler_destroy(sampler);
    bmf_gpu_texture_destroy(atlas);
    bmf_gpu_texture_destroy(target);
    bmf_gpu_texture_destroy(depth);
    bmf_gpu_buffer_destroy(quad_buffer);
    bmf_gpu_buffer_destroy(instance_buffer);
    bmf_gpu_buffer_destroy(uniform_buffer);
    s = bmf_gpu_get_stats();
    bmf_check(t, s.buffers == 0 && s.textures == 1 && s.samplers == 0 && s.pipelines == 0 && s.bindsets == 0,
              __FILE__, __LINE__, "only the surface is left");
    bmf_check(t, !gpu_buffer_live(quad_buffer) && !gpu_texture_live(atlas) && !gpu_pipeline_live(pipeline) &&
              !gpu_sampler_live(sampler) && !gpu_bindset_live(bindset_a), __FILE__, __LINE__, "destroyed handles are stale");
    bmf_gpu_buffer reused = bmf_gpu_buffer_create(&vb);
    bmf_check(t, reused.id != quad_buffer.id && gpu_handle_slot(reused.id) == gpu_handle_slot(uniform_buffer.id),
              __FILE__, __LINE__, "slot reused (LIFO) with a new generation");
    bmf_check(t, !gpu_buffer_live(uniform_buffer), __FILE__, __LINE__, "old handle to the reused slot stays stale");
    bmf_gpu_buffer_destroy(reused);
    bmf_gpu_shutdown();
}

// Expected crashes: each breaks one validation rule; the assert must stop the process.
static void test_gpu_validation_draw_outside_pass(bmf_test* t) {
    gpu_test_init_null(0, 0);
    bmf_gpu_pipeline_desc pd = gpu_test_pipeline_desc(BMF_GPU_FORMAT_BGRA8_UNORM, BMF_GPU_FORMAT_NONE);
    pd.vertex_buffer_count = 0;
    bmf_gpu_draw_desc draw = { bmf_gpu_pipeline_create(&pd), { 0 }, { { 0 }, { 0 } }, { 0, 0 }, 3, 1, 0, 0, { 0 } };
    bmf_gpu_begin_frame();
    bmf_gpu_draw(&draw);
}

static void test_gpu_validation_format_mismatch(bmf_test* t) {
    gpu_test_init_null(0, 0);
    bmf_gpu_texture_desc td = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET, 8, 8, 0, "rgba target" };
    bmf_gpu_pass_desc pass = { bmf_gpu_texture_create(&td), { 0 }, BMF_GPU_LOAD_CLEAR, { 0, 0, 0, 0 }, BMF_GPU_LOAD_CLEAR, 0, "pass" };
    bmf_gpu_pipeline_desc pd = gpu_test_pipeline_desc(BMF_GPU_FORMAT_BGRA8_UNORM, BMF_GPU_FORMAT_NONE);   // not RGBA8
    pd.vertex_buffer_count = 0;
    bmf_gpu_draw_desc draw = { bmf_gpu_pipeline_create(&pd), { 0 }, { { 0 }, { 0 } }, { 0, 0 }, 3, 1, 0, 0, { 0 } };
    bmf_gpu_begin_frame();
    bmf_gpu_begin_pass(&pass);
    bmf_gpu_draw(&draw);
}

static void test_gpu_validation_write_overlap(bmf_test* t) {
    gpu_test_init_null(0, 0);
    bmf_gpu_buffer_desc bd = { BMF_GPU_BUFFER_VERTEX, 256, 1, 0, "ring" };
    bmf_gpu_buffer b = bmf_gpu_buffer_create(&bd);
    static u8 data[64];
    bmf_gpu_buffer_write(b, 64, data, 64);
    bmf_gpu_buffer_write(b, 0, data, 64);   // before the previous range in the same period
}

static void test_gpu_validation_static_uniform_write(bmf_test* t) {
    gpu_test_init_null(0, 0);
    bmf_gpu_buffer_desc ud = { BMF_GPU_BUFFER_UNIFORM, 256, 0, 0, "constants" };
    bmf_gpu_buffer u = bmf_gpu_buffer_create(&ud);
    static u8 data[64];
    bmf_gpu_buffer_write(u, 0, data, 64);   // UNIFORM buffers must be dynamic to be written
}

static void test_gpu_validation_vertex_read_past_end(bmf_test* t) {
    gpu_test_init_null(0, 0);
    bmf_gpu_buffer_desc vb = { BMF_GPU_BUFFER_VERTEX, 32, 0, 0, "quad" };
    bmf_gpu_buffer_desc ib = { BMF_GPU_BUFFER_VERTEX, 20 * 10, 1, 0, "instances" };
    bmf_gpu_buffer quad = bmf_gpu_buffer_create(&vb);
    bmf_gpu_buffer instances = bmf_gpu_buffer_create(&ib);
    bmf_gpu_pipeline_desc pd = gpu_test_pipeline_desc(BMF_GPU_FORMAT_BGRA8_UNORM, BMF_GPU_FORMAT_NONE);
    bmf_gpu_texture_desc td = { BMF_GPU_FORMAT_BGRA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET, 8, 8, 0, "target" };
    bmf_gpu_pass_desc pass = { bmf_gpu_texture_create(&td), { 0 }, BMF_GPU_LOAD_CLEAR, { 0, 0, 0, 0 }, BMF_GPU_LOAD_CLEAR, 0, "pass" };
    bmf_gpu_draw_desc draw = { bmf_gpu_pipeline_create(&pd), { 0 }, { quad, instances }, { 0, 0 }, 4, 11, 0, 0, { 0 } };   // 11 > 10 instances
    bmf_gpu_begin_frame();
    bmf_gpu_begin_pass(&pass);
    bmf_gpu_draw(&draw);
}

// A scissor rectangle must lie inside the pass's color target (WebGPU rule).
static void test_gpu_validation_scissor_outside(bmf_test* t) {
    gpu_test_init_null(0, 0);
    bmf_gpu_texture_desc td = { BMF_GPU_FORMAT_BGRA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET, 8, 8, 0, "target" };
    bmf_gpu_pass_desc pass = { bmf_gpu_texture_create(&td), { 0 }, BMF_GPU_LOAD_CLEAR, { 0, 0, 0, 0 }, BMF_GPU_LOAD_CLEAR, 0, "pass" };
    bmf_gpu_pipeline_desc pd = gpu_test_pipeline_desc(BMF_GPU_FORMAT_BGRA8_UNORM, BMF_GPU_FORMAT_NONE);
    pd.vertex_buffer_count = 0;
    bmf_gpu_draw_desc draw = { bmf_gpu_pipeline_create(&pd), { 0 }, { { 0 }, { 0 } }, { 0, 0 }, 3, 1, 0, 0, { 4, 4, 5, 2 } };   // x + w = 9 > 8
    bmf_gpu_begin_frame();
    bmf_gpu_begin_pass(&pass);
    bmf_gpu_draw(&draw);
}

// ---------------------------------------------------------------- gpu.timing_ring (task 2-40)
// The timing ring on the null backend's fake GPU clock (gpu.h bmf_gpu_test_timing): pass p of
// frame f lasts (f * 16 + p + 1) * 1000 ticks, so every result says which frame and pass it
// measured, and the expected nanoseconds are computed here independently of gpu.c.
static const char* const GPU_TEST_TIMING_LABELS[5] = { "pass.a", "pass.b", "pass.c", "pass.d", "pass.e" };

static u64 gpu_test_timing_expected_ns(u64 frame, i32 pass, u64 frequency) {
    return (frame * 16 + (u64)pass + 1) * 1000 * 1000000000ull / frequency;   // < 2^64 for the frames used here
}

// Starts the null backend with the fake clock and returns an offscreen target for passes.
static bmf_gpu_texture gpu_test_timing_start(u64 frequency, i32 latency, u64 disjoint_every, u64 disjoint_phase) {
    bmf_gpu_test_timing fake = { 1, frequency, latency, disjoint_every, disjoint_phase };
    bmf_gpu_test_timing_fake(&fake);
    bmf_gpu_desc desc;
    bmf_memset(&desc, 0, sizeof desc);
    desc.backend = BMF_GPU_BACKEND_NULL;
    desc.timing = 1;
    if (bmf_gpu_init(&desc) != BMF_OK) bmf_panic("gpu test: null backend init failed");
    bmf_gpu_texture_desc td = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET, 8, 8, 0, "timing target" };
    return bmf_gpu_texture_create(&td);
}

static void gpu_test_timing_stop(void) {
    bmf_gpu_shutdown();
    bmf_gpu_test_timing_fake(0);
}

// One frame of `passes` passes on `target`.
static void gpu_test_timing_frame(bmf_gpu_texture target, i32 passes) {
    bmf_gpu_begin_frame();
    for (i32 p = 0; p < passes; p++) {
        bmf_gpu_pass_desc pass = { target, { 0 }, BMF_GPU_LOAD_CLEAR, { 0, 0, 0, 0 }, BMF_GPU_LOAD_CLEAR, 0, GPU_TEST_TIMING_LABELS[p] };
        bmf_gpu_begin_pass(&pass);
        bmf_gpu_end_pass();
    }
    bmf_gpu_end_frame();
}

// Checks a popped result against the fake clock: `passes` passes (the first 4 timed) with their
// labels and exact durations. Returns 1 when it matches.
static b32 gpu_test_timing_result_ok(const bmf_gpu_timing_frame* r, i32 passes, u64 frequency) {
    i32 timed = passes < BMF_GPU_TIMING_PASSES ? passes : BMF_GPU_TIMING_PASSES;
    if (r->invalid || r->pass_count != timed) return 0;
    for (i32 p = 0; p < timed; p++)
        if (!bmf_cstr_eq(r->labels[p], GPU_TEST_TIMING_LABELS[p]) || r->pass_ns[p] != gpu_test_timing_expected_ns(r->frame, p, frequency)) return 0;
    return 1;
}

static void test_gpu_timing_ring(bmf_test* t) {
    char message[256];

    // Without the fake, the null backend has no timing, and says why.
    gpu_test_init_null(0, 0);
    bmf_gpu_timing_info info = bmf_gpu_timing_get_info();
    bmf_check(t, !info.available && info.reason[0] != 0, __FILE__, __LINE__, "the null backend has no timing");
    bmf_gpu_shutdown();
    info = bmf_gpu_timing_get_info();
    bmf_check(t, !info.available && bmf_cstr_eq(info.reason, "the GPU is not running (no display)"), __FILE__, __LINE__, info.reason);

    // 1. Latency 2 at 10 MHz, 3 passes a frame, popped after every frame: each frame comes out
    // exactly 2 frames late, in order, with its own durations (ns = ticks * 100).
    bmf_gpu_texture target = gpu_test_timing_start(10000000ull, 2, 0, 0);
    info = bmf_gpu_timing_get_info();
    bmf_check(t, info.available && bmf_cstr_eq(info.adapter, "fake clock (tests)"), __FILE__, __LINE__, "the fake clock is on");
    u64 next = 1;
    b32 in_order = 1, values = 1, late_by_two = 1;
    for (i32 f = 1; f <= 100; f++) {
        gpu_test_timing_frame(target, 3);
        bmf_gpu_timing_frame r;
        while (bmf_gpu_timing_pop(&r)) {
            in_order = in_order && r.frame == next;
            values = values && gpu_test_timing_result_ok(&r, 3, 10000000ull);
            next = r.frame + 1;
        }
        late_by_two = late_by_two && next == (u64)(f >= 2 ? f - 1 : 1);   // frames up to f - 2 are out
    }
    bmf_check(t, in_order && values && late_by_two, __FILE__, __LINE__, "latency 2: in order, exact durations, 2 frames late");
    bmf_check_eq_i64(t, bmf_gpu_timing_pending(100), 2, __FILE__, __LINE__, "two frames in flight");
    bmf_check_eq_i64(t, bmf_gpu_timing_pending(98), 0, __FILE__, __LINE__, "none up to frame 98");
    bmf_check_eq_i64(t, bmf_gpu_timing_finish(100, 1000000000ll), 0, __FILE__, __LINE__, "finish reads the last two");
    bmf_gpu_timing_frame last[2];
    b32 got = bmf_gpu_timing_pop(&last[0]) && bmf_gpu_timing_pop(&last[1]) && !bmf_gpu_timing_pop(&last[1]);
    bmf_check(t, got && last[0].frame == 99 && last[1].frame == 100 && gpu_test_timing_result_ok(&last[1], 3, 10000000ull), __FILE__, __LINE__, "frames 99 and 100");
    info = bmf_gpu_timing_get_info();
    bmf_check(t, info.frames_timed == 100 && info.dropped == 0 && info.invalid == 0, __FILE__, __LINE__, "100 timed");
    // A frame without passes has no result and nothing in flight.
    bmf_gpu_begin_frame();
    bmf_gpu_end_frame();
    bmf_check(t, bmf_gpu_timing_pending(~0ull) == 0 && !bmf_gpu_timing_pop(&last[0]), __FILE__, __LINE__, "no passes, no result");
    gpu_test_timing_stop();

    // 2. Another frequency (3 MHz, not a divisor of 1e9: ns rounded down) and 5 passes a frame:
    // 4 are timed, the 5th is counted.
    target = gpu_test_timing_start(3000000ull, 0, 0, 0);
    values = 1;
    i32 results = 0;
    for (i32 f = 1; f <= 20; f++) {
        gpu_test_timing_frame(target, 5);
        bmf_gpu_timing_frame r;
        while (bmf_gpu_timing_pop(&r)) {
            values = values && r.frame == (u64)f && gpu_test_timing_result_ok(&r, 5, 3000000ull);
            results++;
        }
    }
    info = bmf_gpu_timing_get_info();
    bmf_fmt_buf(message, (i32)sizeof message, "3 MHz: %i results, untimed passes %lu, values %i", results, info.untimed_passes, values);
    bmf_check(t, values && results == 20 && info.untimed_passes == 20, __FILE__, __LINE__, message);
    gpu_test_timing_stop();

    // 3. Disjoint frames (every 7th, phase 3) come out marked invalid, in their place.
    target = gpu_test_timing_start(1000000000ull, 1, 7, 3);
    b32 marks = 1;
    i32 invalid = 0;
    next = 1;
    for (i32 f = 1; f <= 50; f++) {
        gpu_test_timing_frame(target, 2);
        bmf_gpu_timing_frame r;
        while (bmf_gpu_timing_pop(&r)) {
            b32 disjoint = r.frame % 7 == 3;
            marks = marks && r.frame == next && r.invalid == disjoint && (disjoint ? r.pass_count == 0 : gpu_test_timing_result_ok(&r, 2, 1000000000ull));
            invalid += r.invalid ? 1 : 0;
            next = r.frame + 1;
        }
    }
    info = bmf_gpu_timing_get_info();
    bmf_fmt_buf(message, (i32)sizeof message, "disjoint: marks %i, invalid %i (info %lu), timed %lu, last %lu", marks, invalid, info.invalid, info.frames_timed, next - 1);
    bmf_check(t, marks && invalid == 7 && info.invalid == 7 && info.frames_timed == 42, __FILE__, __LINE__, message);
    gpu_test_timing_stop();

    // 4. The ring: with results 63 frames late every frame is timed (a slot is free again just in
    // time); 64 frames late, a frame whose slot is still in flight is not timed (dropped) and the
    // older result is kept: frames 1-64 and 129-192 of 256 are timed.
    for (i32 latency = 63; latency <= 64; latency++) {
        target = gpu_test_timing_start(1000000000ull, latency, 0, 0);
        u64 timed_mask[4] = { 0, 0, 0, 0 };
        values = 1;
        next = 0;
        for (i32 f = 1; f <= 257; f++) {   // the last frame only lets the results of frame 192 (64) out
            if (f == 257) bmf_gpu_timing_finish(256, 1000000000ll);
            else gpu_test_timing_frame(target, 1);
            bmf_gpu_timing_frame r;
            while (bmf_gpu_timing_pop(&r)) {
                values = values && r.frame > next && gpu_test_timing_result_ok(&r, 1, 1000000000ull);
                next = r.frame;
                timed_mask[(r.frame - 1) / 64] |= 1ull << ((r.frame - 1) % 64);
            }
        }
        info = bmf_gpu_timing_get_info();
        b32 expected = latency == 63 ? (timed_mask[0] == ~0ull && timed_mask[1] == ~0ull && timed_mask[2] == ~0ull && timed_mask[3] == ~0ull && info.dropped == 0)
                                     : (timed_mask[0] == ~0ull && timed_mask[1] == 0 && timed_mask[2] == ~0ull && timed_mask[3] == 0 && info.dropped == 128);
        bmf_fmt_buf(message, (i32)sizeof message, "latency %i: timed %lx %lx %lx %lx, dropped %lu, values %i", latency, timed_mask[0], timed_mask[1],
                    timed_mask[2], timed_mask[3], info.dropped, values);
        bmf_check(t, expected && values && info.frames_timed + info.dropped == 256, __FILE__, __LINE__, message);
        gpu_test_timing_stop();
    }

    // 5. pending and finish up to a frame: results that never come back by themselves (latency
    // 1000) are read by finish, only up to the frame asked for.
    target = gpu_test_timing_start(1000000000ull, 1000, 0, 0);
    for (i32 f = 1; f <= 10; f++) gpu_test_timing_frame(target, 1);
    bmf_gpu_timing_frame r;
    bmf_check(t, !bmf_gpu_timing_pop(&r) && bmf_gpu_timing_pending(10) == 10 && bmf_gpu_timing_pending(4) == 4, __FILE__, __LINE__, "10 in flight");
    bmf_check_eq_i64(t, bmf_gpu_timing_finish(4, 1000000000ll), 0, __FILE__, __LINE__, "finish through frame 4");
    i32 popped = 0;
    while (bmf_gpu_timing_pop(&r)) popped += r.frame == (u64)(popped + 1) && gpu_test_timing_result_ok(&r, 1, 1000000000ull) ? 1 : 0;
    bmf_check(t, popped == 4 && bmf_gpu_timing_pending(10) == 6, __FILE__, __LINE__, "frames 1-4 out, 5-10 in flight");
    gpu_test_timing_stop();

    // 6. Results nobody popped are kept: 100 frames with results back at once but no pop, so the
    // ring holds frames 1-64 and frames 65-100 are dropped (an older result is never overwritten:
    // pop is in frame order and may legitimately wait behind an older frame).
    target = gpu_test_timing_start(1000000000ull, 0, 0, 0);
    for (i32 f = 1; f <= 100; f++) gpu_test_timing_frame(target, 1);
    popped = 0;
    values = 1;
    while (bmf_gpu_timing_pop(&r)) {
        values = values && r.frame == (u64)(popped + 1) && gpu_test_timing_result_ok(&r, 1, 1000000000ull);
        popped++;
    }
    info = bmf_gpu_timing_get_info();
    bmf_fmt_buf(message, (i32)sizeof message, "unpopped: %i popped (values %i), dropped %lu", popped, values, info.dropped);
    bmf_check(t, popped == 64 && values && info.dropped == 36, __FILE__, __LINE__, message);
    gpu_test_timing_stop();
}

// ---------------------------------------------------------------- Metal (task 3-43)
// gpu.metal_compile_options (every OS): the MTLCompileOptions every generated MSL library is
// compiled with keep fast math off and MSL 2.3 (D-14 as amended 2026-12-06; the parity tolerance
// assumes IEEE results): mathMode Safe and precise functions where the OS has them, else
// fastMathEnabled NO, set only where mathMode was not.
static void test_gpu_metal_compile_options(bmf_test* t) {
    i32 language = -1, math_mode = -1, functions = -1, fast_math = -1;
    for (i32 i = 0; i < GPU_METAL_COMPILE_OPTION_COUNT; i++) {
        const gpu_metal_compile_option* o = &GPU_METAL_COMPILE_OPTIONS[i];
        if (bmf_cstr_eq(o->setter, "setLanguageVersion:")) language = i;
        if (bmf_cstr_eq(o->setter, "setMathMode:")) math_mode = i;
        if (bmf_cstr_eq(o->setter, "setMathFloatingPointFunctions:")) functions = i;
        if (bmf_cstr_eq(o->setter, "setFastMathEnabled:")) fast_math = i;
        bmf_check(t, o->exclusive_with < i, __FILE__, __LINE__, "an exclusive entry names an earlier one");
    }
    bmf_check(t, language >= 0 && GPU_METAL_COMPILE_OPTIONS[language].value == 0x20003u && !GPU_METAL_COMPILE_OPTIONS[language].when_available,
              __FILE__, __LINE__, "MSL 2.3 (MTLLanguageVersion2_3 = 0x20003), always set");
    bmf_check(t, math_mode >= 0 && GPU_METAL_COMPILE_OPTIONS[math_mode].value == 0u && GPU_METAL_COMPILE_OPTIONS[math_mode].when_available,
              __FILE__, __LINE__, "mathMode = MTLMathModeSafe (0) where the OS has it");
    bmf_check(t, functions >= 0 && GPU_METAL_COMPILE_OPTIONS[functions].value == 1u && GPU_METAL_COMPILE_OPTIONS[functions].when_available,
              __FILE__, __LINE__, "mathFloatingPointFunctions = Precise (1) where the OS has it");
    bmf_check(t, fast_math >= 0 && GPU_METAL_COMPILE_OPTIONS[fast_math].value == 0u && GPU_METAL_COMPILE_OPTIONS[fast_math].exclusive_with == math_mode,
              __FILE__, __LINE__, "fastMathEnabled = NO, set where mathMode is not available");
}

#if BMF_GPU_HAS_METAL
// gpu.metal_clear_readback (a Mac): the device starts headless, a cleared render target reads
// back as the clear color (RGBA8: 0.25, 0.5, 0.75, 1 -> 64, 128, 191, 255 within one step). The
// drawing paths (pipelines from the generated MSL, draws, scissor, blending) are checked by the
// `.macos` golden shots (test --golden-macos).
static void test_gpu_metal_clear_readback(bmf_test* t) {
    bmf_gpu_desc desc;
    bmf_memset(&desc, 0, sizeof desc);
    desc.backend = BMF_GPU_BACKEND_METAL;
    desc.timing = 1;
    if (bmf_gpu_init(&desc) != BMF_OK) { bmf_check(t, 0, __FILE__, __LINE__, bmf_gpu_unavailable_reason()); return; }
    bmf_test_note(t, bmf_gpu_adapter_name());
    bmf_gpu_texture_desc target;
    bmf_memset(&target, 0, sizeof target);
    target.format = BMF_GPU_FORMAT_RGBA8_UNORM;
    target.usage = BMF_GPU_TEXTURE_RENDER_TARGET | BMF_GPU_TEXTURE_COPY_SRC;
    target.width = 8;
    target.height = 4;
    target.label = "metal test target";
    bmf_gpu_texture texture = bmf_gpu_texture_create(&target);
    bmf_gpu_begin_frame();
    bmf_gpu_pass_desc pass;
    bmf_memset(&pass, 0, sizeof pass);
    pass.color = texture;
    pass.color_load = BMF_GPU_LOAD_CLEAR;
    pass.clear_color = (bmf_v4){ 0.25f, 0.5f, 0.75f, 1.0f };
    pass.label = "metal test clear";
    bmf_gpu_begin_pass(&pass);
    bmf_gpu_end_pass();
    bmf_gpu_end_frame();
    static u8 pixels[8 * 4 * 4];
    bmf_check(t, bmf_gpu_texture_read_begin(texture) == BMF_OK, __FILE__, __LINE__, "read begins");
    bmf_check(t, bmf_gpu_texture_read_end(pixels, (i64)sizeof pixels) == BMF_OK, __FILE__, __LINE__, "read ends");
    b32 all = 1;
    for (i32 i = 0; i < 8 * 4; i++) {
        const u8* p = pixels + i * 4;
        all &= p[0] >= 63 && p[0] <= 65 && p[1] >= 127 && p[1] <= 129 && p[2] >= 190 && p[2] <= 192 && p[3] == 255;
    }
    char message[128];
    bmf_fmt_buf(message, (i32)sizeof message, "every pixel is the clear color (first %u,%u,%u,%u)", (u32)pixels[0], (u32)pixels[1], (u32)pixels[2], (u32)pixels[3]);
    bmf_check(t, all, __FILE__, __LINE__, message);
    bmf_gpu_texture_destroy(texture);
    bmf_gpu_shutdown();
}
#endif
