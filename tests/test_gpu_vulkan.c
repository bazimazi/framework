// Tests for the Vulkan backend (M20; task 3-11: instance, device, memory, offscreen target, clears,
// readback). win64 debug and agent builds (A-15) and Linux (task 3-27: on lavapipe in WSL; the Win32
// swapchain test is Windows only, Linux has gpu.vulkan_linux_surface); Android (3-33): headless only
// in the test runner (no activity, no window); the surface lifecycle code Android needs (a window
// destroyed and made again, SURFACE_LOST, the RGBA format, the identity pre-transform) runs on a
// Win32 window in gpu.vulkan_surface_lifecycle.
// The tests ask for the Khronos validation layer
// (debug_layer); when it is not installed they run without it (A-18) and the init test says so.
// Reuses gpu_d3d11_test_fill and gpu_d3d11_test_compare (test_gpu_d3d11.c, backend-independent).
#if !BMF_OS_WINDOWS
// Linux (task 3-27): the tests run on the devices the loader lists (lavapipe in WSL). The
// backend-independent helpers of test_gpu_d3d11.c (Windows only), the same code.
static void gpu_d3d11_test_compare(bmf_test* t, const u8* actual, const u8* expected, i32 width, i32 height, i32 tolerance,
                                   const char* what, i32 line) {
    i32 bad = 0;
    i32 first = -1;
    for (i32 i = 0; i < width * height * 4; i++) {
        i32 difference = (i32)actual[i] - (i32)expected[i];
        if (difference > tolerance || difference < -tolerance) {
            if (first < 0) first = i;
            bad++;
        }
    }
    if (bad) {
        char note[300];
        i32 pixel = first / 4;
        bmf_fmt_buf(note, (i32)sizeof note, "%s: %i bad channels; first at (%i,%i): got %i,%i,%i,%i expected %i,%i,%i,%i", what, bad, pixel % width,
                    pixel / width, actual[pixel * 4], actual[pixel * 4 + 1], actual[pixel * 4 + 2], actual[pixel * 4 + 3], expected[pixel * 4],
                    expected[pixel * 4 + 1], expected[pixel * 4 + 2], expected[pixel * 4 + 3]);
        bmf_test_note(t, note);
    }
    bmf_check_eq_i64(t, bad, 0, __FILE__, line, what);
}

static void gpu_d3d11_test_fill(u8* image, i32 width, i32 height, u8 r, u8 g, u8 b, u8 a) {
    for (i32 i = 0; i < width * height; i++) {
        image[i * 4 + 0] = r;
        image[i * 4 + 1] = g;
        image[i * 4 + 2] = b;
        image[i * 4 + 3] = a;
    }
}
#endif

// Starts the Vulkan backend headless: `software` prefers a CPU device (none is registered on a
// plain Windows machine: then the hardware one starts). Stops the test process when Vulkan cannot
// start (every caller needs it).
static void gpu_vulkan_test_init(bmf_test* t, b32 software) {
    bmf_gpu_desc desc;
    bmf_memset(&desc, 0, sizeof desc);
    desc.backend = BMF_GPU_BACKEND_VULKAN;
    desc.software = software;
    desc.debug_layer = 1;
    bmf_err err = bmf_gpu_init(&desc);
    bmf_check_eq_i64(t, err, BMF_OK, __FILE__, __LINE__, bmf_gpu_unavailable_reason());
    if (err != BMF_OK) bmf_panic("gpu vulkan test: Vulkan init failed (bmf_gpu_unavailable_reason in the check above)");
}

static const u8* gpu_vulkan_test_read(bmf_test* t, bmf_gpu_texture texture, i64 capacity) {
    static u8 pixels[2200 * 1100 * 4];
    BMF_ASSERT(capacity <= (i64)sizeof pixels);
    bmf_check_eq_i64(t, bmf_gpu_texture_read_begin(texture), BMF_OK, __FILE__, __LINE__, "read_begin");
    bmf_check_eq_i64(t, bmf_gpu_texture_read_end(pixels, capacity), BMF_OK, __FILE__, __LINE__, "read_end finishes at once on Vulkan");
    return pixels;
}

// One frame with one pass that clears (or keeps) `target`.
static void gpu_vulkan_test_clear(bmf_gpu_texture target, bmf_gpu_load load, bmf_v4 color) {
    bmf_gpu_begin_frame();
    bmf_gpu_pass_desc pass;
    bmf_memset(&pass, 0, sizeof pass);
    pass.color = target;
    pass.color_load = load;
    pass.clear_color = color;
    pass.label = "vulkan test clear";
    bmf_gpu_begin_pass(&pass);
    bmf_gpu_end_pass();
    bmf_gpu_end_frame();
}

// ---------------------------------------------------------------- gpu.vulkan_init
// Instance and device on this machine, with a software and a hardware request; the three memory
// blocks with host-visible coherent ring and staging memory; frames without passes; shutdown and
// a second init. The note records the device, the init times and the memory types.
static void test_gpu_vulkan_init(bmf_test* t) {
    gpu_vulkan_test_init(t, 1);
    bmf_check(t, bmf_gpu_backend_active() == BMF_GPU_BACKEND_VULKAN, __FILE__, __LINE__, "backend is Vulkan");
    bmf_check(t, gpu_vulkan.properties.apiVersion >= (u32)VK_API_VERSION_1_1, __FILE__, __LINE__, "a Vulkan 1.1 device");
    bmf_check(t, bmf_gpu_adapter_name()[0] != 0, __FILE__, __LINE__, "adapter name");
    bmf_check(t, bmf_gpu_adapter_software() == (gpu_vulkan.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU), __FILE__, __LINE__,
              "software = a CPU device");
    VkMemoryPropertyFlags host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    bmf_check(t, (gpu_vulkan.ring_block.properties & host) == host && gpu_vulkan.ring_block.mapped != 0, __FILE__, __LINE__, "ring: host-visible coherent, mapped");
    bmf_check(t, (gpu_vulkan.staging_block.properties & host) == host && gpu_vulkan.staging_block.mapped != 0, __FILE__, __LINE__,
              "staging: host-visible coherent, mapped");
    bmf_check(t, gpu_vulkan.device_block.size == 64 << 20 && gpu_vulkan.ring_block.size == 16 << 20 && gpu_vulkan.staging_block.size == 16 << 20,
              __FILE__, __LINE__, "block budgets 64 / 16 / 16 MiB");
    bmf_check(t, bmf_gpu_surface().id == 0 && bmf_gpu_begin_frame() == 0, __FILE__, __LINE__, "headless: no surface to present");
    bmf_gpu_end_frame();
    for (i32 i = 0; i < 5; i++) {
        bmf_gpu_begin_frame();
        bmf_gpu_end_frame();
    }
    bmf_check_eq_u64(t, bmf_gpu_get_stats().frames, 6, __FILE__, __LINE__, "six frames");
    bmf_check_eq_u64(t, gpu_vulkan.submitted_serial, 6, __FILE__, __LINE__, "one submit per frame");
    bmf_check_eq_u64(t, gpu_vulkan.completed_serial, 4, __FILE__, __LINE__, "frame 6 began after frame 4 was done: one frame in flight while the next records");
    char software_note[160];
    bmf_fmt_buf(software_note, (i32)sizeof software_note, "software request: '%s' (%s)", bmf_gpu_adapter_name(),
                bmf_gpu_adapter_software() ? "cpu" : "hardware: no CPU device registered");
    bmf_gpu_shutdown();

    gpu_vulkan_test_init(t, 0);
    const VkPhysicalDeviceProperties* p = &gpu_vulkan.properties;
    char note[900];
    bmf_fmt_buf(note, (i32)sizeof note,
                "%s; hardware request: '%s' type %u, Vulkan %u.%u.%u, instance %li us, device %li us, memory %li us; memory types (flags): "
                "device-local %u (0x%x), ring %u (0x%x), staging %u (0x%x); bufferImageGranularity %li, minUniformBufferOffsetAlignment %li; "
                "validation layer %s",
                software_note, bmf_gpu_adapter_name(), p->deviceType, p->apiVersion >> 22, (p->apiVersion >> 12) & 0x3FFu, p->apiVersion & 0xFFFu,
                gpu_vulkan.instance_ns / 1000, gpu_vulkan.device_ns / 1000, gpu_vulkan.memory_ns / 1000, gpu_vulkan.device_block.memory_type,
                gpu_vulkan.device_block.properties, gpu_vulkan.ring_block.memory_type, gpu_vulkan.ring_block.properties,
                gpu_vulkan.staging_block.memory_type, gpu_vulkan.staging_block.properties, (i64)p->limits.bufferImageGranularity,
                (i64)p->limits.minUniformBufferOffsetAlignment, gpu_vulkan.validation ? "on" : "not installed (A-18: optional)");
    bmf_test_note(t, note);
    bmf_check(t, p->limits.minUniformBufferOffsetAlignment <= BMF_GPU_UNIFORM_OFFSET_ALIGNMENT, __FILE__, __LINE__,
              "uniform offsets of 256 bytes are aligned (3-12)");
    bmf_gpu_shutdown();
    bmf_check(t, gpu_vulkan.device == 0 && gpu_vulkan.instance == 0, __FILE__, __LINE__, "shutdown releases the device and the instance");
}

// ---------------------------------------------------------------- gpu.vulkan_memory_blocks
// The suballocator alone, on a block without device memory: first fit with alignment, gaps
// reused after a free, the used and peak counters, and the block's granularity.
static void test_gpu_vulkan_memory_blocks(bmf_test* t) {
    static gpu_vulkan_block block;
    bmf_memset(&block, 0, sizeof block);
    block.name = "test";
    block.size = 4096;
    block.granularity = 64;
    block.memory_type = 3;
    VkMemoryRequirements small = { 100, 16, 1u << 3 };
    VkMemoryRequirements big = { 1000, 256, 0xFFu };
    i64 a = gpu_vulkan_block_alloc(&block, small, "a");
    i64 b = gpu_vulkan_block_alloc(&block, big, "b");
    i64 c = gpu_vulkan_block_alloc(&block, small, "c");
    bmf_check(t, a == 0 && b == 256 && c == 128, __FILE__, __LINE__, "0, then 256 (alignment 256), then c in the gap between them (granularity 64)");
    bmf_check(t, block.count == 3 && block.used == 1200 && block.peak == 1200, __FILE__, __LINE__, "three live, 1200 bytes");
    gpu_vulkan_block_free(&block, b);
    i64 d = gpu_vulkan_block_alloc(&block, small, "d");
    bmf_check(t, d == 256, __FILE__, __LINE__, "after a free, d takes the first gap that fits (after c, 64-aligned)");
    i64 e = gpu_vulkan_block_alloc(&block, big, "e");
    bmf_check(t, e == 512, __FILE__, __LINE__, "e after d, 256-aligned");
    bmf_check(t, block.count == 4 && block.used == 1300 && block.peak == 1300, __FILE__, __LINE__, "four live, peak 1300");
    gpu_vulkan_block_free(&block, a);
    gpu_vulkan_block_free(&block, c);
    gpu_vulkan_block_free(&block, d);
    gpu_vulkan_block_free(&block, e);
    bmf_check(t, block.count == 0 && block.used == 0, __FILE__, __LINE__, "empty again");
    VkMemoryRequirements whole = { 4096, 1, 1u << 3 };
    bmf_check_eq_i64(t, gpu_vulkan_block_alloc(&block, whole, "whole"), 0, __FILE__, __LINE__, "the whole block fits exactly");
}

// Expected crash: the device-local budget (64 MiB, D-16) cannot hold three 4096 x 2048 RGBA8
// targets (32 MiB of pixels each, plus the driver's padding): the panic names the budget.
static void test_gpu_vulkan_budget_panics(bmf_test* t) {
    gpu_vulkan_test_init(t, 0);
    bmf_gpu_texture_desc desc = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET, 4096, 2048, 0, "32 MiB" };
    bmf_gpu_texture_create(&desc);
    bmf_gpu_texture_create(&desc);   // the second one already panics where the driver pads each image
    bmf_gpu_texture_create(&desc);   // panics: "bmf_gpu: Vulkan memory budget 'device-local' (64 MiB, fixed: D-16) exhausted: ..."
    bmf_gpu_shutdown();
}

// ---------------------------------------------------------------- gpu.vulkan_clear
// Exact bytes for clears of RGBA8 UNORM, BGRA8 UNORM (read as RGBA) and RGBA8 sRGB (the linear
// clear color encoded: 0.5 -> 188, alpha linear), and readback rows: odd sizes (tight rows), a
// target read in several staging bands, a read inside a frame, a LOAD pass keeping the contents,
// and two targets cleared in the same frame. On the device a hardware request gets (the UHD 770
// here) and, when a browser ships one, on SwiftShader's Vulkan ICD (A-18) through VK_DRIVER_FILES.
static i32 gpu_vulkan_test_clears(bmf_test* t, const char* device) {
    static u8 expected[2200 * 1100 * 4];
    char what[200];
    bmf_v4 color = { 51.0f / 255.0f, 102.0f / 255.0f, 153.0f / 255.0f, 204.0f / 255.0f };
    bmf_gpu_format formats[2] = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_FORMAT_BGRA8_UNORM };
    for (i32 f = 0; f < 2; f++) {
        bmf_gpu_texture_desc target_desc = { formats[f], BMF_GPU_TEXTURE_RENDER_TARGET | BMF_GPU_TEXTURE_COPY_SRC, 64, 32, 0, "clear target" };
        bmf_gpu_texture target = bmf_gpu_texture_create(&target_desc);
        gpu_vulkan_test_clear(target, BMF_GPU_LOAD_CLEAR, color);
        gpu_d3d11_test_fill(expected, 64, 32, 51, 102, 153, 204);
        bmf_fmt_buf(what, (i32)sizeof what, "%s: %s clear", device, f == 0 ? "rgba8" : "bgra8 (read as rgba)");
        gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, target, 64 * 32 * 4), expected, 64, 32, 0, what, __LINE__);
        // A LOAD pass keeps the contents; a second CLEAR replaces them.
        gpu_vulkan_test_clear(target, BMF_GPU_LOAD_KEEP, (bmf_v4){ 1.0f, 1.0f, 1.0f, 1.0f });
        bmf_fmt_buf(what, (i32)sizeof what, "%s: %s kept by a LOAD pass", device, f == 0 ? "rgba8" : "bgra8");
        gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, target, 64 * 32 * 4), expected, 64, 32, 0, what, __LINE__);
        gpu_vulkan_test_clear(target, BMF_GPU_LOAD_CLEAR, (bmf_v4){ 1.0f, 0.0f, 0.0f, 1.0f });
        gpu_d3d11_test_fill(expected, 64, 32, 255, 0, 0, 255);
        bmf_fmt_buf(what, (i32)sizeof what, "%s: %s cleared again", device, f == 0 ? "rgba8" : "bgra8");
        gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, target, 64 * 32 * 4), expected, 64, 32, 0, what, __LINE__);
        bmf_gpu_texture_destroy(target);
    }

    // sRGB: the clear color is linear and encoded like rendered output; alpha stays linear. The
    // linear values encode to whole numbers (188.000003, 63.999999, 10.0000002: the third on the
    // linear segment), so any conforming rounding gives exactly these bytes. Linear 0.5 encodes to
    // 187.516: WARP and SwiftShader round it to 188, the Intel driver to 187 (both within Vulkan's
    // sRGB conversion tolerance), so it is only checked to be one of the two (and reported).
    bmf_gpu_texture_desc srgb_desc = { BMF_GPU_FORMAT_RGBA8_UNORM_SRGB, BMF_GPU_TEXTURE_RENDER_TARGET | BMF_GPU_TEXTURE_COPY_SRC, 8, 8, 0, "srgb" };
    bmf_gpu_texture srgb = bmf_gpu_texture_create(&srgb_desc);
    gpu_vulkan_test_clear(srgb, BMF_GPU_LOAD_CLEAR, (bmf_v4){ 0.50288646f, 0.051269457f, 0.0030352699f, 0.6f });
    gpu_d3d11_test_fill(expected, 8, 8, 188, 64, 10, 153);
    bmf_fmt_buf(what, (i32)sizeof what, "%s: srgb clear encodes", device);
    gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, srgb, 8 * 8 * 4), expected, 8, 8, 0, what, __LINE__);
    gpu_vulkan_test_clear(srgb, BMF_GPU_LOAD_CLEAR, (bmf_v4){ 0.5f, 0.0f, 1.0f, 0.6f });
    i32 half = gpu_vulkan_test_read(t, srgb, 8 * 8 * 4)[0];
    bmf_fmt_buf(what, (i32)sizeof what, "%s: srgb linear 0.5 encodes to 187 or 188 (187.516)", device);
    bmf_check(t, half == 187 || half == 188, __FILE__, __LINE__, what);
    bmf_gpu_texture_destroy(srgb);

    // Rows: an odd size (7 x 5: 28-byte rows, tightly packed), two targets in one frame, and a read
    // inside a frame (it submits the frame's commands so far; the frame then goes on).
    bmf_gpu_texture_desc odd_desc = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET | BMF_GPU_TEXTURE_COPY_SRC, 7, 5, 0, "odd" };
    bmf_gpu_texture odd = bmf_gpu_texture_create(&odd_desc);
    bmf_gpu_texture other = bmf_gpu_texture_create(&odd_desc);
    bmf_gpu_begin_frame();
    bmf_gpu_pass_desc pass;
    bmf_memset(&pass, 0, sizeof pass);
    pass.color = odd;
    pass.color_load = BMF_GPU_LOAD_CLEAR;
    pass.clear_color = (bmf_v4){ 0.0f, 1.0f, 0.0f, 1.0f };
    bmf_gpu_begin_pass(&pass);
    bmf_gpu_end_pass();
    gpu_d3d11_test_fill(expected, 7, 5, 0, 255, 0, 255);
    bmf_fmt_buf(what, (i32)sizeof what, "%s: 7 x 5 read inside the frame", device);
    gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, odd, 7 * 5 * 4), expected, 7, 5, 0, what, __LINE__);
    pass.color = other;
    pass.clear_color = (bmf_v4){ 0.0f, 0.0f, 1.0f, 0.0f };
    bmf_gpu_begin_pass(&pass);
    bmf_gpu_end_pass();
    bmf_gpu_end_frame();
    gpu_d3d11_test_fill(expected, 7, 5, 0, 0, 255, 0);
    bmf_fmt_buf(what, (i32)sizeof what, "%s: the second target of the frame", device);
    gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, other, 7 * 5 * 4), expected, 7, 5, 0, what, __LINE__);
    gpu_d3d11_test_fill(expected, 7, 5, 0, 255, 0, 255);
    bmf_fmt_buf(what, (i32)sizeof what, "%s: the first target is unchanged", device);
    gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, odd, 7 * 5 * 4), expected, 7, 5, 0, what, __LINE__);
    bmf_gpu_texture_destroy(odd);
    bmf_gpu_texture_destroy(other);

    // Bands: 2100 x 1000 RGBA8 is 8.4 MB, more than one 8 MiB staging band (998 rows), so the
    // readback copies two bands and every row lands at its place.
    bmf_gpu_texture_desc large_desc = { BMF_GPU_FORMAT_BGRA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET | BMF_GPU_TEXTURE_COPY_SRC, 2100, 1000, 0, "large" };
    bmf_gpu_texture large = bmf_gpu_texture_create(&large_desc);
    gpu_vulkan_test_clear(large, BMF_GPU_LOAD_CLEAR, (bmf_v4){ 1.0f, 128.0f / 255.0f, 0.0f, 1.0f });
    u64 serial_before = gpu_vulkan.submitted_serial;
    gpu_d3d11_test_fill(expected, 2100, 1000, 255, 128, 0, 255);
    bmf_fmt_buf(what, (i32)sizeof what, "%s: 2100 x 1000 in two bands", device);
    gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, large, 2100 * 1000 * 4), expected, 2100, 1000, 0, what, __LINE__);
    bmf_check_eq_u64(t, gpu_vulkan.submitted_serial - serial_before, 2, __FILE__, __LINE__, "two band submits");
    bmf_check_eq_i64(t, gpu_vulkan.staging_block.used, 0, __FILE__, __LINE__, "the staging range is free again");
    bmf_gpu_texture_destroy(large);
    bmf_check_eq_i64(t, gpu_vulkan.device_block.used, 0, __FILE__, __LINE__, "every image's memory is free again");
    return half;
}

#if BMF_OS_WINDOWS
// The newest Edge (or Chrome) folder's SwiftShader Vulkan ICD manifest, as a wide path; 0 when
// there is none.
static const WCHAR* gpu_vulkan_test_swiftshader(void) {
    static WCHAR path[600];
    static const char* const roots[2] = { "C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\", "C:\\Program Files\\Google\\Chrome\\Application\\" };
    for (i32 r = 0; r < 2; r++) {
        i32 root_length = 0;
        for (const char* c = roots[r]; *c; c++) path[root_length++] = (WCHAR)*c;
        path[root_length] = '*';
        path[root_length + 1] = 0;
        WIN32_FIND_DATAW found;
        HANDLE find = FindFirstFileW(path, &found);
        if (find == WIN32_INVALID_HANDLE_VALUE) continue;
        WCHAR best[64];
        best[0] = 0;
        do {
            if (!(found.dwFileAttributes & WIN32_FILE_ATTRIBUTE_DIRECTORY) || found.cFileName[0] < '0' || found.cFileName[0] > '9') continue;
            i32 n = 0;
            while (found.cFileName[n] && n < 63) n++;
            // Version folders: compare as text when equally long (newer is larger), else take the longer.
            i32 best_n = 0;
            while (best[best_n]) best_n++;
            b32 newer = n > best_n;
            for (i32 i = 0; n == best_n && i < n && !newer; i++) {
                if (found.cFileName[i] != best[i]) { newer = found.cFileName[i] > best[i]; break; }
            }
            if (!newer) continue;
            for (i32 i = 0; i < n; i++) best[i] = found.cFileName[i];
            best[n] = 0;
        } while (FindNextFileW(find, &found));
        FindClose(find);
        if (!best[0]) continue;
        i32 length = root_length;
        for (i32 i = 0; best[i]; i++) path[length++] = best[i];
        const char* manifest = "\\vk_swiftshader_icd.json";
        for (const char* c = manifest; *c; c++) path[length++] = (WCHAR)*c;
        path[length] = 0;
        if (GetFileAttributesW(path) != 0xFFFFFFFFu) return path;
    }
    return 0;
}
#endif

static void test_gpu_vulkan_clear(bmf_test* t) {
    gpu_vulkan_test_init(t, 0);
    char note[700];
    i32 length = bmf_fmt_buf(note, (i32)sizeof note, "hardware request: '%s'", bmf_gpu_adapter_name());
    i32 half = gpu_vulkan_test_clears(t, bmf_gpu_adapter_name());
    length += bmf_fmt_buf(note + length, (i32)sizeof note - length, " (srgb 0.5 -> %i)", half);
    bmf_gpu_shutdown();

    // SwiftShader (A-18: the browsers' own ICD; optional, skipped with a note when absent). The
    // loader reads VK_DRIVER_FILES (VK_ICD_FILENAMES before loader 1.3.207) at instance creation.
#if !BMF_OS_WINDOWS
    bmf_fmt_buf(note + length, (i32)sizeof note - length, "; SwiftShader: Windows only (the browsers' ICD)");
#else
    const WCHAR* swiftshader = gpu_vulkan_test_swiftshader();
    if (!swiftshader) {
        bmf_fmt_buf(note + length, (i32)sizeof note - length, "; SwiftShader: skipped (no Edge or Chrome with vk_swiftshader_icd.json)");
    } else {
        static const WCHAR driver_files[] = { 'V', 'K', '_', 'D', 'R', 'I', 'V', 'E', 'R', '_', 'F', 'I', 'L', 'E', 'S', 0 };
        static const WCHAR icd_filenames[] = { 'V', 'K', '_', 'I', 'C', 'D', '_', 'F', 'I', 'L', 'E', 'N', 'A', 'M', 'E', 'S', 0 };
        SetEnvironmentVariableW(driver_files, swiftshader);
        SetEnvironmentVariableW(icd_filenames, swiftshader);
        gpu_vulkan_test_init(t, 1);
        b32 cpu = bmf_gpu_adapter_software();
        bmf_check(t, cpu, __FILE__, __LINE__, "VK_DRIVER_FILES gives SwiftShader, a CPU device");
        length += bmf_fmt_buf(note + length, (i32)sizeof note - length, "; SwiftShader: '%s' (cpu %i)", bmf_gpu_adapter_name(), cpu);
        if (cpu) length += bmf_fmt_buf(note + length, (i32)sizeof note - length, " (srgb 0.5 -> %i)", gpu_vulkan_test_clears(t, bmf_gpu_adapter_name()));
        bmf_gpu_shutdown();
        SetEnvironmentVariableW(driver_files, 0);
        SetEnvironmentVariableW(icd_filenames, 0);
    }
#endif
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- failures
// The panic texts name the call (and for a failed create, the object's label and the result).
static void test_gpu_vulkan_result_text(bmf_test* t) {
    char text[400];
    gpu_vulkan_failure_text(text, (i32)sizeof text, VK_ERROR_DEVICE_LOST, "vkQueueSubmit", "frame commands");
    bmf_check(t, bmf_cstr_eq(text, "bmf_gpu: Vulkan device lost in vkQueueSubmit: VK_ERROR_DEVICE_LOST (-4) (driver crash, update or GPU reset)"),
              __FILE__, __LINE__, text);
    gpu_vulkan_failure_text(text, (i32)sizeof text, VK_ERROR_OUT_OF_DEVICE_MEMORY, "vkCreateImage", "atlas");
    bmf_check(t, bmf_cstr_eq(text, "bmf_gpu: Vulkan vkCreateImage failed for 'atlas': VK_ERROR_OUT_OF_DEVICE_MEMORY (-2)"), __FILE__, __LINE__, text);
    gpu_vulkan_failure_text(text, (i32)sizeof text, -12345, "vkCreateFramebuffer", 0);
    bmf_check(t, bmf_cstr_eq(text, "bmf_gpu: Vulkan vkCreateFramebuffer failed for '(no label)': VkResult -12345"), __FILE__, __LINE__, text);
    bmf_check(t, bmf_cstr_eq(gpu_vulkan_result_name(VK_ERROR_OUT_OF_DATE_KHR), "VK_ERROR_OUT_OF_DATE_KHR") && gpu_vulkan_result_name(77) == 0,
              __FILE__, __LINE__, "names");
}

// Expected crash: the queue reports the device lost at the frame's submit (forced): a panic that
// names vkQueueSubmit.
static void test_gpu_vulkan_device_lost_panics(bmf_test* t) {
    gpu_vulkan_test_init(t, 0);
    gpu_vulkan_test_failure.call = "vkQueueSubmit";
    gpu_vulkan_test_failure.result = VK_ERROR_DEVICE_LOST;
    bmf_gpu_begin_frame();
    bmf_gpu_end_frame();
    bmf_gpu_shutdown();
}

// Expected crash: creating an image fails (forced out of device memory): a panic that names
// vkCreateImage and the texture's label.
static void test_gpu_vulkan_create_failure_panics(bmf_test* t) {
    gpu_vulkan_test_init(t, 0);
    gpu_vulkan_test_failure.call = "vkCreateImage";
    gpu_vulkan_test_failure.result = VK_ERROR_OUT_OF_DEVICE_MEMORY;
    bmf_gpu_texture_desc desc = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET, 16, 16, 0, "forced failure" };
    bmf_gpu_texture_create(&desc);
    bmf_gpu_shutdown();
}

// ---------------------------------------------------------------- task 3-12: resources and bind sets
// Test shaders (tests/shaders/*.bsl) as SPIR-V: out/gen/test_shaders_vulkan.h (`build test` only),
// ids GPU_TEST_SHADER_FIRST and up, copied into the backend's table before use.
#include "out/gen/test_shaders_vulkan.h"

static void gpu_vulkan_test_shaders(bmf_test* t) {
    for (i32 id = GPU_TEST_SHADER_FIRST; id < GPU_TEST_SHADER_END; id++) gpu_vulkan_shader_codes[id] = gpu_vulkan_test_shader_codes[id];
    bmf_check(t, gpu_vulkan_shader_codes[GPU_TEST_SHADER_COLOR].vertex_words != 0 && gpu_vulkan_shader_codes[GPU_TEST_SHADER_TEXTURE].fragment_words != 0,
              __FILE__, __LINE__, "test shaders present");
}

// The Binding decorations of a SPIR-V module (OpDecorate %id Binding N: bit N).
static u32 gpu_vulkan_test_spirv_bindings(const u32* words, i32 word_count) {
    u32 mask = 0;
    for (i32 at = 5; at < word_count;) {
        u32 op = words[at] & 0xFFFFu, n = words[at] >> 16;
        if (n == 0) break;
        if (op == 71 && n == 4 && words[at + 2] == 33) mask |= 1u << words[at + 3];
        at += (i32)n;
    }
    return mask;
}

// Plan acceptance (3-12), the D3D11 buffer test ported: contents through every write path, read
// back as the GPU sees them (a staging copy): a default buffer with data, one without (zeros) and
// a partial write to it (outside a frame, and inside a render pass: uploads go in front of the
// frame's commands); a dynamic ring with two appends in one frame around a queued GPU copy (the
// second append must not move the first); the next frame's first write in the other region; a
// copy held on the GPU across a period boundary while the next period writes the same offsets
// (the ring must not reuse the in-flight region); dynamic uniform appends at 256-byte offsets;
// default uniform data and zeros; every object released.
static void gpu_vulkan_test_buffers_run(bmf_test* t, b32 software, char* note, i32 note_capacity) {
    gpu_vulkan_test_init(t, software);
    i32 object_baseline = gpu_vulkan_test_object_count();
    static u8 readback[200000];
    static u8 pattern[1024];
    for (i32 i = 0; i < (i32)sizeof pattern; i++) pattern[i] = (u8)(i * 7 + 3);

    // Default buffer with initial data.
    bmf_gpu_buffer_desc with_data = { BMF_GPU_BUFFER_VERTEX, 64, 0, pattern, "with data" };
    bmf_gpu_buffer a = bmf_gpu_buffer_create(&with_data);
    gpu_vulkan_test_read_buffer(gpu_handle_slot(a.id), readback, 64);
    bmf_check_eq_mem(t, readback, pattern, 64, __FILE__, __LINE__, "initial data");

    // Default buffer without data: zeros everywhere; then a partial write.
    bmf_gpu_buffer_desc no_data = { BMF_GPU_BUFFER_VERTEX, 200000, 0, 0, "zeros" };
    bmf_gpu_buffer b = bmf_gpu_buffer_create(&no_data);
    bmf_gpu_buffer_write(b, 140000, pattern, 16);
    gpu_vulkan_test_read_buffer(gpu_handle_slot(b.id), readback, 200000);
    i32 nonzero = 0;
    for (i32 i = 0; i < 200000; i++) nonzero += (i < 140000 || i >= 140016) && readback[i] != 0;
    bmf_check_eq_i64(t, nonzero, 0, __FILE__, __LINE__, "zero-filled outside the written range");
    bmf_check_eq_mem(t, readback + 140000, pattern, 16, __FILE__, __LINE__, "partial write to a default buffer");

    // A write inside a render pass (copies are not allowed there: it goes into the uploads).
    bmf_gpu_texture_desc target_desc = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET, 8, 8, 0, "pass target" };
    bmf_gpu_texture target = bmf_gpu_texture_create(&target_desc);
    bmf_gpu_begin_frame();
    bmf_gpu_pass_desc pass;
    bmf_memset(&pass, 0, sizeof pass);
    pass.color = target;
    bmf_gpu_begin_pass(&pass);
    bmf_gpu_buffer_write(b, 160000, pattern + 500, 32);   // after the earlier write of this period (gpu.h ordering)
    bmf_gpu_end_pass();
    bmf_gpu_end_frame();
    gpu_vulkan_test_read_buffer(gpu_handle_slot(b.id), readback, 200000);
    bmf_check_eq_mem(t, readback + 160000, pattern + 500, 32, __FILE__, __LINE__, "a write inside a render pass");
    bmf_check_eq_mem(t, readback + 140000, pattern, 16, __FILE__, __LINE__, "the earlier write is kept");
    bmf_gpu_texture_destroy(target);

    // Dynamic ring: two appends in one frame keep each other (the second one does not move to the
    // other region); a GPU copy queued between them reads the first.
    bmf_gpu_buffer_desc ring_desc = { BMF_GPU_BUFFER_VERTEX, 4096, 1, 0, "ring" };
    bmf_gpu_buffer ring = bmf_gpu_buffer_create(&ring_desc);
    i32 ring_slot = gpu_handle_slot(ring.id);
    static u8 copied[64];
    bmf_gpu_begin_frame();
    bmf_gpu_buffer_write(ring, 0, pattern, 64);
    gpu_vulkan_test_buffer_copy(ring_slot, 64, 0);   // as if a draw read the first append
    bmf_gpu_buffer_write(ring, 64, pattern + 100, 64);
    i64 first_region = gpu_vulkan_region_offset(ring_slot);
    bmf_gpu_end_frame();
    gpu_vulkan_test_buffer_copy_result(copied);
    bmf_check_eq_mem(t, copied, pattern, 64, __FILE__, __LINE__, "the queued copy read the first append");
    gpu_vulkan_test_read_buffer(ring_slot, readback, 128);
    bmf_check_eq_mem(t, readback, pattern, 64, __FILE__, __LINE__, "first append survives the second");
    bmf_check_eq_mem(t, readback + 64, pattern + 100, 64, __FILE__, __LINE__, "second append");
    bmf_gpu_begin_frame();
    bmf_gpu_buffer_write(ring, 0, pattern + 200, 32);   // the next frame's first write: the other region
    bmf_gpu_end_frame();
    bmf_check(t, gpu_vulkan_region_offset(ring_slot) != first_region, __FILE__, __LINE__, "the next period writes the other region");
    gpu_vulkan_test_read_buffer(ring_slot, readback, 32);
    bmf_check_eq_mem(t, readback, pattern + 200, 32, __FILE__, __LINE__, "first write of the next frame");

    // The region in flight is not reused: frame P writes its region and a copy of it waits on the
    // GPU (held by an event); frame P + 1 writes the same offsets before the copy may run. The copy
    // must still read P's bytes (with one region it would read P + 1's: the host writes are made
    // visible to it when it is released).
    bmf_gpu_begin_frame();
    bmf_gpu_buffer_write(ring, 0, pattern + 300, 64);
    gpu_vulkan_test_buffer_copy(ring_slot, 64, 1);
    i64 held_region = gpu_vulkan_region_offset(ring_slot);
    bmf_gpu_end_frame();
    bmf_gpu_begin_frame();
    bmf_gpu_buffer_write(ring, 0, pattern + 400, 64);
    i64 next_region = gpu_vulkan_region_offset(ring_slot);
    gpu_vulkan_test_buffer_copy_release();
    bmf_gpu_end_frame();
    gpu_vulkan_test_buffer_copy_result(copied);
    bmf_check(t, next_region != held_region, __FILE__, __LINE__, "the period after writes the other region");
    bmf_check_eq_mem(t, copied, pattern + 300, 64, __FILE__, __LINE__, "the copy in flight reads its own period's bytes");
    gpu_vulkan_test_read_buffer(ring_slot, readback, 64);
    bmf_check_eq_mem(t, readback, pattern + 400, 64, __FILE__, __LINE__, "the next period's bytes");
    bmf_gpu_begin_frame();
    bmf_gpu_buffer_write(ring, 0, pattern + 500, 16);
    bmf_check(t, gpu_vulkan_region_offset(ring_slot) == held_region, __FILE__, __LINE__, "two periods later the first region again");
    bmf_gpu_end_frame();

    // Uniform buffers: dynamic appends at binding offsets; default ones hold their create data.
    bmf_gpu_buffer_desc dynamic_uniform_desc = { BMF_GPU_BUFFER_UNIFORM, 1024, 1, 0, "dynamic uniforms" };
    bmf_gpu_buffer dynamic_uniform = bmf_gpu_buffer_create(&dynamic_uniform_desc);
    bmf_gpu_buffer_write(dynamic_uniform, 0, pattern, 64);
    bmf_gpu_buffer_write(dynamic_uniform, 256, pattern + 300, 64);
    gpu_vulkan_test_read_buffer(gpu_handle_slot(dynamic_uniform.id), readback, 320);
    bmf_check_eq_mem(t, readback, pattern, 64, __FILE__, __LINE__, "dynamic uniform at 0");
    bmf_check_eq_mem(t, readback + 256, pattern + 300, 64, __FILE__, __LINE__, "dynamic uniform at 256");
    bmf_check_eq_i64(t, gpu_vulkan_region_offset(gpu_handle_slot(dynamic_uniform.id)) % 256, 0, __FILE__, __LINE__, "regions are 256-aligned");
    bmf_gpu_buffer_desc uniform_desc = { BMF_GPU_BUFFER_UNIFORM, 512, 0, pattern, "uniforms" };
    bmf_gpu_buffer uniform = bmf_gpu_buffer_create(&uniform_desc);
    gpu_vulkan_test_read_buffer(gpu_handle_slot(uniform.id), readback, 512);
    bmf_check_eq_mem(t, readback, pattern, 512, __FILE__, __LINE__, "default uniform create data");
    bmf_gpu_buffer_desc zero_uniform_desc = { BMF_GPU_BUFFER_UNIFORM, 1024, 0, 0, "zero uniforms" };
    bmf_gpu_buffer zero_uniform = bmf_gpu_buffer_create(&zero_uniform_desc);
    gpu_vulkan_test_read_buffer(gpu_handle_slot(zero_uniform.id), readback, 1024);
    nonzero = 0;
    for (i32 i = 0; i < 1024; i++) nonzero += readback[i] != 0;
    bmf_check_eq_i64(t, nonzero, 0, __FILE__, __LINE__, "default uniform without data is zeros");
    // A dynamic buffer with create data: both regions start with it.
    bmf_gpu_buffer_desc dynamic_data_desc = { BMF_GPU_BUFFER_VERTEX, 64, 1, pattern + 600, "dynamic with data" };
    bmf_gpu_buffer dynamic_data = bmf_gpu_buffer_create(&dynamic_data_desc);
    gpu_vulkan_test_read_buffer(gpu_handle_slot(dynamic_data.id), readback, 64);
    bmf_check_eq_mem(t, readback, pattern + 600, 64, __FILE__, __LINE__, "dynamic buffer create data");

    bmf_gpu_buffer_destroy(a);
    bmf_gpu_buffer_destroy(b);
    bmf_gpu_buffer_destroy(ring);
    bmf_gpu_buffer_destroy(dynamic_uniform);
    bmf_gpu_buffer_destroy(uniform);
    bmf_gpu_buffer_destroy(zero_uniform);
    bmf_gpu_buffer_destroy(dynamic_data);
    bmf_check_eq_i64(t, gpu_vulkan_test_object_count(), object_baseline, __FILE__, __LINE__, "every buffer released");
    bmf_check(t, gpu_vulkan.ring_block.used == 0 && gpu_vulkan.staging_block.used == 0 && gpu_vulkan.device_block.used == 0, __FILE__, __LINE__,
              "ring, staging and device-local memory free again");
    bmf_fmt_buf(note, note_capacity, "'%s': %lu submits; peaks: staging %li bytes, ring %li, device-local %li", bmf_gpu_adapter_name(),
                gpu_vulkan.submitted_serial, gpu_vulkan.staging_block.peak, gpu_vulkan.ring_block.peak, gpu_vulkan.device_block.peak);
    bmf_gpu_shutdown();
}

// Plan acceptance (3-12), the D3D11 texture test ported: every format and usage, uploads read back
// exactly (RGBA8, sRGB without conversion, BGRA8 read as RGBA, a texture larger than the staging
// budget in bands), every sampler, passes to offscreen targets with depth, SAMPLED textures resting
// in SHADER_READ_ONLY_OPTIMAL (after create, after a pass, after a readback), bind sets whose
// bindings are exactly the SPIR-V modules' Binding decorations, every object released, 1000
// create/destroy cycles without growth, and shutdown releasing leftovers.
static void gpu_vulkan_test_textures_run(bmf_test* t, b32 software, char* note, i32 note_capacity) {
    gpu_vulkan_test_init(t, software);
    gpu_vulkan_test_shaders(t);
    i32 object_baseline = gpu_vulkan_test_object_count();
    static u8 pixels[16 * 16 * 4];
    for (i32 i = 0; i < (i32)sizeof pixels; i++) pixels[i] = (u8)(i * 13 + 1);

    bmf_gpu_texture_desc descs[] = {
        { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_SAMPLED | BMF_GPU_TEXTURE_COPY_SRC, 16, 16, pixels, "rgba8" },
        { BMF_GPU_FORMAT_RGBA8_UNORM_SRGB, BMF_GPU_TEXTURE_SAMPLED | BMF_GPU_TEXTURE_COPY_SRC, 16, 16, pixels, "rgba8 srgb" },
        { BMF_GPU_FORMAT_R8_UNORM, BMF_GPU_TEXTURE_SAMPLED, 13, 7, pixels, "r8 odd width" },
        { BMF_GPU_FORMAT_BGRA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET | BMF_GPU_TEXTURE_SAMPLED | BMF_GPU_TEXTURE_COPY_SRC, 64, 32, 0, "bgra8 target" },
        { BMF_GPU_FORMAT_RGBA8_UNORM_SRGB, BMF_GPU_TEXTURE_RENDER_TARGET, 64, 32, 0, "srgb target" },
        { BMF_GPU_FORMAT_DEPTH24_STENCIL8, BMF_GPU_TEXTURE_RENDER_TARGET, 64, 32, 0, "depth" },
        { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET | BMF_GPU_TEXTURE_SAMPLED | BMF_GPU_TEXTURE_COPY_SRC, 8, 8, pixels, "target with data" },
        { BMF_GPU_FORMAT_BGRA8_UNORM, BMF_GPU_TEXTURE_SAMPLED | BMF_GPU_TEXTURE_COPY_SRC, 16, 16, pixels, "bgra8 with data" },
        { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_SAMPLED, 4, 4, 0, "sampled without data" },
    };
    enum { TEXTURE_COUNT = (i32)(sizeof descs / sizeof descs[0]) };
    bmf_gpu_texture textures[TEXTURE_COUNT];
    for (i32 i = 0; i < TEXTURE_COUNT; i++) textures[i] = bmf_gpu_texture_create(&descs[i]);
    i32 resting = 0;
    for (i32 i = 0; i < TEXTURE_COUNT; i++)
        if (descs[i].usage & BMF_GPU_TEXTURE_SAMPLED) resting += gpu_vulkan.image_layouts[gpu_handle_slot(textures[i].id)] == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    bmf_check_eq_i64(t, resting, 7, __FILE__, __LINE__, "the 7 SAMPLED textures rest in SHADER_READ_ONLY_OPTIMAL after create");

    // Uploads read back exactly: copies do not convert sRGB, BGRA8 reads back as RGBA.
    static u8 expected[16 * 16 * 4];
    gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, textures[0], 16 * 16 * 4), pixels, 16, 16, 0, "rgba8 upload", __LINE__);
    gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, textures[1], 16 * 16 * 4), pixels, 16, 16, 0, "srgb upload (no conversion)", __LINE__);
    gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, textures[6], 8 * 8 * 4), pixels, 8, 8, 0, "render target with data", __LINE__);
    for (i32 i = 0; i < 16 * 16; i++) {
        expected[i * 4 + 0] = pixels[i * 4 + 2];
        expected[i * 4 + 1] = pixels[i * 4 + 1];
        expected[i * 4 + 2] = pixels[i * 4 + 0];
        expected[i * 4 + 3] = pixels[i * 4 + 3];
    }
    gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, textures[7], 16 * 16 * 4), expected, 16, 16, 0, "bgra8 upload read as rgba", __LINE__);
    bmf_check(t, gpu_vulkan.image_layouts[gpu_handle_slot(textures[0].id)] == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL &&
                 gpu_vulkan.image_layouts[gpu_handle_slot(textures[7].id)] == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
              __FILE__, __LINE__, "a readback leaves SAMPLED textures in SHADER_READ_ONLY_OPTIMAL");

    bmf_gpu_sampler samplers[4];
    for (i32 i = 0; i < 4; i++) {
        bmf_gpu_sampler_desc sampler_desc = { (bmf_gpu_filter)(i & 1), (bmf_gpu_address)(i >> 1), "test sampler" };
        samplers[i] = bmf_gpu_sampler_create(&sampler_desc);
        bmf_check(t, gpu_vulkan.samplers[gpu_handle_slot(samplers[i].id)] != 0, __FILE__, __LINE__, "sampler made");
    }

    for (i32 frame = 0; frame < 2; frame++) {
        bmf_gpu_begin_frame();
        bmf_gpu_pass_desc pass;
        bmf_memset(&pass, 0, sizeof pass);
        pass.color = textures[3];
        pass.depth = textures[5];
        pass.color_load = BMF_GPU_LOAD_CLEAR;
        pass.clear_color = (bmf_v4){ 0.0f, 102.0f / 255.0f, 1.0f, 1.0f };
        pass.depth_load = BMF_GPU_LOAD_CLEAR;
        pass.clear_depth = 1.0f;
        bmf_gpu_begin_pass(&pass);
        bmf_gpu_end_pass();
        pass.color = textures[4];
        pass.color_load = BMF_GPU_LOAD_KEEP;
        pass.depth_load = BMF_GPU_LOAD_KEEP;
        bmf_gpu_begin_pass(&pass);
        bmf_gpu_end_pass();
        bmf_gpu_end_frame();
    }
    bmf_check_eq_i64(t, bmf_gpu_get_stats().passes, 2, __FILE__, __LINE__, "two passes per frame");
    bmf_check(t, gpu_vulkan.image_layouts[gpu_handle_slot(textures[3].id)] == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, __FILE__, __LINE__,
              "a SAMPLED target is back in SHADER_READ_ONLY_OPTIMAL after its pass");
    bmf_check(t, gpu_vulkan.image_layouts[gpu_handle_slot(textures[4].id)] == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, __FILE__, __LINE__,
              "a target that is not SAMPLED stays an attachment");
    static u8 cleared[64 * 32 * 4];
    gpu_d3d11_test_fill(cleared, 64, 32, 0, 102, 255, 255);
    gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, textures[3], 64 * 32 * 4), cleared, 64, 32, 0, "the sampled target's clear", __LINE__);

    // Bind sets: draw2d (uniform(0) in the vertex stage, texture2d(0) and sampler(0) in the
    // fragment stage) and every test shader; each set layout's bindings must be the modules' own.
    bmf_gpu_buffer_desc uniform_desc = { BMF_GPU_BUFFER_UNIFORM, 1024, 1, 0, "uniforms" };
    bmf_gpu_buffer uniforms = bmf_gpu_buffer_create(&uniform_desc);
    bmf_gpu_bindset_desc bindset_desc;
    bmf_memset(&bindset_desc, 0, sizeof bindset_desc);
    bindset_desc.shader = BMF_SHADER_DRAW2D;
    bindset_desc.uniforms[0] = (bmf_gpu_uniform_binding){ uniforms, 256, 256 };
    bindset_desc.textures[0] = textures[0];
    bindset_desc.samplers[0] = samplers[1];
    bindset_desc.label = "draw2d bind set";
    bmf_gpu_bindset draw2d_set = bmf_gpu_bindset_create(&bindset_desc);
    bmf_memset(&bindset_desc, 0, sizeof bindset_desc);
    bindset_desc.shader = GPU_TEST_SHADER_TEXTURE;
    bindset_desc.textures[0] = textures[3];   // a render target that is sampled later
    bindset_desc.samplers[0] = samplers[0];
    bmf_gpu_bindset texture_set = bmf_gpu_bindset_create(&bindset_desc);
    bmf_check_eq_u64(t, gpu_vulkan.bindset_bindings[gpu_handle_slot(draw2d_set.id)], (1u << 0) | (1u << 8) | (1u << 16), __FILE__, __LINE__,
                     "draw2d's set writes bindings 0, 8 and 16");
    i32 shaders_checked = 0;
    for (i32 id = 0; id < BMF_GPU_MAX_SHADERS; id++) {
        const gpu_vulkan_shader_code* code = &gpu_vulkan_shader_codes[id];
        if (!code->vertex_words) continue;
        gpu_vulkan_shader_layout(id, code->name);
        u32 vertex = gpu_vulkan_test_spirv_bindings(code->vertex_words, code->vertex_word_count);
        u32 fragment = gpu_vulkan_test_spirv_bindings(code->fragment_words, code->fragment_word_count);
        char what[200];
        bmf_fmt_buf(what, (i32)sizeof what, "%s: set layout bindings (vertex 0x%x, fragment 0x%x) = the SPIR-V Binding decorations (0x%x, 0x%x)", code->name,
                    gpu_vulkan.set_layout_vertex_bindings[id], gpu_vulkan.set_layout_fragment_bindings[id], vertex, fragment);
        bmf_check(t, gpu_vulkan.set_layout_vertex_bindings[id] == vertex && gpu_vulkan.set_layout_fragment_bindings[id] == fragment, __FILE__, __LINE__, what);
        shaders_checked++;
    }
    bmf_check_eq_i64(t, shaders_checked, BMF_SHADER_COUNT + (GPU_TEST_SHADER_END - GPU_TEST_SHADER_FIRST), __FILE__, __LINE__, "every shader's layout checked");
    bmf_check_eq_u64(t, gpu_vulkan.bindset_bindings[gpu_handle_slot(draw2d_set.id)],
                     gpu_vulkan.set_layout_vertex_bindings[BMF_SHADER_DRAW2D] | gpu_vulkan.set_layout_fragment_bindings[BMF_SHADER_DRAW2D], __FILE__, __LINE__,
                     "the set writes exactly its layout's bindings");

    // A texture larger than the staging budget (16 MiB): uploaded in bands, read back exactly.
    enum { BIG_W = 1100, BIG_H = 4000 };
    static u8 big[BIG_W * BIG_H * 4];
    for (i32 i = 0; i < BIG_W * BIG_H * 4; i++) big[i] = (u8)((i >> 2) * 31 + (i & 3) * 7 + (i >> 14));
    u64 submits_before = gpu_vulkan.submitted_serial;
    bmf_gpu_texture_desc big_desc = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_SAMPLED | BMF_GPU_TEXTURE_COPY_SRC, BIG_W, BIG_H, big, "17.6 MB" };
    bmf_gpu_texture big_texture = bmf_gpu_texture_create(&big_desc);
    u64 upload_submits = gpu_vulkan.submitted_serial - submits_before;
    static u8 big_read[BIG_W * BIG_H * 4];
    bmf_check_eq_i64(t, bmf_gpu_texture_read_begin(big_texture), BMF_OK, __FILE__, __LINE__, "read_begin");
    bmf_check_eq_i64(t, bmf_gpu_texture_read_end(big_read, (i64)sizeof big_read), BMF_OK, __FILE__, __LINE__, "read_end");
    i32 big_bad = 0, first_bad = -1;
    for (i32 i = 0; i < BIG_W * BIG_H * 4; i++)
        if (big_read[i] != big[i]) { big_bad++; if (first_bad < 0) first_bad = i; }
    char big_note[160];
    bmf_fmt_buf(big_note, (i32)sizeof big_note, "%i x %i upload in bands read back: %i bytes differ, first at row %i", BIG_W, BIG_H, big_bad,
                first_bad < 0 ? -1 : first_bad / (BIG_W * 4));
    bmf_check(t, big_bad == 0, __FILE__, __LINE__, big_note);
    bmf_check(t, upload_submits >= 1, __FILE__, __LINE__, "staging filled up: the uploads so far were submitted to make room");
    bmf_gpu_texture_destroy(big_texture);

    bmf_gpu_bindset_destroy(draw2d_set);
    bmf_gpu_bindset_destroy(texture_set);
    bmf_gpu_buffer_destroy(uniforms);
    for (i32 i = 0; i < TEXTURE_COUNT; i++) bmf_gpu_texture_destroy(textures[i]);
    for (i32 i = 0; i < 4; i++) bmf_gpu_sampler_destroy(samplers[i]);
    bmf_check_eq_i64(t, gpu_vulkan_test_object_count(), object_baseline, __FILE__, __LINE__, "every texture, view, sampler, set and framebuffer released");
    bmf_check(t, gpu_vulkan.device_block.used == 0 && gpu_vulkan.staging_block.used == 0 && gpu_vulkan.ring_block.used == 0, __FILE__, __LINE__,
              "every block empty again");

    // 1000 create/destroy cycles of every kind of object, with a frame that writes the dynamic
    // buffers and clears the target (framebuffers come and go with it): no growth.
    i64 start = bmf_platform_time_ns();
    i32 render_passes_before = gpu_vulkan.render_pass_count;
    for (i32 cycle = 0; cycle < 1000; cycle++) {
        bmf_gpu_buffer_desc vertex_desc = { BMF_GPU_BUFFER_VERTEX, 256, 0, pixels, "cycle vertices" };
        bmf_gpu_buffer_desc ring_desc = { BMF_GPU_BUFFER_VERTEX, 1024, 1, 0, "cycle ring" };
        bmf_gpu_buffer_desc cycle_uniform_desc = { BMF_GPU_BUFFER_UNIFORM, 512, 1, 0, "cycle uniforms" };
        bmf_gpu_texture_desc sampled_desc = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_SAMPLED, 8, 8, pixels, "cycle texture" };
        bmf_gpu_texture_desc cycle_target_desc = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET | BMF_GPU_TEXTURE_SAMPLED, 8, 8, 0, "cycle target" };
        bmf_gpu_sampler_desc sampler_desc = { BMF_GPU_FILTER_LINEAR, BMF_GPU_ADDRESS_CLAMP, "cycle sampler" };
        bmf_gpu_buffer vertices = bmf_gpu_buffer_create(&vertex_desc);
        bmf_gpu_buffer cycle_ring = bmf_gpu_buffer_create(&ring_desc);
        bmf_gpu_buffer cycle_uniforms = bmf_gpu_buffer_create(&cycle_uniform_desc);
        bmf_gpu_texture sampled = bmf_gpu_texture_create(&sampled_desc);
        bmf_gpu_texture cycle_target = bmf_gpu_texture_create(&cycle_target_desc);
        bmf_gpu_sampler sampler = bmf_gpu_sampler_create(&sampler_desc);
        bmf_memset(&bindset_desc, 0, sizeof bindset_desc);
        bindset_desc.shader = BMF_SHADER_DRAW2D;
        bindset_desc.uniforms[0] = (bmf_gpu_uniform_binding){ cycle_uniforms, 0, 256 };
        bindset_desc.textures[0] = cycle % 2 ? sampled : cycle_target;
        bindset_desc.samplers[0] = sampler;
        bmf_gpu_bindset bindset = bmf_gpu_bindset_create(&bindset_desc);
        bmf_gpu_begin_frame();
        bmf_gpu_buffer_write(cycle_ring, 0, pixels, 64);
        bmf_gpu_buffer_write(cycle_uniforms, 0, pixels, 256);
        bmf_gpu_pass_desc pass;
        bmf_memset(&pass, 0, sizeof pass);
        pass.color = cycle_target;
        bmf_gpu_begin_pass(&pass);
        bmf_gpu_end_pass();
        bmf_gpu_end_frame();
        bmf_gpu_bindset_destroy(bindset);
        bmf_gpu_sampler_destroy(sampler);
        bmf_gpu_texture_destroy(cycle_target);
        bmf_gpu_texture_destroy(sampled);
        bmf_gpu_buffer_destroy(cycle_uniforms);
        bmf_gpu_buffer_destroy(cycle_ring);
        bmf_gpu_buffer_destroy(vertices);
    }
    i64 cycles_ms = (bmf_platform_time_ns() - start) / 1000000;
    bmf_check_eq_i64(t, gpu_vulkan_test_object_count(), object_baseline, __FILE__, __LINE__, "1000 cycles: object count back to the baseline");
    bmf_check(t, gpu_vulkan.device_block.used == 0 && gpu_vulkan.staging_block.used == 0 && gpu_vulkan.ring_block.used == 0 &&
                 gpu_vulkan.device_block.count == 0 && gpu_vulkan.ring_block.count == 0, __FILE__, __LINE__, "1000 cycles: no memory left behind");
    bmf_check(t, gpu_vulkan.render_pass_count - render_passes_before <= 1, __FILE__, __LINE__, "1000 cycles: the render pass cache does not grow");
    bmf_fmt_buf(note, note_capacity, "'%s': big upload: %lu submits to make room; 1000 create/destroy cycles in %li ms; peaks: staging %li, device-local %li",
                bmf_gpu_adapter_name(), upload_submits, cycles_ms, gpu_vulkan.staging_block.peak, gpu_vulkan.device_block.peak);

    // Shutdown with live resources releases them.
    bmf_gpu_texture leftover = bmf_gpu_texture_create(&descs[3]);
    bmf_gpu_buffer_desc buffer_desc = { BMF_GPU_BUFFER_VERTEX, 256, 0, 0, "leftover" };
    bmf_gpu_buffer_create(&buffer_desc);
    bmf_gpu_sampler_desc leftover_sampler = { BMF_GPU_FILTER_NEAREST, BMF_GPU_ADDRESS_CLAMP, "leftover" };
    bmf_gpu_sampler_create(&leftover_sampler);
    bmf_check(t, gpu_vulkan.images[gpu_handle_slot(leftover.id)] != 0, __FILE__, __LINE__, "leftover texture exists");
    bmf_gpu_shutdown();
    bmf_check(t, gpu_vulkan.images[gpu_handle_slot(leftover.id)] == 0 && gpu_vulkan.device == 0, __FILE__, __LINE__, "shutdown released everything");
}

// Runs a test body on the device a hardware request gets (the UHD 770 here) and, when a browser
// ships it, on SwiftShader's Vulkan ICD (A-18; VK_DRIVER_FILES, as gpu.vulkan_clear), with a note
// of both runs.
static void gpu_vulkan_test_two_devices(bmf_test* t, void (*run)(bmf_test* t, b32 software, char* note, i32 note_capacity)) {
    char hardware[300], software[300], note[700];
    run(t, 0, hardware, (i32)sizeof hardware);
#if !BMF_OS_WINDOWS
    bmf_fmt_buf(software, (i32)sizeof software, "SwiftShader: Windows only (Linux: the loader's devices, lavapipe in WSL)");
#else
    const WCHAR* swiftshader = gpu_vulkan_test_swiftshader();
    if (!swiftshader) {
        bmf_fmt_buf(software, (i32)sizeof software, "SwiftShader: skipped (no Edge or Chrome with vk_swiftshader_icd.json)");
    } else {
        static const WCHAR driver_files[] = { 'V', 'K', '_', 'D', 'R', 'I', 'V', 'E', 'R', '_', 'F', 'I', 'L', 'E', 'S', 0 };
        static const WCHAR icd_filenames[] = { 'V', 'K', '_', 'I', 'C', 'D', '_', 'F', 'I', 'L', 'E', 'N', 'A', 'M', 'E', 'S', 0 };
        SetEnvironmentVariableW(driver_files, swiftshader);
        SetEnvironmentVariableW(icd_filenames, swiftshader);
        run(t, 1, software, (i32)sizeof software);
        SetEnvironmentVariableW(driver_files, 0);
        SetEnvironmentVariableW(icd_filenames, 0);
    }
#endif
    bmf_fmt_buf(note, (i32)sizeof note, "%s; %s", hardware, software);
    bmf_test_note(t, note);
}

static void test_gpu_vulkan_buffers(bmf_test* t) { gpu_vulkan_test_two_devices(t, gpu_vulkan_test_buffers_run); }
static void test_gpu_vulkan_textures(bmf_test* t) { gpu_vulkan_test_two_devices(t, gpu_vulkan_test_textures_run); }

// ---------------------------------------------------------------- task 3-13: pipelines, passes, draws, readback
// The D3D11 exact-pixel tests (test_gpu_d3d11.c) ported, with the same test shaders as SPIR-V and
// the same expected images, run on the device a hardware request gets (the UHD 770 here) and on
// SwiftShader when a browser ships it (gpu_vulkan_test_two_devices).

static bmf_gpu_pipeline_desc gpu_vulkan_test_color_pipeline(bmf_gpu_topology topology, bmf_gpu_blend blend, bmf_gpu_cull cull, bmf_gpu_format format) {
    bmf_gpu_pipeline_desc desc;
    bmf_memset(&desc, 0, sizeof desc);
    desc.shader = GPU_TEST_SHADER_COLOR;
    desc.vertex_buffer_count = 2;
    desc.vertex_buffers[0] = (bmf_gpu_vertex_layout){ 8, BMF_GPU_STEP_VERTEX, 1, { { BMF_GPU_VERTEX_F32X2, 0, 0 } } };
    desc.vertex_buffers[1] = (bmf_gpu_vertex_layout){ 4, BMF_GPU_STEP_INSTANCE, 1, { { BMF_GPU_VERTEX_U8X4_UNORM, 0, 1 } } };
    desc.topology = topology;
    desc.blend = blend;
    desc.cull = cull;
    desc.color_format = format;
    desc.label = "color";
    return desc;
}

// One triangle matches the expected pixels exactly (gpu.d3d11_triangle_pixels): corners on pixel
// corners and no pixel center on an edge, so pixel (x, y) is inside when x >= 8, y >= 8 and
// 2x + 3y < 133.5. Also vertex and instance streams (first_instance 1), a uniform binding at
// offset 256 of a dynamic buffer whose first 256 bytes are garbage, culling of the clockwise
// (back) face, and both color formats; then the CPU cost of a draw with identical and with
// alternating state.
static void gpu_vulkan_test_triangle_run(bmf_test* t, b32 software, char* note, i32 note_capacity) {
    gpu_vulkan_test_init(t, software);
    gpu_vulkan_test_shaders(t);
    i32 object_baseline = gpu_vulkan_test_object_count();
    static const f32 corners[6] = { 8.0f, 8.0f, 56.0f, 8.0f, 8.0f, 40.0f };   // clockwise on screen = back face
    static const u8 colors[8] = { 1, 2, 3, 4, 255, 128, 0, 255 };            // instance 1 is the one drawn
    bmf_gpu_buffer_desc vertex_desc = { BMF_GPU_BUFFER_VERTEX, (i32)sizeof corners, 0, corners, "corners" };
    bmf_gpu_buffer_desc instance_desc = { BMF_GPU_BUFFER_VERTEX, (i32)sizeof colors, 0, colors, "colors" };
    bmf_gpu_buffer_desc uniform_desc = { BMF_GPU_BUFFER_UNIFORM, 272, 1, 0, "params" };   // the binding is its last 16 bytes
    bmf_gpu_buffer vertices = bmf_gpu_buffer_create(&vertex_desc);
    bmf_gpu_buffer instances = bmf_gpu_buffer_create(&instance_desc);
    bmf_gpu_buffer uniforms = bmf_gpu_buffer_create(&uniform_desc);
    static const f32 garbage[64] = { 1e9f, 1e9f, 1e9f, 1e9f };
    static const f32 params[4] = { 64.0f, 64.0f, 0.0f, 0.0f };
    bmf_gpu_bindset_desc bindset_desc;
    bmf_memset(&bindset_desc, 0, sizeof bindset_desc);
    bindset_desc.shader = GPU_TEST_SHADER_COLOR;
    bindset_desc.uniforms[0] = (bmf_gpu_uniform_binding){ uniforms, 256, 16 };
    bindset_desc.label = "params at 256";
    bmf_gpu_bindset bindset = bmf_gpu_bindset_create(&bindset_desc);

    static u8 expected[64 * 64 * 4], empty[64 * 64 * 4];
    gpu_d3d11_test_fill(expected, 64, 64, 0, 0, 0, 255);
    for (i32 y = 0; y < 64; y++)
        for (i32 x = 0; x < 64; x++)
            if (x >= 8 && y >= 8 && 2 * x + 3 * y < 134) bmf_memcpy(expected + (y * 64 + x) * 4, colors + 4, 4);
    gpu_d3d11_test_fill(empty, 64, 64, 0, 0, 0, 255);

    bmf_gpu_format formats[2] = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_FORMAT_BGRA8_UNORM };
    for (i32 f = 0; f < 2; f++) {
        bmf_gpu_pipeline_desc pipeline_desc = gpu_vulkan_test_color_pipeline(BMF_GPU_TOPOLOGY_TRIANGLE_LIST, BMF_GPU_BLEND_OPAQUE, BMF_GPU_CULL_FRONT, formats[f]);
        bmf_gpu_pipeline draws_back_faces = bmf_gpu_pipeline_create(&pipeline_desc);
        pipeline_desc.cull = BMF_GPU_CULL_BACK;
        bmf_gpu_pipeline culls_back_faces = bmf_gpu_pipeline_create(&pipeline_desc);
        bmf_gpu_texture_desc target_desc = { formats[f], BMF_GPU_TEXTURE_RENDER_TARGET | BMF_GPU_TEXTURE_COPY_SRC, 64, 64, 0, "triangle target" };
        bmf_gpu_texture drawn = bmf_gpu_texture_create(&target_desc);
        bmf_gpu_texture culled = bmf_gpu_texture_create(&target_desc);
        bmf_gpu_begin_frame();
        bmf_gpu_buffer_write(uniforms, 0, garbage, (i32)sizeof garbage);   // a wrong offset would read this
        bmf_gpu_buffer_write(uniforms, 256, params, (i32)sizeof params);
        for (i32 pass_index = 0; pass_index < 2; pass_index++) {
            bmf_gpu_pass_desc pass;
            bmf_memset(&pass, 0, sizeof pass);
            pass.color = pass_index == 0 ? drawn : culled;
            pass.color_load = BMF_GPU_LOAD_CLEAR;
            pass.clear_color = (bmf_v4){ 0.0f, 0.0f, 0.0f, 1.0f };
            bmf_gpu_begin_pass(&pass);
            bmf_gpu_draw_desc draw;
            bmf_memset(&draw, 0, sizeof draw);
            draw.pipeline = pass_index == 0 ? draws_back_faces : culls_back_faces;
            draw.bindset = bindset;
            draw.vertex_buffers[0] = vertices;
            draw.vertex_buffers[1] = instances;
            draw.vertex_count = 3;
            draw.instance_count = 1;
            draw.first_instance = 1;
            bmf_gpu_draw(&draw);
            bmf_gpu_end_pass();
        }
        bmf_gpu_end_frame();
        gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, drawn, 64 * 64 * 4), expected, 64, 64, 0, f == 0 ? "rgba8 triangle" : "bgra8 triangle", __LINE__);
        gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, culled, 64 * 64 * 4), empty, 64, 64, 0, "back face culled", __LINE__);
        bmf_gpu_texture_destroy(drawn);
        bmf_gpu_texture_destroy(culled);
        bmf_gpu_pipeline_destroy(draws_back_faces);
        bmf_gpu_pipeline_destroy(culls_back_faces);
    }
    bmf_check_eq_i64(t, bmf_gpu_get_stats().draws, 2, __FILE__, __LINE__, "two draws in the last frame");

    // Submit cost (CPU side of bmf_gpu_draw, frontend + backend), 10 000 draws per case: identical
    // state (every bind skipped), and pipelines alternating every draw.
    bmf_gpu_pipeline_desc bench_desc = gpu_vulkan_test_color_pipeline(BMF_GPU_TOPOLOGY_TRIANGLE_LIST, BMF_GPU_BLEND_OPAQUE, BMF_GPU_CULL_NONE, BMF_GPU_FORMAT_RGBA8_UNORM);
    bmf_gpu_pipeline pipelines[2];
    pipelines[0] = bmf_gpu_pipeline_create(&bench_desc);
    bench_desc.blend = BMF_GPU_BLEND_ADDITIVE;
    pipelines[1] = bmf_gpu_pipeline_create(&bench_desc);
    bmf_gpu_texture_desc bench_target_desc = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET, 64, 64, 0, "bench target" };
    bmf_gpu_texture bench_target = bmf_gpu_texture_create(&bench_target_desc);
    i64 nanoseconds[2];
    for (i32 bench = 0; bench < 2; bench++) {
        bmf_gpu_begin_frame();
        bmf_gpu_buffer_write(uniforms, 256, params, (i32)sizeof params);
        bmf_gpu_pass_desc pass;
        bmf_memset(&pass, 0, sizeof pass);
        pass.color = bench_target;
        bmf_gpu_begin_pass(&pass);
        bmf_gpu_draw_desc draw;
        bmf_memset(&draw, 0, sizeof draw);
        draw.bindset = bindset;
        draw.vertex_buffers[0] = vertices;
        draw.vertex_buffers[1] = instances;
        draw.vertex_count = 3;
        draw.instance_count = 1;
        i64 start = bmf_platform_time_ns();
        for (i32 i = 0; i < 10000; i++) {
            draw.pipeline = pipelines[bench == 0 ? 0 : (i & 1)];
            bmf_gpu_draw(&draw);
        }
        nanoseconds[bench] = bmf_platform_time_ns() - start;
        bmf_gpu_end_pass();
        bmf_gpu_end_frame();
    }
    bmf_gpu_texture_destroy(bench_target);
    bmf_gpu_pipeline_destroy(pipelines[0]);
    bmf_gpu_pipeline_destroy(pipelines[1]);
    bmf_gpu_bindset_destroy(bindset);
    bmf_gpu_buffer_destroy(vertices);
    bmf_gpu_buffer_destroy(instances);
    bmf_gpu_buffer_destroy(uniforms);
    bmf_check_eq_i64(t, gpu_vulkan_test_object_count(), object_baseline, __FILE__, __LINE__, "pipelines, bind set and buffers released");
    bmf_fmt_buf(note, note_capacity, "'%s': draw submit: same state %li ns/draw, alternating pipelines %li ns/draw (10000 draws each)", bmf_gpu_adapter_name(),
                nanoseconds[0] / 10000, nanoseconds[1] / 10000);
    bmf_gpu_shutdown();
}

// Texture upload, views and samplers through real sampling (gpu.d3d11_texture_sampling):
// point-sampling a texture into a target of the same size copies it exactly (pixel centers hit
// texel centers), RGBA8 and R8 with an odd width.
static void gpu_vulkan_test_sampling_run(bmf_test* t, b32 software, char* note, i32 note_capacity) {
    gpu_vulkan_test_init(t, software);
    gpu_vulkan_test_shaders(t);
    static u8 rgba[16 * 16 * 4];
    for (i32 i = 0; i < (i32)sizeof rgba; i++) rgba[i] = (u8)(i * 37 + 11);
    static u8 r8[13 * 7];
    for (i32 i = 0; i < (i32)sizeof r8; i++) r8[i] = (u8)(i * 29 + 5);
    static u8 r8_expected[13 * 7 * 4];
    for (i32 i = 0; i < 13 * 7; i++) {
        r8_expected[i * 4 + 0] = r8[i];
        r8_expected[i * 4 + 1] = 0;
        r8_expected[i * 4 + 2] = 0;
        r8_expected[i * 4 + 3] = 255;
    }
    bmf_gpu_sampler_desc sampler_desc = { BMF_GPU_FILTER_NEAREST, BMF_GPU_ADDRESS_CLAMP, "point" };
    bmf_gpu_sampler sampler = bmf_gpu_sampler_create(&sampler_desc);
    bmf_gpu_pipeline_desc pipeline_desc;
    bmf_memset(&pipeline_desc, 0, sizeof pipeline_desc);
    pipeline_desc.shader = GPU_TEST_SHADER_TEXTURE;
    pipeline_desc.topology = BMF_GPU_TOPOLOGY_TRIANGLE_STRIP;
    pipeline_desc.color_format = BMF_GPU_FORMAT_RGBA8_UNORM;
    pipeline_desc.label = "copy";
    bmf_gpu_pipeline pipeline = bmf_gpu_pipeline_create(&pipeline_desc);
    struct { u8* data; i32 width, height; bmf_gpu_format format; const u8* expected; const char* what; } cases[2] = {
        { rgba, 16, 16, BMF_GPU_FORMAT_RGBA8_UNORM, rgba, "rgba8 texture sampled" },
        { r8, 13, 7, BMF_GPU_FORMAT_R8_UNORM, r8_expected, "r8 texture sampled (odd width)" },
    };
    for (i32 c = 0; c < 2; c++) {
        bmf_gpu_texture_desc source_desc = { cases[c].format, BMF_GPU_TEXTURE_SAMPLED, cases[c].width, cases[c].height, cases[c].data, "source" };
        bmf_gpu_texture source = bmf_gpu_texture_create(&source_desc);
        bmf_gpu_texture_desc target_desc = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET | BMF_GPU_TEXTURE_COPY_SRC, cases[c].width, cases[c].height, 0,
                                             "copy target" };
        bmf_gpu_texture target = bmf_gpu_texture_create(&target_desc);
        bmf_gpu_bindset_desc bindset_desc;
        bmf_memset(&bindset_desc, 0, sizeof bindset_desc);
        bindset_desc.shader = GPU_TEST_SHADER_TEXTURE;
        bindset_desc.textures[0] = source;
        bindset_desc.samplers[0] = sampler;
        bmf_gpu_bindset bindset = bmf_gpu_bindset_create(&bindset_desc);
        bmf_gpu_begin_frame();
        bmf_gpu_pass_desc pass;
        bmf_memset(&pass, 0, sizeof pass);
        pass.color = target;
        pass.color_load = BMF_GPU_LOAD_CLEAR;
        bmf_gpu_begin_pass(&pass);
        bmf_gpu_draw_desc draw;
        bmf_memset(&draw, 0, sizeof draw);
        draw.pipeline = pipeline;
        draw.bindset = bindset;
        draw.vertex_count = 4;
        draw.instance_count = 1;
        bmf_gpu_draw(&draw);
        bmf_gpu_end_pass();
        bmf_gpu_end_frame();
        gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, target, cases[c].width * cases[c].height * 4), cases[c].expected, cases[c].width, cases[c].height, 0,
                               cases[c].what, __LINE__);
        bmf_gpu_texture_destroy(source);   // the bind set may outlive what it names (never drawn with again)
        bmf_gpu_bindset_destroy(bindset);
        bmf_gpu_texture_destroy(target);
    }
    bmf_gpu_pipeline_destroy(pipeline);
    bmf_gpu_sampler_destroy(sampler);
    bmf_fmt_buf(note, note_capacity, "'%s': rgba8 16 x 16 and r8 13 x 7 copied exactly", bmf_gpu_adapter_name());
    bmf_gpu_shutdown();
}

// Blend presets and the depth test through pixels (gpu.d3d11_blend_depth): left half
// premultiplied, right half additive, over a blue clear; then depth: a near quad hides a farther
// one drawn later, a nearer one drawn last shows.
static void gpu_vulkan_test_blend_depth_run(bmf_test* t, b32 software, char* note, i32 note_capacity) {
    gpu_vulkan_test_init(t, software);
    gpu_vulkan_test_shaders(t);
    i32 object_baseline = gpu_vulkan_test_object_count();
    static const f32 rects[24] = {
        0.0f, 0.0f, 32.0f, 0.0f, 0.0f, 64.0f, 32.0f, 64.0f,
        32.0f, 0.0f, 64.0f, 0.0f, 32.0f, 64.0f, 64.0f, 64.0f,
        0.0f, 0.0f, 64.0f, 0.0f, 0.0f, 64.0f, 64.0f, 64.0f,
    };
    static const u8 colors[20] = {
        128, 0, 0, 128,     // 0: half-transparent red, premultiplied
        0, 64, 0, 0,        // 1: additive green
        255, 0, 0, 255,     // 2: red
        0, 255, 0, 255,     // 3: green
        0, 0, 255, 255,     // 4: blue
    };
    bmf_gpu_buffer_desc vertex_desc = { BMF_GPU_BUFFER_VERTEX, (i32)sizeof rects, 0, rects, "rects" };
    bmf_gpu_buffer_desc instance_desc = { BMF_GPU_BUFFER_VERTEX, (i32)sizeof colors, 0, colors, "colors" };
    bmf_gpu_buffer vertices = bmf_gpu_buffer_create(&vertex_desc);
    bmf_gpu_buffer instances = bmf_gpu_buffer_create(&instance_desc);
    bmf_gpu_buffer_desc uniform_desc = { BMF_GPU_BUFFER_UNIFORM, 1024, 1, 0, "params" };
    bmf_gpu_buffer uniforms = bmf_gpu_buffer_create(&uniform_desc);
    f32 depths[4] = { 0.0f, 0.5f, 0.75f, 0.25f };
    bmf_gpu_bindset bindsets[4];
    for (i32 i = 0; i < 4; i++) {
        f32 params[4] = { 64.0f, 64.0f, depths[i], 0.0f };
        bmf_gpu_buffer_write(uniforms, i * 256, params, (i32)sizeof params);
        bmf_gpu_bindset_desc bindset_desc;
        bmf_memset(&bindset_desc, 0, sizeof bindset_desc);
        bindset_desc.shader = GPU_TEST_SHADER_COLOR;
        bindset_desc.uniforms[0] = (bmf_gpu_uniform_binding){ uniforms, i * 256, 16 };
        bindsets[i] = bmf_gpu_bindset_create(&bindset_desc);
    }
    bmf_gpu_pipeline_desc pipeline_desc = gpu_vulkan_test_color_pipeline(BMF_GPU_TOPOLOGY_TRIANGLE_STRIP, BMF_GPU_BLEND_PREMULTIPLIED, BMF_GPU_CULL_NONE,
                                                                          BMF_GPU_FORMAT_RGBA8_UNORM);
    bmf_gpu_pipeline premultiplied = bmf_gpu_pipeline_create(&pipeline_desc);
    pipeline_desc.blend = BMF_GPU_BLEND_ADDITIVE;
    bmf_gpu_pipeline additive = bmf_gpu_pipeline_create(&pipeline_desc);
    pipeline_desc.blend = BMF_GPU_BLEND_OPAQUE;
    pipeline_desc.depth_format = BMF_GPU_FORMAT_DEPTH24_STENCIL8;
    pipeline_desc.depth_test = 1;
    pipeline_desc.depth_write = 1;
    bmf_gpu_pipeline depth_tested = bmf_gpu_pipeline_create(&pipeline_desc);
    bmf_gpu_texture_desc target_desc = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET | BMF_GPU_TEXTURE_COPY_SRC, 64, 64, 0, "target" };
    bmf_gpu_texture blend_target = bmf_gpu_texture_create(&target_desc);
    bmf_gpu_texture depth_target = bmf_gpu_texture_create(&target_desc);
    bmf_gpu_texture_desc depth_desc = { BMF_GPU_FORMAT_DEPTH24_STENCIL8, BMF_GPU_TEXTURE_RENDER_TARGET, 64, 64, 0, "depth" };
    bmf_gpu_texture depth = bmf_gpu_texture_create(&depth_desc);

    bmf_gpu_begin_frame();
    bmf_gpu_pass_desc pass;
    bmf_memset(&pass, 0, sizeof pass);
    pass.color = blend_target;
    pass.color_load = BMF_GPU_LOAD_CLEAR;
    pass.clear_color = (bmf_v4){ 0.0f, 0.0f, 1.0f, 1.0f };
    bmf_gpu_begin_pass(&pass);
    bmf_gpu_draw_desc draw;
    bmf_memset(&draw, 0, sizeof draw);
    draw.vertex_buffers[0] = vertices;
    draw.vertex_buffers[1] = instances;
    draw.vertex_count = 4;
    draw.instance_count = 1;
    draw.bindset = bindsets[0];
    draw.pipeline = premultiplied;
    bmf_gpu_draw(&draw);
    draw.pipeline = additive;
    draw.first_vertex = 4;
    draw.first_instance = 1;
    bmf_gpu_draw(&draw);
    bmf_gpu_end_pass();
    pass.color = depth_target;
    pass.depth = depth;
    pass.clear_color = (bmf_v4){ 0.0f, 0.0f, 0.0f, 1.0f };
    pass.depth_load = BMF_GPU_LOAD_CLEAR;
    pass.clear_depth = 1.0f;
    bmf_gpu_begin_pass(&pass);
    draw.pipeline = depth_tested;
    draw.first_vertex = 8;      // whole target, red at depth 0.5
    draw.first_instance = 2;
    draw.bindset = bindsets[1];
    bmf_gpu_draw(&draw);
    draw.first_instance = 3;    // whole target, green at 0.75: behind, hidden
    draw.bindset = bindsets[2];
    bmf_gpu_draw(&draw);
    draw.first_vertex = 0;      // left half, blue at 0.25: in front
    draw.first_instance = 4;
    draw.bindset = bindsets[3];
    bmf_gpu_draw(&draw);
    bmf_gpu_end_pass();
    bmf_gpu_end_frame();

    // Premultiplied: rgb = src + dst * (1 - 128/255); additive: dst + src.
    static u8 expected[64 * 64 * 4];
    for (i32 y = 0; y < 64; y++) {
        for (i32 x = 0; x < 64; x++) {
            u8* p = expected + (y * 64 + x) * 4;
            if (x < 32) { p[0] = 128; p[1] = 0; p[2] = 127; p[3] = 255; }
            else        { p[0] = 0; p[1] = 64; p[2] = 255; p[3] = 255; }
        }
    }
    gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, blend_target, 64 * 64 * 4), expected, 64, 64, 0, "premultiplied and additive blend", __LINE__);
    for (i32 y = 0; y < 64; y++) {
        for (i32 x = 0; x < 64; x++) {
            u8* p = expected + (y * 64 + x) * 4;
            if (x < 32) { p[0] = 0; p[1] = 0; p[2] = 255; p[3] = 255; }
            else        { p[0] = 255; p[1] = 0; p[2] = 0; p[3] = 255; }
        }
    }
    gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, depth_target, 64 * 64 * 4), expected, 64, 64, 0, "depth test", __LINE__);
    bmf_check_eq_i64(t, bmf_gpu_get_stats().draws, 5, __FILE__, __LINE__, "five draws");
    bmf_check_eq_i64(t, bmf_gpu_get_stats().pipeline_changes, 3, __FILE__, __LINE__, "pipeline changes counted per pass");
    for (i32 i = 0; i < 4; i++) bmf_gpu_bindset_destroy(bindsets[i]);
    bmf_gpu_pipeline_destroy(premultiplied);
    bmf_gpu_pipeline_destroy(additive);
    bmf_gpu_pipeline_destroy(depth_tested);
    bmf_gpu_texture_destroy(blend_target);
    bmf_gpu_texture_destroy(depth_target);
    bmf_gpu_texture_destroy(depth);
    bmf_gpu_buffer_destroy(vertices);
    bmf_gpu_buffer_destroy(instances);
    bmf_gpu_buffer_destroy(uniforms);
    bmf_check_eq_i64(t, gpu_vulkan_test_object_count(), object_baseline, __FILE__, __LINE__, "everything released");
    bmf_fmt_buf(note, note_capacity, "'%s': blend and depth exact", bmf_gpu_adapter_name());
    bmf_gpu_shutdown();
}

// Scissor rectangles through pixels (gpu.d3d11_scissor_pixels): whole-target quads drawn with a
// scissor fill exactly its pixels (y down from the top row); a whole-target scissor equals off; a
// new pass starts with the scissor off although the previous pass ended clipped.
static void gpu_vulkan_test_scissor_run(bmf_test* t, b32 software, char* note, i32 note_capacity) {
    gpu_vulkan_test_init(t, software);
    gpu_vulkan_test_shaders(t);
    static const f32 whole[8] = { 0.0f, 0.0f, 64.0f, 0.0f, 0.0f, 64.0f, 64.0f, 64.0f };
    static const u8 colors[12] = { 255, 0, 0, 255,   0, 255, 0, 255,   0, 0, 255, 255 };   // red, green, blue
    bmf_gpu_buffer_desc vertex_desc = { BMF_GPU_BUFFER_VERTEX, (i32)sizeof whole, 0, whole, "whole" };
    bmf_gpu_buffer_desc instance_desc = { BMF_GPU_BUFFER_VERTEX, (i32)sizeof colors, 0, colors, "colors" };
    bmf_gpu_buffer vertices = bmf_gpu_buffer_create(&vertex_desc);
    bmf_gpu_buffer instances = bmf_gpu_buffer_create(&instance_desc);
    static const f32 params[64] = { 64.0f, 64.0f };   // target size; the buffer is 256 bytes, default (not dynamic)
    bmf_gpu_buffer_desc uniform_desc = { BMF_GPU_BUFFER_UNIFORM, 256, 0, params, "params" };
    bmf_gpu_buffer uniforms = bmf_gpu_buffer_create(&uniform_desc);
    bmf_gpu_bindset_desc bindset_desc;
    bmf_memset(&bindset_desc, 0, sizeof bindset_desc);
    bindset_desc.shader = GPU_TEST_SHADER_COLOR;
    bindset_desc.uniforms[0] = (bmf_gpu_uniform_binding){ uniforms, 0, 16 };
    bmf_gpu_bindset bindset = bmf_gpu_bindset_create(&bindset_desc);
    bmf_gpu_pipeline_desc pipeline_desc = gpu_vulkan_test_color_pipeline(BMF_GPU_TOPOLOGY_TRIANGLE_STRIP, BMF_GPU_BLEND_OPAQUE, BMF_GPU_CULL_NONE,
                                                                          BMF_GPU_FORMAT_RGBA8_UNORM);
    bmf_gpu_pipeline pipeline = bmf_gpu_pipeline_create(&pipeline_desc);
    bmf_gpu_texture_desc target_desc = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET | BMF_GPU_TEXTURE_COPY_SRC, 64, 64, 0, "target" };
    bmf_gpu_texture first_target = bmf_gpu_texture_create(&target_desc);
    bmf_gpu_texture second_target = bmf_gpu_texture_create(&target_desc);
    bmf_gpu_begin_frame();
    bmf_gpu_pass_desc pass;
    bmf_memset(&pass, 0, sizeof pass);
    pass.color = first_target;
    pass.color_load = BMF_GPU_LOAD_CLEAR;
    pass.clear_color = (bmf_v4){ 0.0f, 0.0f, 0.0f, 1.0f };
    bmf_gpu_begin_pass(&pass);
    bmf_gpu_draw_desc draw;
    bmf_memset(&draw, 0, sizeof draw);
    draw.pipeline = pipeline;
    draw.bindset = bindset;
    draw.vertex_buffers[0] = vertices;
    draw.vertex_buffers[1] = instances;
    draw.vertex_count = 4;
    draw.instance_count = 1;
    draw.first_instance = 0;
    draw.scissor = (bmf_gpu_scissor){ 4, 8, 20, 30 };    // red [4,24) x [8,38)
    bmf_gpu_draw(&draw);
    draw.first_instance = 1;
    draw.scissor = (bmf_gpu_scissor){ 40, 0, 24, 9 };    // green [40,64) x [0,9), touching the target's edges
    bmf_gpu_draw(&draw);
    draw.first_instance = 2;
    draw.scissor = (bmf_gpu_scissor){ 30, 50, 1, 1 };    // blue, one pixel (30, 50)
    bmf_gpu_draw(&draw);
    bmf_gpu_end_pass();
    pass.color = second_target;
    bmf_gpu_begin_pass(&pass);
    draw.first_instance = 0;
    draw.scissor = (bmf_gpu_scissor){ 0, 0, 0, 0 };      // off: the whole target, although the last pass ended clipped
    bmf_gpu_draw(&draw);
    draw.first_instance = 1;
    draw.scissor = (bmf_gpu_scissor){ 0, 0, 64, 64 };    // the whole target: the same state as off
    bmf_gpu_draw(&draw);
    bmf_gpu_end_pass();
    bmf_gpu_end_frame();
    static u8 expected[64 * 64 * 4];
    gpu_d3d11_test_fill(expected, 64, 64, 0, 0, 0, 255);
    for (i32 y = 8; y < 38; y++)
        for (i32 x = 4; x < 24; x++) expected[(y * 64 + x) * 4 + 0] = 255;
    for (i32 y = 0; y < 9; y++)
        for (i32 x = 40; x < 64; x++) expected[(y * 64 + x) * 4 + 1] = 255;
    expected[(50 * 64 + 30) * 4 + 2] = 255;
    gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, first_target, 64 * 64 * 4), expected, 64, 64, 0, "scissored quads", __LINE__);
    gpu_d3d11_test_fill(expected, 64, 64, 0, 255, 0, 255);
    gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, second_target, 64 * 64 * 4), expected, 64, 64, 0, "a pass starts unclipped", __LINE__);
    bmf_check_eq_i64(t, bmf_gpu_get_stats().scissor_changes, 3, __FILE__, __LINE__, "scissor changes: 3 in the first pass, 0 in the second");
    bmf_gpu_bindset_destroy(bindset);
    bmf_gpu_pipeline_destroy(pipeline);
    bmf_gpu_texture_destroy(first_target);
    bmf_gpu_texture_destroy(second_target);
    bmf_gpu_buffer_destroy(vertices);
    bmf_gpu_buffer_destroy(instances);
    bmf_gpu_buffer_destroy(uniforms);
    bmf_fmt_buf(note, note_capacity, "'%s': scissor rectangles exact", bmf_gpu_adapter_name());
    bmf_gpu_shutdown();
}

// `flat` varyings (gpu.d3d11_flat_varying, tests/shaders/flat.bsl): one triangle with a red, a green
// and a blue vertex; on the left half every pixel is the first (provoking) vertex's color with the
// flat uint corner id 1 in alpha; on the right half the smooth varying is interpolated. Vulkan's
// provoking vertex is the first one, as D3D's.
static void gpu_vulkan_test_flat_run(bmf_test* t, b32 software, char* note, i32 note_capacity) {
    gpu_vulkan_test_init(t, software);
    gpu_vulkan_test_shaders(t);
    static const f32 positions[6] = { 2.0f, 2.0f, 62.0f, 2.0f, 2.0f, 62.0f };
    static const u8 colors[12] = { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255 };
    bmf_gpu_buffer_desc position_desc = { BMF_GPU_BUFFER_VERTEX, (i32)sizeof positions, 0, positions, "flat positions" };
    bmf_gpu_buffer_desc color_desc = { BMF_GPU_BUFFER_VERTEX, (i32)sizeof colors, 0, colors, "flat colors" };
    bmf_gpu_buffer position_buffer = bmf_gpu_buffer_create(&position_desc);
    bmf_gpu_buffer color_buffer = bmf_gpu_buffer_create(&color_desc);
    bmf_gpu_pipeline_desc pipeline_desc;
    bmf_memset(&pipeline_desc, 0, sizeof pipeline_desc);
    pipeline_desc.shader = GPU_TEST_SHADER_FLAT;
    pipeline_desc.vertex_buffer_count = 2;
    pipeline_desc.vertex_buffers[0] = (bmf_gpu_vertex_layout){ 8, BMF_GPU_STEP_VERTEX, 1, { { BMF_GPU_VERTEX_F32X2, 0, 0 } } };
    pipeline_desc.vertex_buffers[1] = (bmf_gpu_vertex_layout){ 4, BMF_GPU_STEP_VERTEX, 1, { { BMF_GPU_VERTEX_U8X4_UNORM, 0, 1 } } };
    pipeline_desc.topology = BMF_GPU_TOPOLOGY_TRIANGLE_LIST;
    pipeline_desc.color_format = BMF_GPU_FORMAT_RGBA8_UNORM;
    pipeline_desc.label = "flat";
    bmf_gpu_pipeline pipeline = bmf_gpu_pipeline_create(&pipeline_desc);
    bmf_gpu_texture_desc target_desc = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET | BMF_GPU_TEXTURE_COPY_SRC, 64, 64, 0, "flat target" };
    bmf_gpu_texture target = bmf_gpu_texture_create(&target_desc);
    bmf_gpu_begin_frame();
    bmf_gpu_pass_desc pass;
    bmf_memset(&pass, 0, sizeof pass);
    pass.color = target;
    pass.color_load = BMF_GPU_LOAD_CLEAR;
    pass.clear_color = (bmf_v4){ 0.0f, 0.0f, 0.0f, 1.0f };
    bmf_gpu_begin_pass(&pass);
    bmf_gpu_draw_desc draw;
    bmf_memset(&draw, 0, sizeof draw);
    draw.pipeline = pipeline;
    draw.vertex_buffers[0] = position_buffer;
    draw.vertex_buffers[1] = color_buffer;
    draw.vertex_count = 3;
    draw.instance_count = 1;
    bmf_gpu_draw(&draw);
    bmf_gpu_end_pass();
    bmf_gpu_end_frame();
    const u8* pixels = gpu_vulkan_test_read(t, target, 64 * 64 * 4);
    i32 flat_pixels = 0, flat_wrong = 0, first_wrong = -1, smooth_green = 0, smooth_blue = 0;
    for (i32 y = 3; y < 61; y++) {
        for (i32 x = 3; x < 61; x++) {
            if (x + y >= 58) continue;   // well inside the triangle (its long edge is x + y = 63)
            const u8* p = pixels + (y * 64 + x) * 4;
            if (x < 31) {
                flat_pixels++;
                if (p[0] != 255 || p[1] != 0 || p[2] != 0 || p[3] != 1) { flat_wrong++; if (first_wrong < 0) first_wrong = y * 64 + x; }
            } else if (x > 32) {
                smooth_green += p[1] > 0;
                smooth_blue += p[2] > 0;
            }
        }
    }
    char message[200];
    bmf_fmt_buf(message, (i32)sizeof message, "flat: %i of %i left-half pixels are not the first vertex's (255, 0, 0, corner 1); first at (%i, %i)",
                flat_wrong, flat_pixels, first_wrong < 0 ? -1 : first_wrong % 64, first_wrong < 0 ? -1 : first_wrong / 64);
    bmf_check(t, flat_pixels > 500 && flat_wrong == 0, __FILE__, __LINE__, message);
    bmf_check(t, smooth_green > 100 && smooth_blue > 100, __FILE__, __LINE__, "smooth: the right half is interpolated (green and blue appear)");
    bmf_gpu_texture_destroy(target);
    bmf_gpu_pipeline_destroy(pipeline);
    bmf_gpu_buffer_destroy(position_buffer);
    bmf_gpu_buffer_destroy(color_buffer);
    bmf_fmt_buf(note, note_capacity, "'%s': %i flat pixels exact", bmf_gpu_adapter_name(), flat_pixels);
    bmf_gpu_shutdown();
}

// Rows land in their place through draws and the banded readback (3-11's note: clears alone cannot
// show a misplaced row). A 2100 x 1000 RGBA8 texture whose every row differs is point-sampled into
// a BGRA8 target of the same size (read in two 8 MiB bands, BGRA swapped to RGBA); then the target
// itself is sampled in the next pass into a second target (a render target read as a texture: its
// pass leaves it in SHADER_READ_ONLY_OPTIMAL) and read back too. Both must equal the texture.
static void gpu_vulkan_test_rows_run(bmf_test* t, b32 software, char* note, i32 note_capacity) {
    gpu_vulkan_test_init(t, software);
    gpu_vulkan_test_shaders(t);
    enum { W = 2100, H = 1000 };
    static u8 source_pixels[W * H * 4];
    for (i32 y = 0; y < H; y++) {
        for (i32 x = 0; x < W; x++) {
            u8* p = source_pixels + ((i64)y * W + x) * 4;
            p[0] = (u8)y;              // the row, low byte
            p[1] = (u8)(y >> 8);       // and high byte
            p[2] = (u8)(x * 7);
            p[3] = (u8)(x >> 3);
        }
    }
    bmf_gpu_sampler_desc sampler_desc = { BMF_GPU_FILTER_NEAREST, BMF_GPU_ADDRESS_CLAMP, "point" };
    bmf_gpu_sampler sampler = bmf_gpu_sampler_create(&sampler_desc);
    bmf_gpu_texture_desc source_desc = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_SAMPLED, W, H, source_pixels, "row-coded source" };
    bmf_gpu_texture source = bmf_gpu_texture_create(&source_desc);
    bmf_gpu_texture_desc first_desc = { BMF_GPU_FORMAT_BGRA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET | BMF_GPU_TEXTURE_SAMPLED | BMF_GPU_TEXTURE_COPY_SRC, W, H, 0, "first" };
    bmf_gpu_texture first = bmf_gpu_texture_create(&first_desc);
    bmf_gpu_texture_desc second_desc = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET | BMF_GPU_TEXTURE_COPY_SRC, W, H, 0, "second" };
    bmf_gpu_texture second = bmf_gpu_texture_create(&second_desc);
    bmf_gpu_pipeline_desc pipeline_desc;
    bmf_memset(&pipeline_desc, 0, sizeof pipeline_desc);
    pipeline_desc.shader = GPU_TEST_SHADER_TEXTURE;
    pipeline_desc.topology = BMF_GPU_TOPOLOGY_TRIANGLE_STRIP;
    pipeline_desc.color_format = BMF_GPU_FORMAT_BGRA8_UNORM;
    bmf_gpu_pipeline to_bgra = bmf_gpu_pipeline_create(&pipeline_desc);
    pipeline_desc.color_format = BMF_GPU_FORMAT_RGBA8_UNORM;
    bmf_gpu_pipeline to_rgba = bmf_gpu_pipeline_create(&pipeline_desc);
    bmf_gpu_bindset bindsets[2];
    for (i32 i = 0; i < 2; i++) {
        bmf_gpu_bindset_desc bindset_desc;
        bmf_memset(&bindset_desc, 0, sizeof bindset_desc);
        bindset_desc.shader = GPU_TEST_SHADER_TEXTURE;
        bindset_desc.textures[0] = i == 0 ? source : first;
        bindset_desc.samplers[0] = sampler;
        bindsets[i] = bmf_gpu_bindset_create(&bindset_desc);
    }
    bmf_gpu_begin_frame();
    for (i32 i = 0; i < 2; i++) {
        bmf_gpu_pass_desc pass;
        bmf_memset(&pass, 0, sizeof pass);
        pass.color = i == 0 ? first : second;
        pass.color_load = BMF_GPU_LOAD_CLEAR;
        bmf_gpu_begin_pass(&pass);
        bmf_gpu_draw_desc draw;
        bmf_memset(&draw, 0, sizeof draw);
        draw.pipeline = i == 0 ? to_bgra : to_rgba;
        draw.bindset = bindsets[i];
        draw.vertex_count = 4;
        draw.instance_count = 1;
        bmf_gpu_draw(&draw);
        bmf_gpu_end_pass();
    }
    bmf_gpu_end_frame();
    u64 serial_before = gpu_vulkan.submitted_serial;
    gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, first, (i64)W * H * 4), source_pixels, W, H, 0, "a drawn bgra8 target read in two bands", __LINE__);
    bmf_check_eq_u64(t, gpu_vulkan.submitted_serial - serial_before, 2, __FILE__, __LINE__, "two band submits");
    gpu_d3d11_test_compare(t, gpu_vulkan_test_read(t, second, (i64)W * H * 4), source_pixels, W, H, 0, "the drawn target sampled in the next pass", __LINE__);
    for (i32 i = 0; i < 2; i++) bmf_gpu_bindset_destroy(bindsets[i]);
    bmf_gpu_pipeline_destroy(to_bgra);
    bmf_gpu_pipeline_destroy(to_rgba);
    bmf_gpu_texture_destroy(source);
    bmf_gpu_texture_destroy(first);
    bmf_gpu_texture_destroy(second);
    bmf_gpu_sampler_destroy(sampler);
    bmf_fmt_buf(note, note_capacity, "'%s': %i x %i rows in place", bmf_gpu_adapter_name(), W, H);
    bmf_gpu_shutdown();
}

static void test_gpu_vulkan_triangle_pixels(bmf_test* t) { gpu_vulkan_test_two_devices(t, gpu_vulkan_test_triangle_run); }
static void test_gpu_vulkan_texture_sampling(bmf_test* t) { gpu_vulkan_test_two_devices(t, gpu_vulkan_test_sampling_run); }
static void test_gpu_vulkan_blend_depth(bmf_test* t) { gpu_vulkan_test_two_devices(t, gpu_vulkan_test_blend_depth_run); }
static void test_gpu_vulkan_scissor_pixels(bmf_test* t) { gpu_vulkan_test_two_devices(t, gpu_vulkan_test_scissor_run); }
static void test_gpu_vulkan_flat_varying(bmf_test* t) { gpu_vulkan_test_two_devices(t, gpu_vulkan_test_flat_run); }
static void test_gpu_vulkan_readback_rows(bmf_test* t) { gpu_vulkan_test_two_devices(t, gpu_vulkan_test_rows_run); }

// Expected crash: sampling a texture that was left in another layout stops at the draw's debug
// check, before the driver sees it (the layout transitions of 3-12 keep sampled textures in
// SHADER_READ_ONLY_OPTIMAL; this test moves one away by hand).
static void test_gpu_vulkan_draw_layout_check_panics(bmf_test* t) {
    gpu_vulkan_test_init(t, 0);
    gpu_vulkan_test_shaders(t);
    static const u8 pixel[4] = { 255, 255, 255, 255 };
    bmf_gpu_texture_desc texture_desc = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_SAMPLED, 1, 1, pixel, "texture" };
    bmf_gpu_texture texture = bmf_gpu_texture_create(&texture_desc);
    bmf_gpu_sampler_desc sampler_desc = { BMF_GPU_FILTER_NEAREST, BMF_GPU_ADDRESS_CLAMP, "point" };
    bmf_gpu_bindset_desc bindset_desc;
    bmf_memset(&bindset_desc, 0, sizeof bindset_desc);
    bindset_desc.shader = GPU_TEST_SHADER_TEXTURE;
    bindset_desc.textures[0] = texture;
    bindset_desc.samplers[0] = bmf_gpu_sampler_create(&sampler_desc);
    bmf_gpu_bindset bindset = bmf_gpu_bindset_create(&bindset_desc);
    bmf_gpu_pipeline_desc pipeline_desc;
    bmf_memset(&pipeline_desc, 0, sizeof pipeline_desc);
    pipeline_desc.shader = GPU_TEST_SHADER_TEXTURE;
    pipeline_desc.topology = BMF_GPU_TOPOLOGY_TRIANGLE_STRIP;
    pipeline_desc.color_format = BMF_GPU_FORMAT_RGBA8_UNORM;
    bmf_gpu_pipeline pipeline = bmf_gpu_pipeline_create(&pipeline_desc);
    bmf_gpu_texture_desc target_desc = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET, 4, 4, 0, "target" };
    bmf_gpu_texture target = bmf_gpu_texture_create(&target_desc);
    bmf_gpu_begin_frame();
    gpu_vulkan_transition(gpu_vulkan_commands(), gpu_handle_slot(texture.id), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0);   // as a missing transition back would leave it
    bmf_gpu_pass_desc pass;
    bmf_memset(&pass, 0, sizeof pass);
    pass.color = target;
    bmf_gpu_begin_pass(&pass);
    bmf_gpu_draw_desc draw;
    bmf_memset(&draw, 0, sizeof draw);
    draw.pipeline = pipeline;
    draw.bindset = bindset;
    draw.vertex_count = 4;
    draw.instance_count = 1;
    bmf_gpu_draw(&draw);   // panics: "gpu_vulkan_draw: a sampled texture is not in SHADER_READ_ONLY_OPTIMAL"
    bmf_gpu_end_pass();
    bmf_gpu_end_frame();
    bmf_gpu_shutdown();
}

// The driver acceptance of the shader compiler's SPIR-V (3-04, checked here): a pipeline for every
// runtime and test shader (draw2d, color, coverage, flat, names, texture), each with a vertex
// layout that feeds every attr(N) of its vertex input, for every color format, with and without
// depth, and for the color shader every topology, blend, cull and depth state of gpu.h.
static void gpu_vulkan_test_every_pipeline_run(bmf_test* t, b32 software, char* note, i32 note_capacity) {
    gpu_vulkan_test_init(t, software);
    gpu_vulkan_test_shaders(t);
    i32 object_baseline = gpu_vulkan_test_object_count();
    typedef struct { i32 shader; i32 stride; i32 count; bmf_gpu_vertex_attribute attributes[BMF_GPU_MAX_VERTEX_ATTRIBUTES]; } shader_inputs;
    static const shader_inputs inputs[] = {
        { BMF_SHADER_DRAW2D, 48, 7, { { BMF_GPU_VERTEX_F32X2, 0, 0 }, { BMF_GPU_VERTEX_F32X2, 8, 1 }, { BMF_GPU_VERTEX_F32, 16, 2 }, { BMF_GPU_VERTEX_U8X4_UNORM, 20, 3 },
                                      { BMF_GPU_VERTEX_F32X4, 24, 4 }, { BMF_GPU_VERTEX_U32, 40, 5 }, { BMF_GPU_VERTEX_U32, 44, 6 } } },
        { GPU_TEST_SHADER_COLOR, 12, 2, { { BMF_GPU_VERTEX_F32X2, 0, 0 }, { BMF_GPU_VERTEX_U8X4_UNORM, 8, 1 } } },
        { GPU_TEST_SHADER_COVERAGE, 40, 5, { { BMF_GPU_VERTEX_F32X2, 0, 0 }, { BMF_GPU_VERTEX_F32X4, 8, 2 }, { BMF_GPU_VERTEX_U32, 24, 3 }, { BMF_GPU_VERTEX_F32, 28, 5 },
                                             { BMF_GPU_VERTEX_F32X3, 28, 6 } } },
        { GPU_TEST_SHADER_FLAT, 12, 2, { { BMF_GPU_VERTEX_F32X2, 0, 0 }, { BMF_GPU_VERTEX_U8X4_UNORM, 8, 1 } } },
        { GPU_TEST_SHADER_NAMES, 8, 1, { { BMF_GPU_VERTEX_F32X2, 0, 0 } } },
        { GPU_TEST_SHADER_TEXTURE, 0, 0, { { BMF_GPU_VERTEX_F32, 0, 0 } } },
    };
    static const bmf_gpu_format formats[4] = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_FORMAT_RGBA8_UNORM_SRGB, BMF_GPU_FORMAT_BGRA8_UNORM, BMF_GPU_FORMAT_R8_UNORM };
    i32 made = 0;
    i64 start = bmf_platform_time_ns();
    for (i32 s = 0; s < (i32)(sizeof inputs / sizeof inputs[0]); s++) {
        for (i32 f = 0; f < 4; f++) {
            for (i32 depth = 0; depth < 2; depth++) {
                bmf_gpu_pipeline_desc desc;
                bmf_memset(&desc, 0, sizeof desc);
                desc.shader = inputs[s].shader;
                desc.vertex_buffer_count = inputs[s].count ? 1 : 0;
                desc.vertex_buffers[0].stride = inputs[s].stride;
                desc.vertex_buffers[0].step = inputs[s].shader == BMF_SHADER_DRAW2D ? BMF_GPU_STEP_INSTANCE : BMF_GPU_STEP_VERTEX;
                desc.vertex_buffers[0].attribute_count = inputs[s].count;
                for (i32 a = 0; a < inputs[s].count; a++) desc.vertex_buffers[0].attributes[a] = inputs[s].attributes[a];
                desc.topology = BMF_GPU_TOPOLOGY_TRIANGLE_STRIP;
                desc.blend = BMF_GPU_BLEND_PREMULTIPLIED;
                desc.color_format = formats[f];
                desc.depth_format = depth ? BMF_GPU_FORMAT_DEPTH24_STENCIL8 : BMF_GPU_FORMAT_NONE;
                desc.depth_test = depth;
                desc.label = "every shader";
                bmf_gpu_pipeline pipeline = bmf_gpu_pipeline_create(&desc);
                made += gpu_vulkan.pipelines[gpu_handle_slot(pipeline.id)] != 0;
                bmf_gpu_pipeline_destroy(pipeline);
            }
        }
    }
    // The color shader in every state: 3 topologies x 3 blends x 3 culls x 4 depth states.
    for (i32 topology = 0; topology < 3; topology++) {
        for (i32 blend = 0; blend < 3; blend++) {
            for (i32 cull = 0; cull < 3; cull++) {
                for (i32 depth = 0; depth < 4; depth++) {
                    bmf_gpu_pipeline_desc desc = gpu_vulkan_test_color_pipeline((bmf_gpu_topology)topology, (bmf_gpu_blend)blend, (bmf_gpu_cull)cull, BMF_GPU_FORMAT_BGRA8_UNORM);
                    desc.depth_format = depth ? BMF_GPU_FORMAT_DEPTH24_STENCIL8 : BMF_GPU_FORMAT_NONE;
                    desc.depth_test = depth == 1 || depth == 3;
                    desc.depth_write = depth >= 2;
                    bmf_gpu_pipeline pipeline = bmf_gpu_pipeline_create(&desc);
                    made += gpu_vulkan.pipelines[gpu_handle_slot(pipeline.id)] != 0;
                    bmf_gpu_pipeline_destroy(pipeline);
                }
            }
        }
    }
    i64 ms = (bmf_platform_time_ns() - start) / 1000000;
    bmf_check_eq_i64(t, made, 6 * 4 * 2 + 3 * 3 * 3 * 4, __FILE__, __LINE__, "every pipeline created");
    bmf_check_eq_i64(t, gpu_vulkan_test_object_count(), object_baseline, __FILE__, __LINE__, "every pipeline destroyed");
    bmf_fmt_buf(note, note_capacity, "'%s': %i pipelines of 6 shaders created and destroyed in %li ms", bmf_gpu_adapter_name(), made, ms);
    bmf_gpu_shutdown();
}

static void test_gpu_vulkan_every_pipeline(bmf_test* t) { gpu_vulkan_test_two_devices(t, gpu_vulkan_test_every_pipeline_run); }

// ---------------------------------------------------------------- task 3-14: the Win32 swapchain
#if BMF_OS_WINDOWS || BMF_OS_LINUX   // Android: the test runner has no window (3-33: the APK)
// Starts the Vulkan backend on a window (hardware: a CPU device cannot present).
static void gpu_vulkan_test_window_init(bmf_test* t, void* window, i32 width, i32 height, b32 vsync) {
    bmf_gpu_desc desc;
    bmf_memset(&desc, 0, sizeof desc);
    desc.backend = BMF_GPU_BACKEND_VULKAN;
    desc.window = window;
    desc.surface_width = width;
    desc.surface_height = height;
    desc.vsync = vsync;
    desc.debug_layer = 1;
    bmf_err err = bmf_gpu_init(&desc);
    bmf_check_eq_i64(t, err, BMF_OK, __FILE__, __LINE__, bmf_gpu_unavailable_reason());
    if (err != BMF_OK) bmf_panic("gpu vulkan test: Vulkan init with a window failed (bmf_gpu_unavailable_reason in the check above)");
}
#endif

#if BMF_OS_WINDOWS
// Resizes the window's outer frame, handles its events and tells the GPU the new client size (as
// the engine does on BMF_EVENT_RESIZED). Returns the client size.
static void gpu_vulkan_test_window_resize(void* window, i32 outer_width, i32 outer_height, i32* client_width, i32* client_height) {
    SetWindowPos((HWND)window, 0, 0, 0, outer_width, outer_height, WIN32_SWP_NOMOVE | WIN32_SWP_NOZORDER | WIN32_SWP_NOACTIVATE);
    bmf_platform_poll_events();
    bmf_event event;
    while (bmf_platform_event_pop(&event)) {}
    RECT client;
    GetClientRect((HWND)window, &client);
    *client_width = client.right - client.left;
    *client_height = client.bottom - client.top;
    if (*client_width > 0 && *client_height > 0) bmf_gpu_surface_resize(*client_width, *client_height);
}

// Plan acceptance (3-14), gpu.d3d11_surface_present and gpu.d3d11_resize_stress mirrored: hidden,
// shown, minimized and restored windows; forced OUT_OF_DATE (acquire) and SUBOPTIMAL (present)
// make the swapchain again; a window resized before the GPU is told; 1000 resizes without object
// growth; never more than one frame in flight; FIFO with vsync, MAILBOX or IMMEDIATE without.
static void test_gpu_vulkan_surface_present(bmf_test* t) {
    i32 width = 0, height = 0;
    void* window = gpu_d3d11_test_window(t, &width, &height);
    gpu_vulkan_test_window_init(t, window, width, height, 0);
    bmf_check(t, gpu_vulkan.surface != 0 && gpu_vulkan.swapchain != 0, __FILE__, __LINE__, "surface and swapchain");
    bmf_check(t, bmf_gpu_surface_format() == BMF_GPU_FORMAT_BGRA8_UNORM && gpu_vulkan.image_formats[gpu_vulkan.surface_slot] == VK_FORMAT_B8G8R8A8_UNORM,
              __FILE__, __LINE__, "surface format BGRA8 UNORM (D3D11's back buffer)");
    bmf_check(t, gpu_vulkan.present_mode == VK_PRESENT_MODE_MAILBOX_KHR || gpu_vulkan.present_mode == VK_PRESENT_MODE_IMMEDIATE_KHR, __FILE__, __LINE__,
              "no vsync: MAILBOX or IMMEDIATE");
    bmf_check(t, gpu_vulkan.swapchain_image_count >= 2 && gpu_vulkan.swapchain_image_count <= 3, __FILE__, __LINE__, "2 or 3 images");
    i32 w = 0, h = 0;
    bmf_gpu_texture_size(bmf_gpu_surface(), &w, &h);
    bmf_check(t, w == width && h == height && gpu_vulkan.swapchain_extent.width == (u32)width && gpu_vulkan.swapchain_extent.height == (u32)height,
              __FILE__, __LINE__, "surface and swapchain size are the client size");
    u32 image_count = gpu_vulkan.swapchain_image_count;
    VkPresentModeKHR mode = gpu_vulkan.present_mode;

    // A hidden window: frames present or are skipped, never blocked.
    i32 hidden_usable = 0;
    i64 hidden_start = bmf_platform_time_ns();
    for (i32 i = 0; i < 10; i++) hidden_usable += gpu_d3d11_test_frame((f32)i / 10.0f);
    i64 hidden_ms = (bmf_platform_time_ns() - hidden_start) / 1000000;
    bmf_check(t, (i32)gpu_vulkan.presents <= hidden_usable && hidden_ms < 5000, __FILE__, __LINE__, "hidden: presents only in usable frames, no hang");
    bmf_check_eq_i64(t, bmf_gpu_get_stats().passes, 1, __FILE__, __LINE__, "one pass in the last frame");

    // Shown: frames present.
    ShowWindow((HWND)window, WIN32_SW_SHOWNOACTIVATE);
    bmf_platform_poll_events();
    u64 presents_before = gpu_vulkan.presents;
    for (i32 i = 0; i < 10; i++) gpu_d3d11_test_frame(0.5f);
    u64 shown_presents = gpu_vulkan.presents - presents_before;
    bmf_check(t, shown_presents >= 9, __FILE__, __LINE__, "a shown window presents its frames");

    // Minimized: frames are skipped without waiting until restore.
    ShowWindow((HWND)window, WIN32_SW_MINIMIZE);
    bmf_platform_poll_events();
    i32 minimized_usable = 0;
    i64 minimized_start = bmf_platform_time_ns();
    for (i32 i = 0; i < 10; i++) minimized_usable += gpu_d3d11_test_frame(0.5f);
    i64 minimized_ms = (bmf_platform_time_ns() - minimized_start) / 1000000;
    ShowWindow((HWND)window, WIN32_SW_RESTORE);
    bmf_platform_poll_events();
    u64 presents_restored = gpu_vulkan.presents;
    for (i32 i = 0; i < 10; i++) gpu_d3d11_test_frame(0.5f);
    u64 restored_presents = gpu_vulkan.presents - presents_restored;
    bmf_check_eq_i64(t, minimized_usable, 0, __FILE__, __LINE__, "minimized: no frame is usable");
    bmf_check(t, minimized_ms < 500, __FILE__, __LINE__, "minimized frames do not block");
    bmf_check(t, restored_presents >= 9, __FILE__, __LINE__, "restored window presents again");

    // OUT_OF_DATE at acquire (forced): that frame is skipped, the next one makes the swapchain
    // again and presents. SUBOPTIMAL at present (forced): presented, made again before the next.
    u64 creates = gpu_vulkan.swapchain_creates;
    gpu_vulkan_test_failure.call = "vkAcquireNextImageKHR";
    gpu_vulkan_test_failure.result = VK_ERROR_OUT_OF_DATE_KHR;
    b32 out_of_date_usable = gpu_d3d11_test_frame(0.5f);
    b32 next_usable = gpu_d3d11_test_frame(0.5f);
    bmf_check(t, !out_of_date_usable && next_usable && gpu_vulkan.swapchain_creates == creates + 1, __FILE__, __LINE__,
              "OUT_OF_DATE: the frame is skipped, the swapchain made again, the next frame presents");
    u64 presents_suboptimal = gpu_vulkan.presents;
    gpu_vulkan_test_failure.call = "vkQueuePresentKHR";
    gpu_vulkan_test_failure.result = VK_SUBOPTIMAL_KHR;
    gpu_d3d11_test_frame(0.5f);
    b32 stale_after_suboptimal = gpu_vulkan.swapchain_stale;
    gpu_d3d11_test_frame(0.5f);
    bmf_check(t, stale_after_suboptimal && !gpu_vulkan.swapchain_stale && gpu_vulkan.swapchain_creates == creates + 2 &&
                     gpu_vulkan.presents == presents_suboptimal + 2,
              __FILE__, __LINE__, "SUBOPTIMAL: presented, the swapchain made again before the next frame");

    // The window resized before the GPU is told (the event not handled yet): frames are skipped or
    // still present the old size, nothing breaks; after bmf_gpu_surface_resize the new size presents.
    RECT outer;
    GetWindowRect((HWND)window, &outer);
    i32 outer_width = outer.right - outer.left, outer_height = outer.bottom - outer.top;
    SetWindowPos((HWND)window, 0, 0, 0, outer_width + 64, outer_height + 32, WIN32_SWP_NOMOVE | WIN32_SWP_NOZORDER | WIN32_SWP_NOACTIVATE);
    i32 early_usable = 0;
    for (i32 i = 0; i < 3; i++) early_usable += gpu_d3d11_test_frame(0.25f);
    i32 client_width = 0, client_height = 0;
    gpu_vulkan_test_window_resize(window, outer_width + 64, outer_height + 32, &client_width, &client_height);
    u64 presents_resized = gpu_vulkan.presents;
    for (i32 i = 0; i < 3; i++) gpu_d3d11_test_frame(0.25f);
    bmf_check(t, gpu_vulkan.presents - presents_resized == 3 && gpu_vulkan.swapchain_extent.width == (u32)client_width &&
                     gpu_vulkan.swapchain_extent.height == (u32)client_height && client_width == width + 64,
              __FILE__, __LINE__, "after bmf_gpu_surface_resize the new size presents");

    // 1000 resizes, each with a frame: nothing grows. Counted after a resize and one frame on both
    // sides (the window's framebuffers are made per image as frames use them).
    gpu_vulkan_test_window_resize(window, outer_width, outer_height, &client_width, &client_height);
    gpu_d3d11_test_frame(0.0f);
    i32 objects_before = gpu_vulkan_test_object_count();
    u64 creates_before = gpu_vulkan.swapchain_creates, presents_before_resizes = gpu_vulkan.presents, skipped_before = gpu_vulkan.skipped_frames;
    i64 start = bmf_platform_time_ns();
    for (i32 i = 0; i < 1000; i++) {
        gpu_vulkan_test_window_resize(window, 200 + (i * 37) % 900, 150 + (i * 53) % 700, &client_width, &client_height);
        gpu_d3d11_test_frame((f32)(i % 10) / 10.0f);
    }
    gpu_vulkan_test_window_resize(window, outer_width, outer_height, &client_width, &client_height);
    gpu_d3d11_test_frame(0.0f);
    i64 resize_ms = (bmf_platform_time_ns() - start) / 1000000;
    i32 objects_after = gpu_vulkan_test_object_count();
    u64 resize_creates = gpu_vulkan.swapchain_creates - creates_before, resize_presents = gpu_vulkan.presents - presents_before_resizes;
    bmf_check_eq_i64(t, objects_after, objects_before, __FILE__, __LINE__, "object count stable after 1000 resizes");
    bmf_check(t, resize_creates >= 1000 && resize_presents >= 1000, __FILE__, __LINE__, "every resize made a swapchain and presented");
    bmf_check(t, client_width == width && client_height == height && gpu_vulkan.swapchain_extent.width == (u32)width, __FILE__, __LINE__,
              "back to the first size");
    bmf_check_eq_u64(t, gpu_vulkan.frames_in_flight_max, 1, __FILE__, __LINE__, "never more than one frame in flight");
    u64 skipped = gpu_vulkan.skipped_frames - skipped_before;
    bmf_gpu_shutdown();
    bmf_check(t, gpu_vulkan.surface == 0 && gpu_vulkan.swapchain == 0 && gpu_vulkan.device == 0, __FILE__, __LINE__, "shutdown releases the swapchain and the surface");

    // Vsync: FIFO; frames present at the display's rate.
    gpu_vulkan_test_window_init(t, window, width, height, 1);
    bmf_check(t, gpu_vulkan.present_mode == VK_PRESENT_MODE_FIFO_KHR, __FILE__, __LINE__, "vsync: FIFO");
    u64 vsync_presents = gpu_vulkan.presents;
    i64 vsync_start = bmf_platform_time_ns();
    for (i32 i = 0; i < 10; i++) gpu_d3d11_test_frame(0.5f);
    i64 vsync_ms = (bmf_platform_time_ns() - vsync_start) / 1000000;
    vsync_presents = gpu_vulkan.presents - vsync_presents;
    bmf_check(t, vsync_presents >= 9 && gpu_vulkan.frames_in_flight_max == 1, __FILE__, __LINE__, "vsync: frames present, one in flight");
    u32 vsync_images = gpu_vulkan.swapchain_image_count;
    bmf_gpu_shutdown();

    static const char* const modes[4] = { "immediate", "mailbox", "fifo", "fifo_relaxed" };
    char note[900];
    bmf_fmt_buf(note, (i32)sizeof note,
                "no vsync: %s, %u images; hidden: %i/10 usable in %li ms; shown: %lu/10 presents; minimized: %i/10 usable in %li ms; restored: %lu/10 presents; "
                "resized before the event: %i/3 usable; 1000 resizes + frames in %li ms: %lu swapchains, %lu presents, %lu skipped, objects %i -> %i; "
                "vsync: fifo, %u images, 10 frames in %li ms (%lu presents)",
                mode < 4 ? modes[mode] : "?", image_count, hidden_usable, hidden_ms, shown_presents, minimized_usable, minimized_ms, restored_presents,
                early_usable, resize_ms, resize_creates, resize_presents, skipped, objects_before, objects_after, vsync_images, vsync_ms, vsync_presents);
    bmf_test_note(t, note);
    bmf_platform_window_close();
    bmf_platform_poll_events();
    bmf_event event;
    while (bmf_platform_event_pop(&event)) {}
}

// ---------------------------------------------------------------- task 3-33: the surface's lifecycle
// Android's window comes and goes; the same backend code runs here on a Win32 window:
// gpu_vulkan_window_lost (what Android's WINDOW_DESTROYED calls) outside and inside a frame
// releases the swapchain and the surface at once; frames are skipped while the native window is
// gone (gpu_vulkan_test_window_gone) and the window stays claimed; once it is back the next frame
// makes a surface and a swapchain and presents; forced VK_ERROR_SURFACE_LOST_KHR at acquire, at
// present and at the capabilities query take the same path; the window was claimed before every
// swapchain (Android: no CPU placeholder frame can connect first); 200 loss cycles leave the
// object count unchanged; the identity pre-transform on a rotated surface (a forced
// currentTransform) makes SUBOPTIMAL expected, so no new swapchain; Android's R8G8B8A8_UNORM
// surface format (forced where the driver offers it) is reported as RGBA8_UNORM and a red clear
// reads back as red.
static void gpu_vulkan_test_clear_surface(bmf_v4 color) {
    bmf_gpu_pass_desc pass;
    bmf_memset(&pass, 0, sizeof pass);
    pass.color = bmf_gpu_surface();
    pass.color_load = BMF_GPU_LOAD_CLEAR;
    pass.clear_color = color;
    pass.label = "vulkan test lifecycle";
    bmf_gpu_begin_pass(&pass);
    bmf_gpu_end_pass();
}

static void test_gpu_vulkan_surface_lifecycle(bmf_test* t) {
    i32 width = 0, height = 0;
    void* window = gpu_d3d11_test_window(t, &width, &height);
    ShowWindow((HWND)window, WIN32_SW_SHOWNOACTIVATE);
    bmf_platform_poll_events();
    bmf_event event;
    while (bmf_platform_event_pop(&event)) {}
    gpu_vulkan_test_window_init(t, window, width, height, 0);
    for (i32 i = 0; i < 3; i++) gpu_d3d11_test_frame(0.5f);
    bmf_check(t, gpu_vulkan.window_claimed && gpu_vulkan.surface_creates == 1 && gpu_vulkan.swapchain_transform == VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR,
              __FILE__, __LINE__, "the window is claimed with the first surface; identity pre-transform");

    // Lost outside a frame with the window gone: released at once, frames skipped, the claim kept.
    u64 presents = gpu_vulkan.presents;
    gpu_vulkan_test_window_gone = 1;
    gpu_vulkan_window_lost();
    b32 released = gpu_vulkan.surface == 0 && gpu_vulkan.swapchain == 0 && gpu_vulkan.swapchain_image_count == 0 && gpu_vulkan.surface_losses == 1;
    i32 gone_usable = 0;
    for (i32 i = 0; i < 5; i++) gone_usable += gpu_d3d11_test_frame(0.5f);
    bmf_gpu_surface_resize(width, height);   // a resize event while there is no window: remembered only
    bmf_check(t, released, __FILE__, __LINE__, "window lost: swapchain and surface released at once (before the platform acknowledges)");
    bmf_check(t, gone_usable == 0 && gpu_vulkan.presents == presents && gpu_vulkan.surface == 0 && gpu_vulkan.surface_creates == 1, __FILE__, __LINE__,
              "no window: frames skipped, nothing presented, no surface made");
    bmf_check(t, gpu_vulkan.window_claimed, __FILE__, __LINE__, "the window stays claimed while it is gone (no placeholder frame in the gap)");

    // Back: the next frame makes a surface and a swapchain and presents.
    gpu_vulkan_test_window_gone = 0;
    b32 back_usable = gpu_d3d11_test_frame(0.5f);
    for (i32 i = 0; i < 3; i++) gpu_d3d11_test_frame(0.5f);
    bmf_check(t, back_usable && gpu_vulkan.surface != 0 && gpu_vulkan.swapchain != 0 && gpu_vulkan.surface_creates == 2 && gpu_vulkan.presents == presents + 4,
              __FILE__, __LINE__, "window back: a new surface and swapchain, every frame presents");

    // Lost inside a frame (Android: the poll after begin_frame took WINDOW_DESTROYED): the frame's
    // pass to the surface is dropped and nothing is presented; the next frame restores.
    presents = gpu_vulkan.presents;
    bmf_gpu_begin_frame();
    gpu_vulkan_window_lost();
    gpu_vulkan_test_clear_surface(bmf_v4_make(0.5f, 0.0f, 0.0f, 1.0f));
    bmf_gpu_end_frame();
    b32 in_frame_released = gpu_vulkan.surface == 0 && gpu_vulkan.presents == presents;
    b32 after_in_frame = gpu_d3d11_test_frame(0.5f);
    bmf_check(t, in_frame_released && after_in_frame && gpu_vulkan.presents == presents + 1 && gpu_vulkan.surface_losses == 2, __FILE__, __LINE__,
              "lost inside a frame: its surface pass dropped, nothing presented; the next frame presents");

    // Forced VK_ERROR_SURFACE_LOST_KHR at acquire, at present and at the capabilities query.
    u64 losses = gpu_vulkan.surface_losses;
    gpu_vulkan_test_failure.call = "vkAcquireNextImageKHR";
    gpu_vulkan_test_failure.result = VK_ERROR_SURFACE_LOST_KHR;
    b32 acquire_lost = gpu_d3d11_test_frame(0.5f);
    b32 after_acquire = gpu_d3d11_test_frame(0.5f);
    gpu_vulkan_test_failure.call = "vkQueuePresentKHR";
    gpu_vulkan_test_failure.result = VK_ERROR_SURFACE_LOST_KHR;
    gpu_d3d11_test_frame(0.5f);
    b32 surface_after_present = gpu_vulkan.surface != 0;
    b32 after_present = gpu_d3d11_test_frame(0.5f);
    gpu_vulkan_test_failure.call = "vkGetPhysicalDeviceSurfaceCapabilitiesKHR";
    gpu_vulkan_test_failure.result = VK_ERROR_SURFACE_LOST_KHR;
    gpu_vulkan.swapchain_stale = 1;   // the next frame makes the swapchain, so it asks for the capabilities
    b32 capabilities_lost = gpu_d3d11_test_frame(0.5f);
    b32 after_capabilities = gpu_d3d11_test_frame(0.5f);
    bmf_check(t, !acquire_lost && after_acquire && !surface_after_present && after_present && !capabilities_lost && after_capabilities &&
                     gpu_vulkan.surface_losses == losses + 3,
              __FILE__, __LINE__, "SURFACE_LOST at acquire, present and capabilities: released, made again, the next frame presents");

    // 200 losses and restores: nothing grows.
    i32 objects_before = gpu_vulkan_test_object_count();
    u64 creates_before = gpu_vulkan.surface_creates;
    presents = gpu_vulkan.presents;
    i64 cycles_start = bmf_platform_time_ns();
    for (i32 i = 0; i < 200; i++) {
        gpu_vulkan_window_lost();
        gpu_d3d11_test_frame((f32)(i % 10) / 10.0f);
    }
    i64 cycles_ms = (bmf_platform_time_ns() - cycles_start) / 1000000;
    i32 objects_after = gpu_vulkan_test_object_count();
    bmf_check_eq_i64(t, objects_after, objects_before, __FILE__, __LINE__, "object count stable after 200 losses");
    bmf_check(t, gpu_vulkan.surface_creates == creates_before + 200 && gpu_vulkan.presents == presents + 200, __FILE__, __LINE__,
              "every loss made a surface again and presented");

    // The identity pre-transform on a rotated surface (Android's currentTransform ROTATE_90): the
    // SUBOPTIMAL that follows is expected and makes no new swapchain.
    gpu_vulkan_test_current_transform = VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR;
    gpu_vulkan.swapchain_stale = 1;
    gpu_d3d11_test_frame(0.5f);
    b32 expected = gpu_vulkan.swapchain_suboptimal_expected && gpu_vulkan.swapchain_transform == VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    u64 swapchains = gpu_vulkan.swapchain_creates, ignored = gpu_vulkan.suboptimal_ignored;
    gpu_vulkan_test_failure.call = "vkQueuePresentKHR";
    gpu_vulkan_test_failure.result = VK_SUBOPTIMAL_KHR;
    gpu_d3d11_test_frame(0.5f);
    gpu_d3d11_test_frame(0.5f);
    bmf_check(t, expected && gpu_vulkan.swapchain_creates == swapchains && gpu_vulkan.suboptimal_ignored == ignored + 1, __FILE__, __LINE__,
              "rotated surface: identity pre-transform, SUBOPTIMAL expected (no new swapchain)");
    gpu_vulkan_test_current_transform = 0;
    gpu_vulkan.swapchain_stale = 1;
    gpu_d3d11_test_frame(0.5f);
    bmf_check(t, !gpu_vulkan.swapchain_suboptimal_expected, __FILE__, __LINE__, "upright surface: SUBOPTIMAL not expected again");

    bmf_check_eq_u64(t, gpu_vulkan.unclaimed_swapchains, 0, __FILE__, __LINE__,
                     "the window was claimed before every swapchain (Android: a CPU placeholder frame cannot connect first)");
    u64 surface_creates = gpu_vulkan.surface_creates, surface_losses = gpu_vulkan.surface_losses;
    bmf_gpu_shutdown();
    bmf_check(t, gpu_vulkan.surface == 0 && gpu_vulkan.swapchain == 0 && !gpu_vulkan.window_claimed, __FILE__, __LINE__, "shutdown releases and unclaims");

    // Android's surface format: R8G8B8A8_UNORM, forced here where the driver offers it.
    char format_note[200];
    gpu_vulkan_test_prefer_rgba = 1;
    gpu_vulkan_test_window_init(t, window, width, height, 0);
    gpu_vulkan_test_prefer_rgba = 0;
    if (gpu_vulkan.surface_format != VK_FORMAT_R8G8B8A8_UNORM) {
        bmf_fmt_buf(format_note, (i32)sizeof format_note, "R8G8B8A8_UNORM surface: skipped (the driver offers none)");
    } else {
        bmf_check(t, bmf_gpu_surface_format() == BMF_GPU_FORMAT_RGBA8_UNORM && gpu_vulkan.image_formats[gpu_vulkan.surface_slot] == VK_FORMAT_R8G8B8A8_UNORM,
                  __FILE__, __LINE__, "an R8G8B8A8_UNORM swapchain is reported as RGBA8_UNORM (pipelines for the surface are made for it)");
        static u8 pixels[1024 * 1024 * 4];
        b32 read = 0, usable = 0;
        for (i32 frame = 0; frame < 5 && !read; frame++) {
            usable = bmf_gpu_begin_frame();
            if (usable) {
                gpu_vulkan_test_clear_surface(bmf_v4_make(1.0f, 0.0f, 0.0f, 1.0f));
                if (bmf_gpu_surface_readable()) bmf_check_eq_i64(t, bmf_gpu_texture_read_begin(bmf_gpu_surface()), BMF_OK, __FILE__, __LINE__, "read_begin");
            }
            bmf_gpu_end_frame();
            if (usable && bmf_gpu_surface_readable()) {
                bmf_check_eq_i64(t, bmf_gpu_texture_read_end(pixels, (i64)sizeof pixels), BMF_OK, __FILE__, __LINE__, "read_end");
                read = 1;
            }
        }
        if (read) bmf_check(t, pixels[0] == 255 && pixels[1] == 0 && pixels[2] == 0 && pixels[3] == 255, __FILE__, __LINE__, "a red clear reads back red (no R/B swap)");
        bmf_fmt_buf(format_note, (i32)sizeof format_note, "R8G8B8A8_UNORM surface: presented, %s", read ? "read back red" : "not readable here");
    }
    bmf_gpu_shutdown();

    char note[600];
    bmf_fmt_buf(note, (i32)sizeof note, "surfaces made %lu, losses %lu; 200 loss cycles in %li ms, objects %i -> %i; %s", surface_creates, surface_losses,
                cycles_ms, objects_before, objects_after, format_note);
    bmf_test_note(t, note);
    bmf_platform_window_close();
    bmf_platform_poll_events();
    while (bmf_platform_event_pop(&event)) {}
}
#elif BMF_OS_LINUX   // Android's surface (VK_KHR_android_surface, task 3-33) has no window in the test runner: gpu.vulkan_surface_lifecycle runs its code on win64
// ---------------------------------------------------------------- task 3-27: Linux surfaces
// One window system: an X11 (VK_KHR_xlib_surface) or Wayland (VK_KHR_wayland_surface) window, a
// swapchain with readable images (bmf_gpu_surface_readable), frames cleared to a color, the
// surface read back inside its frame and presented. B8G8R8A8_UNORM: the clear's values arrive
// as written (linear 0.5 is 128; an sRGB swapchain would encode it to 188). On Wayland the
// window attaches no placeholder buffer of its own while the swapchain exists, and does again
// after shutdown. Appends a note part; skips (with the reason) when the window cannot open.
static void gpu_vulkan_test_linux_window(bmf_test* t, bmf_window_system system, const char* name, char* note, i32 note_capacity) {
    bmf_window_desc desc = { "bmf vulkan test", 96, 64, 0, system };
    if (!bmf_platform_window_open(&desc)) {
        bmf_fmt_buf(note, note_capacity, "%s: skipped (%s)", name, bmf_platform_window_failure());
        return;
    }
    bmf_platform_poll_events();
    bmf_event event;
    while (bmf_platform_event_pop(&event)) {}
    bmf_window_size size = bmf_platform_window_size();
    i64 init_start = bmf_platform_time_ns();
    gpu_vulkan_test_window_init(t, bmf_platform_window_native(), size.width, size.height, 1);
    i64 init_ms = (bmf_platform_time_ns() - init_start) / 1000000;
    char what[160];
    bmf_fmt_buf(what, (i32)sizeof what, "%s: surface, swapchain of B8G8R8A8_UNORM with readable images, the window told", name);
    bmf_check(t, gpu_vulkan.surface != 0 && gpu_vulkan.swapchain != 0 && bmf_gpu_surface_readable() && linux_window.gpu_presents &&
                 gpu_vulkan.image_formats[gpu_vulkan.surface_slot] == VK_FORMAT_B8G8R8A8_UNORM, __FILE__, __LINE__, what);
    i32 attaches = linux_wayland.placeholder_attaches;
    static u8 pixels[1024 * 1024 * 4];
    i32 usable = 0, read = 0;
    u64 presents = gpu_vulkan.presents;
    i64 frames_start = bmf_platform_time_ns();
    for (i32 frame = 0; frame < 30; frame++) {
        bmf_platform_poll_events();
        while (bmf_platform_event_pop(&event)) {}
        b32 frame_usable = bmf_gpu_begin_frame();
        usable += frame_usable;
        if (frame_usable) {
            bmf_gpu_pass_desc pass;
            bmf_memset(&pass, 0, sizeof pass);
            pass.color = bmf_gpu_surface();
            pass.color_load = BMF_GPU_LOAD_CLEAR;
            pass.clear_color = bmf_v4_make(0.5f, 0.25f, 0.75f, 1.0f);
            pass.label = "vulkan test linux surface";
            bmf_gpu_begin_pass(&pass);
            bmf_gpu_end_pass();
            if (frame == 10) bmf_check_eq_i64(t, bmf_gpu_texture_read_begin(bmf_gpu_surface()), BMF_OK, __FILE__, __LINE__, "read_begin of the surface");
        }
        bmf_gpu_end_frame();
        if (frame_usable && frame == 10) {
            bmf_check_eq_i64(t, bmf_gpu_texture_read_end(pixels, (i64)sizeof pixels), BMF_OK, __FILE__, __LINE__, "read_end of the surface");
            read = 1;
        }
    }
    i64 frames_ms = (bmf_platform_time_ns() - frames_start) / 1000000;
    presents = gpu_vulkan.presents - presents;
    bmf_fmt_buf(what, (i32)sizeof what, "%s: frames usable and presented, one in flight", name);
    bmf_check(t, usable >= 25 && presents >= 25 && gpu_vulkan.frames_in_flight_max == 1 && read, __FILE__, __LINE__, what);
    if (read) {
        static u8 expected[1024 * 1024 * 4];
        gpu_d3d11_test_fill(expected, size.width, size.height, 128, 64, 191, 255);
        bmf_fmt_buf(what, (i32)sizeof what, "%s: the presented frame as written (UNORM, no sRGB encode)", name);
        gpu_d3d11_test_compare(t, pixels, expected, size.width, size.height, 1, what, __LINE__);
    }
    if (system == BMF_WINDOW_SYSTEM_WAYLAND) {
        linux_wayland_apply_size(1);   // an acknowledged configure: a commit, no buffer of ours
        bmf_fmt_buf(what, (i32)sizeof what, "%s: no placeholder buffer while the swapchain presents", name);
        bmf_check_eq_i64(t, linux_wayland.placeholder_attaches - attaches, 0, __FILE__, __LINE__, what);
    }
    bmf_gpu_shutdown();
    bmf_fmt_buf(what, (i32)sizeof what, "%s: shutdown releases the swapchain and tells the window", name);
    bmf_check(t, gpu_vulkan.surface == 0 && !linux_window.gpu_presents, __FILE__, __LINE__, what);
    if (system == BMF_WINDOW_SYSTEM_WAYLAND) {
        attaches = linux_wayland.placeholder_attaches;
        linux_wayland_apply_size(1);
        bmf_fmt_buf(what, (i32)sizeof what, "%s: the placeholder buffer again without a GPU", name);
        bmf_check_eq_i64(t, linux_wayland.placeholder_attaches - attaches, 1, __FILE__, __LINE__, what);
    }
    bmf_fmt_buf(note, note_capacity, "%s %ix%i: init %li ms, %i/30 frames usable, %lu presents in %li ms (vsync), surface 0x%x,0x%x,0x%x,0x%x",
                name, size.width, size.height, init_ms, usable, presents, frames_ms, read ? pixels[0] : 0, read ? pixels[1] : 0, read ? pixels[2] : 0,
                read ? pixels[3] : 0);
    bmf_platform_window_close();
    bmf_platform_poll_events();
    while (bmf_platform_event_pop(&event)) {}
}

static void test_gpu_vulkan_linux_surface(bmf_test* t) {
    char x11[300], wayland[300], note[700];
    gpu_vulkan_test_linux_window(t, BMF_WINDOW_SYSTEM_X11, "x11", x11, (i32)sizeof x11);
    gpu_vulkan_test_linux_window(t, BMF_WINDOW_SYSTEM_WAYLAND, "wayland", wayland, (i32)sizeof wayland);
    bmf_fmt_buf(note, (i32)sizeof note, "%s; %s", x11, wayland);
    bmf_test_note(t, note);
}
#endif

// ---------------------------------------------------------------- task 3-15: GPU pass timing
// Plan acceptance (3-15), gpu.d3d11_timing on Vulkan: 40 frames of a light pass (one full-target
// quad into 16 x 16) and a heavy one (the quad 32 times, additively, into 2048 x 2048; SwiftShader:
// 4 times into 512 x 512), every frame back in order with its labels, heavy > light; then one heavy
// frame alone whose GPU time must fit the wall time from its begin_frame to its fence and be at
// least a tenth of it (measured: a third on the UHD 770 and on SwiftShader; a clock read at the
// wrong rate, such as timestampPeriod ignored on the Intel driver's 19.2 MHz clock, is 52 x off);
// unavailable when not requested, and when the queue has no timestampValidBits (forced).
static void gpu_vulkan_test_timing_run(bmf_test* t, b32 software, char* note, i32 note_capacity) {
    bmf_gpu_desc desc;
    bmf_memset(&desc, 0, sizeof desc);
    desc.backend = BMF_GPU_BACKEND_VULKAN;
    desc.software = software;
    desc.debug_layer = 1;
    desc.timing = 1;
    bmf_check_eq_i64(t, bmf_gpu_init(&desc), BMF_OK, __FILE__, __LINE__, "Vulkan init with timing");
    gpu_vulkan_test_shaders(t);
    char adapter[300];   // the backend's copy goes at shutdown
    bmf_fmt_buf(adapter, (i32)sizeof adapter, "%s, %lu Hz, %i valid bits", gpu_vulkan.adapter_name, gpu_vulkan.timing_frequency,
                (i32)__builtin_popcountll(gpu_vulkan.timing_mask));
    bmf_gpu_timing_info info = bmf_gpu_timing_get_info();
    bmf_check(t, info.available && info.software == gpu_vulkan.software && bmf_cstr_eq(info.adapter, gpu_vulkan.adapter_name), __FILE__, __LINE__,
              "timestamp queries available, adapter and software flag from the device");
    i32 heavy_size = software ? 512 : 2048, heavy_layers = software ? 4 : 32;
    bmf_gpu_texture_desc light_desc = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET, 16, 16, 0, "light" };
    bmf_gpu_texture_desc heavy_desc = { BMF_GPU_FORMAT_RGBA8_UNORM, BMF_GPU_TEXTURE_RENDER_TARGET, heavy_size, heavy_size, 0, "heavy" };
    bmf_gpu_texture targets[2] = { bmf_gpu_texture_create(&light_desc), bmf_gpu_texture_create(&heavy_desc) };
    bmf_gpu_pipeline_desc pipeline_desc = gpu_vulkan_test_color_pipeline(BMF_GPU_TOPOLOGY_TRIANGLE_LIST, BMF_GPU_BLEND_ADDITIVE, BMF_GPU_CULL_NONE, BMF_GPU_FORMAT_RGBA8_UNORM);
    bmf_gpu_pipeline pipeline = bmf_gpu_pipeline_create(&pipeline_desc);
    static const f32 quad[12] = { 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f };   // the whole target with params {1, 1}
    static const u8 colors[128] = { 1, 1, 1, 1 };
    bmf_gpu_buffer_desc vertex_desc = { BMF_GPU_BUFFER_VERTEX, (i32)sizeof quad, 0, quad, "quad" };
    bmf_gpu_buffer_desc instance_desc = { BMF_GPU_BUFFER_VERTEX, (i32)sizeof colors, 0, colors, "layers" };
    static const f32 params[4] = { 1.0f, 1.0f, 0.0f, 0.0f };
    bmf_gpu_buffer_desc uniform_desc = { BMF_GPU_BUFFER_UNIFORM, 16, 0, params, "params" };
    bmf_gpu_buffer vertices = bmf_gpu_buffer_create(&vertex_desc);
    bmf_gpu_buffer instances = bmf_gpu_buffer_create(&instance_desc);
    bmf_gpu_buffer uniforms = bmf_gpu_buffer_create(&uniform_desc);
    bmf_gpu_bindset_desc bindset_desc;
    bmf_memset(&bindset_desc, 0, sizeof bindset_desc);
    bindset_desc.shader = GPU_TEST_SHADER_COLOR;
    bindset_desc.uniforms[0] = (bmf_gpu_uniform_binding){ uniforms, 0, 16 };
    bindset_desc.label = "params";
    bmf_gpu_bindset bindset = bmf_gpu_bindset_create(&bindset_desc);
    enum { FRAMES = 40 };
    i32 frames = software ? 20 : FRAMES;
    static u64 light_ns[FRAMES], heavy_ns[FRAMES];
    i32 results = 0, invalid = 0;
    b32 labels = 1, in_order = 1;
    u64 last_frame = 0;
    for (i32 f = 0; f <= frames; f++) {
        b32 alone = f == frames;   // the last frame: the heavy pass alone, timed against the wall clock
        i64 frame_start = bmf_platform_time_ns();
        bmf_gpu_begin_frame();
        for (i32 p = alone ? 1 : 0; p < 2; p++) {
            bmf_gpu_pass_desc pass;
            bmf_memset(&pass, 0, sizeof pass);
            pass.color = targets[p];
            pass.color_load = BMF_GPU_LOAD_CLEAR;
            pass.clear_color = (bmf_v4){ 0.0f, 0.0f, 0.0f, 1.0f };
            pass.label = p == 0 ? "light" : "heavy";
            bmf_gpu_begin_pass(&pass);
            bmf_gpu_draw_desc draw;
            bmf_memset(&draw, 0, sizeof draw);
            draw.pipeline = pipeline;
            draw.bindset = bindset;
            draw.vertex_buffers[0] = vertices;
            draw.vertex_buffers[1] = instances;
            draw.vertex_count = 6;
            draw.instance_count = p == 0 ? 1 : heavy_layers;
            bmf_gpu_draw(&draw);
            bmf_gpu_end_pass();
        }
        bmf_gpu_end_frame();
        if (alone) {
            i32 pending = bmf_gpu_timing_finish((u64)frames + 1, 5000000000ll);
            i64 wall_ns = bmf_platform_time_ns() - frame_start;
            bmf_gpu_timing_frame r;
            u64 alone_ns = 0;
            while (bmf_gpu_timing_pop(&r)) {
                in_order = in_order && r.frame > last_frame;
                last_frame = r.frame;
                if (r.frame == (u64)frames + 1 && !r.invalid && r.pass_count == 1 && bmf_cstr_eq(r.labels[0], "heavy")) alone_ns = r.pass_ns[0];
                else if (r.invalid) invalid++;
                else if (results < FRAMES && r.pass_count == 2) { light_ns[results] = r.pass_ns[0]; heavy_ns[results] = r.pass_ns[1]; results++; }
            }
            bmf_check_eq_i64(t, pending, 0, __FILE__, __LINE__, "finish reads every frame");
            bmf_check(t, alone_ns > 0 && (i64)alone_ns <= wall_ns && (i64)alone_ns * 10 >= wall_ns, __FILE__, __LINE__,
                      "the heavy pass alone: its GPU time fits the wall time of its frame and is at least a tenth of it (the tick rate)");
            bmf_fmt_buf(note, note_capacity, "alone: %lu ns of %li ns wall", alone_ns, wall_ns);
            break;
        }
        bmf_gpu_timing_frame r;
        while (bmf_gpu_timing_pop(&r)) {   // results that are back, as the profiler takes them
            in_order = in_order && r.frame > last_frame;
            last_frame = r.frame;
            if (r.invalid) { invalid++; continue; }
            labels = labels && r.pass_count == 2 && bmf_cstr_eq(r.labels[0], "light") && bmf_cstr_eq(r.labels[1], "heavy");
            if (results < FRAMES) { light_ns[results] = r.pass_ns[0]; heavy_ns[results] = r.pass_ns[1]; results++; }
        }
    }
    char alone_note[160];
    bmf_fmt_buf(alone_note, (i32)sizeof alone_note, "%s", note);
    info = bmf_gpu_timing_get_info();
    bmf_check(t, info.dropped == 0 && results + invalid == frames && last_frame == (u64)frames + 1, __FILE__, __LINE__, "every frame came back");
    bmf_check(t, labels && in_order, __FILE__, __LINE__, "labels and frame order");
    bmf_gpu_shutdown();
    u64 light_tmp[FRAMES], heavy_tmp[FRAMES];
    u64 light_p50 = 0, heavy_p50 = 0;
    if (results > 0) {
        bmf_sort_u64(light_ns, 0, results, light_tmp, 0);
        bmf_sort_u64(heavy_ns, 0, results, heavy_tmp, 0);
        light_p50 = light_ns[results / 2];
        heavy_p50 = heavy_ns[results / 2];
    }
    bmf_check(t, results >= frames - 2 && heavy_p50 > light_p50 && heavy_p50 > 0, __FILE__, __LINE__, "the heavy pass takes longer");

    // Unavailable: not requested; a queue without timestamps (forced).
    desc.timing = 0;
    bmf_gpu_init(&desc);
    bmf_check(t, !bmf_gpu_timing_get_info().available && bmf_cstr_eq(bmf_gpu_timing_get_info().reason, "not requested (bmf_gpu_desc.timing: debug and BMF_AGENT builds)"),
              __FILE__, __LINE__, "timing off when not requested");
    bmf_gpu_shutdown();
    desc.timing = 1;
    gpu_vulkan_test_no_timestamps = 1;
    bmf_gpu_init(&desc);
    gpu_vulkan_test_no_timestamps = 0;
    bmf_check(t, !bmf_gpu_timing_get_info().available && bmf_cstr_eq(bmf_gpu_timing_get_info().reason, "the Vulkan queue has no timestamps (timestampValidBits 0)") &&
                     gpu_vulkan.timing_pool == 0,
              __FILE__, __LINE__, "unavailable on a queue without timestampValidBits");
    bmf_gpu_begin_frame();
    bmf_gpu_end_frame();
    bmf_gpu_shutdown();
    bmf_fmt_buf(note, note_capacity, "'%s': %i frames timed, %i invalid; light p50 %lu ns, heavy (%i x %i x %i) p50 %lu ns; %s", adapter, results, invalid,
                light_p50, heavy_layers, heavy_size, heavy_size, heavy_p50, alone_note);
}

static void test_gpu_vulkan_timing(bmf_test* t) { gpu_vulkan_test_two_devices(t, gpu_vulkan_test_timing_run); }
