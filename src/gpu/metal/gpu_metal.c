// gpu_metal.c: the Metal backend of the GPU API (task 3-43; macOS and iOS). Included by bmf.c
// before gpu.c where BMF_GPU_HAS_METAL is 1 (gpu.h: every macOS and iOS build); the default
// backend there. gpu.c calls the gpu_metal_* functions below at its `backend:` points with
// validated arguments and frontend pool slot indices. Nothing here re-validates. Metal is an
// Objective-C API: every call goes through apple_objc.h's exact-type call shapes (R1: no SDK
// headers; the device comes from Metal.framework's C function MTLCreateSystemDefaultDevice).
//
// Shaders (D-14 as amended 2026-12-06, docs/decisions.md): out/gen/shaders_metal.h holds the MSL
// text tools/shader generates from shaders/*.bsl (3-05) and each shader's resource masks; each
// shader's library is compiled from that source the first time a pipeline uses it
// (newLibraryWithSource:options:error: with GPU_METAL_COMPILE_OPTIONS: MSL 2.3, fast math off,
// gpu_metal_options.h), and kept for the device's lifetime (no cache on disk in v1). Entry points
// vs_main and ps_main; buffer indices as the generated text says: uniform(N) = buffer N for both
// stages, vertex buffer i = buffer 16 + i (MTLVertexDescriptor), texture2d(N) = texture N,
// sampler(N) = sampler N.
//
// Clip space and winding: gpu.h's clip space is D3D's and Metal's NDC is the same (y up, depth
// 0..1, the target's top row at y = +1), so no flip; front faces are counter-clockwise in NDC
// (setFrontFacingWinding: CounterClockwise).
//
// Submission: one command buffer per pass (so a pass's GPU time is its command buffer's
// GPUStartTime..GPUEndTime: gpu.h "timing"), committed at end_pass; buffer writes that need the
// GPU (a non-dynamic buffer: a blit from the staging buffer) go into an upload command buffer that
// is committed before the next pass's, readback's or present's command buffer, so a write lands
// before every draw of its frame (gpu.h's write-period rule); Metal runs a queue's command
// buffers in commit order, and buffers and textures are hazard-tracked (Metal's default), so a
// write never races an earlier frame still reading. One frame in flight: begin_frame waits for the
// last command buffer of the frame before the previous one (waitUntilCompleted), like D3D11's
// latency 1 and Vulkan's fences.
//
// Memory (D-16: fixed tables here; Metal allocates its objects itself, as a Vulkan driver does):
// buffers in shared storage; a dynamic buffer has two regions (size rounded up to 256 bytes) and
// the first write of a write period moves to the other one (D3D11's DISCARD, Vulkan's ring): it was
// last read two or more periods ago, whose last command buffer is waited for first (normally done);
// the CPU then writes it directly. A non-dynamic buffer's contents at create are copied directly
// (the GPU has not seen it); a later write goes through the 16 MiB staging buffer (linear; when
// full, the pending uploads are committed and waited for and it starts again; a larger write goes
// in bands). Textures: render targets and depth in private storage; a texture with initial pixels
// in managed storage on macOS (shared on iOS), filled with replaceRegion at create (gpu.h has no
// later texture write). DEPTH24_STENCIL8 is Depth32Float_Stencil8 (Apple GPUs have no 24-bit depth
// format; depth tests compare the same way). Readback: a blit into a shared buffer of the image's
// size made for the read, then waitUntilCompleted at read_end (D3D11's and Vulkan's stall).
//
// The surface: the window's CAMetalLayer (bmf_platform_window_native: bmf_apple_native_window;
// device, BGRA8Unorm, the drawable size, displaySyncEnabled = vsync on macOS). begin_frame takes
// the next drawable (CAMetalLayer waits for one, up to a second) and the frontend's surface slot
// stands for its texture during the frame; end_frame presents it (presentDrawable: on a last
// command buffer) when a pass rendered to it. The surface cannot be read (framebufferOnly).
//
// Objective-C objects: everything kept beyond one call is retained here and released explicitly;
// every entry point runs inside its own autorelease pool, which drains the temporaries (descriptors,
// strings). Errors: a library or pipeline that does not compile is a panic with Metal's message
// (the generated MSL is a build product: a bug); a create Metal refuses is a panic naming the label;
// no device is BMF_ERR_UNSUPPORTED at init. A command buffer with an error status panics when it is
// waited for. Metal's own validation: MTL_DEBUG_LAYER=1 in the environment on the Mac.

#include "out/gen/shaders_metal.h"   // MSL text and resource masks (build.c, task 3-43)

extern apple_id MTLCreateSystemDefaultDevice(void);   // Metal.framework (apple_imports.txt)

enum {
    GPU_METAL_STAGING_SIZE = 16 << 20,          // staging for writes to non-dynamic buffers
    GPU_METAL_REGION_ALIGNMENT = 256,           // dynamic buffer regions: BMF_GPU_UNIFORM_OFFSET_ALIGNMENT
    GPU_METAL_VERTEX_BUFFER_BASE = 16,          // vertex buffer i is Metal buffer index 16 + i (the generated MSL's bmf_resources line)
    // Metal's enums (NSUInteger), from the documented API.
    GPU_METAL_STORAGE_SHARED = 0, GPU_METAL_STORAGE_MANAGED = 1, GPU_METAL_STORAGE_PRIVATE = 2,   // MTLStorageMode
    GPU_METAL_RESOURCE_SHARED = 0 << 4,         // MTLResourceStorageModeShared (with CPUCacheModeDefault)
    GPU_METAL_USAGE_SHADER_READ = 1, GPU_METAL_USAGE_RENDER_TARGET = 4,                           // MTLTextureUsage
    GPU_METAL_PIXEL_R8 = 10, GPU_METAL_PIXEL_RGBA8 = 70, GPU_METAL_PIXEL_RGBA8_SRGB = 71, GPU_METAL_PIXEL_BGRA8 = 80, GPU_METAL_PIXEL_DEPTH32_STENCIL8 = 260,
    GPU_METAL_VERTEX_UCHAR4_NORMALIZED = 9, GPU_METAL_VERTEX_FLOAT = 28, GPU_METAL_VERTEX_FLOAT2 = 29, GPU_METAL_VERTEX_FLOAT3 = 30,
    GPU_METAL_VERTEX_FLOAT4 = 31, GPU_METAL_VERTEX_UINT = 36,                                      // MTLVertexFormat
    GPU_METAL_STEP_PER_VERTEX = 1, GPU_METAL_STEP_PER_INSTANCE = 2,                                // MTLVertexStepFunction
    GPU_METAL_BLEND_ONE = 1, GPU_METAL_BLEND_ONE_MINUS_SOURCE_ALPHA = 5, GPU_METAL_BLEND_OP_ADD = 0,
    GPU_METAL_COMPARE_LESS_EQUAL = 3, GPU_METAL_COMPARE_ALWAYS = 7,                                 // MTLCompareFunction
    GPU_METAL_PRIMITIVE_LINE = 1, GPU_METAL_PRIMITIVE_TRIANGLE = 3, GPU_METAL_PRIMITIVE_TRIANGLE_STRIP = 4,
    GPU_METAL_TOPOLOGY_CLASS_LINE = 2, GPU_METAL_TOPOLOGY_CLASS_TRIANGLE = 3,                       // MTLPrimitiveTopologyClass
    GPU_METAL_CULL_NONE = 0, GPU_METAL_CULL_FRONT = 1, GPU_METAL_CULL_BACK = 2, GPU_METAL_WINDING_COUNTER_CLOCKWISE = 1,
    GPU_METAL_LOAD_DONT_CARE = 0, GPU_METAL_LOAD_LOAD = 1, GPU_METAL_LOAD_CLEAR = 2, GPU_METAL_STORE_DONT_CARE = 0, GPU_METAL_STORE_STORE = 1,
    GPU_METAL_FILTER_NEAREST = 0, GPU_METAL_FILTER_LINEAR = 1, GPU_METAL_ADDRESS_CLAMP = 0, GPU_METAL_ADDRESS_REPEAT = 2,
    GPU_METAL_STATUS_COMPLETED = 4, GPU_METAL_STATUS_ERROR = 5,                                    // MTLCommandBufferStatus
};

typedef struct gpu_metal_buffer {
    apple_id buffer;     // MTLBuffer (shared storage)
    i32 size;            // the frontend's size
    i32 region;          // dynamic: the region in use (0 or 1)
    i32 region_size;     // dynamic: size rounded up to GPU_METAL_REGION_ALIGNMENT
    b32 dynamic;
    u64 region_period;   // dynamic: the write period the current region was taken in
} gpu_metal_buffer;

typedef struct gpu_metal_texture {
    apple_id texture;    // MTLTexture (the surface's: the drawable's, during a frame only)
    bmf_gpu_format format;
    i32 width, height;
} gpu_metal_texture;

typedef struct gpu_metal_pipeline {
    apple_id state;      // MTLRenderPipelineState
    apple_id depth;      // MTLDepthStencilState
    u64 primitive;       // MTLPrimitiveType
    u64 cull;            // MTLCullMode
    i32 vertex_buffer_count;
} gpu_metal_pipeline;

static struct {
    b32 running;
    apple_id device, queue, layer;
    char adapter_name[128];
    b32 has_surface;
    i32 surface_slot;
    apple_id drawable;                  // retained during a frame, 0 otherwise
    apple_id libraries[BMF_GPU_MAX_SHADERS], vertex_functions[BMF_GPU_MAX_SHADERS], fragment_functions[BMF_GPU_MAX_SHADERS];
    apple_id default_depth;             // no depth test, no write: pipelines without depth
    gpu_metal_buffer buffers[BMF_GPU_MAX_BUFFERS];
    gpu_metal_texture textures[BMF_GPU_MAX_TEXTURES];
    apple_id samplers[BMF_GPU_MAX_SAMPLERS];
    gpu_metal_pipeline pipelines[BMF_GPU_MAX_PIPELINES];
    bmf_gpu_bindset_desc bindsets[BMF_GPU_MAX_BINDSETS];
    // Submission.
    u64 period;                         // end_frame calls (gpu.c's write_period)
    apple_id period_cb[2];              // the last command buffer committed in period p, at p % 2 (retained)
    u64 period_cb_period[2];
    apple_id upload_cb, upload_blit;    // pending uploads (retained), committed before the next command buffer
    apple_id staging;                   // GPU_METAL_STAGING_SIZE shared bytes
    i64 staging_used;
    apple_id last_upload_cb;            // the last committed upload (retained): the staging space is free once it is done
    // The current pass.
    apple_id pass_cb, encoder;          // retained
    apple_id last_pass_cb;              // the pass just committed (retained until the timing stamp takes it)
    i32 last_pipeline, last_bindset;    // -1 at pass start
    i32 last_uniform_buffers[BMF_GPU_MAX_BIND_UNIFORMS];   // slot and offset bound at uniform index i, -1 at pass start
    i64 last_uniform_offsets[BMF_GPU_MAX_BIND_UNIFORMS];
    i32 last_vertex_buffers[BMF_GPU_MAX_VERTEX_BUFFERS];
    i32 last_vertex_offsets[BMF_GPU_MAX_VERTEX_BUFFERS];
    // Readback.
    apple_id read_cb, read_buffer;
    i32 read_width, read_height;
    bmf_gpu_format read_format;
    // Timing: the command buffer of timed pass p of the frame in ring slot s (retained).
    apple_id timing_cb[BMF_GPU_TIMING_FRAMES][BMF_GPU_TIMING_PASSES];
} gpu_metal;

static const char* gpu_metal_unavailable = "";      // why the last init failed (bmf_gpu_unavailable_reason)
static const char* gpu_metal_timing_unavailable = "";

static inline i32 gpu_metal_handle_slot(u32 id) { return (i32)(id >> BMF_HANDLE_GENERATION_BITS); }   // gpu.c's gpu_handle_slot (gpu.c comes after the backends)
static apple_sel gpu_metal_sel(apple_selector s) { return apple_objc_sel(s); }
static void gpu_metal_release(apple_id* object) {
    if (*object) apple_msg_void(*object, apple_objc_sel(APPLE_SEL_release));
    *object = 0;
}
static apple_id gpu_metal_retain(apple_id object) { return object ? apple_msg_id(object, apple_objc_sel(APPLE_SEL_retain)) : 0; }
static apple_id gpu_metal_string(const char* text) {
    return apple_msg_id_cstr(apple_objc_class(APPLE_CLASS_NSString), apple_objc_sel(APPLE_SEL_stringWithUTF8String_), text);
}
// An NSError's localizedDescription as UTF-8 (static text for the panic message).
static const char* gpu_metal_error_text(apple_id error) {
    if (!error) return "(no NSError)";
    apple_id text = apple_msg_id(error, apple_objc_sel(APPLE_SEL_localizedDescription));
    return text ? (const char*)apple_msg_id(text, apple_objc_sel(APPLE_SEL_UTF8String)) : "(no description)";
}

static apple_id gpu_metal_new_command_buffer(void) {
    apple_id cb = gpu_metal_retain(apple_msg_id(gpu_metal.queue, gpu_metal_sel(APPLE_SEL_commandBuffer)));
    if (!cb) bmf_panic("bmf_gpu: Metal commandBuffer returned nil");
    return cb;
}

static void gpu_metal_wait(apple_id cb, const char* what) {
    apple_msg_void(cb, gpu_metal_sel(APPLE_SEL_waitUntilCompleted));
    if (apple_msg_u64(cb, gpu_metal_sel(APPLE_SEL_status)) == GPU_METAL_STATUS_ERROR) {
        char message[200];
        bmf_fmt_buf(message, (i32)sizeof message, "bmf_gpu: a Metal command buffer failed (%s; device lost or a GPU fault)", what);
        bmf_panic(message);
    }
}

// Commits `cb` (pending uploads first) and keeps it as its period's last command buffer.
static void gpu_metal_commit(apple_id cb) {
    if (gpu_metal.upload_cb) {
        apple_msg_void(gpu_metal.upload_blit, gpu_metal_sel(APPLE_SEL_endEncoding));
        gpu_metal_release(&gpu_metal.upload_blit);
        apple_msg_void(gpu_metal.upload_cb, gpu_metal_sel(APPLE_SEL_commit));
        gpu_metal_release(&gpu_metal.last_upload_cb);
        gpu_metal.last_upload_cb = gpu_metal.upload_cb;   // keeps the reference
        gpu_metal.upload_cb = 0;
    }
    if (!cb) return;
    apple_msg_void(cb, gpu_metal_sel(APPLE_SEL_commit));
    i32 k = (i32)(gpu_metal.period % 2);
    if (gpu_metal.period_cb[k] && gpu_metal.period_cb_period[k] < gpu_metal.period) gpu_metal_wait(gpu_metal.period_cb[k], "an earlier frame");   // period - 2: normally done (one frame in flight)
    gpu_metal_release(&gpu_metal.period_cb[k]);
    gpu_metal.period_cb[k] = gpu_metal_retain(cb);
    gpu_metal.period_cb_period[k] = gpu_metal.period;
}

// Waits until every command buffer of write period `period` and earlier is done.
static void gpu_metal_wait_period(u64 period) {
    i32 k = (i32)(period % 2);
    if (gpu_metal.period_cb[k] && gpu_metal.period_cb_period[k] <= period) {
        gpu_metal_wait(gpu_metal.period_cb[k], "an earlier frame");
        gpu_metal_release(&gpu_metal.period_cb[k]);
    }
}

static void gpu_metal_wait_idle(void) {
    gpu_metal_commit(0);   // pending uploads
    for (i32 k = 0; k < 2; k++) if (gpu_metal.period_cb[k]) { gpu_metal_wait(gpu_metal.period_cb[k], "idle"); gpu_metal_release(&gpu_metal.period_cb[k]); }
    if (gpu_metal.last_upload_cb) { gpu_metal_wait(gpu_metal.last_upload_cb, "uploads"); gpu_metal_release(&gpu_metal.last_upload_cb); }
}

// ---------------------------------------------------------------- init and surface
static bmf_err gpu_metal_init(const bmf_gpu_desc* desc, i32 surface_slot) {
    void* pool = apple_objc_pool_push();
    bmf_memset(&gpu_metal, 0, sizeof gpu_metal);
    gpu_metal_unavailable = "";
    gpu_metal.device = MTLCreateSystemDefaultDevice();   // +1 (a create function)
    if (!gpu_metal.device) {
        gpu_metal_unavailable = "Metal: MTLCreateSystemDefaultDevice returned no device";
        apple_objc_pool_pop(pool);
        return BMF_ERR_UNSUPPORTED;
    }
    gpu_metal.queue = apple_msg_id(gpu_metal.device, gpu_metal_sel(APPLE_SEL_newCommandQueue));
    gpu_metal.staging = apple_msg_id_u64_u64(gpu_metal.device, gpu_metal_sel(APPLE_SEL_newBufferWithLength_options_), GPU_METAL_STAGING_SIZE, GPU_METAL_RESOURCE_SHARED);
    if (!gpu_metal.queue || !gpu_metal.staging) {
        gpu_metal_release(&gpu_metal.staging);
        gpu_metal_release(&gpu_metal.queue);
        gpu_metal_release(&gpu_metal.device);
        gpu_metal_unavailable = "Metal: the device made no command queue or staging buffer";
        apple_objc_pool_pop(pool);
        return BMF_ERR_UNSUPPORTED;
    }
    apple_id name = apple_msg_id(gpu_metal.device, gpu_metal_sel(APPLE_SEL_name));
    const char* text = name ? (const char*)apple_msg_id(name, apple_objc_sel(APPLE_SEL_UTF8String)) : "";
    bmf_fmt_buf(gpu_metal.adapter_name, (i32)sizeof gpu_metal.adapter_name, "%s", text ? text : "");
    apple_id depth_desc = apple_msg_id(apple_msg_id(apple_objc_class(APPLE_CLASS_MTLDepthStencilDescriptor), gpu_metal_sel(APPLE_SEL_alloc)), gpu_metal_sel(APPLE_SEL_init));
    apple_msg_void_u64(depth_desc, gpu_metal_sel(APPLE_SEL_setDepthCompareFunction_), GPU_METAL_COMPARE_ALWAYS);
    apple_msg_void_bool(depth_desc, gpu_metal_sel(APPLE_SEL_setDepthWriteEnabled_), 0);
    gpu_metal.default_depth = apple_msg_id_id(gpu_metal.device, gpu_metal_sel(APPLE_SEL_newDepthStencilStateWithDescriptor_), depth_desc);
    gpu_metal_release(&depth_desc);
    gpu_metal.surface_slot = surface_slot;
    if (desc->window) {
        const bmf_apple_native_window* native = (const bmf_apple_native_window*)desc->window;
        gpu_metal.layer = gpu_metal_retain((apple_id)native->metal_layer);
        if (!gpu_metal.layer) bmf_panic("bmf_gpu: the window has no CAMetalLayer");
        gpu_metal.has_surface = 1;
        apple_msg_void_id(gpu_metal.layer, gpu_metal_sel(APPLE_SEL_setDevice_), gpu_metal.device);
        apple_msg_void_u64(gpu_metal.layer, gpu_metal_sel(APPLE_SEL_setPixelFormat_), GPU_METAL_PIXEL_BGRA8);
        apple_cg_size size = { (f64)desc->surface_width, (f64)desc->surface_height };
        apple_msg_void_size(gpu_metal.layer, gpu_metal_sel(APPLE_SEL_setDrawableSize_), size);
        if (apple_msg_bool_sel(gpu_metal.layer, gpu_metal_sel(APPLE_SEL_respondsToSelector_), gpu_metal_sel(APPLE_SEL_setDisplaySyncEnabled_)))   // macOS only
            apple_msg_void_bool(gpu_metal.layer, gpu_metal_sel(APPLE_SEL_setDisplaySyncEnabled_), desc->vsync ? 1 : 0);
        gpu_metal.textures[surface_slot].format = BMF_GPU_FORMAT_BGRA8_UNORM;
        gpu_metal.textures[surface_slot].width = desc->surface_width;
        gpu_metal.textures[surface_slot].height = desc->surface_height;
    }
    gpu_metal.running = 1;
    apple_objc_pool_pop(pool);
    return BMF_OK;
}

static void gpu_metal_surface_resize(i32 width, i32 height) {
    void* pool = apple_objc_pool_push();
    apple_cg_size size = { (f64)width, (f64)height };
    apple_msg_void_size(gpu_metal.layer, gpu_metal_sel(APPLE_SEL_setDrawableSize_), size);
    gpu_metal.textures[gpu_metal.surface_slot].width = width;
    gpu_metal.textures[gpu_metal.surface_slot].height = height;
    apple_objc_pool_pop(pool);
}

static void gpu_metal_shutdown(void) {
    void* pool = apple_objc_pool_push();
    gpu_metal_wait_idle();
    for (i32 s = 0; s < BMF_GPU_TIMING_FRAMES; s++) for (i32 p = 0; p < BMF_GPU_TIMING_PASSES; p++) gpu_metal_release(&gpu_metal.timing_cb[s][p]);
    for (i32 i = 0; i < BMF_GPU_MAX_BUFFERS; i++) gpu_metal_release(&gpu_metal.buffers[i].buffer);
    for (i32 i = 0; i < BMF_GPU_MAX_TEXTURES; i++) if (i != gpu_metal.surface_slot || !gpu_metal.has_surface) gpu_metal_release(&gpu_metal.textures[i].texture);
    for (i32 i = 0; i < BMF_GPU_MAX_SAMPLERS; i++) gpu_metal_release(&gpu_metal.samplers[i]);
    for (i32 i = 0; i < BMF_GPU_MAX_PIPELINES; i++) { gpu_metal_release(&gpu_metal.pipelines[i].state); gpu_metal_release(&gpu_metal.pipelines[i].depth); }
    for (i32 i = 0; i < BMF_GPU_MAX_SHADERS; i++) {
        gpu_metal_release(&gpu_metal.vertex_functions[i]);
        gpu_metal_release(&gpu_metal.fragment_functions[i]);
        gpu_metal_release(&gpu_metal.libraries[i]);
    }
    gpu_metal_release(&gpu_metal.last_pass_cb);
    gpu_metal_release(&gpu_metal.drawable);
    gpu_metal_release(&gpu_metal.read_cb);
    gpu_metal_release(&gpu_metal.read_buffer);
    gpu_metal_release(&gpu_metal.default_depth);
    gpu_metal_release(&gpu_metal.staging);
    gpu_metal_release(&gpu_metal.layer);
    gpu_metal_release(&gpu_metal.queue);
    gpu_metal_release(&gpu_metal.device);
    gpu_metal.running = 0;
    apple_objc_pool_pop(pool);
}

// ---------------------------------------------------------------- buffers
static void gpu_metal_buffer_create(i32 slot, const bmf_gpu_buffer_desc* desc) {
    void* pool = apple_objc_pool_push();
    gpu_metal_buffer* b = &gpu_metal.buffers[slot];
    bmf_memset(b, 0, sizeof *b);
    b->size = desc->size;
    b->dynamic = desc->dynamic;
    b->region_size = (desc->size + GPU_METAL_REGION_ALIGNMENT - 1) / GPU_METAL_REGION_ALIGNMENT * GPU_METAL_REGION_ALIGNMENT;
    i64 length = desc->dynamic ? 2 * (i64)b->region_size : (i64)desc->size;
    b->buffer = apple_msg_id_u64_u64(gpu_metal.device, gpu_metal_sel(APPLE_SEL_newBufferWithLength_options_), (u64)length, GPU_METAL_RESOURCE_SHARED);
    if (!b->buffer) {
        char message[200];
        bmf_fmt_buf(message, (i32)sizeof message, "bmf_gpu: Metal refused a buffer of %li bytes (%s)", length, desc->label ? desc->label : "?");
        bmf_panic(message);
    }
    u8* contents = (u8*)apple_msg_id(b->buffer, gpu_metal_sel(APPLE_SEL_contents));
    if (desc->data) bmf_memcpy(contents, desc->data, desc->size);   // not seen by the GPU yet
    else bmf_memset(contents, 0, length);
    apple_objc_pool_pop(pool);
}

static void gpu_metal_buffer_destroy(i32 slot) {
    void* pool = apple_objc_pool_push();
    gpu_metal_release(&gpu_metal.buffers[slot].buffer);   // Metal keeps it alive for command buffers still using it
    apple_objc_pool_pop(pool);
}

// The region a draw of the current period reads.
static inline i64 gpu_metal_region_offset(i32 slot) {
    const gpu_metal_buffer* b = &gpu_metal.buffers[slot];
    return b->dynamic ? (i64)b->region * b->region_size : 0;
}

// Copies `size` bytes into the staging buffer and records a blit to `slot` at `offset`.
static void gpu_metal_staged_write(i32 slot, i64 offset, const u8* data, i64 size) {
    while (size > 0) {
        i64 room = GPU_METAL_STAGING_SIZE - gpu_metal.staging_used;
        if (room < 4) {   // full: submit and wait for every upload that reads it, then start again
            gpu_metal_commit(0);
            if (gpu_metal.last_upload_cb) { gpu_metal_wait(gpu_metal.last_upload_cb, "uploads"); gpu_metal_release(&gpu_metal.last_upload_cb); }
            gpu_metal.staging_used = 0;
            room = GPU_METAL_STAGING_SIZE;
        }
        i64 band = size < room ? size : room;
        u8* staging = (u8*)apple_msg_id(gpu_metal.staging, gpu_metal_sel(APPLE_SEL_contents));
        bmf_memcpy(staging + gpu_metal.staging_used, data, band);
        if (!gpu_metal.upload_cb) {
            gpu_metal.upload_cb = gpu_metal_new_command_buffer();
            gpu_metal.upload_blit = gpu_metal_retain(apple_msg_id(gpu_metal.upload_cb, gpu_metal_sel(APPLE_SEL_blitCommandEncoder)));
        }
        apple_msg_void_id_u64_id_u64_u64(gpu_metal.upload_blit, gpu_metal_sel(APPLE_SEL_copyFromBuffer_sourceOffset_toBuffer_destinationOffset_size_),
                                         gpu_metal.staging, (u64)gpu_metal.staging_used, gpu_metal.buffers[slot].buffer, (u64)offset, (u64)band);
        gpu_metal.staging_used += (band + 3) & ~3;
        data += band;
        offset += band;
        size -= band;
    }
}

static void gpu_metal_buffer_write(i32 slot, i32 offset, const void* data, i32 size, b32 first_in_period) {
    void* pool = apple_objc_pool_push();
    gpu_metal_buffer* b = &gpu_metal.buffers[slot];
    if (b->dynamic) {
        if (first_in_period) {   // the other region: last read two or more periods ago
            if (gpu_metal.period >= 2) gpu_metal_wait_period(gpu_metal.period - 2);
            b->region ^= 1;
            b->region_period = gpu_metal.period;
        }
        u8* contents = (u8*)apple_msg_id(b->buffer, gpu_metal_sel(APPLE_SEL_contents));
        bmf_memcpy(contents + gpu_metal_region_offset(slot) + offset, data, size);
    } else {
        gpu_metal_staged_write(slot, offset, (const u8*)data, size);
    }
    apple_objc_pool_pop(pool);
}

// ---------------------------------------------------------------- textures and samplers
static u64 gpu_metal_pixel_format(bmf_gpu_format format) {
    switch (format) {
    case BMF_GPU_FORMAT_RGBA8_UNORM: return GPU_METAL_PIXEL_RGBA8;
    case BMF_GPU_FORMAT_RGBA8_UNORM_SRGB: return GPU_METAL_PIXEL_RGBA8_SRGB;
    case BMF_GPU_FORMAT_BGRA8_UNORM: return GPU_METAL_PIXEL_BGRA8;
    case BMF_GPU_FORMAT_R8_UNORM: return GPU_METAL_PIXEL_R8;
    case BMF_GPU_FORMAT_DEPTH24_STENCIL8: return GPU_METAL_PIXEL_DEPTH32_STENCIL8;
    default: return 0;
    }
}

static void gpu_metal_texture_create(i32 slot, const bmf_gpu_texture_desc* desc) {
    void* pool = apple_objc_pool_push();
    apple_id descriptor = apple_msg_id_u64_u64_u64_bool(apple_objc_class(APPLE_CLASS_MTLTextureDescriptor),
                                                        gpu_metal_sel(APPLE_SEL_texture2DDescriptorWithPixelFormat_width_height_mipmapped_),
                                                        gpu_metal_pixel_format(desc->format), (u64)desc->width, (u64)desc->height, 0);
    u64 usage = ((desc->usage & BMF_GPU_TEXTURE_SAMPLED) ? GPU_METAL_USAGE_SHADER_READ : 0u) | ((desc->usage & BMF_GPU_TEXTURE_RENDER_TARGET) ? GPU_METAL_USAGE_RENDER_TARGET : 0u);
    apple_msg_void_u64(descriptor, gpu_metal_sel(APPLE_SEL_setUsage_), usage);
    u64 storage = desc->data ? (BMF_OS_IOS ? GPU_METAL_STORAGE_SHARED : GPU_METAL_STORAGE_MANAGED) : GPU_METAL_STORAGE_PRIVATE;
    apple_msg_void_u64(descriptor, gpu_metal_sel(APPLE_SEL_setStorageMode_), storage);
    apple_id texture = apple_msg_id_id(gpu_metal.device, gpu_metal_sel(APPLE_SEL_newTextureWithDescriptor_), descriptor);
    if (!texture) {
        char message[200];
        bmf_fmt_buf(message, (i32)sizeof message, "bmf_gpu: Metal refused a %ix%i texture (%s)", desc->width, desc->height, desc->label ? desc->label : "?");
        bmf_panic(message);
    }
    if (desc->data) {
        i32 bytes = desc->format == BMF_GPU_FORMAT_R8_UNORM ? 1 : 4;
        apple_mtl_region region = { { 0, 0, 0 }, { (u64)desc->width, (u64)desc->height, 1 } };
        apple_msg_void_region_u64_ptr_u64(texture, gpu_metal_sel(APPLE_SEL_replaceRegion_mipmapLevel_withBytes_bytesPerRow_), region, 0, desc->data, (u64)desc->width * (u64)bytes);
    }
    gpu_metal.textures[slot].texture = texture;
    gpu_metal.textures[slot].format = desc->format;
    gpu_metal.textures[slot].width = desc->width;
    gpu_metal.textures[slot].height = desc->height;
    apple_objc_pool_pop(pool);
}

static void gpu_metal_texture_destroy(i32 slot) {
    void* pool = apple_objc_pool_push();
    gpu_metal_release(&gpu_metal.textures[slot].texture);
    apple_objc_pool_pop(pool);
}

static void gpu_metal_sampler_create(i32 slot, const bmf_gpu_sampler_desc* desc) {
    void* pool = apple_objc_pool_push();
    apple_id descriptor = apple_msg_id(apple_msg_id(apple_objc_class(APPLE_CLASS_MTLSamplerDescriptor), gpu_metal_sel(APPLE_SEL_alloc)), gpu_metal_sel(APPLE_SEL_init));
    u64 filter = desc->filter == BMF_GPU_FILTER_LINEAR ? GPU_METAL_FILTER_LINEAR : GPU_METAL_FILTER_NEAREST;
    u64 address = desc->address == BMF_GPU_ADDRESS_REPEAT ? GPU_METAL_ADDRESS_REPEAT : GPU_METAL_ADDRESS_CLAMP;
    apple_msg_void_u64(descriptor, gpu_metal_sel(APPLE_SEL_setMinFilter_), filter);
    apple_msg_void_u64(descriptor, gpu_metal_sel(APPLE_SEL_setMagFilter_), filter);
    apple_msg_void_u64(descriptor, gpu_metal_sel(APPLE_SEL_setSAddressMode_), address);
    apple_msg_void_u64(descriptor, gpu_metal_sel(APPLE_SEL_setTAddressMode_), address);
    gpu_metal.samplers[slot] = apple_msg_id_id(gpu_metal.device, gpu_metal_sel(APPLE_SEL_newSamplerStateWithDescriptor_), descriptor);
    gpu_metal_release(&descriptor);
    if (!gpu_metal.samplers[slot]) bmf_panic("bmf_gpu: Metal refused a sampler");
    apple_objc_pool_pop(pool);
}

static void gpu_metal_sampler_destroy(i32 slot) {
    void* pool = apple_objc_pool_push();
    gpu_metal_release(&gpu_metal.samplers[slot]);
    apple_objc_pool_pop(pool);
}

// ---------------------------------------------------------------- shaders and pipelines
// The shader's library and entry points, compiled from the generated MSL on first use with
// GPU_METAL_COMPILE_OPTIONS (fast math off). A shader that does not compile is a panic.
static void gpu_metal_shader_load(i32 shader, const char* label) {
    if (gpu_metal.libraries[shader]) return;
    BMF_ASSERT(shader >= 0 && shader < BMF_SHADER_COUNT && "gpu_metal: shader id outside the generated table");
    apple_id options = apple_msg_id(apple_msg_id(apple_objc_class(APPLE_CLASS_MTLCompileOptions), gpu_metal_sel(APPLE_SEL_alloc)), gpu_metal_sel(APPLE_SEL_init));
    b32 set[GPU_METAL_COMPILE_OPTION_COUNT];
    for (i32 i = 0; i < GPU_METAL_COMPILE_OPTION_COUNT; i++) {
        const gpu_metal_compile_option* option = &GPU_METAL_COMPILE_OPTIONS[i];
        apple_sel setter = sel_registerName(option->setter);
        set[i] = 0;
        if (option->exclusive_with >= 0 && set[option->exclusive_with]) continue;
        if (option->when_available && !apple_msg_bool_sel(options, gpu_metal_sel(APPLE_SEL_respondsToSelector_), setter)) continue;
        if (bmf_cstr_eq(option->setter, "setFastMathEnabled:")) apple_msg_void_bool(options, setter, option->value != 0);
        else apple_msg_void_u64(options, setter, option->value);
        set[i] = 1;
    }
    apple_id error = 0;
    apple_id source = gpu_metal_string(gpu_metal_shader_sources[shader]);
    apple_id library = apple_msg_id_id_id_ptr(gpu_metal.device, gpu_metal_sel(APPLE_SEL_newLibraryWithSource_options_error_), source, options, &error);
    gpu_metal_release(&options);
    if (!library) {
        static char message[2048];
        bmf_fmt_buf(message, (i32)sizeof message, "bmf_gpu: Metal could not compile shader %s (%s): %s", gpu_metal_shader_names[shader], label ? label : "?", gpu_metal_error_text(error));
        bmf_panic(message);
    }
    gpu_metal.libraries[shader] = library;
    gpu_metal.vertex_functions[shader] = apple_msg_id_id(library, gpu_metal_sel(APPLE_SEL_newFunctionWithName_), gpu_metal_string("vs_main"));
    gpu_metal.fragment_functions[shader] = apple_msg_id_id(library, gpu_metal_sel(APPLE_SEL_newFunctionWithName_), gpu_metal_string("ps_main"));
    if (!gpu_metal.vertex_functions[shader] || !gpu_metal.fragment_functions[shader]) bmf_panic("bmf_gpu: a Metal library has no vs_main or ps_main");
}

static u64 gpu_metal_vertex_format(bmf_gpu_vertex_format format) {
    switch (format) {
    case BMF_GPU_VERTEX_F32: return GPU_METAL_VERTEX_FLOAT;
    case BMF_GPU_VERTEX_F32X2: return GPU_METAL_VERTEX_FLOAT2;
    case BMF_GPU_VERTEX_F32X3: return GPU_METAL_VERTEX_FLOAT3;
    case BMF_GPU_VERTEX_F32X4: return GPU_METAL_VERTEX_FLOAT4;
    case BMF_GPU_VERTEX_U32: return GPU_METAL_VERTEX_UINT;
    case BMF_GPU_VERTEX_U8X4_UNORM: return GPU_METAL_VERTEX_UCHAR4_NORMALIZED;
    }
    return 0;
}

static void gpu_metal_pipeline_create(i32 slot, const bmf_gpu_pipeline_desc* desc) {
    void* pool = apple_objc_pool_push();
    gpu_metal_shader_load(desc->shader, desc->label);
    apple_id descriptor = apple_msg_id(apple_msg_id(apple_objc_class(APPLE_CLASS_MTLRenderPipelineDescriptor), gpu_metal_sel(APPLE_SEL_alloc)), gpu_metal_sel(APPLE_SEL_init));
    apple_msg_void_id(descriptor, gpu_metal_sel(APPLE_SEL_setVertexFunction_), gpu_metal.vertex_functions[desc->shader]);
    apple_msg_void_id(descriptor, gpu_metal_sel(APPLE_SEL_setFragmentFunction_), gpu_metal.fragment_functions[desc->shader]);
    if (desc->vertex_buffer_count > 0) {
        apple_id vertex = apple_msg_id(apple_objc_class(APPLE_CLASS_MTLVertexDescriptor), gpu_metal_sel(APPLE_SEL_vertexDescriptor));
        apple_id attributes = apple_msg_id(vertex, gpu_metal_sel(APPLE_SEL_attributes));
        apple_id layouts = apple_msg_id(vertex, gpu_metal_sel(APPLE_SEL_layouts));
        for (i32 b = 0; b < desc->vertex_buffer_count; b++) {
            const bmf_gpu_vertex_layout* layout = &desc->vertex_buffers[b];
            u64 index = GPU_METAL_VERTEX_BUFFER_BASE + (u64)b;
            for (i32 a = 0; a < layout->attribute_count; a++) {
                apple_id attribute = apple_msg_id_u64(attributes, gpu_metal_sel(APPLE_SEL_objectAtIndexedSubscript_), (u64)layout->attributes[a].location);
                apple_msg_void_u64(attribute, gpu_metal_sel(APPLE_SEL_setFormat_), gpu_metal_vertex_format(layout->attributes[a].format));
                apple_msg_void_u64(attribute, gpu_metal_sel(APPLE_SEL_setOffset_), (u64)layout->attributes[a].offset);
                apple_msg_void_u64(attribute, gpu_metal_sel(APPLE_SEL_setBufferIndex_), index);
            }
            apple_id buffer_layout = apple_msg_id_u64(layouts, gpu_metal_sel(APPLE_SEL_objectAtIndexedSubscript_), index);
            apple_msg_void_u64(buffer_layout, gpu_metal_sel(APPLE_SEL_setStride_), (u64)layout->stride);
            apple_msg_void_u64(buffer_layout, gpu_metal_sel(APPLE_SEL_setStepFunction_), layout->step == BMF_GPU_STEP_INSTANCE ? GPU_METAL_STEP_PER_INSTANCE : GPU_METAL_STEP_PER_VERTEX);
        }
        apple_msg_void_id(descriptor, gpu_metal_sel(APPLE_SEL_setVertexDescriptor_), vertex);
    }
    apple_id color = apple_msg_id_u64(apple_msg_id(descriptor, gpu_metal_sel(APPLE_SEL_colorAttachments)), gpu_metal_sel(APPLE_SEL_objectAtIndexedSubscript_), 0);
    apple_msg_void_u64(color, gpu_metal_sel(APPLE_SEL_setPixelFormat_), gpu_metal_pixel_format(desc->color_format));
    if (desc->blend != BMF_GPU_BLEND_OPAQUE) {
        u64 destination = desc->blend == BMF_GPU_BLEND_ADDITIVE ? GPU_METAL_BLEND_ONE : GPU_METAL_BLEND_ONE_MINUS_SOURCE_ALPHA;
        apple_msg_void_bool(color, gpu_metal_sel(APPLE_SEL_setBlendingEnabled_), 1);
        apple_msg_void_u64(color, gpu_metal_sel(APPLE_SEL_setSourceRGBBlendFactor_), GPU_METAL_BLEND_ONE);
        apple_msg_void_u64(color, gpu_metal_sel(APPLE_SEL_setDestinationRGBBlendFactor_), destination);
        apple_msg_void_u64(color, gpu_metal_sel(APPLE_SEL_setRgbBlendOperation_), GPU_METAL_BLEND_OP_ADD);
        apple_msg_void_u64(color, gpu_metal_sel(APPLE_SEL_setSourceAlphaBlendFactor_), GPU_METAL_BLEND_ONE);
        apple_msg_void_u64(color, gpu_metal_sel(APPLE_SEL_setDestinationAlphaBlendFactor_), destination);
        apple_msg_void_u64(color, gpu_metal_sel(APPLE_SEL_setAlphaBlendOperation_), GPU_METAL_BLEND_OP_ADD);
    }
    if (desc->depth_format != BMF_GPU_FORMAT_NONE) {
        apple_msg_void_u64(descriptor, gpu_metal_sel(APPLE_SEL_setDepthAttachmentPixelFormat_), GPU_METAL_PIXEL_DEPTH32_STENCIL8);
        apple_msg_void_u64(descriptor, gpu_metal_sel(APPLE_SEL_setStencilAttachmentPixelFormat_), GPU_METAL_PIXEL_DEPTH32_STENCIL8);
    }
    apple_msg_void_u64(descriptor, gpu_metal_sel(APPLE_SEL_setInputPrimitiveTopology_), desc->topology == BMF_GPU_TOPOLOGY_LINE_LIST ? GPU_METAL_TOPOLOGY_CLASS_LINE : GPU_METAL_TOPOLOGY_CLASS_TRIANGLE);
    apple_id error = 0;
    apple_id state = apple_msg_id_id_ptr(gpu_metal.device, gpu_metal_sel(APPLE_SEL_newRenderPipelineStateWithDescriptor_error_), descriptor, &error);
    gpu_metal_release(&descriptor);
    if (!state) {
        static char message[2048];
        bmf_fmt_buf(message, (i32)sizeof message, "bmf_gpu: Metal refused pipeline %s: %s", desc->label ? desc->label : "?", gpu_metal_error_text(error));
        bmf_panic(message);
    }
    gpu_metal_pipeline* p = &gpu_metal.pipelines[slot];
    p->state = state;
    p->primitive = desc->topology == BMF_GPU_TOPOLOGY_LINE_LIST ? GPU_METAL_PRIMITIVE_LINE : desc->topology == BMF_GPU_TOPOLOGY_TRIANGLE_STRIP ? GPU_METAL_PRIMITIVE_TRIANGLE_STRIP : GPU_METAL_PRIMITIVE_TRIANGLE;
    p->cull = desc->cull == BMF_GPU_CULL_BACK ? GPU_METAL_CULL_BACK : desc->cull == BMF_GPU_CULL_FRONT ? GPU_METAL_CULL_FRONT : GPU_METAL_CULL_NONE;
    p->vertex_buffer_count = desc->vertex_buffer_count;
    p->depth = 0;
    if (desc->depth_format != BMF_GPU_FORMAT_NONE) {
        apple_id depth_desc = apple_msg_id(apple_msg_id(apple_objc_class(APPLE_CLASS_MTLDepthStencilDescriptor), gpu_metal_sel(APPLE_SEL_alloc)), gpu_metal_sel(APPLE_SEL_init));
        apple_msg_void_u64(depth_desc, gpu_metal_sel(APPLE_SEL_setDepthCompareFunction_), desc->depth_test ? GPU_METAL_COMPARE_LESS_EQUAL : GPU_METAL_COMPARE_ALWAYS);
        apple_msg_void_bool(depth_desc, gpu_metal_sel(APPLE_SEL_setDepthWriteEnabled_), desc->depth_write ? 1 : 0);
        p->depth = apple_msg_id_id(gpu_metal.device, gpu_metal_sel(APPLE_SEL_newDepthStencilStateWithDescriptor_), depth_desc);
        gpu_metal_release(&depth_desc);
    }
    apple_objc_pool_pop(pool);
}

static void gpu_metal_pipeline_destroy(i32 slot) {
    void* pool = apple_objc_pool_push();
    gpu_metal_release(&gpu_metal.pipelines[slot].state);
    gpu_metal_release(&gpu_metal.pipelines[slot].depth);
    apple_objc_pool_pop(pool);
}

// ---------------------------------------------------------------- bind sets
// The bind set fills exactly the slots the shader's MSL declares (the generated masks).
static inline b32 gpu_metal_bindset_fits_shader(const bmf_gpu_bindset_desc* desc) {
    if (desc->shader < 0 || desc->shader >= BMF_SHADER_COUNT) return 0;
    const u32* masks = gpu_metal_shader_resources[desc->shader];
    for (i32 i = 0; i < BMF_GPU_MAX_BIND_UNIFORMS; i++) if ((desc->uniforms[i].buffer.id != 0) != (((masks[0] >> i) & 1) != 0)) return 0;
    for (i32 i = 0; i < BMF_GPU_MAX_BIND_TEXTURES; i++) if ((desc->textures[i].id != 0) != (((masks[1] >> i) & 1) != 0)) return 0;
    for (i32 i = 0; i < BMF_GPU_MAX_BIND_SAMPLERS; i++) if ((desc->samplers[i].id != 0) != (((masks[2] >> i) & 1) != 0)) return 0;
    return 1;
}

static void gpu_metal_bindset_create(i32 slot, const bmf_gpu_bindset_desc* desc) { gpu_metal.bindsets[slot] = *desc; }
static void gpu_metal_bindset_destroy(i32 slot) { bmf_memset(&gpu_metal.bindsets[slot], 0, sizeof gpu_metal.bindsets[slot]); }

// ---------------------------------------------------------------- frames and passes
static b32 gpu_metal_begin_frame(void) {
    void* pool = apple_objc_pool_push();
    if (gpu_metal.period >= 2) gpu_metal_wait_period(gpu_metal.period - 2);   // one frame in flight
    b32 usable = 0;
    if (gpu_metal.has_surface) {
        const gpu_metal_texture* surface = &gpu_metal.textures[gpu_metal.surface_slot];
        if (surface->width > 0 && surface->height > 0) {
            gpu_metal.drawable = gpu_metal_retain(apple_msg_id(gpu_metal.layer, gpu_metal_sel(APPLE_SEL_nextDrawable)));   // waits for one (up to 1 s)
            if (gpu_metal.drawable) {
                gpu_metal.textures[gpu_metal.surface_slot].texture = apple_msg_id(gpu_metal.drawable, gpu_metal_sel(APPLE_SEL_texture));
                usable = 1;
            }
        }
    }
    apple_objc_pool_pop(pool);
    return usable;
}

static void gpu_metal_end_frame(b32 present) {
    void* pool = apple_objc_pool_push();
    if (gpu_metal.drawable && present) {
        apple_id cb = gpu_metal_new_command_buffer();
        apple_msg_void_id(cb, gpu_metal_sel(APPLE_SEL_presentDrawable_), gpu_metal.drawable);
        gpu_metal_commit(cb);
        gpu_metal_release(&cb);
    } else {
        gpu_metal_commit(0);   // pending uploads
    }
    gpu_metal_release(&gpu_metal.drawable);
    if (gpu_metal.has_surface) gpu_metal.textures[gpu_metal.surface_slot].texture = 0;
    gpu_metal.period++;
    apple_objc_pool_pop(pool);
}

static void gpu_metal_begin_pass(i32 color_slot, i32 depth_slot, i32 width, i32 height, const bmf_gpu_pass_desc* desc) {
    void* pool = apple_objc_pool_push();
    (void)width; (void)height;
    apple_id pass = apple_msg_id(apple_objc_class(APPLE_CLASS_MTLRenderPassDescriptor), gpu_metal_sel(APPLE_SEL_renderPassDescriptor));
    apple_id color = apple_msg_id_u64(apple_msg_id(pass, gpu_metal_sel(APPLE_SEL_colorAttachments)), gpu_metal_sel(APPLE_SEL_objectAtIndexedSubscript_), 0);
    apple_msg_void_id(color, gpu_metal_sel(APPLE_SEL_setTexture_), gpu_metal.textures[color_slot].texture);
    apple_msg_void_u64(color, gpu_metal_sel(APPLE_SEL_setLoadAction_), desc->color_load == BMF_GPU_LOAD_CLEAR ? GPU_METAL_LOAD_CLEAR : GPU_METAL_LOAD_LOAD);
    apple_msg_void_u64(color, gpu_metal_sel(APPLE_SEL_setStoreAction_), GPU_METAL_STORE_STORE);
    apple_mtl_clear_color clear = { desc->clear_color.x, desc->clear_color.y, desc->clear_color.z, desc->clear_color.w };
    apple_msg_void_clear_color(color, gpu_metal_sel(APPLE_SEL_setClearColor_), clear);
    if (depth_slot >= 0) {
        apple_id depth = apple_msg_id(pass, gpu_metal_sel(APPLE_SEL_depthAttachment));
        apple_msg_void_id(depth, gpu_metal_sel(APPLE_SEL_setTexture_), gpu_metal.textures[depth_slot].texture);
        apple_msg_void_u64(depth, gpu_metal_sel(APPLE_SEL_setLoadAction_), desc->depth_load == BMF_GPU_LOAD_CLEAR ? GPU_METAL_LOAD_CLEAR : GPU_METAL_LOAD_LOAD);
        apple_msg_void_u64(depth, gpu_metal_sel(APPLE_SEL_setStoreAction_), GPU_METAL_STORE_STORE);
        apple_msg_void_f64(depth, gpu_metal_sel(APPLE_SEL_setClearDepth_), (f64)desc->clear_depth);
        apple_id stencil = apple_msg_id(pass, gpu_metal_sel(APPLE_SEL_stencilAttachment));
        apple_msg_void_id(stencil, gpu_metal_sel(APPLE_SEL_setTexture_), gpu_metal.textures[depth_slot].texture);
        apple_msg_void_u64(stencil, gpu_metal_sel(APPLE_SEL_setLoadAction_), GPU_METAL_LOAD_DONT_CARE);
        apple_msg_void_u64(stencil, gpu_metal_sel(APPLE_SEL_setStoreAction_), GPU_METAL_STORE_DONT_CARE);
    }
    gpu_metal.pass_cb = gpu_metal_new_command_buffer();
    gpu_metal.encoder = gpu_metal_retain(apple_msg_id_id(gpu_metal.pass_cb, gpu_metal_sel(APPLE_SEL_renderCommandEncoderWithDescriptor_), pass));
    if (!gpu_metal.encoder) bmf_panic("bmf_gpu: Metal made no render command encoder");
    apple_msg_void_u64(gpu_metal.encoder, gpu_metal_sel(APPLE_SEL_setFrontFacingWinding_), GPU_METAL_WINDING_COUNTER_CLOCKWISE);
    gpu_metal.last_pipeline = gpu_metal.last_bindset = -1;
    for (i32 b = 0; b < BMF_GPU_MAX_VERTEX_BUFFERS; b++) { gpu_metal.last_vertex_buffers[b] = -1; gpu_metal.last_vertex_offsets[b] = -1; }
    for (i32 i = 0; i < BMF_GPU_MAX_BIND_UNIFORMS; i++) { gpu_metal.last_uniform_buffers[i] = -1; gpu_metal.last_uniform_offsets[i] = -1; }
    apple_objc_pool_pop(pool);
}

static void gpu_metal_end_pass(void) {
    void* pool = apple_objc_pool_push();
    apple_msg_void(gpu_metal.encoder, gpu_metal_sel(APPLE_SEL_endEncoding));
    gpu_metal_release(&gpu_metal.encoder);
    gpu_metal_commit(gpu_metal.pass_cb);
    gpu_metal_release(&gpu_metal.last_pass_cb);
    gpu_metal.last_pass_cb = gpu_metal.pass_cb;   // keeps the reference (the timing stamp may take it)
    gpu_metal.pass_cb = 0;
    apple_objc_pool_pop(pool);
}

static void gpu_metal_scissor(const bmf_gpu_scissor* scissor) {
    apple_mtl_scissor rect = { (u64)scissor->x, (u64)scissor->y, (u64)scissor->w, (u64)scissor->h };
    apple_msg_void_scissor(gpu_metal.encoder, gpu_metal_sel(APPLE_SEL_setScissorRect_), rect);
}

// Binds a uniform range to both stages at Metal buffer index `index`, unless that exact buffer and
// offset are bound there already (a dynamic buffer's offset includes its current region, which a
// write can move within a pass: D3D11's DISCARD, so later draws see the new data).
static void gpu_metal_bind_uniform(i32 index, const bmf_gpu_uniform_binding* u) {
    i32 slot = gpu_metal_handle_slot(u->buffer.id);
    i64 offset = gpu_metal_region_offset(slot) + u->offset;
    if (gpu_metal.last_uniform_buffers[index] == slot && gpu_metal.last_uniform_offsets[index] == offset) return;
    apple_msg_void_id_u64_u64(gpu_metal.encoder, gpu_metal_sel(APPLE_SEL_setVertexBuffer_offset_atIndex_), gpu_metal.buffers[slot].buffer, (u64)offset, (u64)index);
    apple_msg_void_id_u64_u64(gpu_metal.encoder, gpu_metal_sel(APPLE_SEL_setFragmentBuffer_offset_atIndex_), gpu_metal.buffers[slot].buffer, (u64)offset, (u64)index);
    gpu_metal.last_uniform_buffers[index] = slot;
    gpu_metal.last_uniform_offsets[index] = offset;
}

static void gpu_metal_draw(i32 pipeline_slot, i32 bindset_slot, const i32* vertex_buffer_slots, const bmf_gpu_draw_desc* desc) {
    const gpu_metal_pipeline* p = &gpu_metal.pipelines[pipeline_slot];
    if (pipeline_slot != gpu_metal.last_pipeline) {
        apple_msg_void_id(gpu_metal.encoder, gpu_metal_sel(APPLE_SEL_setRenderPipelineState_), p->state);
        apple_msg_void_id(gpu_metal.encoder, gpu_metal_sel(APPLE_SEL_setDepthStencilState_), p->depth ? p->depth : gpu_metal.default_depth);
        apple_msg_void_u64(gpu_metal.encoder, gpu_metal_sel(APPLE_SEL_setCullMode_), p->cull);
        gpu_metal.last_pipeline = pipeline_slot;
    }
    // Uniforms are checked at every draw (their offsets follow dynamic regions); textures and
    // samplers only when the bind set changes.
    if (bindset_slot >= 0) {
        const bmf_gpu_bindset_desc* b = &gpu_metal.bindsets[bindset_slot];
        for (i32 i = 0; i < BMF_GPU_MAX_BIND_UNIFORMS; i++) if (b->uniforms[i].buffer.id) gpu_metal_bind_uniform(i, &b->uniforms[i]);
    }
    if (bindset_slot >= 0 && bindset_slot != gpu_metal.last_bindset) {
        const bmf_gpu_bindset_desc* b = &gpu_metal.bindsets[bindset_slot];
        for (i32 i = 0; i < BMF_GPU_MAX_BIND_TEXTURES; i++) {
            if (!b->textures[i].id) continue;
            apple_id texture = gpu_metal.textures[gpu_metal_handle_slot(b->textures[i].id)].texture;
            apple_msg_void_id_u64(gpu_metal.encoder, gpu_metal_sel(APPLE_SEL_setVertexTexture_atIndex_), texture, (u64)i);
            apple_msg_void_id_u64(gpu_metal.encoder, gpu_metal_sel(APPLE_SEL_setFragmentTexture_atIndex_), texture, (u64)i);
        }
        for (i32 i = 0; i < BMF_GPU_MAX_BIND_SAMPLERS; i++) {
            if (!b->samplers[i].id) continue;
            apple_id sampler = gpu_metal.samplers[gpu_metal_handle_slot(b->samplers[i].id)];
            apple_msg_void_id_u64(gpu_metal.encoder, gpu_metal_sel(APPLE_SEL_setVertexSamplerState_atIndex_), sampler, (u64)i);
            apple_msg_void_id_u64(gpu_metal.encoder, gpu_metal_sel(APPLE_SEL_setFragmentSamplerState_atIndex_), sampler, (u64)i);
        }
        gpu_metal.last_bindset = bindset_slot;
    }
    for (i32 v = 0; v < p->vertex_buffer_count; v++) {
        i32 slot = vertex_buffer_slots[v];
        i32 offset = (i32)gpu_metal_region_offset(slot) + desc->vertex_buffer_offsets[v];
        if (slot == gpu_metal.last_vertex_buffers[v] && offset == gpu_metal.last_vertex_offsets[v]) continue;
        apple_msg_void_id_u64_u64(gpu_metal.encoder, gpu_metal_sel(APPLE_SEL_setVertexBuffer_offset_atIndex_), gpu_metal.buffers[slot].buffer, (u64)offset, GPU_METAL_VERTEX_BUFFER_BASE + (u64)v);
        gpu_metal.last_vertex_buffers[v] = slot;
        gpu_metal.last_vertex_offsets[v] = offset;
    }
    apple_msg_void_u64x5(gpu_metal.encoder, gpu_metal_sel(APPLE_SEL_drawPrimitives_vertexStart_vertexCount_instanceCount_baseInstance_), p->primitive,
                         (u64)desc->first_vertex, (u64)desc->vertex_count, (u64)desc->instance_count, (u64)desc->first_instance);
}

// ---------------------------------------------------------------- timing
// One command buffer per pass: a timed pass's time is its command buffer's GPUStartTime ..
// GPUEndTime (seconds, CFTimeInterval), counted here in nanoseconds (frequency 1e9). Read without
// waiting (status Completed) unless the frontend asks for a flush.
static b32 gpu_metal_timing_init(void) { gpu_metal_timing_unavailable = ""; return 1; }

static void gpu_metal_timing_frame_begin(i32 slot) {
    for (i32 p = 0; p < BMF_GPU_TIMING_PASSES; p++) gpu_metal_release(&gpu_metal.timing_cb[slot][p]);
}

static void gpu_metal_timing_stamp(i32 slot, i32 index) {
    if (index % 2 == 0) return;   // the pass's command buffer starts with the pass
    gpu_metal_release(&gpu_metal.timing_cb[slot][index / 2]);
    gpu_metal.timing_cb[slot][index / 2] = gpu_metal_retain(gpu_metal.last_pass_cb);
}

static i32 gpu_metal_timing_read(i32 slot, i32 pass_count, u64* ticks, u64* frequency, b32 flush) {
    void* pool = apple_objc_pool_push();
    i32 result = GPU_TIMING_READ_OK;
    for (i32 p = 0; p < pass_count && result == GPU_TIMING_READ_OK; p++) {
        apple_id cb = gpu_metal.timing_cb[slot][p];
        if (!cb) { result = GPU_TIMING_READ_INVALID; break; }
        u64 status = apple_msg_u64(cb, gpu_metal_sel(APPLE_SEL_status));
        if (status == GPU_METAL_STATUS_ERROR) { result = GPU_TIMING_READ_INVALID; break; }
        if (status != GPU_METAL_STATUS_COMPLETED) {
            if (!flush) { result = GPU_TIMING_READ_PENDING; break; }
            apple_msg_void(cb, gpu_metal_sel(APPLE_SEL_waitUntilCompleted));
        }
        f64 start = apple_msg_f64(cb, gpu_metal_sel(APPLE_SEL_GPUStartTime));
        f64 end = apple_msg_f64(cb, gpu_metal_sel(APPLE_SEL_GPUEndTime));
        ticks[2 * p] = start > 0.0 ? (u64)(start * 1e9) : 0;
        ticks[2 * p + 1] = end > 0.0 ? (u64)(end * 1e9) : 0;
    }
    if (result != GPU_TIMING_READ_PENDING) for (i32 p = 0; p < BMF_GPU_TIMING_PASSES; p++) gpu_metal_release(&gpu_metal.timing_cb[slot][p]);
    *frequency = 1000000000ull;
    apple_objc_pool_pop(pool);
    return result;
}

// ---------------------------------------------------------------- readback
static void gpu_metal_read_begin(i32 slot, i32 width, i32 height, bmf_gpu_format format) {
    void* pool = apple_objc_pool_push();
    u64 bytes = (u64)width * (u64)height * 4;
    gpu_metal.read_buffer = apple_msg_id_u64_u64(gpu_metal.device, gpu_metal_sel(APPLE_SEL_newBufferWithLength_options_), bytes, GPU_METAL_RESOURCE_SHARED);
    if (!gpu_metal.read_buffer) bmf_panic("bmf_gpu: Metal refused the readback buffer");
    gpu_metal.read_cb = gpu_metal_new_command_buffer();
    apple_id blit = apple_msg_id(gpu_metal.read_cb, gpu_metal_sel(APPLE_SEL_blitCommandEncoder));
    apple_mtl_origin origin = { 0, 0, 0 };
    apple_mtl_size size = { (u64)width, (u64)height, 1 };
    apple_msg_void_texture_to_buffer(blit, gpu_metal_sel(APPLE_SEL_copyFromTexture_sourceSlice_sourceLevel_sourceOrigin_sourceSize_toBuffer_destinationOffset_destinationBytesPerRow_destinationBytesPerImage_),
                                     gpu_metal.textures[slot].texture, 0, 0, origin, size, gpu_metal.read_buffer, 0, (u64)width * 4, bytes);
    apple_msg_void(blit, gpu_metal_sel(APPLE_SEL_endEncoding));
    gpu_metal_commit(gpu_metal.read_cb);
    gpu_metal.read_width = width;
    gpu_metal.read_height = height;
    gpu_metal.read_format = format;
    apple_objc_pool_pop(pool);
}

// RGBA rows top to bottom (Metal's rows are top to bottom already); BGRA swapped.
static void gpu_metal_read_end(u8* out) {
    void* pool = apple_objc_pool_push();
    gpu_metal_wait(gpu_metal.read_cb, "readback");
    const u8* data = (const u8*)apple_msg_id(gpu_metal.read_buffer, gpu_metal_sel(APPLE_SEL_contents));
    i64 pixels = (i64)gpu_metal.read_width * gpu_metal.read_height;
    if (gpu_metal.read_format == BMF_GPU_FORMAT_BGRA8_UNORM) {
        for (i64 i = 0; i < pixels; i++) { out[i * 4 + 0] = data[i * 4 + 2]; out[i * 4 + 1] = data[i * 4 + 1]; out[i * 4 + 2] = data[i * 4 + 0]; out[i * 4 + 3] = data[i * 4 + 3]; }
    } else {
        bmf_memcpy(out, data, pixels * 4);
    }
    gpu_metal_release(&gpu_metal.read_cb);
    gpu_metal_release(&gpu_metal.read_buffer);
    apple_objc_pool_pop(pool);
}
