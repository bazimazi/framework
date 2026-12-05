// test_webgpu.c: the WebGPU backend's images (task 1B-42). The `webgpu` host check of `build test`
// (build.c, WEBGPU_SCENES) renders each scene from the same protocol script natively (WARP) and
// in headless Edge (WebGPU on SwiftShader) into out/test/webgpu/<name>.native.png and .web.png.
// webgpu.goldens compares each web image with its per-backend golden tests/golden/webgpu/webgpu.<name>.png
// (A-08, the normal golden tolerance; --update-golden webgpu[.<name>] records them) and with the native image
// at the looser cross-backend parity tolerance (shader parity: the same SDF math on both backends).

enum {
    WEBGPU_TEST_PARITY_TOLERANCE = 16,   // per channel: bilinear filtering precision differs (sprites: up to 10 measured)
};
static const f64 WEBGPU_TEST_PARITY_MAX_FRACTION = 0.005;

static const char* const webgpu_test_scenes[] = { "hello", "physics_falling", "physics_stack", "physics_joints", "sprites10k", "clip", "text" };

// Reads out/test/webgpu/<name>.<kind>.png into `out` (RGBA). Returns 0 when it is missing or not ours.
static b32 webgpu_test_load(const char* name, const char* kind, bmf_arena* arena, u8* out, i64 capacity, i32* width, i32* height) {
    char path[512];
    bmf_fmt_buf(path, (i32)sizeof path, "%s/out/test/webgpu/%s.%s.png", golden_root_dir, name, kind);
    bmf_str file;
    if (bmf_platform_file_read(path, arena, &file) != BMF_OK) return 0;
    return golden_png_read(file.ptr, file.len, out, capacity, width, height);
}

// ---------------------------------------------------------------- webgpu.goldens
static void test_webgpu_goldens(bmf_test* t) {
    golden_init();
    static u8 web[1024 * 1024 * 4], native[1024 * 1024 * 4];
    i64 mark = bmf_arena_mark(&golden_arena);
    char note[1024];
    i32 used = 0;
    for (i32 i = 0; i < (i32)(sizeof webgpu_test_scenes / sizeof webgpu_test_scenes[0]); i++) {
        const char* name = webgpu_test_scenes[i];
        i32 w = 0, h = 0, nw = 0, nh = 0;
        b32 have_web = webgpu_test_load(name, "web", &golden_arena, web, (i64)sizeof web, &w, &h);
        b32 have_native = webgpu_test_load(name, "native", &golden_arena, native, (i64)sizeof native, &nw, &nh);
        char message[256];
        bmf_fmt_buf(message, (i32)sizeof message, "%s: out/test/webgpu/%s.web.png and .native.png come from the webgpu host check of build test", name, name);
        bmf_check(t, have_web && have_native && w == nw && h == nh, __FILE__, __LINE__, message);
        if (!have_web || !have_native || w != nw || h != nh) continue;
        char golden_name[96];
        bmf_fmt_buf(golden_name, (i32)sizeof golden_name, "webgpu.%s", name);
        test_golden_image_backend(t, "webgpu", golden_name, web, w, h);
        bmf_image_diff_result parity = bmf_image_diff(web, native, w, h, WEBGPU_TEST_PARITY_TOLERANCE, 0);
        bmf_image_diff_result exact = bmf_image_diff(web, native, w, h, 0, 0);
        bmf_fmt_buf(message, (i32)sizeof message, "%s: %li pixels differ from WARP by more than %i (at most %f%%); largest channel difference %i",
                    name, parity.differing, (i32)WEBGPU_TEST_PARITY_TOLERANCE, WEBGPU_TEST_PARITY_MAX_FRACTION * 100.0, parity.max_channel_diff);
        bmf_check(t, parity.differing_fraction <= WEBGPU_TEST_PARITY_MAX_FRACTION, __FILE__, __LINE__, message);
        used += bmf_fmt_buf(note + used, (i32)sizeof note - used, "%s%s: max %i, %li px differ", used ? "; " : "", name, exact.max_channel_diff, exact.differing);
    }
    bmf_test_note(t, note);
    bmf_arena_pop_to(&golden_arena, mark);
}
