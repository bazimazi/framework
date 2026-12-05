// gpu_webgpu.c: the WebGPU backend (task 1B-42, SPEC §9.2), the C half. The JS half is the GPU
// part of src/platform/web/bmf_web.js, which owns every WebGPU object in arrays indexed by the
// frontend's pool slot indices (as gpu_d3d11.c does with its COM objects).
//
// Crossings (SPEC §9.2): resource creation and destruction, buffer writes and texture uploads are
// direct imports (rare, or one per draw2d flush). A frame's passes and draws are appended to a
// command stream in linear memory and executed by one bmf_wgpu_submit call at end_frame, which
// records one command encoder and submits it. Descriptors cross as flat i32 arrays, so JS never
// depends on C struct layout. The device is acquired by the page before the module starts
// (WebGPU's requestAdapter/requestDevice are asynchronous); bmf_wgpu_init only reports it.
//
// Readback: a copy into a mappable buffer is recorded (in the frame's stream, or submitted at
// once outside a frame), then mapAsync resolves between animation frames: read_end answers
// BMF_ERR_PENDING until then (gpu.h).

BMF_WEB_IMPORT(bmf_wgpu_init) i32 bmf_wgpu_init(i32 with_surface);
BMF_WEB_IMPORT(bmf_wgpu_shader) void bmf_wgpu_shader(i32 id, const char* source, i32 length);
BMF_WEB_IMPORT(bmf_wgpu_buffer_create) void bmf_wgpu_buffer_create(i32 slot, i32 usage, i32 size, const void* data);
BMF_WEB_IMPORT(bmf_wgpu_buffer_write) void bmf_wgpu_buffer_write(i32 slot, i32 offset, const void* data, i32 size);
BMF_WEB_IMPORT(bmf_wgpu_texture_create) void bmf_wgpu_texture_create(i32 slot, i32 format, i32 usage, i32 width, i32 height, const void* data);
BMF_WEB_IMPORT(bmf_wgpu_sampler_create) void bmf_wgpu_sampler_create(i32 slot, i32 filter, i32 address);
BMF_WEB_IMPORT(bmf_wgpu_pipeline_create) void bmf_wgpu_pipeline_create(i32 slot, const i32* words, i32 count);
BMF_WEB_IMPORT(bmf_wgpu_bindset_create) void bmf_wgpu_bindset_create(i32 slot, const i32* words, i32 count);
BMF_WEB_IMPORT(bmf_wgpu_destroy) void bmf_wgpu_destroy(i32 kind, i32 slot);
BMF_WEB_IMPORT(bmf_wgpu_submit) void bmf_wgpu_submit(const u32* words, i32 count);
BMF_WEB_IMPORT(bmf_wgpu_read_end) i32 bmf_wgpu_read_end(u8* out, i32 capacity);
BMF_WEB_IMPORT(bmf_wgpu_timing_init) i32 bmf_wgpu_timing_init(i32 frames, i32 passes, char* adapter, i32 adapter_capacity);
BMF_WEB_IMPORT(bmf_wgpu_timing_read) i32 bmf_wgpu_timing_read(i32 slot, i32 stamp_count, u32* out);

// Kinds for bmf_wgpu_destroy, ops of the command stream (bmf_web.js has the same numbers).
enum { GPU_WEBGPU_BUFFER = 0, GPU_WEBGPU_TEXTURE = 1, GPU_WEBGPU_SAMPLER = 2, GPU_WEBGPU_PIPELINE = 3, GPU_WEBGPU_BINDSET = 4 };
enum {
    GPU_WEBGPU_OP_PASS = 1,      // color slot, depth slot (-1), color load, depth load, clear r g b a (f32 bits), clear depth (bits), to surface,
                                 // timestamp query of the pass's begin (its end is the next index; -1 = untimed, task 2-40)
    GPU_WEBGPU_OP_DRAW = 2,      // pipeline, bindset (-1), vb0 slot, vb0 offset, vb1 slot, vb1 offset, vertex count, instance count, first vertex, first instance
    GPU_WEBGPU_OP_PASS_END = 3,
    GPU_WEBGPU_OP_READ = 4,      // texture slot, width, height, format: copy into the readback buffer after the passes before it
    GPU_WEBGPU_OP_PRESENT = 5,   // nothing: the surface was rendered this frame (the browser presents it)
    GPU_WEBGPU_OP_SCISSOR = 6,   // x, y, width, height: setScissorRect for the following draws of the pass (off = the whole target)
    GPU_WEBGPU_OP_TIMING = 7,    // ring slot, stamp count: resolve the slot's stamps and copy them to its map buffer (task 2-40)
    GPU_WEBGPU_STREAM_WORDS = 64 * 1024,
};

static struct {
    u32 stream[GPU_WEBGPU_STREAM_WORDS];
    i32 count;
    b32 in_frame;
    b32 shaders_made;
    char adapter[128];   // the adapter's vendor/architecture/description (timing info, task 2-40)
} gpu_webgpu;

static void gpu_webgpu_put(const u32* words, i32 n) {
    if (gpu_webgpu.count + n > GPU_WEBGPU_STREAM_WORDS) bmf_panic("WebGPU command stream full (more than about 5000 draws in a frame)");
    bmf_memcpy(gpu_webgpu.stream + gpu_webgpu.count, words, (i64)n * 4);
    gpu_webgpu.count += n;
}

// Pool slot of a handle (gpu.c's gpu_handle_slot, which is defined after this file).
static i32 gpu_webgpu_slot(u32 id) { return (i32)(id >> BMF_HANDLE_GENERATION_BITS); }

static u32 gpu_webgpu_bits(f32 v) { u32 u; bmf_memcpy(&u, &v, 4); return u; }

// Returns BMF_ERR_UNSUPPORTED when the page has no device; else sets the surface format.
static bmf_err gpu_webgpu_init(const bmf_gpu_desc* desc, bmf_gpu_format* out_surface_format) {
    i32 format = bmf_wgpu_init(desc->window != 0);
    if (format <= 0 || format >= BMF_GPU_FORMAT_COUNT) return BMF_ERR_UNSUPPORTED;
    *out_surface_format = (bmf_gpu_format)format;
    bmf_memset(&gpu_webgpu, 0, sizeof gpu_webgpu);
    for (i32 i = 0; i < BMF_SHADER_COUNT; i++) bmf_wgpu_shader(i, gpu_webgpu_shader_sources[i], bmf_cstr_len(gpu_webgpu_shader_sources[i]));
    return BMF_OK;
}

static void gpu_webgpu_buffer_create(i32 slot, const bmf_gpu_buffer_desc* desc) { bmf_wgpu_buffer_create(slot, (i32)desc->usage, desc->size, desc->data); }
static void gpu_webgpu_buffer_write(i32 slot, i32 offset, const void* data, i32 size) { bmf_wgpu_buffer_write(slot, offset, data, size); }
static void gpu_webgpu_texture_create(i32 slot, const bmf_gpu_texture_desc* desc) {
    bmf_wgpu_texture_create(slot, (i32)desc->format, (i32)desc->usage, desc->width, desc->height, desc->data);
}
static void gpu_webgpu_sampler_create(i32 slot, const bmf_gpu_sampler_desc* desc) { bmf_wgpu_sampler_create(slot, (i32)desc->filter, (i32)desc->address); }

// Flat form: shader, vertex buffer count, per buffer (stride, step, attribute count, 8 x (format,
// offset, location)), topology, blend, cull, color format, depth format, depth test, depth write.
static void gpu_webgpu_pipeline_create(i32 slot, const bmf_gpu_pipeline_desc* desc) {
    i32 words[2 + BMF_GPU_MAX_VERTEX_BUFFERS * (3 + BMF_GPU_MAX_VERTEX_ATTRIBUTES * 3) + 7];
    i32 n = 0;
    words[n++] = desc->shader;
    words[n++] = desc->vertex_buffer_count;
    for (i32 b = 0; b < BMF_GPU_MAX_VERTEX_BUFFERS; b++) {
        const bmf_gpu_vertex_layout* layout = &desc->vertex_buffers[b];
        words[n++] = layout->stride;
        words[n++] = (i32)layout->step;
        words[n++] = layout->attribute_count;
        for (i32 a = 0; a < BMF_GPU_MAX_VERTEX_ATTRIBUTES; a++) {
            words[n++] = (i32)layout->attributes[a].format;
            words[n++] = layout->attributes[a].offset;
            words[n++] = layout->attributes[a].location;
        }
    }
    words[n++] = (i32)desc->topology;
    words[n++] = (i32)desc->blend;
    words[n++] = (i32)desc->cull;
    words[n++] = (i32)desc->color_format;
    words[n++] = (i32)desc->depth_format;
    words[n++] = desc->depth_test;
    words[n++] = desc->depth_write;
    bmf_wgpu_pipeline_create(slot, words, n);
}

// Flat form: shader, 4 x (buffer slot or -1, offset, size), 8 texture slots, 4 sampler slots (-1 = none).
static void gpu_webgpu_bindset_create(i32 slot, const bmf_gpu_bindset_desc* desc) {
    i32 words[1 + BMF_GPU_MAX_BIND_UNIFORMS * 3 + BMF_GPU_MAX_BIND_TEXTURES + BMF_GPU_MAX_BIND_SAMPLERS];
    i32 n = 0;
    words[n++] = desc->shader;
    for (i32 i = 0; i < BMF_GPU_MAX_BIND_UNIFORMS; i++) {
        words[n++] = desc->uniforms[i].buffer.id ? gpu_webgpu_slot(desc->uniforms[i].buffer.id) : -1;
        words[n++] = desc->uniforms[i].offset;
        words[n++] = desc->uniforms[i].size;
    }
    for (i32 i = 0; i < BMF_GPU_MAX_BIND_TEXTURES; i++) words[n++] = desc->textures[i].id ? gpu_webgpu_slot(desc->textures[i].id) : -1;
    for (i32 i = 0; i < BMF_GPU_MAX_BIND_SAMPLERS; i++) words[n++] = desc->samplers[i].id ? gpu_webgpu_slot(desc->samplers[i].id) : -1;
    bmf_wgpu_bindset_create(slot, words, n);
}

static void gpu_webgpu_destroy(i32 kind, i32 slot) { bmf_wgpu_destroy(kind, slot); }

static void gpu_webgpu_begin_frame(void) {
    gpu_webgpu.in_frame = 1;
    gpu_webgpu.count = 0;
}

// `query`: the pass's begin stamp index in the timing query set (frontend: slot * passes * 2 +
// pass * 2; the end stamp is query + 1), or -1 when the pass is not timed.
static void gpu_webgpu_begin_pass(i32 color_slot, i32 depth_slot, b32 to_surface, i32 query, const bmf_gpu_pass_desc* desc) {
    u32 words[12] = {
        GPU_WEBGPU_OP_PASS, (u32)color_slot, (u32)depth_slot, (u32)desc->color_load, (u32)desc->depth_load,
        gpu_webgpu_bits(desc->clear_color.x), gpu_webgpu_bits(desc->clear_color.y), gpu_webgpu_bits(desc->clear_color.z),
        gpu_webgpu_bits(desc->clear_color.w), gpu_webgpu_bits(desc->clear_depth), (u32)to_surface, (u32)query,
    };
    gpu_webgpu_put(words, 12);
}

// ---------------------------------------------------------------- timing (task 2-40)
// Asks the page for a query set of BMF_GPU_TIMING_FRAMES x BMF_GPU_TIMING_PASSES x 2 timestamps.
// Returns 0 when the device has no `timestamp-query` (the page requests it when the adapter has it).
static b32 gpu_webgpu_timing_init(const char** out_adapter, b32* out_software) {
    i32 flags = bmf_wgpu_timing_init(BMF_GPU_TIMING_FRAMES, BMF_GPU_TIMING_PASSES, gpu_webgpu.adapter, (i32)sizeof gpu_webgpu.adapter);
    gpu_webgpu.adapter[sizeof gpu_webgpu.adapter - 1] = 0;
    *out_adapter = gpu_webgpu.adapter;
    *out_software = (flags & 2) != 0;   // a fallback (software) adapter, e.g. SwiftShader
    return (flags & 1) != 0;
}

// At end_frame, before the submit: the slot's stamps are resolved into the page's resolve buffer
// and copied to the slot's map buffer, which is mapped after the submit.
static void gpu_webgpu_timing_frame_end(i32 slot, i32 pass_count) {
    if (pass_count == 0) return;
    u32 words[3] = { GPU_WEBGPU_OP_TIMING, (u32)slot, (u32)(pass_count * 2) };
    gpu_webgpu_put(words, 3);
}

// GPU_TIMING_READ_OK with `stamp_count` nanosecond timestamps in `ticks`, READ_PENDING while the
// map is not back, READ_INVALID when it failed.
static i32 gpu_webgpu_timing_read(i32 slot, i32 pass_count, u64* ticks) {
    u32 words[BMF_GPU_TIMING_PASSES * 4];   // each stamp as two u32 halves, low first
    i32 status = bmf_wgpu_timing_read(slot, pass_count * 2, words);
    if (status == 0) return GPU_TIMING_READ_PENDING;
    if (status < 0) return GPU_TIMING_READ_INVALID;
    for (i32 i = 0; i < pass_count * 2; i++) ticks[i] = (u64)words[2 * i] | ((u64)words[2 * i + 1] << 32);
    return GPU_TIMING_READ_OK;
}

static void gpu_webgpu_end_pass(void) {
    u32 op = GPU_WEBGPU_OP_PASS_END;
    gpu_webgpu_put(&op, 1);
}

static void gpu_webgpu_draw(i32 pipeline_slot, i32 bindset_slot, const i32 vertex_buffer_slots[BMF_GPU_MAX_VERTEX_BUFFERS], const bmf_gpu_draw_desc* desc) {
    u32 words[11] = {
        GPU_WEBGPU_OP_DRAW, (u32)pipeline_slot, (u32)bindset_slot,
        (u32)vertex_buffer_slots[0], (u32)desc->vertex_buffer_offsets[0], (u32)vertex_buffer_slots[1], (u32)desc->vertex_buffer_offsets[1],
        (u32)desc->vertex_count, (u32)desc->instance_count, (u32)desc->first_vertex, (u32)desc->first_instance,
    };
    gpu_webgpu_put(words, 11);
}

// Emitted by the frontend only when the scissor changes; a render pass starts with the whole
// target, so a pass that never clips has no scissor op.
static void gpu_webgpu_scissor(const bmf_gpu_scissor* scissor) {
    u32 words[5] = { GPU_WEBGPU_OP_SCISSOR, (u32)scissor->x, (u32)scissor->y, (u32)scissor->w, (u32)scissor->h };
    gpu_webgpu_put(words, 5);
}

static void gpu_webgpu_end_frame(b32 present) {
    if (present) {
        u32 op = GPU_WEBGPU_OP_PRESENT;
        gpu_webgpu_put(&op, 1);
    }
    bmf_wgpu_submit(gpu_webgpu.stream, gpu_webgpu.count);
    gpu_webgpu.count = 0;
    gpu_webgpu.in_frame = 0;
}

// Inside a frame the copy joins the frame's stream (after its passes); outside it is submitted now.
static void gpu_webgpu_read_begin(i32 slot, i32 width, i32 height, bmf_gpu_format format) {
    u32 words[5] = { GPU_WEBGPU_OP_READ, (u32)slot, (u32)width, (u32)height, (u32)format };
    if (gpu_webgpu.in_frame) {
        gpu_webgpu_put(words, 5);
    } else {
        bmf_wgpu_submit(words, 5);
    }
}

// BMF_OK with RGBA rows top to bottom in `out`, BMF_ERR_PENDING while the map is not back.
static bmf_err gpu_webgpu_read_end(u8* out, i64 capacity) {
    i32 status = bmf_wgpu_read_end(out, capacity > 0x7FFFFFFF ? 0x7FFFFFFF : (i32)capacity);
    if (status == 0) return BMF_ERR_PENDING;
    if (status < 0) bmf_panic("WebGPU readback failed (the device was lost?)");
    return BMF_OK;
}
