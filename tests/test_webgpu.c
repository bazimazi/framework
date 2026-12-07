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

static const char* const webgpu_test_scenes[] = { "hello", "physics_falling", "physics_stack", "physics_joints", "sprites10k", "clip", "text", "infinitebounce", "target" };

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
    char note[4096];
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

// ---------------------------------------------------------------- vulkan.goldens (tasks 3-13, 3-27)
// Two host checks of `build test` feed it (build.c, after `webgpu`):
// - `vulkan` renders the scenes natively with `--gpu vulkan --headless --hardware-gpu` (win64
//   debug: the Intel driver here) into out/test/webgpu/<name>.vulkan.png;
// - `linux_vulkan` renders them on Linux in WSL with Vulkan on lavapipe (`--headless --gpu
//   vulkan`) into <name>.lavapipe.png, and hello's scene in a window under WSLg, read from the
//   presented frame, into hello.x11.png and hello.wayland.png.
// A-19: the stored Vulkan set is lavapipe's, tests/golden/vulkan/vulkan.<name>.png (the normal
// golden tolerance; `build test vulkan.goldens --update-golden vulkan` records it). Each lavapipe
// image must also be within the cross-backend parity tolerance (16 per channel on at most 0.5 %
// of pixels) of WARP's (<name>.native.png, from the `webgpu` check); each windowed image within
// it of the headless lavapipe image; each Windows Vulkan image within it of WARP's and of the
// stored lavapipe set. The note sums each comparison kind over the scenes: the largest channel
// difference, the pixels that differ at all and those beyond 16. A check that could not run here
// writes out/test/webgpu/vulkan.skipped, lavapipe.skipped or window.skipped with the reason, and
// this test notes it (D-04: loud, never silent).

typedef struct vulkan_test_sum { i32 images; i32 max_channel_diff; i64 differing; i64 beyond; } vulkan_test_sum;

// Checks the parity rule for one pair of images and adds the pair to `sum`.
static void vulkan_test_parity(bmf_test* t, const char* label, const u8* image, const u8* reference, i32 w, i32 h, vulkan_test_sum* sum) {
    bmf_image_diff_result parity = bmf_image_diff(image, reference, w, h, WEBGPU_TEST_PARITY_TOLERANCE, 0);
    bmf_image_diff_result exact = bmf_image_diff(image, reference, w, h, 0, 0);
    char message[300];
    bmf_fmt_buf(message, (i32)sizeof message, "%s: %li pixels differ by more than %i (at most %f%%); largest channel difference %i",
                label, parity.differing, (i32)WEBGPU_TEST_PARITY_TOLERANCE, WEBGPU_TEST_PARITY_MAX_FRACTION * 100.0, parity.max_channel_diff);
    bmf_check(t, parity.differing_fraction <= WEBGPU_TEST_PARITY_MAX_FRACTION, __FILE__, __LINE__, message);
    sum->images++;
    if (exact.max_channel_diff > sum->max_channel_diff) sum->max_channel_diff = exact.max_channel_diff;
    sum->differing += exact.differing;
    sum->beyond += parity.differing;
}

// The first line of out/test/webgpu/<kind>.skipped (why a host check did not run here), or 0 when
// the file is absent.
static const char* vulkan_test_skipped(const char* kind, char* out, i32 capacity) {
    char path[512];
    bmf_fmt_buf(path, (i32)sizeof path, "%s/out/test/webgpu/%s.skipped", golden_root_dir, kind);
    bmf_str text;
    if (bmf_platform_file_read(path, &golden_arena, &text) != BMF_OK) return 0;
    i32 n = 0;
    while (n < (i32)text.len && n < capacity - 1 && text.ptr[n] != '\n') { out[n] = (char)text.ptr[n]; n++; }
    out[n] = 0;
    return out;
}

static void test_vulkan_goldens(bmf_test* t) {
    golden_init();
    static u8 image[1024 * 1024 * 4], native[1024 * 1024 * 4], lavapipe[1024 * 1024 * 4];
    i64 mark = bmf_arena_mark(&golden_arena);
    char hardware_why[160], lavapipe_why[160], window_why[160];
    const char* hardware_skipped = vulkan_test_skipped("vulkan", hardware_why, (i32)sizeof hardware_why);
    const char* lavapipe_skipped = vulkan_test_skipped("lavapipe", lavapipe_why, (i32)sizeof lavapipe_why);
    const char* window_skipped = vulkan_test_skipped("window", window_why, (i32)sizeof window_why);
    vulkan_test_sum lavapipe_warp = { 0, 0, 0, 0 }, window_headless = { 0, 0, 0, 0 }, hardware_warp = { 0, 0, 0, 0 }, hardware_lavapipe = { 0, 0, 0, 0 };
    for (i32 i = 0; i < (i32)(sizeof webgpu_test_scenes / sizeof webgpu_test_scenes[0]); i++) {
        const char* name = webgpu_test_scenes[i];
        i32 nw = 0, nh = 0, w = 0, h = 0;
        b32 have_native = webgpu_test_load(name, "native", &golden_arena, native, (i64)sizeof native, &nw, &nh);
        char message[300], label[96], golden_name[96], golden_path[600], out_stem[600];
        bmf_fmt_buf(message, (i32)sizeof message, "%s: out/test/webgpu/%s.native.png comes from the webgpu host check of build test", name, name);
        bmf_check(t, have_native, __FILE__, __LINE__, message);
        if (!have_native) continue;
        bmf_fmt_buf(golden_name, (i32)sizeof golden_name, "vulkan.%s", name);
        bmf_fmt_buf(golden_path, (i32)sizeof golden_path, "%s/tests/golden/vulkan/%s.png", golden_root_dir, golden_name);

        // lavapipe in WSL (3-27): the stored set, WARP at parity, the windowed frames at parity.
        b32 have_lavapipe = 0;
        if (!lavapipe_skipped) {
            have_lavapipe = webgpu_test_load(name, "lavapipe", &golden_arena, lavapipe, (i64)sizeof lavapipe, &w, &h) && w == nw && h == nh;
            bmf_fmt_buf(message, (i32)sizeof message, "%s: out/test/webgpu/%s.lavapipe.png comes from the linux_vulkan host check of build test", name, name);
            bmf_check(t, have_lavapipe, __FILE__, __LINE__, message);
        }
        if (have_lavapipe) {
            test_golden_image_backend(t, "vulkan", golden_name, lavapipe, w, h);
            bmf_fmt_buf(label, (i32)sizeof label, "%s lavapipe vs WARP", name);
            vulkan_test_parity(t, label, lavapipe, native, w, h, &lavapipe_warp);
            static const char* const windows[2] = { "x11", "wayland" };
            for (i32 k = 0; k < 2 && bmf_cstr_eq(name, "hello") && !window_skipped; k++) {
                i32 ww = 0, wh = 0;
                b32 have_window = webgpu_test_load(name, windows[k], &golden_arena, image, (i64)sizeof image, &ww, &wh) && ww == w && wh == h;
                bmf_fmt_buf(message, (i32)sizeof message, "%s: out/test/webgpu/%s.%s.png (the presented frame) comes from the linux_vulkan host check",
                            name, name, windows[k]);
                bmf_check(t, have_window, __FILE__, __LINE__, message);
                if (!have_window) continue;
                bmf_fmt_buf(label, (i32)sizeof label, "%s %s window (the presented frame) vs headless", name, windows[k]);
                vulkan_test_parity(t, label, image, lavapipe, w, h, &window_headless);
            }
        }

        // The Windows device (3-13): WARP at parity, and the stored lavapipe set at parity (A-19).
        if (hardware_skipped) continue;
        b32 have_vulkan = webgpu_test_load(name, "vulkan", &golden_arena, image, (i64)sizeof image, &w, &h) && w == nw && h == nh;
        bmf_fmt_buf(message, (i32)sizeof message, "%s: out/test/webgpu/%s.vulkan.png comes from the vulkan host check of build test", name, name);
        bmf_check(t, have_vulkan, __FILE__, __LINE__, message);
        if (!have_vulkan) continue;
        bmf_fmt_buf(label, (i32)sizeof label, "%s Windows Vulkan vs WARP", name);
        vulkan_test_parity(t, label, image, native, w, h, &hardware_warp);
        i32 max_diff = -1;
        i64 over = 0;
        bmf_fmt_buf(out_stem, (i32)sizeof out_stem, "%s/out/test/golden/%s.windows_vulkan", golden_root_dir, golden_name);
        b32 parity_ok = golden_compare_image_within(golden_path, image, w, h, out_stem, message, (i32)sizeof message, &max_diff, &over,
                                                    (i32)WEBGPU_TEST_PARITY_TOLERANCE, WEBGPU_TEST_PARITY_MAX_FRACTION);
        bmf_check(t, parity_ok || golden_update_matches(golden_name), __FILE__, __LINE__, message);
        hardware_lavapipe.images++;
        if (max_diff > hardware_lavapipe.max_channel_diff) hardware_lavapipe.max_channel_diff = max_diff;
        hardware_lavapipe.beyond += over;
    }
    char note[512];
    i32 used = 0;
    if (lavapipe_skipped) used += bmf_fmt_buf(note + used, (i32)sizeof note - used, "lavapipe skipped: %s; ", lavapipe_skipped);
    else used += bmf_fmt_buf(note + used, (i32)sizeof note - used, "lavapipe vs WARP: %i images, max %i, %li px differ, %li beyond 16; ",
                             lavapipe_warp.images, lavapipe_warp.max_channel_diff, lavapipe_warp.differing, lavapipe_warp.beyond);
    if (window_skipped) used += bmf_fmt_buf(note + used, (i32)sizeof note - used, "windows skipped: %s; ", window_skipped);
    else if (!lavapipe_skipped)
        used += bmf_fmt_buf(note + used, (i32)sizeof note - used, "presented frame vs headless (x11, wayland): %i images, max %i, %li px differ; ",
                            window_headless.images, window_headless.max_channel_diff, window_headless.differing);
    if (hardware_skipped) bmf_fmt_buf(note + used, (i32)sizeof note - used, "Windows Vulkan skipped: %s", hardware_skipped);
    else bmf_fmt_buf(note + used, (i32)sizeof note - used, "Windows Vulkan vs WARP: %i images, max %i, %li px differ, %li beyond 16; vs the stored lavapipe set: max %i, %li beyond 16",
                     hardware_warp.images, hardware_warp.max_channel_diff, hardware_warp.differing, hardware_warp.beyond,
                     hardware_lavapipe.max_channel_diff, hardware_lavapipe.beyond);
    bmf_test_note(t, note);
    bmf_arena_pop_to(&golden_arena, mark);
}
