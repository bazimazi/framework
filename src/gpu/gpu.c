// gpu.c: the GPU frontend (SPEC §12.1, D-25, D-38): handle pools, validation, frame/pass
// state, stats. With BMF_GPU_BACKEND_NULL this file is the whole backend: it validates and
// counts every call and renders nothing.
//
// Backend contract (tasks 1A-14 D3D11, 1B-42 WebGPU, M20 Vulkan): each backend keeps its native
// objects in arrays indexed by the pool slot index of the frontend handle. Every public function
// below validates first, then updates frontend state, then (where marked `backend:`) calls the
// active backend with slot indices and already-validated descriptors. A backend never
// re-validates and never sees an invalid handle. Backend files are included before this one
// (bmf.c) and define static gpu_<backend>_* functions. Each call site is a switch on the backend
// picked at init (task 3-10, `--gpu`) with one case per compiled backend (BMF_GPU_HAS_*, gpu.h);
// the null backend is the default case and does nothing.
//
// Validation runs in debug builds only (BMF_ASSERT); each assert's expression carries a message
// naming the function and the rule. Release builds keep only the bookkeeping.

typedef struct gpu_buffer_info {
    u32 usage;
    i32 size;
    b32 dynamic;
    u64 write_period;   // gpu_frontend.write_period of the last write
    i32 write_end;      // end of the last write's range in that period
    const char* label;
} gpu_buffer_info;

typedef struct gpu_texture_info {
    bmf_gpu_format format;
    u32 usage;
    i32 width;
    i32 height;
    b32 is_surface;
    const char* label;
} gpu_texture_info;

// Timing (task 2-40, gpu.h "timing"): one ring slot per frame in flight, slot = frame % ring size.
// READY and INVALID wait for bmf_gpu_timing_pop.
enum { GPU_TIMING_FREE = 0, GPU_TIMING_RECORDING = 1, GPU_TIMING_PENDING = 2, GPU_TIMING_READY = 3, GPU_TIMING_INVALID = 4 };

typedef struct gpu_timing_slot {
    i32 state;                                   // GPU_TIMING_*
    i32 pass_count;                              // timed passes (stamps 2p, 2p + 1)
    u64 frame;                                   // the frame number this slot holds
    const char* labels[BMF_GPU_TIMING_PASSES];
    u64 pass_ns[BMF_GPU_TIMING_PASSES];          // READY: the durations
} gpu_timing_slot;

static struct {
    b32 running;
    bmf_gpu_desc desc;
    const char* adapter;           // the device's name (bmf_gpu_adapter_name), "" for the null backend
    b32 software;                  // a software rasterizer (bmf_gpu_adapter_software)
    bmf_gpu_texture surface;
    bmf_gpu_format surface_format;

    b32 in_frame;
    b32 in_pass;
    b32 frame_surface_usable;      // begin_frame result: passes to the surface reach the backend
    b32 frame_surface_rendered;    // a pass rendered to the surface this frame: present at end_frame
    u64 write_period;              // counts end_frame calls; orders bmf_gpu_buffer_write ranges

    // Current pass.
    bmf_gpu_texture pass_color;
    bmf_gpu_texture pass_depth;
    bmf_gpu_format pass_color_format;
    bmf_gpu_format pass_depth_format;
    bmf_gpu_pipeline pass_last_pipeline;   // {0} at pass start
    bmf_gpu_bindset pass_last_bindset;
    bmf_gpu_scissor pass_scissor;          // the last draw's scissor resolved (off = {0, 0, width, height})
    i32 pass_width;                        // color target size in pixels
    i32 pass_height;
    b32 pass_first_draw;
    b32 pass_dropped;              // a surface pass while the surface is unusable: validate only

    b32 read_in_flight;
    bmf_gpu_texture read_texture;

    bmf_gpu_stats frame;           // counters of the frame in progress
    bmf_gpu_stats last;            // counters of the last completed frame

    // Timing (task 2-40).
    b32 timing_on;
    const char* timing_reason;     // why timing_on is 0
    b32 timing_frame;              // the frame in progress is timed (its slot was free)
    i32 timing_pass;               // the current pass's index among the frame's timed passes, -1 = untimed
    u64 timing_pop_frame;          // the next frame bmf_gpu_timing_pop looks at
    u64 timing_poll_frame;         // the oldest frame that may still be in flight
    u64 timing_frames_timed;
    u64 timing_dropped;
    u64 timing_invalid;
    u64 timing_untimed_passes;
    gpu_timing_slot timing[BMF_GPU_TIMING_FRAMES];

    bmf_pool buffer_pool;
    bmf_pool texture_pool;
    bmf_pool sampler_pool;
    bmf_pool pipeline_pool;
    bmf_pool bindset_pool;
    bmf_pool_slot buffer_slots[BMF_GPU_MAX_BUFFERS];
    bmf_pool_slot texture_slots[BMF_GPU_MAX_TEXTURES];
    bmf_pool_slot sampler_slots[BMF_GPU_MAX_SAMPLERS];
    bmf_pool_slot pipeline_slots[BMF_GPU_MAX_PIPELINES];
    bmf_pool_slot bindset_slots[BMF_GPU_MAX_BINDSETS];
    gpu_buffer_info buffers[BMF_GPU_MAX_BUFFERS];
    gpu_texture_info textures[BMF_GPU_MAX_TEXTURES];
    bmf_gpu_sampler_desc samplers[BMF_GPU_MAX_SAMPLERS];
    bmf_gpu_pipeline_desc pipelines[BMF_GPU_MAX_PIPELINES];
    bmf_gpu_bindset_desc bindsets[BMF_GPU_MAX_BINDSETS];
} gpu_frontend;

// ---------------------------------------------------------------- handle lookup
static inline b32 gpu_buffer_live(bmf_gpu_buffer h)     { return bmf_pool_valid(&gpu_frontend.buffer_pool, gpu_frontend.buffer_slots, h.id); }
static inline b32 gpu_texture_live(bmf_gpu_texture h)   { return bmf_pool_valid(&gpu_frontend.texture_pool, gpu_frontend.texture_slots, h.id); }
static inline b32 gpu_sampler_live(bmf_gpu_sampler h)   { return bmf_pool_valid(&gpu_frontend.sampler_pool, gpu_frontend.sampler_slots, h.id); }
static inline b32 gpu_pipeline_live(bmf_gpu_pipeline h) { return bmf_pool_valid(&gpu_frontend.pipeline_pool, gpu_frontend.pipeline_slots, h.id); }
static inline b32 gpu_bindset_live(bmf_gpu_bindset h)   { return bmf_pool_valid(&gpu_frontend.bindset_pool, gpu_frontend.bindset_slots, h.id); }

// Slot index of a live handle (callers validate liveness first, in debug).
static inline i32 gpu_handle_slot(u32 id) { return (i32)(id >> BMF_HANDLE_GENERATION_BITS); }

static inline i32 gpu_format_bytes(bmf_gpu_format f) {
    switch (f) {
    case BMF_GPU_FORMAT_RGBA8_UNORM:
    case BMF_GPU_FORMAT_RGBA8_UNORM_SRGB:
    case BMF_GPU_FORMAT_BGRA8_UNORM:
    case BMF_GPU_FORMAT_DEPTH24_STENCIL8: return 4;
    case BMF_GPU_FORMAT_R8_UNORM: return 1;
    case BMF_GPU_FORMAT_NONE:
    case BMF_GPU_FORMAT_COUNT: break;
    }
    return 0;
}

static inline b32 gpu_format_is_color(bmf_gpu_format f) {
    return f == BMF_GPU_FORMAT_RGBA8_UNORM || f == BMF_GPU_FORMAT_RGBA8_UNORM_SRGB ||
           f == BMF_GPU_FORMAT_BGRA8_UNORM || f == BMF_GPU_FORMAT_R8_UNORM;
}

static inline i32 gpu_vertex_format_bytes(bmf_gpu_vertex_format f) {
    switch (f) {
    case BMF_GPU_VERTEX_F32: return 4;
    case BMF_GPU_VERTEX_F32X2: return 8;
    case BMF_GPU_VERTEX_F32X3: return 12;
    case BMF_GPU_VERTEX_F32X4: return 16;
    case BMF_GPU_VERTEX_U32: return 4;
    case BMF_GPU_VERTEX_U8X4_UNORM: return 4;
    }
    return 0;
}

// ---------------------------------------------------------------- timing backends (task 2-40)
#if defined(BMF_BUILD_TESTS)
// The fake GPU clock of the null backend (gpu.h bmf_gpu_test_timing). Kept outside gpu_frontend,
// which init and shutdown clear: a test sets it before bmf_gpu_init.
static bmf_gpu_test_timing gpu_test_timing;
static struct {
    u64 clock;
    u64 ticks[BMF_GPU_TIMING_FRAMES][BMF_GPU_TIMING_PASSES * 2];
} gpu_fake_timing;

void bmf_gpu_test_timing_fake(const bmf_gpu_test_timing* fake) {
    bmf_memset(&gpu_test_timing, 0, sizeof gpu_test_timing);
    if (fake) gpu_test_timing = *fake;
    gpu_fake_timing.clock = 1000000;
}
#endif

// Timestamp `index` of the frame in `slot`: 2p at pass p's begin, 2p + 1 at its end. D3D11 ends a
// timestamp query; WebGPU writes both stamps through the pass descriptor (nothing here).
static void gpu_timing_backend_stamp(i32 slot, i32 index) {
    switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11: gpu_d3d11_timing_stamp(slot, index); break;
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN: gpu_vulkan_timing_stamp(slot, index); break;
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL: gpu_metal_timing_stamp(slot, index); break;
#endif
#if defined(BMF_BUILD_TESTS)
    case BMF_GPU_BACKEND_NULL: {
        u64 frame = gpu_frontend.timing[slot].frame;
        gpu_fake_timing.clock += index % 2 == 0 ? 7u : (frame * 16 + (u64)(index / 2) + 1) * 1000;
        gpu_fake_timing.ticks[slot][index] = gpu_fake_timing.clock;
        break;
    }
#endif
    default: break;   // WebGPU: nothing here (the pass descriptor writes both stamps)
    }
    (void)slot;
    (void)index;
}

// Reads the stamps of the frame in `slot` without waiting (`flush`: D3D11 may flush the queue; the
// fake ignores its latency). GPU_TIMING_READ_OK fills ticks[0 .. 2 * pass_count) and the ticks
// per second; READ_INVALID = a disjoint frame; READ_PENDING = not back yet.
static i32 gpu_timing_backend_read(i32 slot, const gpu_timing_slot* s, u64* ticks, u64* frequency, b32 flush) {
    switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11: return gpu_d3d11_timing_read(slot, s->pass_count, ticks, frequency, flush);
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN:
        if (s->pass_count == 0) return GPU_TIMING_READ_OK;   // nothing was written for this frame
        return gpu_vulkan_timing_read(slot, s->pass_count, ticks, frequency, flush);
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL:
        if (s->pass_count == 0) return GPU_TIMING_READ_OK;   // no pass was timed in this frame
        return gpu_metal_timing_read(slot, s->pass_count, ticks, frequency, flush);
#endif
#if BMF_GPU_HAS_WEBGPU
    case BMF_GPU_BACKEND_WEBGPU:
        if (s->pass_count == 0) return GPU_TIMING_READ_OK;   // nothing was resolved for this frame
        *frequency = 1000000000ull;                           // WebGPU timestamps are nanoseconds
        return gpu_webgpu_timing_read(slot, s->pass_count, ticks);
#endif
#if defined(BMF_BUILD_TESTS)
    case BMF_GPU_BACKEND_NULL: {
        if (s->pass_count == 0) return GPU_TIMING_READ_OK;   // nothing was measured (like WebGPU)
        if (!flush && gpu_frontend.last.frames < s->frame + (u64)gpu_test_timing.latency_frames) return GPU_TIMING_READ_PENDING;
        // Like D3D11: the stamps and the frequency are read either way; the disjoint flag decides.
        for (i32 i = 0; i < s->pass_count * 2; i++) ticks[i] = gpu_fake_timing.ticks[slot][i];
        *frequency = gpu_test_timing.frequency;
        b32 disjoint = gpu_test_timing.disjoint_every && s->frame % gpu_test_timing.disjoint_every == gpu_test_timing.disjoint_phase;
        return disjoint ? GPU_TIMING_READ_INVALID : GPU_TIMING_READ_OK;
    }
#endif
    default: break;
    }
    (void)slot;
    (void)s;
    (void)ticks;
    (void)frequency;
    (void)flush;
    return GPU_TIMING_READ_INVALID;
}

// Ticks of a `frequency` Hz clock in nanoseconds, without overflow for clocks up to 18 GHz.
static inline u64 gpu_timing_ns(u64 ticks, u64 frequency) {
    return ticks / frequency * 1000000000ull + ticks % frequency * 1000000000ull / frequency;
}

// Tries to read the PENDING frame in `slot`: READY with its durations, INVALID, FREE when it had
// no timed pass, or still PENDING. Returns 1 when it is no longer pending.
static b32 gpu_timing_read(i32 slot, b32 flush) {
    gpu_timing_slot* s = &gpu_frontend.timing[slot];
    u64 ticks[BMF_GPU_TIMING_PASSES * 2];
    u64 frequency = 0;
    i32 result = gpu_timing_backend_read(slot, s, ticks, &frequency, flush);
    if (result == GPU_TIMING_READ_PENDING) return 0;
    if (s->pass_count == 0) {   // a frame without timed passes (D3D11 read its disjoint query): no result
        s->state = GPU_TIMING_FREE;
        return 1;
    }
    b32 valid = result == GPU_TIMING_READ_OK && frequency > 0;
    for (i32 p = 0; p < s->pass_count && valid; p++) valid = ticks[2 * p + 1] >= ticks[2 * p];
    if (!valid) {
        gpu_frontend.timing_invalid++;
        s->state = GPU_TIMING_INVALID;   // popped as invalid, so a report knows its frame
        return 1;
    }
    for (i32 p = 0; p < s->pass_count; p++) s->pass_ns[p] = gpu_timing_ns(ticks[2 * p + 1] - ticks[2 * p], frequency);
    s->state = GPU_TIMING_READY;
    gpu_frontend.timing_frames_timed++;
    return 1;
}

// Reads the frames in flight in frame order, up to the first one not back yet (results stay in
// order; on every backend later frames finish later). `through_frame` limits it.
static void gpu_timing_poll(u64 through_frame, b32 flush) {
    while (gpu_frontend.timing_poll_frame <= through_frame) {
        u64 frame = gpu_frontend.timing_poll_frame;
        i32 slot = (i32)(frame % BMF_GPU_TIMING_FRAMES);
        gpu_timing_slot* s = &gpu_frontend.timing[slot];
        if (s->frame == frame && s->state == GPU_TIMING_PENDING && !gpu_timing_read(slot, flush)) return;
        gpu_frontend.timing_poll_frame++;
    }
}

// ---------------------------------------------------------------- init and surface
// Why the last bmf_gpu_init failed (bmf_gpu_unavailable_reason). Outside gpu_frontend, which a
// failed init clears.
static const char* gpu_unavailable_reason = "";

const char* bmf_gpu_backend_missing(bmf_gpu_backend backend) {
    switch (backend) {
    case BMF_GPU_BACKEND_NULL: return 0;
    case BMF_GPU_BACKEND_D3D11: return BMF_GPU_HAS_D3D11 ? 0 : "D3D11 exists in Windows builds only";
    case BMF_GPU_BACKEND_WEBGPU: return BMF_GPU_HAS_WEBGPU ? 0 : "WebGPU exists in web builds only";
    case BMF_GPU_BACKEND_VULKAN:
        return BMF_GPU_HAS_VULKAN ? 0
                                  : "Vulkan is compiled into win64 debug and --agent builds only (A-15: shipping Windows builds are D3D11 "
                                    "only; every Linux build has it, task 3-27; Android: task 3-33)";
    case BMF_GPU_BACKEND_METAL: return BMF_GPU_HAS_METAL ? 0 : "Metal exists in macOS and iOS builds only";
    case BMF_GPU_BACKEND_COUNT: break;
    }
    return "unknown backend";
}

const char* bmf_gpu_backend_name(bmf_gpu_backend backend) {
    switch (backend) {
    case BMF_GPU_BACKEND_NULL: return "null";
    case BMF_GPU_BACKEND_D3D11: return "d3d11";
    case BMF_GPU_BACKEND_WEBGPU: return "webgpu";
    case BMF_GPU_BACKEND_VULKAN: return "vulkan";
    case BMF_GPU_BACKEND_METAL: return "metal";
    case BMF_GPU_BACKEND_COUNT: break;
    }
    return "unknown";
}

const char* bmf_gpu_unavailable_reason(void) { return gpu_unavailable_reason; }

bmf_err bmf_gpu_init(const bmf_gpu_desc* desc) {
    BMF_ASSERT(!gpu_frontend.running && "bmf_gpu_init: already running (call bmf_gpu_shutdown first)");
    BMF_ASSERT((u32)desc->backend < BMF_GPU_BACKEND_COUNT && "bmf_gpu_init: unknown backend");
    BMF_ASSERT((!desc->window || (desc->surface_width > 0 && desc->surface_height > 0)) &&
               "bmf_gpu_init: a window needs surface_width and surface_height > 0");
    gpu_unavailable_reason = "";
    if (bmf_gpu_backend_missing(desc->backend)) {
        gpu_unavailable_reason = bmf_gpu_backend_missing(desc->backend);
        return BMF_ERR_UNSUPPORTED;
    }
    bmf_gpu_format surface_format = BMF_GPU_FORMAT_BGRA8_UNORM;
#if BMF_GPU_HAS_WEBGPU
    // backend: the page acquired the device before start; WebGPU chooses the canvas format.
    if (desc->backend == BMF_GPU_BACKEND_WEBGPU && gpu_webgpu_init(desc, &surface_format) != BMF_OK) {
        gpu_unavailable_reason = "the page has no WebGPU device";
        return BMF_ERR_UNSUPPORTED;
    }
#endif

    bmf_memset(&gpu_frontend, 0, sizeof gpu_frontend);
    gpu_frontend.running = 1;
    gpu_frontend.desc = *desc;
    gpu_frontend.surface_format = surface_format;
    gpu_frontend.adapter = "";
    bmf_pool_init(&gpu_frontend.buffer_pool, gpu_frontend.buffer_slots, BMF_GPU_MAX_BUFFERS);
    bmf_pool_init(&gpu_frontend.texture_pool, gpu_frontend.texture_slots, BMF_GPU_MAX_TEXTURES);
    bmf_pool_init(&gpu_frontend.sampler_pool, gpu_frontend.sampler_slots, BMF_GPU_MAX_SAMPLERS);
    bmf_pool_init(&gpu_frontend.pipeline_pool, gpu_frontend.pipeline_slots, BMF_GPU_MAX_PIPELINES);
    bmf_pool_init(&gpu_frontend.bindset_pool, gpu_frontend.bindset_slots, BMF_GPU_MAX_BINDSETS);

    if (desc->window) {
        // The surface is an ordinary texture slot, so passes treat it like any render target.
        gpu_frontend.surface.id = bmf_pool_alloc(&gpu_frontend.texture_pool, gpu_frontend.texture_slots);
        gpu_texture_info* info = &gpu_frontend.textures[gpu_handle_slot(gpu_frontend.surface.id)];
        info->format = gpu_frontend.surface_format;
        info->usage = BMF_GPU_TEXTURE_RENDER_TARGET;
        info->width = desc->surface_width;
        info->height = desc->surface_height;
        info->is_surface = 1;
        info->label = "surface";
    }
    // backend: the device, and the swapchain with a window.
    i32 surface_slot = desc->window ? gpu_handle_slot(gpu_frontend.surface.id) : -1;
    bmf_err err = BMF_OK;
    switch (desc->backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11:
        err = gpu_d3d11_init(desc, surface_slot);
        if (err != BMF_OK) gpu_unavailable_reason = "no D3D11 device (d3d11.dll missing, or neither the hardware nor WARP has the D3D11.1 runtime)";
        gpu_frontend.adapter = gpu_d3d11.adapter_name;
        gpu_frontend.software = gpu_d3d11.warp;
        break;
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN:
        err = gpu_vulkan_init(desc, surface_slot);
        if (err != BMF_OK) gpu_unavailable_reason = gpu_vulkan_unavailable;
        gpu_frontend.adapter = gpu_vulkan.adapter_name;
        gpu_frontend.software = gpu_vulkan.software;
        // The window's images can be copied from (task 3-27: bmf_gpu_surface_readable).
        if (err == BMF_OK && surface_slot >= 0 && gpu_vulkan.surface_readable)
            gpu_frontend.textures[surface_slot].usage |= BMF_GPU_TEXTURE_COPY_SRC;
        // Android's surfaces have no BGRA (task 3-33): the swapchain is R8G8B8A8_UNORM, and pipelines
        // that render to the surface must say so (bmf_gpu_surface_format).
        if (err == BMF_OK && surface_slot >= 0 && gpu_vulkan.surface_format == VK_FORMAT_R8G8B8A8_UNORM) {
            gpu_frontend.surface_format = BMF_GPU_FORMAT_RGBA8_UNORM;
            gpu_frontend.textures[surface_slot].format = BMF_GPU_FORMAT_RGBA8_UNORM;
        }
        break;
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL:
        err = gpu_metal_init(desc, surface_slot);
        if (err != BMF_OK) gpu_unavailable_reason = gpu_metal_unavailable;
        gpu_frontend.adapter = gpu_metal.adapter_name;
        gpu_frontend.software = 0;   // Metal has no software device
        break;
#endif
    default: break;
    }
    (void)surface_slot;
    if (err != BMF_OK) {
        bmf_memset(&gpu_frontend, 0, sizeof gpu_frontend);
        return err;
    }

    // Timing (task 2-40): on when requested and the backend can measure; else the reason.
    gpu_frontend.timing_reason = "not requested (bmf_gpu_desc.timing: debug and BMF_AGENT builds)";
    gpu_frontend.timing_pass = -1;
    gpu_frontend.timing_pop_frame = 1;
    gpu_frontend.timing_poll_frame = 1;
    if (desc->timing) {
        switch (desc->backend) {
        case BMF_GPU_BACKEND_NULL:
            gpu_frontend.timing_reason = "the null backend has no GPU (--no-gpu, or no device)";
#if defined(BMF_BUILD_TESTS)
            if (gpu_test_timing.on) {
                gpu_frontend.timing_on = 1;
                gpu_frontend.adapter = "fake clock (tests)";
            }
#endif
            break;
#if BMF_GPU_HAS_D3D11
        case BMF_GPU_BACKEND_D3D11:
            gpu_frontend.timing_on = gpu_d3d11_timing_init();
            gpu_frontend.timing_reason = "the D3D11 device cannot create timestamp queries";
            break;
#endif
#if BMF_GPU_HAS_WEBGPU
        case BMF_GPU_BACKEND_WEBGPU:
            gpu_frontend.timing_on = gpu_webgpu_timing_init(&gpu_frontend.adapter, &gpu_frontend.software);
            gpu_frontend.timing_reason = "the WebGPU device has no timestamp-query feature";
            break;
#endif
#if BMF_GPU_HAS_VULKAN
        case BMF_GPU_BACKEND_VULKAN:
            gpu_frontend.timing_on = gpu_vulkan_timing_init();
            gpu_frontend.timing_reason = gpu_vulkan_timing_unavailable;
            break;
#endif
#if BMF_GPU_HAS_METAL
        case BMF_GPU_BACKEND_METAL:
            gpu_frontend.timing_on = gpu_metal_timing_init();
            gpu_frontend.timing_reason = gpu_metal_timing_unavailable;
            break;
#endif
        default:
            gpu_frontend.timing_reason = "this backend has no pass timing";
            break;
        }
    }
    return BMF_OK;
}

void bmf_gpu_shutdown(void) {
    BMF_ASSERT(gpu_frontend.running && "bmf_gpu_shutdown: not running");
    BMF_ASSERT(!gpu_frontend.in_frame && "bmf_gpu_shutdown: inside a frame (call bmf_gpu_end_frame first)");
    // backend: release every live object, then the device.
    switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11: gpu_d3d11_shutdown(); break;
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN: gpu_vulkan_shutdown(); break;
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL: gpu_metal_shutdown(); break;
#endif
#if BMF_GPU_HAS_WEBGPU
    case BMF_GPU_BACKEND_WEBGPU: gpu_webgpu_destroy(-1, -1); break;   // every object
#endif
    default: break;
    }
    bmf_memset(&gpu_frontend, 0, sizeof gpu_frontend);
}

bmf_gpu_backend bmf_gpu_backend_active(void) {
    BMF_ASSERT(gpu_frontend.running && "bmf_gpu_backend_active: not running");
    return gpu_frontend.desc.backend;
}

const char* bmf_gpu_adapter_name(void) {
    BMF_ASSERT(gpu_frontend.running && "bmf_gpu_adapter_name: not running");
    return gpu_frontend.adapter;
}

b32 bmf_gpu_adapter_software(void) {
    BMF_ASSERT(gpu_frontend.running && "bmf_gpu_adapter_software: not running");
    return gpu_frontend.software;
}

bmf_gpu_texture bmf_gpu_surface(void) {
    BMF_ASSERT(gpu_frontend.running && "bmf_gpu_surface: not running");
    return gpu_frontend.surface;
}

bmf_gpu_format bmf_gpu_surface_format(void) {
    BMF_ASSERT(gpu_frontend.running && "bmf_gpu_surface_format: not running");
    return gpu_frontend.surface_format;
}

b32 bmf_gpu_surface_readable(void) {
    BMF_ASSERT(gpu_frontend.running && "bmf_gpu_surface_readable: not running");
    if (!gpu_frontend.surface.id) return 0;
    return (gpu_frontend.textures[gpu_handle_slot(gpu_frontend.surface.id)].usage & BMF_GPU_TEXTURE_COPY_SRC) != 0;
}

void bmf_gpu_surface_resize(i32 width, i32 height) {
    BMF_ASSERT(gpu_frontend.running && gpu_frontend.surface.id != 0 && "bmf_gpu_surface_resize: no surface (started without a window)");
    BMF_ASSERT(!gpu_frontend.in_frame && "bmf_gpu_surface_resize: inside a frame");
    BMF_ASSERT(width > 0 && height > 0 && width <= BMF_GPU_MAX_TEXTURE_SIZE && height <= BMF_GPU_MAX_TEXTURE_SIZE &&
               "bmf_gpu_surface_resize: size must be 1..BMF_GPU_MAX_TEXTURE_SIZE");
    gpu_texture_info* info = &gpu_frontend.textures[gpu_handle_slot(gpu_frontend.surface.id)];
    info->width = width;
    info->height = height;
    switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11: gpu_d3d11_surface_resize(width, height); break;
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN: gpu_vulkan_surface_resize(width, height); break;
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL: gpu_metal_surface_resize(width, height); break;
#endif
    default: break;
    }
}

// ---------------------------------------------------------------- buffers
bmf_gpu_buffer bmf_gpu_buffer_create(const bmf_gpu_buffer_desc* desc) {
    BMF_ASSERT(gpu_frontend.running && "bmf_gpu_buffer_create: not running");
    BMF_ASSERT(desc->usage != 0 && (desc->usage & ~(u32)(BMF_GPU_BUFFER_VERTEX | BMF_GPU_BUFFER_UNIFORM)) == 0 &&
               "bmf_gpu_buffer_create: usage must be a non-empty set of BMF_GPU_BUFFER_* bits");
    BMF_ASSERT((!(desc->usage & BMF_GPU_BUFFER_UNIFORM) || desc->usage == BMF_GPU_BUFFER_UNIFORM) &&
               "bmf_gpu_buffer_create: UNIFORM cannot be combined with other usage bits");
    BMF_ASSERT(desc->size > 0 && desc->size <= BMF_GPU_MAX_BUFFER_SIZE && desc->size % 4 == 0 &&
               "bmf_gpu_buffer_create: size must be a multiple of 4 in 4..BMF_GPU_MAX_BUFFER_SIZE");
    BMF_ASSERT((desc->usage != BMF_GPU_BUFFER_UNIFORM || (desc->size % 16 == 0 && desc->size <= BMF_GPU_MAX_UNIFORM_BUFFER_SIZE)) &&
               "bmf_gpu_buffer_create: a UNIFORM buffer's size must be a multiple of 16 and <= BMF_GPU_MAX_UNIFORM_BUFFER_SIZE");

    bmf_gpu_buffer h = { bmf_pool_alloc(&gpu_frontend.buffer_pool, gpu_frontend.buffer_slots) };
    if (h.id == 0) bmf_panic("bmf_gpu_buffer_create: buffer pool full (BMF_GPU_MAX_BUFFERS)");
    gpu_buffer_info* info = &gpu_frontend.buffers[gpu_handle_slot(h.id)];
    info->usage = desc->usage;
    info->size = desc->size;
    info->dynamic = desc->dynamic;
    info->write_period = ~0ull;   // never written: the next write is its period's first
    info->write_end = 0;
    info->label = desc->label;
    switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11: gpu_d3d11_buffer_create(gpu_handle_slot(h.id), desc); break;
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN: gpu_vulkan_buffer_create(gpu_handle_slot(h.id), desc); break;
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL: gpu_metal_buffer_create(gpu_handle_slot(h.id), desc); break;
#endif
#if BMF_GPU_HAS_WEBGPU
    case BMF_GPU_BACKEND_WEBGPU: gpu_webgpu_buffer_create(gpu_handle_slot(h.id), desc); break;
#endif
    default: break;
    }
    return h;
}

void bmf_gpu_buffer_destroy(bmf_gpu_buffer buffer) {
    BMF_ASSERT(gpu_frontend.running && gpu_buffer_live(buffer) && "bmf_gpu_buffer_destroy: handle is not a live buffer");
    BMF_ASSERT(!gpu_frontend.in_frame && "bmf_gpu_buffer_destroy: inside a frame");
    switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11: gpu_d3d11_buffer_destroy(gpu_handle_slot(buffer.id)); break;
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN: gpu_vulkan_buffer_destroy(gpu_handle_slot(buffer.id)); break;
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL: gpu_metal_buffer_destroy(gpu_handle_slot(buffer.id)); break;
#endif
#if BMF_GPU_HAS_WEBGPU
    case BMF_GPU_BACKEND_WEBGPU: gpu_webgpu_destroy(GPU_WEBGPU_BUFFER, gpu_handle_slot(buffer.id)); break;
#endif
    default: break;
    }
    bmf_pool_free(&gpu_frontend.buffer_pool, gpu_frontend.buffer_slots, buffer.id);
}

void bmf_gpu_buffer_write(bmf_gpu_buffer buffer, i32 offset, const void* data, i32 size) {
    BMF_ASSERT(gpu_frontend.running && gpu_buffer_live(buffer) && "bmf_gpu_buffer_write: handle is not a live buffer");
    gpu_buffer_info* info = &gpu_frontend.buffers[gpu_handle_slot(buffer.id)];
    BMF_ASSERT(data != 0 && size > 0 && "bmf_gpu_buffer_write: needs data and size > 0");
    BMF_ASSERT(offset >= 0 && offset % 4 == 0 && size % 4 == 0 && "bmf_gpu_buffer_write: offset and size must be multiples of 4");
    BMF_ASSERT((i64)offset + size <= info->size && "bmf_gpu_buffer_write: range goes past the end of the buffer");
    BMF_ASSERT((info->usage != BMF_GPU_BUFFER_UNIFORM || info->dynamic) &&
               "bmf_gpu_buffer_write: a UNIFORM buffer must be dynamic to be written (pass constant data at create)");
    BMF_ASSERT((info->write_period != gpu_frontend.write_period || offset >= info->write_end) &&
               "bmf_gpu_buffer_write: range overlaps or precedes an earlier write to this buffer in the same frame");
    b32 first_in_period = info->write_period != gpu_frontend.write_period;
    info->write_period = gpu_frontend.write_period;
    info->write_end = offset + size;
    gpu_frontend.frame.bytes_written += size;
    switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11: gpu_d3d11_buffer_write(gpu_handle_slot(buffer.id), offset, data, size, first_in_period); break;
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN: gpu_vulkan_buffer_write(gpu_handle_slot(buffer.id), offset, data, size, first_in_period); break;
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL: gpu_metal_buffer_write(gpu_handle_slot(buffer.id), offset, data, size, first_in_period); break;
#endif
#if BMF_GPU_HAS_WEBGPU
    case BMF_GPU_BACKEND_WEBGPU: gpu_webgpu_buffer_write(gpu_handle_slot(buffer.id), offset, data, size); break;
#endif
    default: break;
    }
    (void)first_in_period;
}

// ---------------------------------------------------------------- textures
bmf_gpu_texture bmf_gpu_texture_create(const bmf_gpu_texture_desc* desc) {
    BMF_ASSERT(gpu_frontend.running && "bmf_gpu_texture_create: not running");
    BMF_ASSERT(desc->format > BMF_GPU_FORMAT_NONE && desc->format < BMF_GPU_FORMAT_COUNT && "bmf_gpu_texture_create: invalid format");
    BMF_ASSERT(desc->usage != 0 &&
               (desc->usage & ~(u32)(BMF_GPU_TEXTURE_SAMPLED | BMF_GPU_TEXTURE_RENDER_TARGET | BMF_GPU_TEXTURE_COPY_SRC)) == 0 &&
               "bmf_gpu_texture_create: usage must be a non-empty set of BMF_GPU_TEXTURE_* bits");
    BMF_ASSERT(desc->width > 0 && desc->height > 0 && desc->width <= BMF_GPU_MAX_TEXTURE_SIZE && desc->height <= BMF_GPU_MAX_TEXTURE_SIZE &&
               "bmf_gpu_texture_create: width and height must be 1..BMF_GPU_MAX_TEXTURE_SIZE");
    BMF_ASSERT((desc->format != BMF_GPU_FORMAT_DEPTH24_STENCIL8 || (desc->usage == BMF_GPU_TEXTURE_RENDER_TARGET && desc->data == 0)) &&
               "bmf_gpu_texture_create: depth textures allow only RENDER_TARGET usage and no initial data");

    bmf_gpu_texture h = { bmf_pool_alloc(&gpu_frontend.texture_pool, gpu_frontend.texture_slots) };
    if (h.id == 0) bmf_panic("bmf_gpu_texture_create: texture pool full (BMF_GPU_MAX_TEXTURES)");
    gpu_texture_info* info = &gpu_frontend.textures[gpu_handle_slot(h.id)];
    info->format = desc->format;
    info->usage = desc->usage;
    info->width = desc->width;
    info->height = desc->height;
    info->is_surface = 0;
    info->label = desc->label;
    switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11: gpu_d3d11_texture_create(gpu_handle_slot(h.id), desc); break;
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN: gpu_vulkan_texture_create(gpu_handle_slot(h.id), desc); break;
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL: gpu_metal_texture_create(gpu_handle_slot(h.id), desc); break;
#endif
#if BMF_GPU_HAS_WEBGPU
    case BMF_GPU_BACKEND_WEBGPU: gpu_webgpu_texture_create(gpu_handle_slot(h.id), desc); break;
#endif
    default: break;
    }
    return h;
}

void bmf_gpu_texture_destroy(bmf_gpu_texture texture) {
    BMF_ASSERT(gpu_frontend.running && gpu_texture_live(texture) && "bmf_gpu_texture_destroy: handle is not a live texture");
    BMF_ASSERT(!gpu_frontend.textures[gpu_handle_slot(texture.id)].is_surface && "bmf_gpu_texture_destroy: the surface cannot be destroyed");
    BMF_ASSERT(!gpu_frontend.in_frame && "bmf_gpu_texture_destroy: inside a frame");
    BMF_ASSERT(!(gpu_frontend.read_in_flight && gpu_frontend.read_texture.id == texture.id) &&
               "bmf_gpu_texture_destroy: a read of this texture is in flight (finish it with bmf_gpu_texture_read_end)");
    switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11: gpu_d3d11_texture_destroy(gpu_handle_slot(texture.id)); break;
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN: gpu_vulkan_texture_destroy(gpu_handle_slot(texture.id)); break;
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL: gpu_metal_texture_destroy(gpu_handle_slot(texture.id)); break;
#endif
#if BMF_GPU_HAS_WEBGPU
    case BMF_GPU_BACKEND_WEBGPU: gpu_webgpu_destroy(GPU_WEBGPU_TEXTURE, gpu_handle_slot(texture.id)); break;
#endif
    default: break;
    }
    bmf_pool_free(&gpu_frontend.texture_pool, gpu_frontend.texture_slots, texture.id);
}

void bmf_gpu_texture_size(bmf_gpu_texture texture, i32* out_width, i32* out_height) {
    BMF_ASSERT(gpu_frontend.running && gpu_texture_live(texture) && "bmf_gpu_texture_size: handle is not a live texture");
    const gpu_texture_info* info = &gpu_frontend.textures[gpu_handle_slot(texture.id)];
    *out_width = info->width;
    *out_height = info->height;
}

// ---------------------------------------------------------------- samplers
bmf_gpu_sampler bmf_gpu_sampler_create(const bmf_gpu_sampler_desc* desc) {
    BMF_ASSERT(gpu_frontend.running && "bmf_gpu_sampler_create: not running");
    BMF_ASSERT((u32)desc->filter <= BMF_GPU_FILTER_LINEAR && "bmf_gpu_sampler_create: invalid filter");
    BMF_ASSERT((u32)desc->address <= BMF_GPU_ADDRESS_REPEAT && "bmf_gpu_sampler_create: invalid address mode");
    bmf_gpu_sampler h = { bmf_pool_alloc(&gpu_frontend.sampler_pool, gpu_frontend.sampler_slots) };
    if (h.id == 0) bmf_panic("bmf_gpu_sampler_create: sampler pool full (BMF_GPU_MAX_SAMPLERS)");
    gpu_frontend.samplers[gpu_handle_slot(h.id)] = *desc;
    switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11: gpu_d3d11_sampler_create(gpu_handle_slot(h.id), desc); break;
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN: gpu_vulkan_sampler_create(gpu_handle_slot(h.id), desc); break;
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL: gpu_metal_sampler_create(gpu_handle_slot(h.id), desc); break;
#endif
#if BMF_GPU_HAS_WEBGPU
    case BMF_GPU_BACKEND_WEBGPU: gpu_webgpu_sampler_create(gpu_handle_slot(h.id), desc); break;
#endif
    default: break;
    }
    return h;
}

void bmf_gpu_sampler_destroy(bmf_gpu_sampler sampler) {
    BMF_ASSERT(gpu_frontend.running && gpu_sampler_live(sampler) && "bmf_gpu_sampler_destroy: handle is not a live sampler");
    BMF_ASSERT(!gpu_frontend.in_frame && "bmf_gpu_sampler_destroy: inside a frame");
    switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11: gpu_d3d11_sampler_destroy(gpu_handle_slot(sampler.id)); break;
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN: gpu_vulkan_sampler_destroy(gpu_handle_slot(sampler.id)); break;
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL: gpu_metal_sampler_destroy(gpu_handle_slot(sampler.id)); break;
#endif
#if BMF_GPU_HAS_WEBGPU
    case BMF_GPU_BACKEND_WEBGPU: gpu_webgpu_destroy(GPU_WEBGPU_SAMPLER, gpu_handle_slot(sampler.id)); break;
#endif
    default: break;
    }
    bmf_pool_free(&gpu_frontend.sampler_pool, gpu_frontend.sampler_slots, sampler.id);
}

// ---------------------------------------------------------------- pipelines
bmf_gpu_pipeline bmf_gpu_pipeline_create(const bmf_gpu_pipeline_desc* desc) {
    BMF_ASSERT(gpu_frontend.running && "bmf_gpu_pipeline_create: not running");
#if BMF_DEBUG
    BMF_ASSERT(desc->shader >= 0 && desc->shader < BMF_GPU_MAX_SHADERS && "bmf_gpu_pipeline_create: shader id out of range");
    BMF_ASSERT(desc->vertex_buffer_count >= 0 && desc->vertex_buffer_count <= BMF_GPU_MAX_VERTEX_BUFFERS &&
               "bmf_gpu_pipeline_create: vertex_buffer_count must be 0..BMF_GPU_MAX_VERTEX_BUFFERS");
    u32 locations_used = 0;
    for (i32 b = 0; b < desc->vertex_buffer_count; b++) {
        const bmf_gpu_vertex_layout* layout = &desc->vertex_buffers[b];
        BMF_ASSERT(layout->stride >= 4 && layout->stride <= BMF_GPU_MAX_VERTEX_STRIDE && layout->stride % 4 == 0 &&
                   "bmf_gpu_pipeline_create: vertex stride must be a multiple of 4 in 4..BMF_GPU_MAX_VERTEX_STRIDE");
        BMF_ASSERT((u32)layout->step <= BMF_GPU_STEP_INSTANCE && "bmf_gpu_pipeline_create: invalid vertex step");
        BMF_ASSERT(layout->attribute_count >= 1 && layout->attribute_count <= BMF_GPU_MAX_VERTEX_ATTRIBUTES &&
                   "bmf_gpu_pipeline_create: attribute_count must be 1..BMF_GPU_MAX_VERTEX_ATTRIBUTES");
        for (i32 a = 0; a < layout->attribute_count; a++) {
            const bmf_gpu_vertex_attribute* attribute = &layout->attributes[a];
            i32 bytes = gpu_vertex_format_bytes(attribute->format);
            BMF_ASSERT(bytes > 0 && "bmf_gpu_pipeline_create: invalid vertex attribute format");
            BMF_ASSERT(attribute->offset >= 0 && attribute->offset % 4 == 0 && attribute->offset + bytes <= layout->stride &&
                       "bmf_gpu_pipeline_create: attribute offset must be a multiple of 4 and the attribute must fit in the stride");
            BMF_ASSERT(attribute->location >= 0 && attribute->location < BMF_GPU_MAX_VERTEX_LOCATIONS &&
                       "bmf_gpu_pipeline_create: attribute location must be 0..BMF_GPU_MAX_VERTEX_LOCATIONS-1");
            BMF_ASSERT(!(locations_used & (1u << attribute->location)) && "bmf_gpu_pipeline_create: attribute location used twice");
            locations_used |= 1u << attribute->location;
        }
    }
    BMF_ASSERT((u32)desc->topology <= BMF_GPU_TOPOLOGY_LINE_LIST && "bmf_gpu_pipeline_create: invalid topology");
    BMF_ASSERT((u32)desc->blend <= BMF_GPU_BLEND_ADDITIVE && "bmf_gpu_pipeline_create: invalid blend");
    BMF_ASSERT((u32)desc->cull <= BMF_GPU_CULL_FRONT && "bmf_gpu_pipeline_create: invalid cull");
    BMF_ASSERT(gpu_format_is_color(desc->color_format) && "bmf_gpu_pipeline_create: color_format must be a color format");
    BMF_ASSERT((desc->depth_format == BMF_GPU_FORMAT_NONE || desc->depth_format == BMF_GPU_FORMAT_DEPTH24_STENCIL8) &&
               "bmf_gpu_pipeline_create: depth_format must be NONE or DEPTH24_STENCIL8");
    BMF_ASSERT((desc->depth_format != BMF_GPU_FORMAT_NONE || (!desc->depth_test && !desc->depth_write)) &&
               "bmf_gpu_pipeline_create: depth_test/depth_write need a depth_format");
#endif
    bmf_gpu_pipeline h = { bmf_pool_alloc(&gpu_frontend.pipeline_pool, gpu_frontend.pipeline_slots) };
    if (h.id == 0) bmf_panic("bmf_gpu_pipeline_create: pipeline pool full (BMF_GPU_MAX_PIPELINES)");
    gpu_frontend.pipelines[gpu_handle_slot(h.id)] = *desc;
    switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11: gpu_d3d11_pipeline_create(gpu_handle_slot(h.id), desc); break;
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN: gpu_vulkan_pipeline_create(gpu_handle_slot(h.id), desc); break;
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL: gpu_metal_pipeline_create(gpu_handle_slot(h.id), desc); break;
#endif
#if BMF_GPU_HAS_WEBGPU
    case BMF_GPU_BACKEND_WEBGPU: gpu_webgpu_pipeline_create(gpu_handle_slot(h.id), desc); break;
#endif
    default: break;
    }
    return h;
}

void bmf_gpu_pipeline_destroy(bmf_gpu_pipeline pipeline) {
    BMF_ASSERT(gpu_frontend.running && gpu_pipeline_live(pipeline) && "bmf_gpu_pipeline_destroy: handle is not a live pipeline");
    BMF_ASSERT(!gpu_frontend.in_frame && "bmf_gpu_pipeline_destroy: inside a frame");
    switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11: gpu_d3d11_pipeline_destroy(gpu_handle_slot(pipeline.id)); break;
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN: gpu_vulkan_pipeline_destroy(gpu_handle_slot(pipeline.id)); break;
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL: gpu_metal_pipeline_destroy(gpu_handle_slot(pipeline.id)); break;
#endif
#if BMF_GPU_HAS_WEBGPU
    case BMF_GPU_BACKEND_WEBGPU: gpu_webgpu_destroy(GPU_WEBGPU_PIPELINE, gpu_handle_slot(pipeline.id)); break;
#endif
    default: break;
    }
    bmf_pool_free(&gpu_frontend.pipeline_pool, gpu_frontend.pipeline_slots, pipeline.id);
}

// ---------------------------------------------------------------- bind sets
// Debug check shared by bindset_create and draw: every referenced resource is live and usable.
static inline b32 gpu_bindset_resources_live(const bmf_gpu_bindset_desc* desc) {
    for (i32 i = 0; i < BMF_GPU_MAX_BIND_UNIFORMS; i++)
        if (desc->uniforms[i].buffer.id != 0 && !gpu_buffer_live(desc->uniforms[i].buffer)) return 0;
    for (i32 i = 0; i < BMF_GPU_MAX_BIND_TEXTURES; i++)
        if (desc->textures[i].id != 0 && !gpu_texture_live(desc->textures[i])) return 0;
    for (i32 i = 0; i < BMF_GPU_MAX_BIND_SAMPLERS; i++)
        if (desc->samplers[i].id != 0 && !gpu_sampler_live(desc->samplers[i])) return 0;
    return 1;
}

bmf_gpu_bindset bmf_gpu_bindset_create(const bmf_gpu_bindset_desc* desc) {
    BMF_ASSERT(gpu_frontend.running && "bmf_gpu_bindset_create: not running");
#if BMF_DEBUG
    BMF_ASSERT(desc->shader >= 0 && desc->shader < BMF_GPU_MAX_SHADERS && "bmf_gpu_bindset_create: shader id out of range");
    BMF_ASSERT(gpu_bindset_resources_live(desc) && "bmf_gpu_bindset_create: a referenced buffer, texture or sampler is not live");
    for (i32 i = 0; i < BMF_GPU_MAX_BIND_UNIFORMS; i++) {
        const bmf_gpu_uniform_binding* u = &desc->uniforms[i];
        if (u->buffer.id == 0) {
            BMF_ASSERT(u->offset == 0 && u->size == 0 && "bmf_gpu_bindset_create: an empty uniform slot must have offset and size 0");
            continue;
        }
        const gpu_buffer_info* info = &gpu_frontend.buffers[gpu_handle_slot(u->buffer.id)];
        BMF_ASSERT(info->usage == BMF_GPU_BUFFER_UNIFORM && "bmf_gpu_bindset_create: uniform slot buffer lacks UNIFORM usage");
        BMF_ASSERT(u->offset >= 0 && u->offset % BMF_GPU_UNIFORM_OFFSET_ALIGNMENT == 0 &&
                   "bmf_gpu_bindset_create: uniform offset must be a multiple of BMF_GPU_UNIFORM_OFFSET_ALIGNMENT");
        BMF_ASSERT(u->size > 0 && u->size % 16 == 0 && (i64)u->offset + u->size <= info->size &&
                   "bmf_gpu_bindset_create: uniform size must be a multiple of 16, > 0, and inside the buffer");
    }
    for (i32 i = 0; i < BMF_GPU_MAX_BIND_TEXTURES; i++) {
        if (desc->textures[i].id == 0) continue;
        const gpu_texture_info* info = &gpu_frontend.textures[gpu_handle_slot(desc->textures[i].id)];
        BMF_ASSERT((info->usage & BMF_GPU_TEXTURE_SAMPLED) && "bmf_gpu_bindset_create: texture lacks SAMPLED usage");
    }
#if BMF_GPU_HAS_D3D11
    // Only a backend with shader bytecode knows the declared registers (the null backend has none).
    if (gpu_frontend.desc.backend == BMF_GPU_BACKEND_D3D11)
        BMF_ASSERT(gpu_d3d11_bindset_fits_shader(desc) &&
                   "bmf_gpu_bindset_create: the shader has no bytecode, or the bind set does not fill exactly the b/t/s slots it declares");
#endif
#if BMF_GPU_HAS_VULKAN
    if (gpu_frontend.desc.backend == BMF_GPU_BACKEND_VULKAN)
        BMF_ASSERT(gpu_vulkan_bindset_fits_shader(desc) &&
                   "bmf_gpu_bindset_create: the shader has no SPIR-V, or the bind set does not fill exactly the slots its stages read");
#endif
#if BMF_GPU_HAS_METAL
    if (gpu_frontend.desc.backend == BMF_GPU_BACKEND_METAL)
        BMF_ASSERT(gpu_metal_bindset_fits_shader(desc) &&
                   "bmf_gpu_bindset_create: the shader has no MSL, or the bind set does not fill exactly the slots its source declares");
#endif
#endif
    bmf_gpu_bindset h = { bmf_pool_alloc(&gpu_frontend.bindset_pool, gpu_frontend.bindset_slots) };
    if (h.id == 0) bmf_panic("bmf_gpu_bindset_create: bind set pool full (BMF_GPU_MAX_BINDSETS)");
    gpu_frontend.bindsets[gpu_handle_slot(h.id)] = *desc;
    // backend: WebGPU creates the bind group here (1B-42).
    switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11: gpu_d3d11_bindset_create(gpu_handle_slot(h.id), desc); break;
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN: gpu_vulkan_bindset_create(gpu_handle_slot(h.id), desc); break;
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL: gpu_metal_bindset_create(gpu_handle_slot(h.id), desc); break;
#endif
#if BMF_GPU_HAS_WEBGPU
    case BMF_GPU_BACKEND_WEBGPU: gpu_webgpu_bindset_create(gpu_handle_slot(h.id), desc); break;
#endif
    default: break;
    }
    return h;
}

void bmf_gpu_bindset_destroy(bmf_gpu_bindset bindset) {
    BMF_ASSERT(gpu_frontend.running && gpu_bindset_live(bindset) && "bmf_gpu_bindset_destroy: handle is not a live bind set");
    BMF_ASSERT(!gpu_frontend.in_frame && "bmf_gpu_bindset_destroy: inside a frame");
    switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11: gpu_d3d11_bindset_destroy(gpu_handle_slot(bindset.id)); break;
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN: gpu_vulkan_bindset_destroy(gpu_handle_slot(bindset.id)); break;
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL: gpu_metal_bindset_destroy(gpu_handle_slot(bindset.id)); break;
#endif
#if BMF_GPU_HAS_WEBGPU
    case BMF_GPU_BACKEND_WEBGPU: gpu_webgpu_destroy(GPU_WEBGPU_BINDSET, gpu_handle_slot(bindset.id)); break;
#endif
    default: break;
    }
    bmf_pool_free(&gpu_frontend.bindset_pool, gpu_frontend.bindset_slots, bindset.id);
}

// ---------------------------------------------------------------- frame and passes
#if BMF_GPU_HAS_VULKAN
// The Vulkan backend lost its window surface (task 3-33: Android destroyed the window, or
// VK_ERROR_SURFACE_LOST_KHR): inside a frame its later passes to the surface are dropped and
// end_frame presents nothing; outside a frame the next begin_frame says whether the surface is
// usable. Declared in gpu_vulkan.c.
static void gpu_frame_surface_lost(void) {
    if (gpu_frontend.in_frame) gpu_frontend.frame_surface_usable = 0;
}
#endif

b32 bmf_gpu_begin_frame(void) {
    BMF_ASSERT(gpu_frontend.running && "bmf_gpu_begin_frame: not running");
    BMF_ASSERT(!gpu_frontend.in_frame && "bmf_gpu_begin_frame: already inside a frame (missing bmf_gpu_end_frame)");
    gpu_frontend.in_frame = 1;
    gpu_frontend.frame_surface_rendered = 0;
    b32 usable = gpu_frontend.surface.id != 0;
    switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11: usable = gpu_d3d11_begin_frame(); break;
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN: usable = gpu_vulkan_begin_frame(); break;
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL: usable = gpu_metal_begin_frame(); break;
#endif
#if BMF_GPU_HAS_WEBGPU
    case BMF_GPU_BACKEND_WEBGPU: gpu_webgpu_begin_frame(); break;
#endif
    default: break;
    }
    gpu_frontend.frame_surface_usable = usable;
    gpu_frontend.timing_frame = 0;
    if (gpu_frontend.timing_on) {
        // This frame's slot. When the frame that had it (BMF_GPU_TIMING_FRAMES or more earlier) is
        // still in flight or its result was not taken yet (bmf_gpu_timing_pop is in frame order and
        // may wait for an older frame), this frame is not timed (dropped): never a wait, and the
        // older result is kept, however late it comes (a GPU far behind, like SwiftShader under a
        // fast page loop; a query that never comes back means a lost device, which ends the run).
        u64 frame = gpu_frontend.last.frames + 1;
        i32 slot = (i32)(frame % BMF_GPU_TIMING_FRAMES);
        gpu_timing_slot* s = &gpu_frontend.timing[slot];
        if (s->state != GPU_TIMING_FREE) {
            gpu_frontend.timing_dropped++;
        } else {
            gpu_frontend.timing_frame = 1;
            s->state = GPU_TIMING_RECORDING;
            s->frame = frame;
            s->pass_count = 0;
#if BMF_GPU_HAS_D3D11
            if (gpu_frontend.desc.backend == BMF_GPU_BACKEND_D3D11) gpu_d3d11_timing_frame_begin(slot);
#endif
#if BMF_GPU_HAS_VULKAN
            if (gpu_frontend.desc.backend == BMF_GPU_BACKEND_VULKAN) gpu_vulkan_timing_frame_begin(slot);
#endif
#if BMF_GPU_HAS_METAL
            if (gpu_frontend.desc.backend == BMF_GPU_BACKEND_METAL) gpu_metal_timing_frame_begin(slot);
#endif
        }
    }
    return usable;
}

void bmf_gpu_end_frame(void) {
    BMF_ASSERT(gpu_frontend.in_frame && "bmf_gpu_end_frame: not inside a frame");
    BMF_ASSERT(!gpu_frontend.in_pass && "bmf_gpu_end_frame: inside a pass (missing bmf_gpu_end_pass)");
    if (gpu_frontend.timing_frame) {
        // Before the backend submits: WebGPU resolves the frame's stamps in its command stream.
        u64 frame = gpu_frontend.last.frames + 1;
        i32 slot = (i32)(frame % BMF_GPU_TIMING_FRAMES);
        gpu_frontend.timing[slot].state = GPU_TIMING_PENDING;
        switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
        case BMF_GPU_BACKEND_D3D11: gpu_d3d11_timing_frame_end(slot); break;
#endif
#if BMF_GPU_HAS_WEBGPU
        case BMF_GPU_BACKEND_WEBGPU: gpu_webgpu_timing_frame_end(slot, gpu_frontend.timing[slot].pass_count); break;
#endif
        default: break;
        }
    }
    switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11: gpu_d3d11_end_frame(gpu_frontend.frame_surface_rendered); break;
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN: gpu_vulkan_end_frame(gpu_frontend.frame_surface_rendered); break;
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL: gpu_metal_end_frame(gpu_frontend.frame_surface_rendered); break;
#endif
#if BMF_GPU_HAS_WEBGPU
    case BMF_GPU_BACKEND_WEBGPU: gpu_webgpu_end_frame(gpu_frontend.frame_surface_rendered); break;
#endif
    default: break;
    }
    gpu_frontend.in_frame = 0;
    gpu_frontend.write_period++;
    gpu_frontend.frame.frames = gpu_frontend.last.frames + 1;
    gpu_frontend.last = gpu_frontend.frame;
    bmf_memset(&gpu_frontend.frame, 0, sizeof gpu_frontend.frame);
    gpu_frontend.timing_frame = 0;
    if (gpu_frontend.timing_on) gpu_timing_poll(gpu_frontend.last.frames, 0);   // results that are back, without waiting
}

void bmf_gpu_begin_pass(const bmf_gpu_pass_desc* desc) {
    BMF_ASSERT(gpu_frontend.in_frame && "bmf_gpu_begin_pass: not inside a frame (call bmf_gpu_begin_frame first)");
    BMF_ASSERT(!gpu_frontend.in_pass && "bmf_gpu_begin_pass: already inside a pass (missing bmf_gpu_end_pass)");
    BMF_ASSERT(gpu_texture_live(desc->color) && "bmf_gpu_begin_pass: color is not a live texture (bmf_gpu_surface() is {0} without a window)");
    const gpu_texture_info* color = &gpu_frontend.textures[gpu_handle_slot(desc->color.id)];
    BMF_ASSERT((color->usage & BMF_GPU_TEXTURE_RENDER_TARGET) && gpu_format_is_color(color->format) &&
               "bmf_gpu_begin_pass: color must be a RENDER_TARGET texture with a color format");
    BMF_ASSERT((u32)desc->color_load <= BMF_GPU_LOAD_KEEP && (u32)desc->depth_load <= BMF_GPU_LOAD_KEEP &&
               "bmf_gpu_begin_pass: invalid load action");
    bmf_gpu_format depth_format = BMF_GPU_FORMAT_NONE;
    if (desc->depth.id != 0) {
        BMF_ASSERT(gpu_texture_live(desc->depth) && "bmf_gpu_begin_pass: depth is not a live texture");
        const gpu_texture_info* depth = &gpu_frontend.textures[gpu_handle_slot(desc->depth.id)];
        BMF_ASSERT(depth->format == BMF_GPU_FORMAT_DEPTH24_STENCIL8 && "bmf_gpu_begin_pass: depth must have a depth format");
        BMF_ASSERT(depth->width == color->width && depth->height == color->height && "bmf_gpu_begin_pass: depth and color sizes differ");
        BMF_ASSERT((desc->depth_load != BMF_GPU_LOAD_CLEAR || (desc->clear_depth >= 0.0f && desc->clear_depth <= 1.0f)) &&
                   "bmf_gpu_begin_pass: clear_depth must be in 0..1");
        depth_format = depth->format;
    }
    gpu_frontend.in_pass = 1;
    gpu_frontend.pass_color = desc->color;
    gpu_frontend.pass_depth = desc->depth;
    gpu_frontend.pass_color_format = color->format;
    gpu_frontend.pass_depth_format = depth_format;
    gpu_frontend.pass_last_pipeline.id = 0;
    gpu_frontend.pass_last_bindset.id = 0;
    gpu_frontend.pass_width = color->width;
    gpu_frontend.pass_height = color->height;
    gpu_frontend.pass_scissor = (bmf_gpu_scissor){ 0, 0, color->width, color->height };   // backends start a pass with it off
    gpu_frontend.pass_first_draw = 1;
    gpu_frontend.frame.passes++;
    b32 to_surface = desc->color.id == gpu_frontend.surface.id;
    gpu_frontend.pass_dropped = to_surface && !gpu_frontend.frame_surface_usable;
    gpu_frontend.timing_pass = -1;
    if (gpu_frontend.pass_dropped) return;
    if (to_surface) gpu_frontend.frame_surface_rendered = 1;
    // Timing: the first BMF_GPU_TIMING_PASSES passes of the frame get a begin stamp before the
    // pass's clears and an end stamp after its last draw (a dropped pass renders nothing: untimed).
    i32 timing_slot = (i32)((gpu_frontend.last.frames + 1) % BMF_GPU_TIMING_FRAMES);
    if (gpu_frontend.timing_frame) {
        gpu_timing_slot* s = &gpu_frontend.timing[timing_slot];
        if (s->pass_count < BMF_GPU_TIMING_PASSES) {
            gpu_frontend.timing_pass = s->pass_count;
            s->labels[s->pass_count] = desc->label;
            gpu_timing_backend_stamp(timing_slot, 2 * s->pass_count);
        } else {
            gpu_frontend.timing_untimed_passes++;
        }
    }
    i32 color_slot = gpu_handle_slot(desc->color.id);
    i32 depth_slot = desc->depth.id ? gpu_handle_slot(desc->depth.id) : -1;
    switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11: gpu_d3d11_begin_pass(color_slot, depth_slot, color->width, color->height, desc); break;
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN: gpu_vulkan_begin_pass(color_slot, depth_slot, color->width, color->height, desc); break;
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL: gpu_metal_begin_pass(color_slot, depth_slot, color->width, color->height, desc); break;
#endif
#if BMF_GPU_HAS_WEBGPU
    case BMF_GPU_BACKEND_WEBGPU: {
        // WebGPU writes the pass's two stamps through its descriptor: query indices 2p, 2p + 1 of the slot's range.
        i32 query = gpu_frontend.timing_pass >= 0 ? timing_slot * BMF_GPU_TIMING_PASSES * 2 + gpu_frontend.timing_pass * 2 : -1;
        gpu_webgpu_begin_pass(color_slot, depth_slot, to_surface, query, desc);
        break;
    }
#endif
    default: break;
    }
    (void)color_slot;
    (void)depth_slot;
}

void bmf_gpu_end_pass(void) {
    BMF_ASSERT(gpu_frontend.in_pass && "bmf_gpu_end_pass: not inside a pass");
    if (!gpu_frontend.pass_dropped) {
        switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_VULKAN
        case BMF_GPU_BACKEND_VULKAN: gpu_vulkan_end_pass(); break;
#endif
#if BMF_GPU_HAS_METAL
        case BMF_GPU_BACKEND_METAL: gpu_metal_end_pass(); break;
#endif
#if BMF_GPU_HAS_WEBGPU
        case BMF_GPU_BACKEND_WEBGPU: gpu_webgpu_end_pass(); break;
#endif
        default: break;   // D3D11 rebinds its targets at the next begin_pass
        }
    }
    if (gpu_frontend.timing_pass >= 0) {
        i32 slot = (i32)((gpu_frontend.last.frames + 1) % BMF_GPU_TIMING_FRAMES);
        gpu_timing_slot* s = &gpu_frontend.timing[slot];
        gpu_timing_backend_stamp(slot, 2 * gpu_frontend.timing_pass + 1);
        s->pass_count = gpu_frontend.timing_pass + 1;
        gpu_frontend.timing_pass = -1;
    }
    gpu_frontend.in_pass = 0;
    gpu_frontend.pass_dropped = 0;
}

void bmf_gpu_draw(const bmf_gpu_draw_desc* desc) {
    BMF_ASSERT(gpu_frontend.in_pass && "bmf_gpu_draw: not inside a pass (call bmf_gpu_begin_pass first)");
    BMF_ASSERT(gpu_pipeline_live(desc->pipeline) && "bmf_gpu_draw: pipeline is not live");
    BMF_ASSERT(desc->vertex_count >= 0 && desc->instance_count >= 0 && desc->first_vertex >= 0 && desc->first_instance >= 0 &&
               "bmf_gpu_draw: counts and first indices must be >= 0");
    const bmf_gpu_scissor* scissor = &desc->scissor;
    BMF_ASSERT((scissor->w != 0 || (scissor->x == 0 && scissor->y == 0 && scissor->h == 0)) &&
               "bmf_gpu_draw: scissor off (w = 0) needs x, y and h = 0 too");
    BMF_ASSERT((scissor->w == 0 || (scissor->w > 0 && scissor->h > 0 && scissor->x >= 0 && scissor->y >= 0 &&
                                    (i64)scissor->x + scissor->w <= gpu_frontend.pass_width &&
                                    (i64)scissor->y + scissor->h <= gpu_frontend.pass_height)) &&
               "bmf_gpu_draw: scissor must have w, h > 0 and lie inside the pass's color target");
    const bmf_gpu_pipeline_desc* pipeline = &gpu_frontend.pipelines[gpu_handle_slot(desc->pipeline.id)];
#if BMF_DEBUG
    BMF_ASSERT(pipeline->color_format == gpu_frontend.pass_color_format && "bmf_gpu_draw: pipeline color_format differs from the pass color target");
    BMF_ASSERT(pipeline->depth_format == gpu_frontend.pass_depth_format &&
               "bmf_gpu_draw: pipeline depth_format differs from the pass depth target (NONE needs a pass without depth)");
    if (desc->bindset.id != 0) {
        BMF_ASSERT(gpu_bindset_live(desc->bindset) && "bmf_gpu_draw: bindset is not live");
        const bmf_gpu_bindset_desc* bindset = &gpu_frontend.bindsets[gpu_handle_slot(desc->bindset.id)];
        BMF_ASSERT(bindset->shader == pipeline->shader && "bmf_gpu_draw: bindset was made for a different shader than the pipeline's");
        BMF_ASSERT(gpu_bindset_resources_live(bindset) && "bmf_gpu_draw: bindset refers to a destroyed resource");
        for (i32 i = 0; i < BMF_GPU_MAX_BIND_TEXTURES; i++) {
            BMF_ASSERT((bindset->textures[i].id == 0 ||
                        (bindset->textures[i].id != gpu_frontend.pass_color.id && bindset->textures[i].id != gpu_frontend.pass_depth.id)) &&
                       "bmf_gpu_draw: bindset samples a texture that is a target of the current pass");
        }
    }
    for (i32 b = 0; b < BMF_GPU_MAX_VERTEX_BUFFERS; b++) {
        if (b >= pipeline->vertex_buffer_count) {
            BMF_ASSERT(desc->vertex_buffers[b].id == 0 && "bmf_gpu_draw: more vertex buffers than the pipeline has layouts");
            continue;
        }
        BMF_ASSERT(gpu_buffer_live(desc->vertex_buffers[b]) && "bmf_gpu_draw: a vertex buffer the pipeline needs is not live");
        const gpu_buffer_info* info = &gpu_frontend.buffers[gpu_handle_slot(desc->vertex_buffers[b].id)];
        BMF_ASSERT((info->usage & BMF_GPU_BUFFER_VERTEX) && "bmf_gpu_draw: vertex buffer lacks VERTEX usage");
        i32 offset = desc->vertex_buffer_offsets[b];
        BMF_ASSERT(offset >= 0 && offset % 4 == 0 && "bmf_gpu_draw: vertex buffer offset must be a multiple of 4");
        // Bytes read: up to the end of the last attribute of the last element (WebGPU's rule).
        const bmf_gpu_vertex_layout* layout = &pipeline->vertex_buffers[b];
        i64 count = layout->step == BMF_GPU_STEP_VERTEX ? desc->vertex_count : desc->instance_count;
        i64 first = layout->step == BMF_GPU_STEP_VERTEX ? desc->first_vertex : desc->first_instance;
        i64 extent = 0;
        for (i32 a = 0; a < layout->attribute_count; a++) {
            i64 end = layout->attributes[a].offset + gpu_vertex_format_bytes(layout->attributes[a].format);
            if (end > extent) extent = end;
        }
        BMF_ASSERT((desc->vertex_count == 0 || desc->instance_count == 0 || offset + (first + count - 1) * layout->stride + extent <= info->size) &&
                   "bmf_gpu_draw: the draw reads past the end of a vertex buffer");
    }
#endif
    if (desc->vertex_count == 0 || desc->instance_count == 0) return;
    if (gpu_frontend.pass_first_draw || desc->pipeline.id != gpu_frontend.pass_last_pipeline.id) gpu_frontend.frame.pipeline_changes++;
    if (gpu_frontend.pass_first_draw || desc->bindset.id != gpu_frontend.pass_last_bindset.id) gpu_frontend.frame.bindset_changes++;
    bmf_gpu_scissor resolved = scissor->w ? *scissor : (bmf_gpu_scissor){ 0, 0, gpu_frontend.pass_width, gpu_frontend.pass_height };
    b32 scissor_changed = resolved.x != gpu_frontend.pass_scissor.x || resolved.y != gpu_frontend.pass_scissor.y ||
                          resolved.w != gpu_frontend.pass_scissor.w || resolved.h != gpu_frontend.pass_scissor.h;
    if (scissor_changed) gpu_frontend.frame.scissor_changes++;
    gpu_frontend.pass_scissor = resolved;
    gpu_frontend.pass_first_draw = 0;
    gpu_frontend.pass_last_pipeline = desc->pipeline;
    gpu_frontend.pass_last_bindset = desc->bindset;
    gpu_frontend.frame.draws++;
    gpu_frontend.frame.instances += desc->instance_count;
    gpu_frontend.frame.vertices += (i64)desc->vertex_count * desc->instance_count;
    (void)pipeline;
    if (gpu_frontend.pass_dropped) return;
    // backend: the scissor first, only when it changed (resolved: off = the whole target), then the draw.
    switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11: {
        if (scissor_changed) gpu_d3d11_scissor(&resolved);
        i32 vertex_buffer_slots[BMF_GPU_MAX_VERTEX_BUFFERS] = { -1, -1 };
        for (i32 b = 0; b < pipeline->vertex_buffer_count; b++) vertex_buffer_slots[b] = gpu_handle_slot(desc->vertex_buffers[b].id);
        gpu_d3d11_draw(gpu_handle_slot(desc->pipeline.id), desc->bindset.id ? gpu_handle_slot(desc->bindset.id) : -1, vertex_buffer_slots, desc);
        break;
    }
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN: {
        if (scissor_changed) gpu_vulkan_scissor(&resolved);
        i32 vertex_buffer_slots[BMF_GPU_MAX_VERTEX_BUFFERS] = { -1, -1 };
        for (i32 b = 0; b < pipeline->vertex_buffer_count; b++) vertex_buffer_slots[b] = gpu_handle_slot(desc->vertex_buffers[b].id);
        gpu_vulkan_draw(gpu_handle_slot(desc->pipeline.id), desc->bindset.id ? gpu_handle_slot(desc->bindset.id) : -1, vertex_buffer_slots, desc);
        break;
    }
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL: {
        if (scissor_changed) gpu_metal_scissor(&resolved);
        i32 vertex_buffer_slots[BMF_GPU_MAX_VERTEX_BUFFERS] = { -1, -1 };
        for (i32 b = 0; b < pipeline->vertex_buffer_count; b++) vertex_buffer_slots[b] = gpu_handle_slot(desc->vertex_buffers[b].id);
        gpu_metal_draw(gpu_handle_slot(desc->pipeline.id), desc->bindset.id ? gpu_handle_slot(desc->bindset.id) : -1, vertex_buffer_slots, desc);
        break;
    }
#endif
#if BMF_GPU_HAS_WEBGPU
    case BMF_GPU_BACKEND_WEBGPU: {
        if (scissor_changed) gpu_webgpu_scissor(&resolved);
        i32 vertex_buffer_slots[BMF_GPU_MAX_VERTEX_BUFFERS] = { -1, -1 };
        for (i32 b = 0; b < pipeline->vertex_buffer_count; b++) vertex_buffer_slots[b] = gpu_handle_slot(desc->vertex_buffers[b].id);
        gpu_webgpu_draw(gpu_handle_slot(desc->pipeline.id), desc->bindset.id ? gpu_handle_slot(desc->bindset.id) : -1, vertex_buffer_slots, desc);
        break;
    }
#endif
    default: break;
    }
}

// ---------------------------------------------------------------- readback
bmf_err bmf_gpu_texture_read_begin(bmf_gpu_texture texture) {
    BMF_ASSERT(gpu_frontend.running && gpu_texture_live(texture) && "bmf_gpu_texture_read_begin: handle is not a live texture");
    BMF_ASSERT(!gpu_frontend.in_pass && "bmf_gpu_texture_read_begin: inside a pass");
    BMF_ASSERT(!gpu_frontend.read_in_flight && "bmf_gpu_texture_read_begin: a read is already in flight");
    const gpu_texture_info* info = &gpu_frontend.textures[gpu_handle_slot(texture.id)];
    BMF_ASSERT((info->usage & BMF_GPU_TEXTURE_COPY_SRC) && "bmf_gpu_texture_read_begin: texture lacks COPY_SRC usage");
    BMF_ASSERT((!info->is_surface || gpu_frontend.in_frame) && "bmf_gpu_texture_read_begin: the surface is read inside the frame that rendered it");
    BMF_ASSERT(gpu_format_bytes(info->format) == 4 && info->format != BMF_GPU_FORMAT_DEPTH24_STENCIL8 &&
               "bmf_gpu_texture_read_begin: format must be RGBA8_UNORM, RGBA8_UNORM_SRGB or BGRA8_UNORM");
    (void)info;   // release linux64 (task 3-21): no backend below reads it until Vulkan
    if (gpu_frontend.desc.backend == BMF_GPU_BACKEND_NULL) return BMF_ERR_UNSUPPORTED;
    switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11: gpu_d3d11_read_begin(gpu_handle_slot(texture.id), info->width, info->height, info->format); break;
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN: gpu_vulkan_read_begin(gpu_handle_slot(texture.id), info->width, info->height, info->format); break;
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL: gpu_metal_read_begin(gpu_handle_slot(texture.id), info->width, info->height, info->format); break;
#endif
#if BMF_GPU_HAS_WEBGPU
    case BMF_GPU_BACKEND_WEBGPU: gpu_webgpu_read_begin(gpu_handle_slot(texture.id), info->width, info->height, info->format); break;
#endif
    default: break;
    }
    gpu_frontend.read_in_flight = 1;
    gpu_frontend.read_texture = texture;
    return BMF_OK;
}

bmf_err bmf_gpu_texture_read_end(u8* out, i64 out_capacity) {
    BMF_ASSERT(gpu_frontend.running && gpu_frontend.read_in_flight && "bmf_gpu_texture_read_end: no read in flight");
    BMF_ASSERT(gpu_texture_live(gpu_frontend.read_texture) && "bmf_gpu_texture_read_end: texture was destroyed");
    const gpu_texture_info* info = &gpu_frontend.textures[gpu_handle_slot(gpu_frontend.read_texture.id)];
    BMF_ASSERT(out != 0 && out_capacity >= (i64)info->width * info->height * 4 && "bmf_gpu_texture_read_end: out is smaller than width * height * 4");
    (void)info;
    // backend: map; BMF_ERR_PENDING until the data is back (WebGPU); convert to RGBA rows top to bottom.
    switch (gpu_frontend.desc.backend) {
#if BMF_GPU_HAS_D3D11
    case BMF_GPU_BACKEND_D3D11: gpu_d3d11_read_end(out); break;
#endif
#if BMF_GPU_HAS_VULKAN
    case BMF_GPU_BACKEND_VULKAN: gpu_vulkan_read_end(out); break;
#endif
#if BMF_GPU_HAS_METAL
    case BMF_GPU_BACKEND_METAL: gpu_metal_read_end(out); break;
#endif
#if BMF_GPU_HAS_WEBGPU
    case BMF_GPU_BACKEND_WEBGPU:
        if (gpu_webgpu_read_end(out, out_capacity) == BMF_ERR_PENDING) return BMF_ERR_PENDING;
        break;
#endif
    default: break;
    }
    gpu_frontend.read_in_flight = 0;
    return BMF_OK;
}

// ---------------------------------------------------------------- stats
bmf_gpu_stats bmf_gpu_get_stats(void) {
    BMF_ASSERT(gpu_frontend.running && "bmf_gpu_get_stats: not running");
    bmf_gpu_stats s = gpu_frontend.last;
    s.buffers = gpu_frontend.buffer_pool.live_count;
    s.textures = gpu_frontend.texture_pool.live_count;
    s.samplers = gpu_frontend.sampler_pool.live_count;
    s.pipelines = gpu_frontend.pipeline_pool.live_count;
    s.bindsets = gpu_frontend.bindset_pool.live_count;
    return s;
}

// ---------------------------------------------------------------- timing (task 2-40)
bmf_gpu_timing_info bmf_gpu_timing_get_info(void) {
    bmf_gpu_timing_info info;
    bmf_memset(&info, 0, sizeof info);
    info.adapter = "";
    if (!gpu_frontend.running) {
        info.reason = "the GPU is not running (no display)";
        return info;
    }
    info.available = gpu_frontend.timing_on;
    info.reason = gpu_frontend.timing_on ? "" : gpu_frontend.timing_reason;
    info.adapter = gpu_frontend.adapter;
    info.software = gpu_frontend.software;
    info.frames_timed = gpu_frontend.timing_frames_timed;
    info.dropped = gpu_frontend.timing_dropped;
    info.invalid = gpu_frontend.timing_invalid;
    info.untimed_passes = gpu_frontend.timing_untimed_passes;
    return info;
}

b32 bmf_gpu_timing_pop(bmf_gpu_timing_frame* out) {
    if (!gpu_frontend.running || !gpu_frontend.timing_on) return 0;
    u64 newest = gpu_frontend.last.frames;   // ended frames
    while (gpu_frontend.timing_pop_frame <= newest) {
        u64 frame = gpu_frontend.timing_pop_frame;
        gpu_timing_slot* s = &gpu_frontend.timing[frame % BMF_GPU_TIMING_FRAMES];
        if (s->frame == frame && s->state == GPU_TIMING_PENDING) return 0;   // in order: wait for it
        gpu_frontend.timing_pop_frame++;
        if (s->frame != frame || (s->state != GPU_TIMING_READY && s->state != GPU_TIMING_INVALID)) continue;   // untimed, or without passes
        out->frame = frame;
        out->invalid = s->state == GPU_TIMING_INVALID;
        out->pass_count = out->invalid ? 0 : s->pass_count;
        for (i32 p = 0; p < BMF_GPU_TIMING_PASSES; p++) {
            out->labels[p] = p < out->pass_count ? s->labels[p] : 0;
            out->pass_ns[p] = p < out->pass_count ? s->pass_ns[p] : 0;
        }
        s->state = GPU_TIMING_FREE;
        return 1;
    }
    return 0;
}

i32 bmf_gpu_timing_pending(u64 through_frame) {
    if (!gpu_frontend.running || !gpu_frontend.timing_on) return 0;
    i32 pending = 0;
    for (i32 i = 0; i < BMF_GPU_TIMING_FRAMES; i++)
        pending += gpu_frontend.timing[i].state == GPU_TIMING_PENDING && gpu_frontend.timing[i].frame <= through_frame;
    return pending;
}

i32 bmf_gpu_timing_finish(u64 through_frame, i64 timeout_ns) {
    BMF_ASSERT(!gpu_frontend.in_frame && "bmf_gpu_timing_finish: inside a frame (it is for reports, never the frame loop)");
    if (!gpu_frontend.running || !gpu_frontend.timing_on) return 0;
    if (through_frame > gpu_frontend.last.frames) through_frame = gpu_frontend.last.frames;
    i64 start = bmf_platform_time_ns();
    for (;;) {
        gpu_timing_poll(through_frame, 1);
        i32 pending = bmf_gpu_timing_pending(through_frame);
        if (pending == 0 || BMF_OS_WEB || bmf_platform_time_ns() - start >= timeout_ns) return pending;
        bmf_platform_sleep_ns(100000);   // the GPU is still busy with them
    }
}
