// gpu_vulkan.c: the Vulkan backend of the GPU API (M20, D-26 as amended by A-15). Included by
// bmf.c before gpu.c where BMF_GPU_HAS_VULKAN is 1 (gpu.h: win64 debug and BMF_AGENT builds; a
// test backend there, selected with `--gpu vulkan`; Linux and Android later). gpu.c calls the
// gpu_vulkan_* functions below at its `backend:` points with validated arguments and frontend
// pool slot indices. Nothing here re-validates.
//
// Baseline (docs/decisions.md 2026-12-05): Vulkan 1.1 core; render pass and framebuffer objects
// (no dynamic rendering); one frame in flight; fixed memory blocks with a suballocator. The
// shaders keep D3D's clip space and every pass flips it with a negative viewport height (core in 1.1).
//
// Task 3-11: the loader (vulkan-1.dll from System32, then vkGetInstanceProcAddr into the gpu_vk
// function table), the instance (with the Khronos validation layer and VK_EXT_debug_utils when
// installed and asked for, A-18), the device choice, one graphics queue, the three memory blocks,
// textures (images, views, memory), passes (render passes and framebuffers, cached; clears),
// command buffers and fences per frame, and readback through a buffer copy.
// Task 3-12: buffers (dynamic: two regions of the ring each; default: device-local, filled
// through staging copies), texture uploads (staging, in bands), samplers, and bind sets
// (descriptor sets from one fixed pool, a set layout per shader from the generated SPIR-V
// metadata).
// Task 3-13: pipelines from the generated SPIR-V modules (gpu.h's blend, topology, cull and depth
// states baked in; viewport and scissor dynamic), draws that skip redundant state like D3D11's,
// and the viewport flip: gpu.h's clip space is D3D's (y up), so every pass sets a viewport with a
// negative height (Vulkan 1.1 core), which keeps NDC y = 1 at the target's top row and front faces
// counter-clockwise in NDC.
// Task 3-14: the Win32 surface (VK_KHR_win32_surface) and a B8G8R8A8_UNORM / SRGB_NONLINEAR
// swapchain (D3D11's look: the UNORM back buffer holds the shaders' values, the compositor reads
// them as sRGB) of 2 images (3 with MAILBOX), FIFO with vsync, else MAILBOX, else IMMEDIATE. The
// frontend's surface texture slot points at the acquired image. begin_frame waits on the fence of
// the frame before the previous one (one frame in flight, as D3D11's latency object), then
// acquires an image; the first submit with commands for it waits on the acquire semaphore at
// COLOR_ATTACHMENT_OUTPUT, end_frame moves it to PRESENT_SRC, signals the image's render
// semaphore and presents. An image acquired in a frame that rendered nothing to the window is
// kept for the next frame (D3D11 keeps its latency token the same way). A minimized window
// (IsIconic, or a zero extent) skips frames without waiting, like D3D11's occlusion path;
// VK_ERROR_OUT_OF_DATE_KHR and VK_SUBOPTIMAL_KHR make the swapchain again before the next frame.
// The extent is the window's client area (Windows' currentExtent): while it differs from the
// frontend's surface size (a resize event not handled yet) frames are skipped.
// Task 3-15: GPU pass timing (gpu.h "timing", task 2-40) with one timestamp query pool of
// BMF_GPU_TIMING_FRAMES x BMF_GPU_TIMING_PASSES x 2 queries: a frame's slot range is reset in
// its command buffer at begin_frame, each timed pass writes a stamp at BOTTOM_OF_PIPE before its
// barriers and clears (everything recorded before it has finished: D3D11's timestamp End) and one
// after its end. A slot is read only once the frame's last submit is known done (its fence,
// polled without waiting): before the reset has run, the queries still hold the slot's previous
// frame. Ticks are masked to the queue's timestampValidBits and counted at
// round(1e9 / timestampPeriod) Hz. A queue without timestampValidBits (some phones) has no timing.
//
// Task 3-33: Android. The loader is libvulkan.so (dlopen), the surface VK_KHR_android_surface on the
// activity's ANativeWindow (bmf_platform_window_native). Android's surfaces offer no BGRA format,
// so the swapchain there is R8G8B8A8_UNORM in SRGB_NONLINEAR and bmf_gpu_surface_format reports
// RGBA8_UNORM (pipelines that render to the surface are made for it; readback needs no swap).
// The window is claimed for the GPU when its surface is made (gpu_vulkan_window_claim: Android's
// CPU placeholder frame stops; a window that showed one takes no swapchain) and stays claimed
// until shutdown. The surface follows the window: when Android destroys it, the platform calls
// gpu_vulkan_window_lost on the engine thread before onNativeWindowDestroyed returns (swapchain
// and surface released; inside a frame the frontend drops the frame's later passes to the surface);
// begin_frame and bmf_gpu_surface_resize make a surface again once a window is there
// (gpu_vulkan_surface_restore); VK_ERROR_SURFACE_LOST_KHR from any surface call takes the same
// path. Rotation arrives as a window resize: the swapchain is made again. The pre-transform is
// IDENTITY (the compositor rotates on a device held against its natural orientation; rendering
// pre-rotated is left until a phone shows the cost), so the SUBOPTIMAL Android then reports at
// every present is expected and does not make the swapchain again.
//
// Uploads (default buffer contents and writes, texture data) are recorded into a second command
// buffer per frame slot, submitted in front of the frame's commands (one vkQueueSubmit, two
// command buffers), with a barrier on each side: earlier submissions' reads finish before the
// copies write, and the copies are visible to vertex input, uniform and shader reads after. So a
// write lands before every draw of its frame (WebGPU's queue.writeBuffer order, gpu.h's
// write-period rule), even when it is made inside a render pass. Staging ranges of a slot's
// uploads are freed once that slot's submit is done.
//
// Device choice: bmf_gpu_desc.software (headless runs) prefers a CPU device (lavapipe,
// SwiftShader), like WARP, and otherwise takes the best hardware one (discrete, then integrated);
// without software the order is the other way round. Either way any Vulkan 1.1 device with a
// graphics queue is taken when it is the only one, and bmf_gpu_adapter_software says which kind
// started (the start line's "software").
//
// Memory (D-16, fixed budgets): three VkDeviceMemory blocks made at init and never grown:
// device-local 64 MiB (images and default buffers; first-fit suballocation), a host-visible
// coherent ring of 16 MiB (dynamic buffers: two regions each, first-fit) and a host-visible
// staging block of 16 MiB (readback and uploads; first-fit). An allocation that does not fit
// panics and names the budget; staging is first emptied (submit and wait) when it is full outside
// a render pass, and large uploads go in bands, so only one band must fit.
//
// Dynamic buffers (3-12): each has two regions of the ring (size rounded up to 256 bytes), one per
// frame in flight. The first write of a write period (gpu.h: between two end_frame calls) moves to
// the other region, D3D11's DISCARD; later writes of the period append in it, NO_OVERWRITE. The
// region it moves to was last written two or more periods ago and read only in that period (bytes
// not written in a period are undefined, gpu.h), so its last reader is in a submit no later than
// the end of the period before last: that serial is waited for (normally done already, since the
// frame slot was reused). Draws bind the ring buffer at the current region (vertex buffers: the
// offset; uniforms: dynamic descriptor offsets).
//
// Commands: GPU_VULKAN_FRAMES (2) command pools, buffers and fences. The CPU records into one
// while the GPU may still run the other (one frame in flight, like D3D11's frame latency 1);
// reusing a slot first waits on its fence. Work outside a frame (readback) records into the
// current slot and is submitted at once. Every submit has a serial; a slot's fence covers its
// serial and every earlier one (fence signal operations include all earlier submissions).
//
// Image layouts are tracked per texture; each pass and copy first moves an image to the layout it
// needs with one barrier from the tracked layout's last stage and access. Render passes start and
// end in the attachment layouts, so they make no transitions themselves. A SAMPLED texture rests
// in SHADER_READ_ONLY_OPTIMAL (3-12): after its upload (or at create without data), after a pass
// that rendered to it and after a readback of it, so a bind set can sample it in any later pass
// without a barrier inside a render pass (not allowed there).
//
// Errors: VK_ERROR_DEVICE_LOST from any call is bmf_panic("bmf_gpu: Vulkan device lost in
// <call>: ..."); any other failed call after init panics naming the call and the object's label
// (creates are not allowed to fail, gpu.h). Init failures (no loader, no 1.1 device, a missing
// format) return BMF_ERR_UNSUPPORTED with the reason in bmf_gpu_unavailable_reason. Validation
// layer errors panic (backend bugs: the frontend validated the call); its warnings go to stderr
// as {"event":"warning","source":"vulkan",...}; without the layer, one warning line per process.

#include "vk_api.h"
#include "out/gen/shaders_vulkan.h"   // SPIR-V modules and per-stage bindings (build.c, task 3-04)

enum {
    GPU_VULKAN_FRAMES = 2,                       // command buffers and fences: the CPU records one, the GPU runs the other
    GPU_VULKAN_DEVICE_BLOCK_SIZE = 64 << 20,     // budgets (D-16): device-local images and buffers
    GPU_VULKAN_RING_BLOCK_SIZE = 16 << 20,       // host-visible coherent ring (dynamic buffers, 3-12)
    GPU_VULKAN_STAGING_BLOCK_SIZE = 16 << 20,    // host-visible staging (readback, uploads)
    GPU_VULKAN_BLOCK_MAX_ALLOCATIONS = 512,      // live suballocations per block
    GPU_VULKAN_READBACK_BAND_BYTES = 8 << 20,    // a readback copies at most this much per submit
    GPU_VULKAN_MAX_RENDER_PASSES = 32,           // (color format, depth format, loads) combinations
    GPU_VULKAN_MAX_FRAMEBUFFERS = 64,            // (color target, depth target) pairs
    GPU_VULKAN_MAX_PHYSICAL_DEVICES = 16,
    GPU_VULKAN_MAX_QUEUE_FAMILIES = 16,
    GPU_VULKAN_MAX_LAYERS = 64,
    GPU_VULKAN_MAX_EXTENSIONS = 256,
    GPU_VULKAN_UPLOAD_BAND_BYTES = 4 << 20,      // an upload copies at most this much per staging range
    GPU_VULKAN_MAX_PENDING_UPLOADS = 128,        // staging ranges of one frame slot's uploads
    GPU_VULKAN_RING_ALIGNMENT = 256,             // dynamic buffer regions: BMF_GPU_UNIFORM_OFFSET_ALIGNMENT
    GPU_VULKAN_MAX_SWAPCHAIN_IMAGES = 8,         // 3-14: 2 or 3 asked for; a driver may add some
    GPU_VULKAN_ACQUIRE_SEMAPHORES = 4,           // a ring: one is reused only after the submit that waited on it is done
    GPU_VULKAN_MAX_SURFACE_FORMATS = 64,
    GPU_VULKAN_MAX_PRESENT_MODES = 16,
    // Descriptor set 0 of every shader (task 3-04): uniform(N) at binding N, texture2d(N) at
    // GPU_VULKAN_TEXTURE_BINDING_BASE + N, sampler(N) at GPU_VULKAN_SAMPLER_BINDING_BASE + N.
    GPU_VULKAN_TEXTURE_BINDING_BASE = 8,
    GPU_VULKAN_SAMPLER_BINDING_BASE = 16,
};
static const u64 GPU_VULKAN_FENCE_TIMEOUT_NS = 10000000000ull;   // 10 s: far beyond the OS's GPU reset timeout
static const u64 GPU_VULKAN_ACQUIRE_TIMEOUT_NS = 1000000000ull;  // 1 s, as D3D11's latency wait: then the frame is skipped

// One VkDeviceMemory block with a first-fit suballocator: live allocations sorted by offset.
typedef struct gpu_vulkan_block {
    const char* name;                            // the budget's name in panics and logs
    VkDeviceMemory memory;
    u32 memory_type;
    VkMemoryPropertyFlags properties;
    i64 size;
    i64 granularity;                             // the least alignment of every allocation
    u8* mapped;                                  // host-visible blocks: mapped for their whole life
    i32 count;
    i64 offsets[GPU_VULKAN_BLOCK_MAX_ALLOCATIONS];
    i64 sizes[GPU_VULKAN_BLOCK_MAX_ALLOCATIONS];
    i64 used;                                    // bytes in live allocations
    i64 peak;
} gpu_vulkan_block;

typedef struct gpu_vulkan_render_pass {
    VkFormat color_format;
    VkFormat depth_format;                       // VK_FORMAT_UNDEFINED: no depth attachment
    bmf_gpu_load color_load;
    bmf_gpu_load depth_load;
    VkRenderPass render_pass;
} gpu_vulkan_render_pass;

typedef struct gpu_vulkan_framebuffer {
    i32 color_slot;                              // frontend texture slots; -1 = free entry
    i32 depth_slot;                              // -1 without depth
    VkImageView color_view;                      // the surface slot has one per swapchain image (3-14)
    VkFramebuffer framebuffer;
} gpu_vulkan_framebuffer;

typedef struct gpu_vulkan_state {
    VkInstance instance;
    VkDebugUtilsMessengerEXT messenger;          // validation layer only
    b32 validation;                              // the Khronos validation layer is on
    VkPhysicalDevice physical_device;
    VkPhysicalDeviceProperties properties;
    VkPhysicalDeviceMemoryProperties memory_properties;
    VkDevice device;
    VkQueue queue;
    u32 queue_family;
    b32 software;                                // a CPU device (lavapipe, SwiftShader)
    char adapter_name[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE];
    VkFormat depth_format;                       // DEPTH24_STENCIL8: D24_UNORM_S8_UINT, else D32_SFLOAT_S8_UINT
    i64 instance_ns;                             // init times (task 3-11 acceptance; logged)
    i64 device_ns;
    i64 memory_ns;
    i64 swapchain_ns;                            // windowed: the first swapchain (3-14)

    gpu_vulkan_block device_block;
    gpu_vulkan_block ring_block;
    gpu_vulkan_block staging_block;
    VkBuffer ring_buffer;                        // the whole ring block (dynamic buffers are regions of it)
    VkBuffer staging_buffer;                     // the whole staging block

    VkCommandPool command_pools[GPU_VULKAN_FRAMES];
    VkCommandBuffer command_buffers[GPU_VULKAN_FRAMES];
    VkCommandBuffer upload_buffers[GPU_VULKAN_FRAMES];   // uploads, submitted in front of the slot's commands
    VkFence fences[GPU_VULKAN_FRAMES];
    u64 fence_serials[GPU_VULKAN_FRAMES];        // the serial of the slot's last submit; 0 = never submitted
    i32 slot;                                    // the slot that records next
    b32 recording;                               // command_buffers[slot] is between begin and end
    b32 upload_recording;                        // upload_buffers[slot] is between begin and end
    b32 in_render_pass;                          // command_buffers[slot] is inside a render pass
    u64 submitted_serial;                        // the last submit's serial
    u64 completed_serial;                        // every submit up to this one has finished
    u64 period_end_serials[2];                   // the last submit of the period before last, of the last period
    i64 pending_uploads[GPU_VULKAN_FRAMES][GPU_VULKAN_MAX_PENDING_UPLOADS];   // staging offsets freed when the slot's submit is done
    i32 pending_upload_count[GPU_VULKAN_FRAMES];
    u64 frames_in_flight_max;                    // the most submits not known done when a frame began (debug check: 1)

    // Window surface and swapchain (3-14); all 0 (surface_slot -1) headless.
    void* window;                                // the native window given at init (made a surface again after a loss, 3-33)
    void* hwnd;                                  // the HWND on win32 (IsIconic), 0 elsewhere
    b32 surface_readable;                        // the swapchain images have TRANSFER_SRC (task 3-27, bmf_gpu_surface_readable)
    VkSurfaceKHR surface;
    VkSwapchainKHR swapchain;
    VkPresentModeKHR present_mode;               // FIFO with vsync; MAILBOX, else IMMEDIATE without
    i32 surface_slot;                            // the frontend's surface texture slot, -1 headless
    i32 surface_width;                           // the frontend's surface size (bmf_gpu_surface_resize)
    i32 surface_height;
    b32 swapchain_stale;                         // made again before the next frame (resize, OUT_OF_DATE, SUBOPTIMAL)
    u32 swapchain_image_count;
    VkExtent2D swapchain_extent;
    VkImage swapchain_images[GPU_VULKAN_MAX_SWAPCHAIN_IMAGES];
    VkImageView swapchain_views[GPU_VULKAN_MAX_SWAPCHAIN_IMAGES];
    VkImageLayout swapchain_layouts[GPU_VULKAN_MAX_SWAPCHAIN_IMAGES];
    VkSemaphore render_semaphores[GPU_VULKAN_MAX_SWAPCHAIN_IMAGES];   // per image: the frame's last submit signals, the present waits
    VkSemaphore acquire_semaphores[GPU_VULKAN_ACQUIRE_SEMAPHORES];
    u64 acquire_wait_serials[GPU_VULKAN_ACQUIRE_SEMAPHORES];         // the submit that waited on each (free once done)
    i32 acquire_next;                            // the acquire semaphore the next acquire signals
    i32 image_index;                             // the acquired image, -1 = none held
    i32 acquire_pending;                         // the held image's acquire semaphore until a submit waits on it, else -1
    b32 surface_recorded;                        // the commands being recorded use the acquired image
    b32 present_pending;                         // the next submit signals the image's render semaphore
    u64 presents;                                // successful vkQueuePresentKHR calls (SUBOPTIMAL included)
    u64 skipped_frames;                          // windowed begin_frame calls that returned 0
    u64 swapchain_creates;                       // swapchains made (init, resize, OUT_OF_DATE, SUBOPTIMAL)
    VkFormat surface_format;                     // B8G8R8A8_UNORM; R8G8B8A8_UNORM where the surface has no BGRA (Android, 3-33)
    b32 window_claimed;                          // the platform knows the GPU presents into the window (gpu_vulkan_window_claim)
    u64 unclaimed_swapchains;                    // swapchains made while the window was not claimed: a bug (tests check 0)
    u64 surface_creates;                         // surfaces made: init and after each loss (3-33)
    u64 surface_losses;                          // window destroyed or VK_ERROR_SURFACE_LOST_KHR: swapchain and surface released
    u64 suboptimal_ignored;                      // SUBOPTIMAL results expected from the identity pre-transform (3-33)
    VkSurfaceTransformFlagBitsKHR swapchain_transform;   // the swapchain's preTransform (IDENTITY where supported)
    b32 swapchain_suboptimal_expected;           // made with a preTransform other than the surface's currentTransform
    b32 restore_warned;                          // a failed surface restore was reported (once until one succeeds)

    // Pass timing (3-15).
    VkQueryPool timing_pool;                     // BMF_GPU_TIMING_FRAMES x BMF_GPU_TIMING_PASSES x 2 timestamps; 0 when timing is off
    u64 timing_frequency;                        // round(1e9 / timestampPeriod) ticks per second
    u64 timing_mask;                             // the queue's timestampValidBits
    i32 timing_slot;                             // the ring slot of the frame being recorded, -1 = untimed
    u64 timing_serials[BMF_GPU_TIMING_FRAMES];   // per ring slot: the frame's last submit

    // Per frontend texture slot.
    VkImage images[BMF_GPU_MAX_TEXTURES];
    VkImageView views[BMF_GPU_MAX_TEXTURES];
    i64 image_offsets[BMF_GPU_MAX_TEXTURES];     // in device_block
    VkFormat image_formats[BMF_GPU_MAX_TEXTURES];
    VkImageLayout image_layouts[BMF_GPU_MAX_TEXTURES];   // the layout after the last recorded command
    b32 image_sampled[BMF_GPU_MAX_TEXTURES];     // SAMPLED usage: rests in SHADER_READ_ONLY_OPTIMAL
    i32 pass_color_slot;                         // the current pass's color target (end_pass)

    // Per frontend buffer slot (3-12). Default buffers: their own VkBuffer in device_block.
    // Dynamic buffers: two regions of region_size bytes at ring_block offset buffer_offsets[slot].
    VkBuffer buffers[BMF_GPU_MAX_BUFFERS];       // 0 for dynamic buffers (they live in ring_buffer)
    i64 buffer_offsets[BMF_GPU_MAX_BUFFERS];     // in device_block, or in ring_block (dynamic)
    i64 buffer_region_sizes[BMF_GPU_MAX_BUFFERS];   // dynamic: the size rounded up to GPU_VULKAN_RING_ALIGNMENT
    b32 buffer_dynamic[BMF_GPU_MAX_BUFFERS];
    i32 buffer_regions[BMF_GPU_MAX_BUFFERS];     // dynamic: the region of the current write period (0 or 1)
    u64 ring_flips;                              // region changes since init (3-13: bind sets rebind their offsets)

    VkSampler samplers[BMF_GPU_MAX_SAMPLERS];

    // Per shader id (3-12): descriptor set 0's layout and the pipeline layout around it, made on
    // first use from the generated metadata; the bindings each stage reads (bit n = binding n).
    VkDescriptorSetLayout set_layouts[BMF_GPU_MAX_SHADERS];
    VkPipelineLayout pipeline_layouts[BMF_GPU_MAX_SHADERS];
    u32 set_layout_vertex_bindings[BMF_GPU_MAX_SHADERS];
    u32 set_layout_fragment_bindings[BMF_GPU_MAX_SHADERS];

    // Bind sets (3-12): descriptor sets from one pool; the uniform buffers' slots per binding for
    // the dynamic offsets (-1 = none), in binding order.
    VkDescriptorPool descriptor_pool;
    VkDescriptorSet descriptor_sets[BMF_GPU_MAX_BINDSETS];
    i32 bindset_shaders[BMF_GPU_MAX_BINDSETS];
    i32 bindset_uniform_buffers[BMF_GPU_MAX_BINDSETS][BMF_GPU_MAX_BIND_UNIFORMS];
    u32 bindset_bindings[BMF_GPU_MAX_BINDSETS];  // the bindings written (bit n = binding n)
    i32 bindset_texture_slots[BMF_GPU_MAX_BINDSETS][BMF_GPU_MAX_BIND_TEXTURES];   // -1 = none (debug check at draw)

    // Pipelines (3-13): the shader modules per shader id (made on first use, kept until
    // shutdown), and per pipeline slot the pipeline, its shader and its vertex buffer count.
    VkShaderModule vertex_modules[BMF_GPU_MAX_SHADERS];
    VkShaderModule fragment_modules[BMF_GPU_MAX_SHADERS];
    VkPipeline pipelines[BMF_GPU_MAX_PIPELINES];
    i32 pipeline_shaders[BMF_GPU_MAX_PIPELINES];
    i32 pipeline_vertex_buffer_counts[BMF_GPU_MAX_PIPELINES];

    // State bound in the current pass (3-13), to skip redundant commands between draws; reset at
    // begin_pass. -1 / 0 = unknown.
    i32 bound_pipeline;
    i32 bound_shader;                            // the bound pipeline's shader (its pipeline layout)
    i32 bound_bindset;
    u64 bound_ring_flips;                        // ring_flips when the bind set's dynamic offsets were bound
    VkBuffer bound_vertex_buffers[BMF_GPU_MAX_VERTEX_BUFFERS];
    i64 bound_vertex_offsets[BMF_GPU_MAX_VERTEX_BUFFERS];

    gpu_vulkan_render_pass render_passes[GPU_VULKAN_MAX_RENDER_PASSES];
    i32 render_pass_count;
    gpu_vulkan_framebuffer framebuffers[GPU_VULKAN_MAX_FRAMEBUFFERS];

    // Readback in flight: bands of rows copied into one staging range, one submit each.
    i32 read_slot;
    i32 read_width;
    i32 read_height;
    b32 read_bgra;                               // swap R and B into RGBA
    i32 read_band_rows;                          // rows per band
    i32 read_row;                                // the first row of the band in flight
    i64 read_offset;                             // the staging range
    u64 read_serial;                             // the submit that copies the band in flight
} gpu_vulkan_state;

static gpu_vulkan_state gpu_vulkan;
static const char* gpu_vulkan_timing_unavailable = "";   // why gpu_vulkan_timing_init returned 0
#if defined(BMF_BUILD_TESTS)
static b32 gpu_vulkan_test_no_timestamps;       // tests only: the queue reports timestampValidBits 0
static b32 gpu_vulkan_test_window_gone;         // tests only: no native window (Android between a window's destroy and the next create)
static b32 gpu_vulkan_test_prefer_rgba;         // tests only: R8G8B8A8_UNORM for the surface where offered (Android's format)
static i32 gpu_vulkan_test_current_transform;   // tests only: nonzero replaces the surface's currentTransform (a rotated phone)
#endif
static void gpu_frame_surface_lost(void);   // gpu.c (task 3-33): the rest of the frame drops its passes to the surface
static bmf_library gpu_vulkan_dll;                 // process lifetime: driver threads must not outlive their code
static const char* gpu_vulkan_unavailable = "";  // why the last init failed (bmf_gpu_unavailable_reason)
static char gpu_vulkan_unavailable_text[320];

// Entry points, loaded at init (vk_api.h); the names are the specification's.
static struct {
    PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr;
    PFN_vkEnumerateInstanceVersion vkEnumerateInstanceVersion;
    PFN_vkEnumerateInstanceLayerProperties vkEnumerateInstanceLayerProperties;
    PFN_vkEnumerateInstanceExtensionProperties vkEnumerateInstanceExtensionProperties;
    PFN_vkCreateInstance vkCreateInstance;
    PFN_vkDestroyInstance vkDestroyInstance;
    PFN_vkEnumeratePhysicalDevices vkEnumeratePhysicalDevices;
    PFN_vkGetPhysicalDeviceProperties vkGetPhysicalDeviceProperties;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties vkGetPhysicalDeviceQueueFamilyProperties;
    PFN_vkGetPhysicalDeviceMemoryProperties vkGetPhysicalDeviceMemoryProperties;
    PFN_vkGetPhysicalDeviceFormatProperties vkGetPhysicalDeviceFormatProperties;
    PFN_vkCreateDevice vkCreateDevice;
    PFN_vkGetDeviceProcAddr vkGetDeviceProcAddr;
    PFN_vkCreateDebugUtilsMessengerEXT vkCreateDebugUtilsMessengerEXT;
    PFN_vkDestroyDebugUtilsMessengerEXT vkDestroyDebugUtilsMessengerEXT;
    PFN_vkSetDebugUtilsObjectNameEXT vkSetDebugUtilsObjectNameEXT;
    PFN_vkDestroyDevice vkDestroyDevice;
    PFN_vkGetDeviceQueue vkGetDeviceQueue;
    PFN_vkDeviceWaitIdle vkDeviceWaitIdle;
    PFN_vkAllocateMemory vkAllocateMemory;
    PFN_vkFreeMemory vkFreeMemory;
    PFN_vkMapMemory vkMapMemory;
    PFN_vkUnmapMemory vkUnmapMemory;
    PFN_vkCreateImage vkCreateImage;
    PFN_vkDestroyImage vkDestroyImage;
    PFN_vkGetImageMemoryRequirements vkGetImageMemoryRequirements;
    PFN_vkBindImageMemory vkBindImageMemory;
    PFN_vkCreateImageView vkCreateImageView;
    PFN_vkDestroyImageView vkDestroyImageView;
    PFN_vkCreateBuffer vkCreateBuffer;
    PFN_vkDestroyBuffer vkDestroyBuffer;
    PFN_vkGetBufferMemoryRequirements vkGetBufferMemoryRequirements;
    PFN_vkBindBufferMemory vkBindBufferMemory;
    PFN_vkCreateCommandPool vkCreateCommandPool;
    PFN_vkDestroyCommandPool vkDestroyCommandPool;
    PFN_vkResetCommandPool vkResetCommandPool;
    PFN_vkAllocateCommandBuffers vkAllocateCommandBuffers;
    PFN_vkBeginCommandBuffer vkBeginCommandBuffer;
    PFN_vkEndCommandBuffer vkEndCommandBuffer;
    PFN_vkCreateFence vkCreateFence;
    PFN_vkDestroyFence vkDestroyFence;
    PFN_vkResetFences vkResetFences;
    PFN_vkWaitForFences vkWaitForFences;
    PFN_vkQueueSubmit vkQueueSubmit;
    PFN_vkCreateRenderPass vkCreateRenderPass;
    PFN_vkDestroyRenderPass vkDestroyRenderPass;
    PFN_vkCreateFramebuffer vkCreateFramebuffer;
    PFN_vkDestroyFramebuffer vkDestroyFramebuffer;
    PFN_vkCmdBeginRenderPass vkCmdBeginRenderPass;
    PFN_vkCmdEndRenderPass vkCmdEndRenderPass;
    PFN_vkCmdPipelineBarrier vkCmdPipelineBarrier;
    PFN_vkCmdCopyImageToBuffer vkCmdCopyImageToBuffer;
    PFN_vkCmdCopyBuffer vkCmdCopyBuffer;                           // task 3-12
    PFN_vkCmdCopyBufferToImage vkCmdCopyBufferToImage;
    PFN_vkCmdFillBuffer vkCmdFillBuffer;
    PFN_vkCreateSampler vkCreateSampler;
    PFN_vkDestroySampler vkDestroySampler;
    PFN_vkCreateDescriptorSetLayout vkCreateDescriptorSetLayout;
    PFN_vkDestroyDescriptorSetLayout vkDestroyDescriptorSetLayout;
    PFN_vkCreateDescriptorPool vkCreateDescriptorPool;
    PFN_vkDestroyDescriptorPool vkDestroyDescriptorPool;
    PFN_vkAllocateDescriptorSets vkAllocateDescriptorSets;
    PFN_vkFreeDescriptorSets vkFreeDescriptorSets;
    PFN_vkUpdateDescriptorSets vkUpdateDescriptorSets;
    PFN_vkCreatePipelineLayout vkCreatePipelineLayout;
    PFN_vkDestroyPipelineLayout vkDestroyPipelineLayout;
    PFN_vkCreateEvent vkCreateEvent;                               // tests only (gpu.vulkan_buffers)
    PFN_vkDestroyEvent vkDestroyEvent;
    PFN_vkSetEvent vkSetEvent;
    PFN_vkCmdWaitEvents vkCmdWaitEvents;
    PFN_vkCreateShaderModule vkCreateShaderModule;                 // task 3-13
    PFN_vkDestroyShaderModule vkDestroyShaderModule;
    PFN_vkCreateGraphicsPipelines vkCreateGraphicsPipelines;
    PFN_vkDestroyPipeline vkDestroyPipeline;
    PFN_vkCmdBindPipeline vkCmdBindPipeline;
    PFN_vkCmdBindDescriptorSets vkCmdBindDescriptorSets;
    PFN_vkCmdBindVertexBuffers vkCmdBindVertexBuffers;
    PFN_vkCmdDraw vkCmdDraw;
    PFN_vkCmdSetViewport vkCmdSetViewport;
    PFN_vkCmdSetScissor vkCmdSetScissor;
    PFN_vkEnumerateDeviceExtensionProperties vkEnumerateDeviceExtensionProperties;   // task 3-14
    PFN_vkDestroySurfaceKHR vkDestroySurfaceKHR;
    PFN_vkGetPhysicalDeviceSurfaceSupportKHR vkGetPhysicalDeviceSurfaceSupportKHR;
    PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR vkGetPhysicalDeviceSurfaceCapabilitiesKHR;
    PFN_vkGetPhysicalDeviceSurfaceFormatsKHR vkGetPhysicalDeviceSurfaceFormatsKHR;
    PFN_vkGetPhysicalDeviceSurfacePresentModesKHR vkGetPhysicalDeviceSurfacePresentModesKHR;
    PFN_vkCreateWin32SurfaceKHR vkCreateWin32SurfaceKHR;
    PFN_vkCreateXlibSurfaceKHR vkCreateXlibSurfaceKHR;        // task 3-27
    PFN_vkCreateWaylandSurfaceKHR vkCreateWaylandSurfaceKHR;
    PFN_vkCreateAndroidSurfaceKHR vkCreateAndroidSurfaceKHR;    // task 3-33
    PFN_vkCreateSemaphore vkCreateSemaphore;
    PFN_vkDestroySemaphore vkDestroySemaphore;
    PFN_vkCreateSwapchainKHR vkCreateSwapchainKHR;
    PFN_vkDestroySwapchainKHR vkDestroySwapchainKHR;
    PFN_vkGetSwapchainImagesKHR vkGetSwapchainImagesKHR;
    PFN_vkAcquireNextImageKHR vkAcquireNextImageKHR;
    PFN_vkQueuePresentKHR vkQueuePresentKHR;
    PFN_vkCreateQueryPool vkCreateQueryPool;                       // task 3-15
    PFN_vkDestroyQueryPool vkDestroyQueryPool;
    PFN_vkCmdResetQueryPool vkCmdResetQueryPool;
    PFN_vkCmdWriteTimestamp vkCmdWriteTimestamp;
    PFN_vkGetQueryPoolResults vkGetQueryPoolResults;
    PFN_vkGetFenceStatus vkGetFenceStatus;
} gpu_vk;

#if defined(BMF_BUILD_TESTS)
// Tests only: the next call named `call` that goes through gpu_vulkan_check reports `result`
// instead of its own (the expected-crash tests of the device-lost and create-failure panics).
static struct {
    const char* call;
    VkResult result;
} gpu_vulkan_test_failure;
#endif

// ---------------------------------------------------------------- errors and messages
static const char* gpu_vulkan_result_name(VkResult result) {
    switch (result) {
    case VK_SUCCESS: return "VK_SUCCESS";
    case VK_NOT_READY: return "VK_NOT_READY";
    case VK_TIMEOUT: return "VK_TIMEOUT";
    case VK_INCOMPLETE: return "VK_INCOMPLETE";
    case VK_ERROR_OUT_OF_HOST_MEMORY: return "VK_ERROR_OUT_OF_HOST_MEMORY";
    case VK_ERROR_OUT_OF_DEVICE_MEMORY: return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
    case VK_ERROR_INITIALIZATION_FAILED: return "VK_ERROR_INITIALIZATION_FAILED";
    case VK_ERROR_DEVICE_LOST: return "VK_ERROR_DEVICE_LOST";
    case VK_ERROR_MEMORY_MAP_FAILED: return "VK_ERROR_MEMORY_MAP_FAILED";
    case VK_ERROR_LAYER_NOT_PRESENT: return "VK_ERROR_LAYER_NOT_PRESENT";
    case VK_ERROR_EXTENSION_NOT_PRESENT: return "VK_ERROR_EXTENSION_NOT_PRESENT";
    case VK_ERROR_FEATURE_NOT_PRESENT: return "VK_ERROR_FEATURE_NOT_PRESENT";
    case VK_ERROR_INCOMPATIBLE_DRIVER: return "VK_ERROR_INCOMPATIBLE_DRIVER";
    case VK_ERROR_TOO_MANY_OBJECTS: return "VK_ERROR_TOO_MANY_OBJECTS";
    case VK_ERROR_FORMAT_NOT_SUPPORTED: return "VK_ERROR_FORMAT_NOT_SUPPORTED";
    case VK_ERROR_FRAGMENTED_POOL: return "VK_ERROR_FRAGMENTED_POOL";
    case VK_ERROR_UNKNOWN: return "VK_ERROR_UNKNOWN";
    case VK_ERROR_OUT_OF_POOL_MEMORY: return "VK_ERROR_OUT_OF_POOL_MEMORY";
    case VK_ERROR_SURFACE_LOST_KHR: return "VK_ERROR_SURFACE_LOST_KHR";
    case VK_ERROR_NATIVE_WINDOW_IN_USE_KHR: return "VK_ERROR_NATIVE_WINDOW_IN_USE_KHR";
    case VK_SUBOPTIMAL_KHR: return "VK_SUBOPTIMAL_KHR";
    case VK_ERROR_OUT_OF_DATE_KHR: return "VK_ERROR_OUT_OF_DATE_KHR";
    default: return 0;
    }
}

// The panic text for a failed call: device lost names the call; any other failure names the
// call, the object's label and the result ("NAME (code)", or the code alone when unknown).
static void gpu_vulkan_failure_text(char* out, i32 capacity, VkResult result, const char* call, const char* label) {
    char result_text[64];
    const char* name = gpu_vulkan_result_name(result);
    if (name) bmf_fmt_buf(result_text, (i32)sizeof result_text, "%s (%i)", name, result);
    else bmf_fmt_buf(result_text, (i32)sizeof result_text, "VkResult %i", result);
    if (result == VK_ERROR_DEVICE_LOST)
        bmf_fmt_buf(out, capacity, "bmf_gpu: Vulkan device lost in %s: %s (driver crash, update or GPU reset)", call, result_text);
    else
        bmf_fmt_buf(out, capacity, "bmf_gpu: Vulkan %s failed for '%s': %s", call, label ? label : "(no label)", result_text);
}

// Stops the process when a call failed (negative VkResult). Positive status codes (VK_TIMEOUT,
// VK_NOT_READY, VK_INCOMPLETE) are the caller's to handle.
static void gpu_vulkan_check(VkResult result, const char* call, const char* label) {
#if defined(BMF_BUILD_TESTS)
    if (gpu_vulkan_test_failure.call && bmf_cstr_eq(gpu_vulkan_test_failure.call, call)) result = gpu_vulkan_test_failure.result;
#endif
    if (result >= 0) return;
    static char message[400];   // static: bmf_panic must not depend on the stack state of a dying device
    gpu_vulkan_failure_text(message, (i32)sizeof message, result, call, label);
    bmf_panic(message);
}

// The result of a call whose non-success codes the caller handles itself (vkAcquireNextImageKHR,
// vkQueuePresentKHR: OUT_OF_DATE, SUBOPTIMAL, TIMEOUT). Tests only: a gpu_vulkan_test_failure for
// `call` replaces it once (the swapchain tests force OUT_OF_DATE and SUBOPTIMAL).
static VkResult gpu_vulkan_result(VkResult result, const char* call) {
#if defined(BMF_BUILD_TESTS)
    if (gpu_vulkan_test_failure.call && bmf_cstr_eq(gpu_vulkan_test_failure.call, call)) {
        result = gpu_vulkan_test_failure.result;
        gpu_vulkan_test_failure.call = 0;
    }
#endif
    (void)call;
    return result;
}

// One {"event":"warning","source":"vulkan","message":...} line on stderr.
static void gpu_vulkan_warn(const char* message) {
    static char line[1400];
    bmf_json_writer w;
    bmf_json_init(&w, line, (i32)sizeof line - 1);
    bmf_json_object_begin(&w);
    bmf_json_key(&w, "event"); bmf_json_string(&w, "warning");
    bmf_json_key(&w, "source"); bmf_json_string(&w, "vulkan");
    bmf_json_key(&w, "message"); bmf_json_string(&w, message);
    bmf_json_object_end(&w);
    line[w.len] = '\n';
    bmf_platform_write(BMF_STREAM_STDERR, line, w.len + 1);
}

// The validation layer's messages (A-18). Errors are backend bugs (the frontend validated the
// call): they stop the process with the layer's text. Warnings go to stderr; the rest is dropped.
static VkBool32 gpu_vulkan_debug_callback(VkDebugUtilsMessageSeverityFlagsEXT severity, VkDebugUtilsMessageTypeFlagsEXT types,
                                          const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
    (void)types;
    (void)user;
    const char* text = data && data->pMessage ? data->pMessage : "(no message)";
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        static char message[1200];
        bmf_fmt_buf(message, (i32)sizeof message, "bmf_gpu: Vulkan validation error %s: %s",
                    data && data->pMessageIdName ? data->pMessageIdName : "", text);
        bmf_panic(message);
    }
    if (severity & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) gpu_vulkan_warn(text);
    return 0;
}

// Names an object in validation messages (only with the layer; labels are string literals).
static void gpu_vulkan_name(VkObjectType type, u64 handle, const char* label) {
    if (!gpu_vk.vkSetDebugUtilsObjectNameEXT || !label) return;
    VkDebugUtilsObjectNameInfoEXT info = { VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT, 0, type, handle, label };
    gpu_vk.vkSetDebugUtilsObjectNameEXT(gpu_vulkan.device, &info);
}

// ---------------------------------------------------------------- memory blocks
// The first memory type in `type_bits` with every `required` property, preferring one that also
// has every `preferred` one. -1 when there is none.
static i32 gpu_vulkan_memory_type(u32 type_bits, VkMemoryPropertyFlags required, VkMemoryPropertyFlags preferred) {
    for (i32 pass = 0; pass < 2; pass++) {
        VkMemoryPropertyFlags wanted = pass == 0 ? required | preferred : required;
        for (u32 i = 0; i < gpu_vulkan.memory_properties.memoryTypeCount; i++) {
            VkMemoryPropertyFlags flags = gpu_vulkan.memory_properties.memoryTypes[i].propertyFlags;
            if ((type_bits & (1u << i)) && (flags & wanted) == wanted) return (i32)i;
        }
    }
    return -1;
}

// Allocates a block (and maps it when `map`). Returns VK_SUCCESS, or the failure (init fails).
static VkResult gpu_vulkan_block_create(gpu_vulkan_block* block, const char* name, i64 size, i64 granularity, u32 type_bits,
                                        VkMemoryPropertyFlags required, VkMemoryPropertyFlags preferred, b32 map) {
    bmf_memset(block, 0, sizeof *block);
    block->name = name;
    block->size = size;
    block->granularity = granularity > 0 ? granularity : 1;
    i32 type = gpu_vulkan_memory_type(type_bits, required, preferred);
    if (type < 0) return VK_ERROR_FEATURE_NOT_PRESENT;
    block->memory_type = (u32)type;
    block->properties = gpu_vulkan.memory_properties.memoryTypes[type].propertyFlags;
    // The ring and the staging block are written and read by the CPU without flushes.
    BMF_ASSERT((!map || (block->properties & (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) ==
                            (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) &&
               "gpu_vulkan_block_create: a mapped block (ring, staging) needs a HOST_VISIBLE | HOST_COHERENT memory type");
    VkMemoryAllocateInfo info = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, 0, (VkDeviceSize)size, (u32)type };
    VkResult result = gpu_vk.vkAllocateMemory(gpu_vulkan.device, &info, 0, &block->memory);
    if (result != VK_SUCCESS) return result;
    if (map) {
        void* mapped = 0;
        result = gpu_vk.vkMapMemory(gpu_vulkan.device, block->memory, 0, VK_WHOLE_SIZE, 0, &mapped);
        block->mapped = (u8*)mapped;
    }
    return result;
}

// A range of `requirements.size` bytes in the block, aligned to the requirement and the block's
// granularity: first fit between the live allocations. -1 when no gap is large enough (or the
// table of live allocations is full). Panics when the memory cannot live in the block's type.
// O(live allocations).
static i64 gpu_vulkan_block_try_alloc(gpu_vulkan_block* block, VkMemoryRequirements requirements, const char* label) {
    static char message[400];
    if (!(requirements.memoryTypeBits & (1u << block->memory_type))) {
        bmf_fmt_buf(message, (i32)sizeof message, "bmf_gpu: Vulkan memory for '%s' cannot live in the %s block (memory type bits 0x%x, block type %u)",
                    label ? label : "(no label)", block->name, requirements.memoryTypeBits, block->memory_type);
        bmf_panic(message);
    }
    if (block->count == GPU_VULKAN_BLOCK_MAX_ALLOCATIONS) return -1;
    i64 size = (i64)requirements.size;
    i64 alignment = (i64)requirements.alignment > block->granularity ? (i64)requirements.alignment : block->granularity;
    i64 end = 0;   // the end of the allocation before the gap being looked at
    i32 at = block->count;
    i64 start = 0;
    for (i32 i = 0; i <= block->count; i++) {
        start = (end + alignment - 1) / alignment * alignment;
        i64 limit = i < block->count ? block->offsets[i] : block->size;
        if (start + size <= limit) { at = i; break; }
        if (i < block->count) end = block->offsets[i] + block->sizes[i];
        at = -1;
    }
    if (at < 0) return -1;
    for (i32 i = block->count; i > at; i--) {
        block->offsets[i] = block->offsets[i - 1];
        block->sizes[i] = block->sizes[i - 1];
    }
    block->offsets[at] = start;
    block->sizes[at] = size;
    block->count++;
    block->used += size;
    if (block->used > block->peak) block->peak = block->used;
    return start;
}

// gpu_vulkan_block_try_alloc that panics when the range does not fit: the budget (D-16) or the
// table of live allocations is full.
static i64 gpu_vulkan_block_alloc(gpu_vulkan_block* block, VkMemoryRequirements requirements, const char* label) {
    i64 offset = gpu_vulkan_block_try_alloc(block, requirements, label);
    if (offset >= 0) return offset;
    static char message[400];
    if (block->count == GPU_VULKAN_BLOCK_MAX_ALLOCATIONS)
        bmf_fmt_buf(message, (i32)sizeof message, "bmf_gpu: Vulkan %s block: %i live allocations, the table is full ('%s')", block->name,
                    (i32)GPU_VULKAN_BLOCK_MAX_ALLOCATIONS, label ? label : "(no label)");
    else
        bmf_fmt_buf(message, (i32)sizeof message, "bmf_gpu: Vulkan memory budget '%s' (%li MiB, fixed: D-16) exhausted: '%s' needs %li bytes, %li in use",
                    block->name, block->size >> 20, label ? label : "(no label)", (i64)requirements.size, block->used);
    bmf_panic(message);
    return -1;
}

static void gpu_vulkan_block_free(gpu_vulkan_block* block, i64 offset) {
    for (i32 i = 0; i < block->count; i++) {
        if (block->offsets[i] != offset) continue;
        block->used -= block->sizes[i];
        for (i32 j = i; j + 1 < block->count; j++) {
            block->offsets[j] = block->offsets[j + 1];
            block->sizes[j] = block->sizes[j + 1];
        }
        block->count--;
        return;
    }
    BMF_ASSERT(0 && "gpu_vulkan_block_free: no allocation at this offset");
}

// ---------------------------------------------------------------- commands and fences
// Waits until the submit in `slot` (and every earlier one) has finished. O(1) when it has.
static void gpu_vulkan_wait_slot(i32 slot) {
    u64 serial = gpu_vulkan.fence_serials[slot];
    if (serial == 0 || serial <= gpu_vulkan.completed_serial) return;
    VkResult result = gpu_vk.vkWaitForFences(gpu_vulkan.device, 1, &gpu_vulkan.fences[slot], 1, GPU_VULKAN_FENCE_TIMEOUT_NS);
    gpu_vulkan_check(result, "vkWaitForFences", "frame fence");
    if (result == VK_TIMEOUT) bmf_panic("bmf_gpu: Vulkan vkWaitForFences timed out after 10 s (the GPU hangs)");
    gpu_vulkan.completed_serial = serial;
}

// Frees the staging ranges of the uploads submitted from `slot` once that submit is done.
static void gpu_vulkan_retire(i32 slot) {
    if (gpu_vulkan.fence_serials[slot] > gpu_vulkan.completed_serial) return;
    for (i32 i = 0; i < gpu_vulkan.pending_upload_count[slot]; i++) gpu_vulkan_block_free(&gpu_vulkan.staging_block, gpu_vulkan.pending_uploads[slot][i]);
    gpu_vulkan.pending_upload_count[slot] = 0;
}

// The command buffer being recorded; starts one in the current slot when none is (after the
// slot's previous submit has finished: at most one submit in flight while the CPU records).
static VkCommandBuffer gpu_vulkan_commands(void) {
    i32 slot = gpu_vulkan.slot;
    VkCommandBuffer cmd = gpu_vulkan.command_buffers[slot];
    if (gpu_vulkan.recording) return cmd;
    gpu_vulkan_wait_slot(slot);
    gpu_vulkan_retire(slot);
    gpu_vulkan_check(gpu_vk.vkResetCommandPool(gpu_vulkan.device, gpu_vulkan.command_pools[slot], 0), "vkResetCommandPool", "frame commands");
    VkCommandBufferBeginInfo begin = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, 0, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, 0 };
    gpu_vulkan_check(gpu_vk.vkBeginCommandBuffer(cmd, &begin), "vkBeginCommandBuffer", "frame commands");
    gpu_vulkan.recording = 1;
    return cmd;
}

// The slot's upload command buffer (task 3-12), started on first use: it runs in front of the
// slot's commands in the same submit. Its first barrier makes the copies wait for every earlier
// submission's vertex input and shader reads (a buffer or image they overwrite may still be read
// by the frame in flight).
static VkCommandBuffer gpu_vulkan_upload_commands(void) {
    gpu_vulkan_commands();   // the slot is recording, so the uploads go out with its submit
    VkCommandBuffer cmd = gpu_vulkan.upload_buffers[gpu_vulkan.slot];
    if (gpu_vulkan.upload_recording) return cmd;
    VkCommandBufferBeginInfo begin = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, 0, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, 0 };
    gpu_vulkan_check(gpu_vk.vkBeginCommandBuffer(cmd, &begin), "vkBeginCommandBuffer", "upload commands");
    gpu_vk.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, 0, 0, 0, 0, 0);
    gpu_vulkan.upload_recording = 1;
    return cmd;
}

// Ends and submits what was recorded (nothing when nothing was), the uploads first, with the
// slot's fence, and moves on to the next slot. The window's image (3-14): the first submit with
// commands for it waits on its acquire semaphore at COLOR_ATTACHMENT_OUTPUT (where its layout
// barrier starts, gpu_vulkan_transition); end_frame's submit before a present signals the image's
// render semaphore.
static void gpu_vulkan_submit(void) {
    if (!gpu_vulkan.recording) return;
    i32 slot = gpu_vulkan.slot;
    VkCommandBuffer cmds[2];
    u32 count = 0;
    if (gpu_vulkan.upload_recording) {
        // The copies' writes become visible to every later vertex input, uniform and shader read.
        VkMemoryBarrier visible = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
                                    VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_UNIFORM_READ_BIT | VK_ACCESS_SHADER_READ_BIT };
        gpu_vk.vkCmdPipelineBarrier(gpu_vulkan.upload_buffers[slot], VK_PIPELINE_STAGE_TRANSFER_BIT,
                                    VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &visible,
                                    0, 0, 0, 0);
        gpu_vulkan_check(gpu_vk.vkEndCommandBuffer(gpu_vulkan.upload_buffers[slot]), "vkEndCommandBuffer", "upload commands");
        cmds[count++] = gpu_vulkan.upload_buffers[slot];
        gpu_vulkan.upload_recording = 0;
    }
    cmds[count++] = gpu_vulkan.command_buffers[slot];
    gpu_vulkan_check(gpu_vk.vkEndCommandBuffer(gpu_vulkan.command_buffers[slot]), "vkEndCommandBuffer", "frame commands");
    gpu_vulkan_check(gpu_vk.vkResetFences(gpu_vulkan.device, 1, &gpu_vulkan.fences[slot]), "vkResetFences", "frame fence");
    i32 wait_index = gpu_vulkan.surface_recorded ? gpu_vulkan.acquire_pending : -1;
    VkSemaphore wait = wait_index >= 0 ? gpu_vulkan.acquire_semaphores[wait_index] : 0;
    VkSemaphore signal = gpu_vulkan.present_pending ? gpu_vulkan.render_semaphores[gpu_vulkan.image_index] : 0;
    VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo submit = { VK_STRUCTURE_TYPE_SUBMIT_INFO, 0, wait ? 1u : 0u, &wait, &wait_stage, count, cmds, signal ? 1u : 0u, &signal };
    gpu_vulkan_check(gpu_vk.vkQueueSubmit(gpu_vulkan.queue, 1, &submit, gpu_vulkan.fences[slot]), "vkQueueSubmit", "frame commands");
    gpu_vulkan.submitted_serial++;
    gpu_vulkan.fence_serials[slot] = gpu_vulkan.submitted_serial;
    if (wait_index >= 0) {
        gpu_vulkan.acquire_wait_serials[wait_index] = gpu_vulkan.submitted_serial;   // the semaphore is free again once this is done
        gpu_vulkan.acquire_pending = -1;
    }
    gpu_vulkan.surface_recorded = 0;
    gpu_vulkan.present_pending = 0;
    gpu_vulkan.recording = 0;
    gpu_vulkan.slot = (slot + 1) % GPU_VULKAN_FRAMES;
}

// Waits until the submit with `serial` has finished. Its slot is (serial - 1) % FRAMES; when the
// slot was reused since, waiting for the reuse covered it.
static void gpu_vulkan_wait_serial(u64 serial) {
    if (serial <= gpu_vulkan.completed_serial) return;
    gpu_vulkan_wait_slot((i32)((serial - 1) % GPU_VULKAN_FRAMES));
}

// Submits what is recorded and waits for every submit: objects may be destroyed then, and every
// upload's staging range is free again. Outside a render pass (destroys: outside a frame, the
// frontend's rule).
static void gpu_vulkan_wait_idle(void) {
    gpu_vulkan_submit();
    for (i32 slot = 0; slot < GPU_VULKAN_FRAMES; slot++) gpu_vulkan_wait_slot(slot);
    for (i32 slot = 0; slot < GPU_VULKAN_FRAMES; slot++) gpu_vulkan_retire(slot);
}

// A staging range of `size` bytes (16-aligned) for an upload or a readback. When staging is full,
// what is recorded is submitted and waited for (every upload's range comes back), unless a render
// pass is open: a command buffer cannot end inside one, so that is a panic naming the budget.
static i64 gpu_vulkan_staging_alloc(i64 size, const char* label) {
    VkMemoryRequirements requirements = { (VkDeviceSize)size, 16, 1u << gpu_vulkan.staging_block.memory_type };
    i64 offset = gpu_vulkan_block_try_alloc(&gpu_vulkan.staging_block, requirements, label);
    if (offset >= 0) return offset;
    if (!gpu_vulkan.in_render_pass) gpu_vulkan_wait_idle();
    return gpu_vulkan_block_alloc(&gpu_vulkan.staging_block, requirements, label);
}

// Keeps a staging range of the current slot's uploads until that slot's submit is done.
static void gpu_vulkan_upload_pending(i64 offset) {
    i32 slot = gpu_vulkan.slot;
    if (gpu_vulkan.pending_upload_count[slot] == GPU_VULKAN_MAX_PENDING_UPLOADS) {
        if (gpu_vulkan.in_render_pass) bmf_panic("bmf_gpu: Vulkan uploads: more than GPU_VULKAN_MAX_PENDING_UPLOADS staging ranges in one frame inside a render pass");
        gpu_vulkan_wait_idle();   // the range was recorded in the submit just made: wait_idle freed its slot's others, this one waits below
        gpu_vulkan_block_free(&gpu_vulkan.staging_block, offset);
        return;
    }
    gpu_vulkan.pending_uploads[slot][gpu_vulkan.pending_upload_count[slot]++] = offset;
}

// ---------------------------------------------------------------- image layouts
// The pipeline stages and accesses of an image in `layout`: as the source of a barrier (the last
// use, `destination` 0) or as its destination (the next use).
static VkPipelineStageFlags gpu_vulkan_layout_stages(VkImageLayout layout, b32 destination, VkAccessFlags* access) {
    switch (layout) {
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
        *access = destination ? (VkAccessFlags)(VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT)
                              : (VkAccessFlags)VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        return VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
        *access = destination ? (VkAccessFlags)(VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT)
                              : (VkAccessFlags)VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        return VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
        *access = destination ? (VkAccessFlags)VK_ACCESS_TRANSFER_READ_BIT : 0u;   // reads need no availability
        return VK_PIPELINE_STAGE_TRANSFER_BIT;
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
        *access = VK_ACCESS_TRANSFER_WRITE_BIT;
        return VK_PIPELINE_STAGE_TRANSFER_BIT;
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
        *access = destination ? (VkAccessFlags)VK_ACCESS_SHADER_READ_BIT : 0u;
        return VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    case VK_IMAGE_LAYOUT_PRESENT_SRC_KHR:
        // A swapchain image (3-14). As the next use: the present, ordered by the render semaphore
        // (nothing to make visible). As the last use: the acquire semaphore's wait, which the
        // submit places at COLOR_ATTACHMENT_OUTPUT: the barrier must start there to follow it.
        *access = 0;
        return destination ? (VkPipelineStageFlags)VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT : (VkPipelineStageFlags)VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    default:   // UNDEFINED: nothing to wait for
        *access = 0;
        return VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    }
}

// Records one barrier that moves the image in texture `slot` from its tracked layout to `layout`
// (`discard`: its contents are not needed, so the old layout is UNDEFINED; the barrier still waits
// for the image's last use). A read-only layout kept as it is needs no barrier.
static void gpu_vulkan_transition(VkCommandBuffer cmd, i32 slot, VkImageLayout layout, b32 discard) {
    VkImageLayout old_layout = gpu_vulkan.image_layouts[slot];
    if (old_layout == layout && (layout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL || layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)) return;
    VkAccessFlags src_access = 0, dst_access = 0;
    VkPipelineStageFlags src_stages = gpu_vulkan_layout_stages(old_layout, 0, &src_access);
    VkPipelineStageFlags dst_stages = gpu_vulkan_layout_stages(layout, 1, &dst_access);
    // A new swapchain image (UNDEFINED) is not ours before its acquire semaphore's wait either.
    if (slot == gpu_vulkan.surface_slot && old_layout == VK_IMAGE_LAYOUT_UNDEFINED) src_stages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    b32 depth = gpu_vulkan.image_formats[slot] == gpu_vulkan.depth_format;
    VkImageMemoryBarrier barrier = {
        VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, 0, src_access, dst_access, discard ? (VkImageLayout)VK_IMAGE_LAYOUT_UNDEFINED : old_layout, layout,
        VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, gpu_vulkan.images[slot],
        { depth ? (VkImageAspectFlags)(VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT) : (VkImageAspectFlags)VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
    };
    gpu_vk.vkCmdPipelineBarrier(cmd, src_stages, dst_stages, 0, 0, 0, 0, 0, 1, &barrier);
    gpu_vulkan.image_layouts[slot] = layout;
}

// ---------------------------------------------------------------- swapchain (task 3-14)
// Destroys the swapchain and what belongs to it: the surface slot's framebuffers, the image views,
// the render and acquire semaphores (one may still hold an acquire's signal: an image acquired but
// never rendered to). The device must be idle (vkDeviceWaitIdle: present operations included).
static void gpu_vulkan_swapchain_release(void) {
    VkDevice device = gpu_vulkan.device;
    for (i32 i = 0; i < GPU_VULKAN_MAX_FRAMEBUFFERS; i++) {
        gpu_vulkan_framebuffer* framebuffer = &gpu_vulkan.framebuffers[i];
        if (framebuffer->color_slot < 0 || framebuffer->color_slot != gpu_vulkan.surface_slot) continue;
        gpu_vk.vkDestroyFramebuffer(device, framebuffer->framebuffer, 0);
        framebuffer->framebuffer = 0;
        framebuffer->color_slot = -1;
    }
    for (u32 i = 0; i < gpu_vulkan.swapchain_image_count; i++) {
        if (gpu_vulkan.swapchain_views[i]) gpu_vk.vkDestroyImageView(device, gpu_vulkan.swapchain_views[i], 0);
        if (gpu_vulkan.render_semaphores[i]) gpu_vk.vkDestroySemaphore(device, gpu_vulkan.render_semaphores[i], 0);
        gpu_vulkan.swapchain_images[i] = 0;
        gpu_vulkan.swapchain_views[i] = 0;
        gpu_vulkan.render_semaphores[i] = 0;
    }
    for (i32 k = 0; k < GPU_VULKAN_ACQUIRE_SEMAPHORES; k++) {
        if (gpu_vulkan.acquire_semaphores[k]) gpu_vk.vkDestroySemaphore(device, gpu_vulkan.acquire_semaphores[k], 0);
        gpu_vulkan.acquire_semaphores[k] = 0;
        gpu_vulkan.acquire_wait_serials[k] = 0;
    }
    if (gpu_vulkan.swapchain) gpu_vk.vkDestroySwapchainKHR(device, gpu_vulkan.swapchain, 0);
    gpu_vulkan.swapchain = 0;
    gpu_vulkan.swapchain_image_count = 0;
    gpu_vulkan.image_index = -1;
    gpu_vulkan.acquire_pending = -1;
    gpu_vulkan.surface_recorded = 0;
    gpu_vulkan.present_pending = 0;
    if (gpu_vulkan.surface_slot >= 0) {   // the surface slot only ever points at swapchain images
        gpu_vulkan.images[gpu_vulkan.surface_slot] = 0;
        gpu_vulkan.views[gpu_vulkan.surface_slot] = 0;
        gpu_vulkan.image_layouts[gpu_vulkan.surface_slot] = VK_IMAGE_LAYOUT_UNDEFINED;
    }
}

// An image acquired but not rendered to (held for the next frame, or acquired in this one): the
// next submit waits on its acquire semaphore (an empty batch is fine), so the semaphore's pending
// signal is consumed before gpu_vulkan_wait_idle and the swapchain's release destroy it (3-33).
static void gpu_vulkan_acquire_settle(void) {
    if (gpu_vulkan.acquire_pending < 0) return;
    gpu_vulkan_commands();
    gpu_vulkan.surface_recorded = 1;
}

// ---------------------------------------------------------------- the window's surface (task 3-33)
// The native window a surface is made for: the one given at init on Windows and Linux (it lives as
// long as the run); on Android the activity's current ANativeWindow, 0 between a window's destroy
// and the next one's create (bmf_platform_window_native).
static void* gpu_vulkan_native_window(void) {
#if defined(BMF_BUILD_TESTS)
    if (gpu_vulkan_test_window_gone) return 0;
#endif
#if BMF_OS_ANDROID
    return bmf_platform_window_native();
#else
    return gpu_vulkan.window;
#endif
}

static void gpu_vulkan_window_lost(void);

// Tells the platform that the GPU presents into the window itself (1), or no longer does (0: at
// shutdown). Claimed when the surface is made, so always before a swapchain connects to the
// window: Android draws a black placeholder frame through ANativeWindow_lock while no GPU
// presents, and a window that showed one refuses a swapchain (VK_ERROR_NATIVE_WINDOW_IN_USE_KHR);
// Wayland stops attaching its placeholder buffer (3-27). The claim stays while the surface is lost
// (Android: between a window's destroy and the next create), so no placeholder fills that gap;
// on Android it also hands the platform gpu_vulkan_window_lost for WINDOW_DESTROYED.
static void gpu_vulkan_window_claim(b32 claimed) {
    if (gpu_vulkan.window_claimed == claimed) return;
    gpu_vulkan.window_claimed = claimed;
#if BMF_OS_LINUX
    bmf_linux_window_gpu_presents(claimed);
#elif BMF_OS_ANDROID
    bmf_android_window_gpu_presents(claimed, claimed ? gpu_vulkan_window_lost : 0);
#endif
}

// Makes gpu_vulkan.surface for `native` (an HWND; a bmf_linux_native_window*; an ANativeWindow*)
// and claims the window. VK_SUCCESS, or the create's failure (no surface then).
static VkResult gpu_vulkan_surface_create(void* native) {
    VkResult result;
#if BMF_OS_WINDOWS
    // The exe's module: its instance registered the window class (3-14).
    VkWin32SurfaceCreateInfoKHR info = { VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR, 0, 0, (void*)GetModuleHandleW(0), native };
    result = gpu_vk.vkCreateWin32SurfaceKHR(gpu_vulkan.instance, &info, 0, &gpu_vulkan.surface);
    gpu_vulkan.hwnd = native;
#elif BMF_OS_ANDROID
    VkAndroidSurfaceCreateInfoKHR info = { VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR, 0, 0, native };
    result = gpu_vk.vkCreateAndroidSurfaceKHR(gpu_vulkan.instance, &info, 0, &gpu_vulkan.surface);
#else
    // Linux (3-27): the X11 Display* and Window, or the wl_display* and wl_surface*.
    const bmf_linux_native_window* window = (const bmf_linux_native_window*)native;
    if (window->kind == BMF_LINUX_WINDOW_KIND_WAYLAND) {
        VkWaylandSurfaceCreateInfoKHR info = { VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR, 0, 0, window->display, window->wayland_surface };
        result = gpu_vk.vkCreateWaylandSurfaceKHR(gpu_vulkan.instance, &info, 0, &gpu_vulkan.surface);
    } else {
        VkXlibSurfaceCreateInfoKHR info = { VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR, 0, 0, window->display, window->x11_window };
        result = gpu_vk.vkCreateXlibSurfaceKHR(gpu_vulkan.instance, &info, 0, &gpu_vulkan.surface);
    }
#endif
    if (result != VK_SUCCESS) {
        gpu_vulkan.surface = 0;
        return result;
    }
    gpu_vulkan.surface_creates++;
    gpu_vulkan_window_claim(1);
    return VK_SUCCESS;
}

// 1 when the surface offers `format` in SRGB_NONLINEAR.
static b32 gpu_vulkan_surface_offers(VkFormat format) {
    static VkSurfaceFormatKHR formats[GPU_VULKAN_MAX_SURFACE_FORMATS];
    u32 count = GPU_VULKAN_MAX_SURFACE_FORMATS;
    VkResult result = gpu_vk.vkGetPhysicalDeviceSurfaceFormatsKHR(gpu_vulkan.physical_device, gpu_vulkan.surface, &count, formats);
    for (u32 i = 0; result >= 0 && i < count; i++)
        if (formats[i].format == format && formats[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) return 1;
    return 0;
}

// The window went away (Android: the engine's WINDOW_DESTROYED command, before the UI thread's
// onNativeWindowDestroyed may return, android_main.c) or the surface was lost
// (VK_ERROR_SURFACE_LOST_KHR): the swapchain and the surface are released after the GPU finished
// with them. Outside a render pass; inside a frame the frontend drops the frame's later passes to
// the surface and end_frame presents nothing. The window stays claimed; the next begin_frame or
// bmf_gpu_surface_resize makes a surface again once a native window is there.
static void gpu_vulkan_window_lost(void) {
    if (!gpu_vulkan.surface) return;
    BMF_ASSERT(!gpu_vulkan.in_render_pass && "gpu_vulkan_window_lost: inside a render pass");
    gpu_vulkan_acquire_settle();
    gpu_vulkan_wait_idle();
    gpu_vulkan_check(gpu_vk.vkDeviceWaitIdle(gpu_vulkan.device), "vkDeviceWaitIdle", "surface lost");   // present operations too
    gpu_vulkan_swapchain_release();
    gpu_vk.vkDestroySurfaceKHR(gpu_vulkan.instance, gpu_vulkan.surface, 0);
    gpu_vulkan.surface = 0;
    gpu_vulkan.swapchain_stale = 1;
    gpu_vulkan.surface_losses++;
    gpu_frame_surface_lost();
    bmf_log(BMF_LOG_INFO, "vulkan: window surface released (losses %lu)", gpu_vulkan.surface_losses);   // the owner's Android lifecycle checks read it
}

// After a loss: makes the surface again when a native window is there, checks that the queue
// presents to it and that it still offers the swapchain's format, and marks the swapchain to be
// made. Returns 1 when there is a surface. A failure is warned about once until a restore works.
static b32 gpu_vulkan_surface_restore(void) {
    if (gpu_vulkan.surface) return 1;
    void* native = gpu_vulkan.surface_slot >= 0 ? gpu_vulkan_native_window() : 0;
    if (!native) return 0;
    const char* why = 0;
    VkResult result = gpu_vulkan_surface_create(native);
    if (result != VK_SUCCESS) why = "the window surface could not be made again";
    if (!why) {
        VkBool32 presents = 0;
        result = gpu_vk.vkGetPhysicalDeviceSurfaceSupportKHR(gpu_vulkan.physical_device, gpu_vulkan.queue_family, gpu_vulkan.surface, &presents);
        if (result != VK_SUCCESS || !presents) why = "the queue does not present to the new window surface";
        else if (!gpu_vulkan_surface_offers(gpu_vulkan.surface_format)) why = "the new window surface lacks the swapchain's format";
        if (why) {
            gpu_vk.vkDestroySurfaceKHR(gpu_vulkan.instance, gpu_vulkan.surface, 0);
            gpu_vulkan.surface = 0;
        }
    }
    if (why) {
        if (!gpu_vulkan.restore_warned) {
            static char message[200];
            const char* name = gpu_vulkan_result_name(result);
            bmf_fmt_buf(message, (i32)sizeof message, "%s (%s); frames are skipped until it can", why, name ? name : "VkResult");
            gpu_vulkan_warn(message);
            gpu_vulkan.restore_warned = 1;
        }
        return 0;
    }
    gpu_vulkan.restore_warned = 0;
    gpu_vulkan.swapchain_stale = 1;
    bmf_log(BMF_LOG_INFO, "vulkan: window surface made again (surfaces %lu)", gpu_vulkan.surface_creates);
    return 1;
}

// 1 when the window is minimized: frames are skipped without waiting (D3D11's IsIconic path).
// Linux (task 3-27) has no such state here (a minimized X11 window keeps its size; Wayland tells
// only from xdg_wm_base v6 on): 0, and the extent rule of gpu_vulkan_swapchain_create applies.
// Android (3-33): a hidden activity has no window, so no surface (begin_frame skips without one).
static b32 gpu_vulkan_window_minimized(void) {
#if BMF_OS_WINDOWS
    return IsIconic((HWND)gpu_vulkan.hwnd) != 0;
#else
    return 0;
#endif
}

// (Re)makes the swapchain for the frontend's surface size, from the old one (oldSwapchain), which
// is then destroyed. Returns 1 when it is ready; 0 when the window's client area (Windows reports
// it as currentExtent) differs from the frontend's size: minimized (a zero extent), or resized
// with the event not handled yet. The swapchain then stays stale and frames are skipped until it
// matches. 0 too when the surface was lost (3-33: released, made again later). Waits for the GPU
// (rare: init, resize, OUT_OF_DATE, SUBOPTIMAL); outside a render pass.
static b32 gpu_vulkan_swapchain_create(void) {
    VkSurfaceCapabilitiesKHR capabilities;
    VkResult result = gpu_vulkan_result(gpu_vk.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu_vulkan.physical_device, gpu_vulkan.surface, &capabilities),
                                        "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
    if (result == VK_ERROR_SURFACE_LOST_KHR) {
        gpu_vulkan_window_lost();
        return 0;
    }
    gpu_vulkan_check(result, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR", "surface");
#if defined(BMF_BUILD_TESTS)
    if (gpu_vulkan_test_current_transform) capabilities.currentTransform = (VkSurfaceTransformFlagBitsKHR)gpu_vulkan_test_current_transform;
#endif
    VkExtent2D extent = { (u32)gpu_vulkan.surface_width, (u32)gpu_vulkan.surface_height };
    b32 fits = capabilities.currentExtent.width == 0xFFFFFFFFu
                   ? extent.width >= capabilities.minImageExtent.width && extent.height >= capabilities.minImageExtent.height &&
                         extent.width <= capabilities.maxImageExtent.width && extent.height <= capabilities.maxImageExtent.height
                   : capabilities.currentExtent.width == extent.width && capabilities.currentExtent.height == extent.height;
    if (!fits) {
        gpu_vulkan.swapchain_stale = 1;
        return 0;
    }
    // 2 images (as D3D11's 2 buffers), 3 with MAILBOX (a queued image may be replaced), within the
    // surface's range.
    u32 image_count = gpu_vulkan.present_mode == VK_PRESENT_MODE_MAILBOX_KHR ? 3u : 2u;
    if (image_count < capabilities.minImageCount) image_count = capabilities.minImageCount;
    if (capabilities.maxImageCount && image_count > capabilities.maxImageCount) image_count = capabilities.maxImageCount;
    VkCompositeAlphaFlagBitsKHR composite = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;   // D3D11: ALPHA_MODE_IGNORE
    if (!(capabilities.supportedCompositeAlpha & composite)) composite = capabilities.supportedCompositeAlpha & (~capabilities.supportedCompositeAlpha + 1u);
    // The identity pre-transform (3-33): on a phone held against its display's natural orientation
    // (Android's currentTransform ROTATE_90/270) the compositor rotates the image, which may cost it
    // a GPU pass per frame; rendering pre-rotated in the vertex stage would save that and is left
    // until a phone shows the cost (PLAN 3-33). Android then reports SUBOPTIMAL at every present:
    // expected, so it does not make the swapchain again (a real change comes as a resize event or
    // OUT_OF_DATE). Windows and Linux report IDENTITY as currentTransform.
    VkSurfaceTransformFlagBitsKHR transform = (capabilities.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
                                                  ? (VkSurfaceTransformFlagBitsKHR)VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR
                                                  : capabilities.currentTransform;
    gpu_vulkan_acquire_settle();
    gpu_vulkan_wait_idle();
    gpu_vulkan_check(gpu_vk.vkDeviceWaitIdle(gpu_vulkan.device), "vkDeviceWaitIdle", "swapchain");   // present operations too
    if (!gpu_vulkan.window_claimed) gpu_vulkan.unclaimed_swapchains++;   // a bug: the claim comes with the surface (gpu_vulkan_window_claim)
    VkSwapchainCreateInfoKHR info = {
        VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR, 0, 0, gpu_vulkan.surface, image_count, gpu_vulkan.surface_format, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR,
        extent, 1, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (gpu_vulkan.surface_readable ? (VkImageUsageFlags)VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0u),
        VK_SHARING_MODE_EXCLUSIVE, 0, 0, transform, composite, gpu_vulkan.present_mode, 1, gpu_vulkan.swapchain,
    };
    VkSwapchainKHR swapchain = 0;
    result = gpu_vulkan_result(gpu_vk.vkCreateSwapchainKHR(gpu_vulkan.device, &info, 0, &swapchain), "vkCreateSwapchainKHR");
    if (result == VK_ERROR_SURFACE_LOST_KHR) {
        gpu_vulkan_window_lost();
        return 0;
    }
    if (result == VK_ERROR_NATIVE_WINDOW_IN_USE_KHR)
        bmf_panic("bmf_gpu: Vulkan vkCreateSwapchainKHR: VK_ERROR_NATIVE_WINDOW_IN_USE_KHR (the window is connected to another API: on Android a CPU "
                  "placeholder frame was posted before the GPU claimed the window, gpu_vulkan_window_claim)");
    gpu_vulkan_check(result, "vkCreateSwapchainKHR", "surface");
    gpu_vulkan_swapchain_release();   // the old one, retired by the create
    gpu_vulkan.swapchain = swapchain;
    gpu_vulkan.swapchain_transform = transform;
    gpu_vulkan.swapchain_suboptimal_expected = transform != capabilities.currentTransform;
    u32 count = GPU_VULKAN_MAX_SWAPCHAIN_IMAGES;
    result = gpu_vk.vkGetSwapchainImagesKHR(gpu_vulkan.device, swapchain, &count, gpu_vulkan.swapchain_images);
    gpu_vulkan_check(result, "vkGetSwapchainImagesKHR", "surface");
    if (result == VK_INCOMPLETE) bmf_panic("bmf_gpu: Vulkan swapchain has more than GPU_VULKAN_MAX_SWAPCHAIN_IMAGES (8) images");
    gpu_vulkan.swapchain_image_count = count;
    VkSemaphoreCreateInfo semaphore_info = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, 0, 0 };
    for (u32 i = 0; i < count; i++) {
        VkImageViewCreateInfo view_info = {
            VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, 0, 0, gpu_vulkan.swapchain_images[i], VK_IMAGE_VIEW_TYPE_2D, gpu_vulkan.surface_format,
            { VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY },
            { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
        };
        gpu_vulkan_check(gpu_vk.vkCreateImageView(gpu_vulkan.device, &view_info, 0, &gpu_vulkan.swapchain_views[i]), "vkCreateImageView", "surface");
        gpu_vulkan_check(gpu_vk.vkCreateSemaphore(gpu_vulkan.device, &semaphore_info, 0, &gpu_vulkan.render_semaphores[i]), "vkCreateSemaphore", "render semaphore");
        gpu_vulkan.swapchain_layouts[i] = VK_IMAGE_LAYOUT_UNDEFINED;
    }
    for (i32 k = 0; k < GPU_VULKAN_ACQUIRE_SEMAPHORES; k++)
        gpu_vulkan_check(gpu_vk.vkCreateSemaphore(gpu_vulkan.device, &semaphore_info, 0, &gpu_vulkan.acquire_semaphores[k]), "vkCreateSemaphore", "acquire semaphore");
    gpu_vulkan.acquire_next = 0;
    gpu_vulkan.swapchain_extent = extent;
    gpu_vulkan.swapchain_stale = 0;
    gpu_vulkan.swapchain_creates++;
    return 1;
}

// Acquires the next image into the surface slot (its image, view and tracked layout). Returns 0
// when there is none this frame: OUT_OF_DATE (the swapchain is made again before the next frame),
// SURFACE_LOST (3-33: swapchain and surface released, made again later) or no image within
// GPU_VULKAN_ACQUIRE_TIMEOUT_NS. SUBOPTIMAL: the image is used, and the swapchain made again after
// it (unless the identity pre-transform made it expected, 3-33).
static b32 gpu_vulkan_acquire(void) {
    i32 k = gpu_vulkan.acquire_next;
    gpu_vulkan_wait_serial(gpu_vulkan.acquire_wait_serials[k]);   // its last wait has run (normally long ago)
    u32 index = 0;
    VkResult result = gpu_vulkan_result(gpu_vk.vkAcquireNextImageKHR(gpu_vulkan.device, gpu_vulkan.swapchain, GPU_VULKAN_ACQUIRE_TIMEOUT_NS,
                                                                     gpu_vulkan.acquire_semaphores[k], 0, &index),
                                        "vkAcquireNextImageKHR");
    if (result == VK_ERROR_OUT_OF_DATE_KHR) {
        gpu_vulkan.swapchain_stale = 1;
        return 0;
    }
    if (result == VK_ERROR_SURFACE_LOST_KHR) {
        gpu_vulkan_window_lost();
        return 0;
    }
    if (result == VK_TIMEOUT || result == VK_NOT_READY) return 0;   // nothing signaled: the semaphore stays free
    gpu_vulkan_check(result, "vkAcquireNextImageKHR", "surface");
    if (result == VK_SUBOPTIMAL_KHR && gpu_vulkan.swapchain_suboptimal_expected) gpu_vulkan.suboptimal_ignored++;
    else if (result == VK_SUBOPTIMAL_KHR) gpu_vulkan.swapchain_stale = 1;
    gpu_vulkan.acquire_next = (k + 1) % GPU_VULKAN_ACQUIRE_SEMAPHORES;
    gpu_vulkan.image_index = (i32)index;
    gpu_vulkan.acquire_pending = k;
    i32 slot = gpu_vulkan.surface_slot;
    gpu_vulkan.images[slot] = gpu_vulkan.swapchain_images[index];
    gpu_vulkan.views[slot] = gpu_vulkan.swapchain_views[index];
    gpu_vulkan.image_layouts[slot] = gpu_vulkan.swapchain_layouts[index];
    return 1;
}

// After a window resize event (outside a frame). The swapchain is made at once when the window
// already has that size, else before the first frame where it has; without a surface (3-33: the
// window is gone, or the surface was lost) once a window is there again.
static void gpu_vulkan_surface_resize(i32 width, i32 height) {
    if (width == gpu_vulkan.surface_width && height == gpu_vulkan.surface_height && !gpu_vulkan.swapchain_stale) return;
    gpu_vulkan.surface_width = width;
    gpu_vulkan.surface_height = height;
    gpu_vulkan.swapchain_stale = 1;
    if (!gpu_vulkan_surface_restore()) return;
    if (!gpu_vulkan_window_minimized()) gpu_vulkan_swapchain_create();
}

// ---------------------------------------------------------------- init and shutdown
// Releases everything init created, newest first. Safe on a partly created state; leaves the
// loader DLL loaded (process lifetime).
static void gpu_vulkan_release_all(void) {
    if (gpu_vulkan.device) {
        if (gpu_vk.vkDeviceWaitIdle) gpu_vk.vkDeviceWaitIdle(gpu_vulkan.device);
        if (gpu_vk.vkDestroySwapchainKHR && gpu_vk.vkDestroySemaphore) gpu_vulkan_swapchain_release();
        VkDevice device = gpu_vulkan.device;
        for (i32 i = 0; i < GPU_VULKAN_MAX_FRAMEBUFFERS; i++)
            if (gpu_vulkan.framebuffers[i].framebuffer) gpu_vk.vkDestroyFramebuffer(device, gpu_vulkan.framebuffers[i].framebuffer, 0);
        for (i32 i = 0; i < gpu_vulkan.render_pass_count; i++) gpu_vk.vkDestroyRenderPass(device, gpu_vulkan.render_passes[i].render_pass, 0);
        for (i32 i = 0; i < BMF_GPU_MAX_TEXTURES; i++) {
            if (gpu_vulkan.views[i]) gpu_vk.vkDestroyImageView(device, gpu_vulkan.views[i], 0);
            if (gpu_vulkan.images[i]) gpu_vk.vkDestroyImage(device, gpu_vulkan.images[i], 0);
        }
        for (i32 i = 0; i < BMF_GPU_MAX_BUFFERS; i++)
            if (gpu_vulkan.buffers[i]) gpu_vk.vkDestroyBuffer(device, gpu_vulkan.buffers[i], 0);
        for (i32 i = 0; i < BMF_GPU_MAX_SAMPLERS; i++)
            if (gpu_vulkan.samplers[i]) gpu_vk.vkDestroySampler(device, gpu_vulkan.samplers[i], 0);
        for (i32 i = 0; i < BMF_GPU_MAX_PIPELINES; i++)
            if (gpu_vulkan.pipelines[i]) gpu_vk.vkDestroyPipeline(device, gpu_vulkan.pipelines[i], 0);
        for (i32 i = 0; i < BMF_GPU_MAX_SHADERS; i++) {
            if (gpu_vulkan.vertex_modules[i]) gpu_vk.vkDestroyShaderModule(device, gpu_vulkan.vertex_modules[i], 0);
            if (gpu_vulkan.fragment_modules[i]) gpu_vk.vkDestroyShaderModule(device, gpu_vulkan.fragment_modules[i], 0);
        }
        if (gpu_vulkan.descriptor_pool) gpu_vk.vkDestroyDescriptorPool(device, gpu_vulkan.descriptor_pool, 0);   // frees its sets
        if (gpu_vulkan.timing_pool) gpu_vk.vkDestroyQueryPool(device, gpu_vulkan.timing_pool, 0);
        for (i32 i = 0; i < BMF_GPU_MAX_SHADERS; i++) {
            if (gpu_vulkan.pipeline_layouts[i]) gpu_vk.vkDestroyPipelineLayout(device, gpu_vulkan.pipeline_layouts[i], 0);
            if (gpu_vulkan.set_layouts[i]) gpu_vk.vkDestroyDescriptorSetLayout(device, gpu_vulkan.set_layouts[i], 0);
        }
        for (i32 slot = 0; slot < GPU_VULKAN_FRAMES; slot++) {
            if (gpu_vulkan.fences[slot]) gpu_vk.vkDestroyFence(device, gpu_vulkan.fences[slot], 0);
            if (gpu_vulkan.command_pools[slot]) gpu_vk.vkDestroyCommandPool(device, gpu_vulkan.command_pools[slot], 0);   // frees its buffers
        }
        if (gpu_vulkan.ring_buffer) gpu_vk.vkDestroyBuffer(device, gpu_vulkan.ring_buffer, 0);
        if (gpu_vulkan.staging_buffer) gpu_vk.vkDestroyBuffer(device, gpu_vulkan.staging_buffer, 0);
        gpu_vulkan_block* blocks[3] = { &gpu_vulkan.device_block, &gpu_vulkan.ring_block, &gpu_vulkan.staging_block };
        for (i32 b = 0; b < 3; b++) {
            if (blocks[b]->mapped) gpu_vk.vkUnmapMemory(device, blocks[b]->memory);
            if (blocks[b]->memory) gpu_vk.vkFreeMemory(device, blocks[b]->memory, 0);
        }
        gpu_vk.vkDestroyDevice(device, 0);
    }
    if (gpu_vulkan.surface) gpu_vk.vkDestroySurfaceKHR(gpu_vulkan.instance, gpu_vulkan.surface, 0);   // after its swapchain
    gpu_vulkan_window_claim(0);   // the window shows its own content again (Wayland's buffer, Android's placeholder frame)
    if (gpu_vulkan.messenger) gpu_vk.vkDestroyDebugUtilsMessengerEXT(gpu_vulkan.instance, gpu_vulkan.messenger, 0);
    if (gpu_vulkan.instance) gpu_vk.vkDestroyInstance(gpu_vulkan.instance, 0);
    bmf_memset(&gpu_vulkan, 0, sizeof gpu_vulkan);
    PFN_vkGetInstanceProcAddr loader = gpu_vk.vkGetInstanceProcAddr;   // kept: the DLL stays loaded
    bmf_memset(&gpu_vk, 0, sizeof gpu_vk);
    gpu_vk.vkGetInstanceProcAddr = loader;
}

// Init failure: releases what was made and keeps the reason for bmf_gpu_unavailable_reason.
static bmf_err gpu_vulkan_init_failed(const char* what, VkResult result) {
    const char* name = gpu_vulkan_result_name(result);
    if (result == VK_SUCCESS) bmf_fmt_buf(gpu_vulkan_unavailable_text, (i32)sizeof gpu_vulkan_unavailable_text, "Vulkan: %s", what);
    else if (name) bmf_fmt_buf(gpu_vulkan_unavailable_text, (i32)sizeof gpu_vulkan_unavailable_text, "Vulkan: %s: %s", what, name);
    else bmf_fmt_buf(gpu_vulkan_unavailable_text, (i32)sizeof gpu_vulkan_unavailable_text, "Vulkan: %s: VkResult %i", what, result);
    gpu_vulkan_unavailable = gpu_vulkan_unavailable_text;
    gpu_vulkan_release_all();
    return BMF_ERR_UNSUPPORTED;
}

static PFN_vkVoidFunction gpu_vulkan_instance_proc(const char* name, const char** missing) {
    PFN_vkVoidFunction function = gpu_vk.vkGetInstanceProcAddr(gpu_vulkan.instance, name);
    if (!function && !*missing) *missing = name;
    return function;
}

static PFN_vkVoidFunction gpu_vulkan_device_proc(const char* name, const char** missing) {
    PFN_vkVoidFunction function = gpu_vk.vkGetDeviceProcAddr(gpu_vulkan.device, name);
    if (!function && !*missing) *missing = name;
    return function;
}

// Starts the backend: loader, instance, device, queue, memory blocks, command buffers. Returns
// BMF_ERR_UNSUPPORTED (nothing left created, the reason in gpu_vulkan_unavailable) when Vulkan
// cannot run here. `surface_slot` is the frontend's window texture slot, -1 headless.
static bmf_err gpu_vulkan_init(const bmf_gpu_desc* desc, i32 surface_slot) {
    gpu_vulkan_release_all();
    gpu_vulkan_unavailable = "";
    gpu_vulkan.surface_slot = -1;
    gpu_vulkan.image_index = -1;
    gpu_vulkan.acquire_pending = -1;
    gpu_vulkan.timing_slot = -1;
    i64 start = bmf_platform_time_ns();

    // The loader: System32's vulkan-1.dll only (installed with the GPU driver); nothing next to the
    // exe can stand in for it. Linux (task 3-27): the system's libvulkan.so.1 through dlopen (D-03
    // as amended by A-16). It stays loaded for the life of the process.
    // Android (3-31, 3-33): libvulkan.so, the system's loader on every device with Vulkan.
    if (!gpu_vulkan_dll) {
#if BMF_OS_WINDOWS
        static const WCHAR vulkan_name[] = { 'v', 'u', 'l', 'k', 'a', 'n', '-', '1', '.', 'd', 'l', 'l', 0 };
        gpu_vulkan_dll = (bmf_library)LoadLibraryExW(vulkan_name, 0, WIN32_LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!gpu_vulkan_dll) return gpu_vulkan_init_failed("vulkan-1.dll is not installed (the GPU driver's Vulkan loader)", VK_SUCCESS);
        gpu_vk.vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)GetProcAddress((HMODULE)gpu_vulkan_dll, "vkGetInstanceProcAddr");
#elif BMF_OS_ANDROID   // the system's loader (no .1 suffix on Android)
        gpu_vulkan_dll = bmf_platform_library_load("libvulkan.so");
        if (!gpu_vulkan_dll) return gpu_vulkan_init_failed("libvulkan.so did not load (Android's Vulkan loader)", VK_SUCCESS);
        gpu_vk.vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)bmf_platform_library_symbol(gpu_vulkan_dll, "vkGetInstanceProcAddr");
#else
        gpu_vulkan_dll = bmf_platform_library_load("libvulkan.so.1");
        if (!gpu_vulkan_dll) return gpu_vulkan_init_failed("libvulkan.so.1 is not installed (the Vulkan loader: package libvulkan1)", VK_SUCCESS);
        gpu_vk.vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr)bmf_platform_library_symbol(gpu_vulkan_dll, "vkGetInstanceProcAddr");
#endif
    }
    if (!gpu_vk.vkGetInstanceProcAddr) return gpu_vulkan_init_failed("the Vulkan loader has no vkGetInstanceProcAddr", VK_SUCCESS);
    const char* missing = 0;
    gpu_vk.vkEnumerateInstanceVersion = (PFN_vkEnumerateInstanceVersion)gpu_vulkan_instance_proc("vkEnumerateInstanceVersion", &missing);
    gpu_vk.vkEnumerateInstanceLayerProperties = (PFN_vkEnumerateInstanceLayerProperties)gpu_vulkan_instance_proc("vkEnumerateInstanceLayerProperties", &missing);
    gpu_vk.vkEnumerateInstanceExtensionProperties =
        (PFN_vkEnumerateInstanceExtensionProperties)gpu_vulkan_instance_proc("vkEnumerateInstanceExtensionProperties", &missing);
    gpu_vk.vkCreateInstance = (PFN_vkCreateInstance)gpu_vulkan_instance_proc("vkCreateInstance", &missing);
    if (missing) return gpu_vulkan_init_failed("the loader is older than Vulkan 1.1 (no vkEnumerateInstanceVersion)", VK_SUCCESS);
    u32 loader_version = 0;
    VkResult result = gpu_vk.vkEnumerateInstanceVersion(&loader_version);
    if (result != VK_SUCCESS || loader_version < (u32)VK_API_VERSION_1_1) return gpu_vulkan_init_failed("the loader is older than Vulkan 1.1", result);

    // The Khronos validation layer (A-18: optional, never required) and VK_EXT_debug_utils, which
    // the layer provides, when the caller asks for them (debug builds).
    static const char validation_layer[] = "VK_LAYER_KHRONOS_validation";
    static const char debug_utils[] = "VK_EXT_debug_utils";
    b32 validation = 0;
    if (desc->debug_layer) {
        static VkLayerProperties layers[GPU_VULKAN_MAX_LAYERS];
        u32 layer_count = GPU_VULKAN_MAX_LAYERS;
        result = gpu_vk.vkEnumerateInstanceLayerProperties(&layer_count, layers);
        for (u32 i = 0; result >= 0 && i < layer_count && !validation; i++) validation = bmf_cstr_eq(layers[i].layerName, validation_layer);
        if (validation) {
            static VkExtensionProperties extensions[GPU_VULKAN_MAX_EXTENSIONS];
            u32 extension_count = GPU_VULKAN_MAX_EXTENSIONS;
            result = gpu_vk.vkEnumerateInstanceExtensionProperties(validation_layer, &extension_count, extensions);
            b32 has_debug_utils = 0;
            for (u32 i = 0; result >= 0 && i < extension_count; i++) has_debug_utils |= bmf_cstr_eq(extensions[i].extensionName, debug_utils);
            validation = has_debug_utils;
        }
        static b32 warned;
        if (!validation && !warned) {
            warned = 1;
            gpu_vulkan_warn("validation layer requested but not installed (VK_LAYER_KHRONOS_validation from the Vulkan SDK; optional, A-18); running without it");
        }
    }
    // Surface extensions with a window (3-14): VK_KHR_surface and the window system's:
    // VK_KHR_win32_surface, which every Windows loader with a display driver has; on Linux (3-27)
    // VK_KHR_xlib_surface or VK_KHR_wayland_surface by the native window's kind
    // (bmf_linux_native_window, platform.h); on Android (3-33) VK_KHR_android_surface for the
    // activity's ANativeWindow.
    static const char surface_extension[] = "VK_KHR_surface";
#if BMF_OS_WINDOWS
    const char* window_surface_extension = "VK_KHR_win32_surface";
#elif BMF_OS_ANDROID
    const char* window_surface_extension = "VK_KHR_android_surface";
#else
    const bmf_linux_native_window* native = (const bmf_linux_native_window*)desc->window;
    const char* window_surface_extension = native && native->kind == BMF_LINUX_WINDOW_KIND_WAYLAND ? "VK_KHR_wayland_surface" : "VK_KHR_xlib_surface";
    if (native && native->kind != BMF_LINUX_WINDOW_KIND_X11 && native->kind != BMF_LINUX_WINDOW_KIND_WAYLAND)
        return gpu_vulkan_init_failed("the window is neither X11 nor Wayland (bmf_linux_native_window.kind)", VK_ERROR_EXTENSION_NOT_PRESENT);
#endif
    if (desc->window) {
        static VkExtensionProperties extensions[GPU_VULKAN_MAX_EXTENSIONS];
        u32 extension_count = GPU_VULKAN_MAX_EXTENSIONS;
        result = gpu_vk.vkEnumerateInstanceExtensionProperties(0, &extension_count, extensions);
        b32 has_surface = 0, has_window_surface = 0;
        for (u32 i = 0; result >= 0 && i < extension_count; i++) {
            has_surface |= bmf_cstr_eq(extensions[i].extensionName, surface_extension);
            has_window_surface |= bmf_cstr_eq(extensions[i].extensionName, window_surface_extension);
        }
        if (!has_surface || !has_window_surface) {
            char why[128];
            bmf_fmt_buf(why, (i32)sizeof why, "the loader has no VK_KHR_surface or %s (no window surface)", window_surface_extension);
            return gpu_vulkan_init_failed(why, VK_ERROR_EXTENSION_NOT_PRESENT);
        }
    }
    const char* layer_names[1] = { validation_layer };
    const char* extension_names[3];
    u32 extension_count = 0;
    if (validation) extension_names[extension_count++] = debug_utils;
    if (desc->window) {
        extension_names[extension_count++] = surface_extension;
        extension_names[extension_count++] = window_surface_extension;
    }
    VkApplicationInfo application = { VK_STRUCTURE_TYPE_APPLICATION_INFO, 0, "bmf", 1, "bmf", 1, VK_API_VERSION_1_1 };
    VkDebugUtilsMessengerCreateInfoEXT messenger_info = {
        VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT, 0, 0,
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
        VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
        gpu_vulkan_debug_callback, 0,
    };
    VkInstanceCreateInfo instance_info = {
        VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, validation ? &messenger_info : 0, 0, &application,
        validation ? 1u : 0u, layer_names, extension_count, extension_names,
    };
    result = gpu_vk.vkCreateInstance(&instance_info, 0, &gpu_vulkan.instance);
    if (result != VK_SUCCESS) return gpu_vulkan_init_failed("vkCreateInstance", result);
    gpu_vk.vkDestroyInstance = (PFN_vkDestroyInstance)gpu_vulkan_instance_proc("vkDestroyInstance", &missing);
    gpu_vk.vkEnumeratePhysicalDevices = (PFN_vkEnumeratePhysicalDevices)gpu_vulkan_instance_proc("vkEnumeratePhysicalDevices", &missing);
    gpu_vk.vkGetPhysicalDeviceProperties = (PFN_vkGetPhysicalDeviceProperties)gpu_vulkan_instance_proc("vkGetPhysicalDeviceProperties", &missing);
    gpu_vk.vkGetPhysicalDeviceQueueFamilyProperties =
        (PFN_vkGetPhysicalDeviceQueueFamilyProperties)gpu_vulkan_instance_proc("vkGetPhysicalDeviceQueueFamilyProperties", &missing);
    gpu_vk.vkGetPhysicalDeviceMemoryProperties =
        (PFN_vkGetPhysicalDeviceMemoryProperties)gpu_vulkan_instance_proc("vkGetPhysicalDeviceMemoryProperties", &missing);
    gpu_vk.vkGetPhysicalDeviceFormatProperties =
        (PFN_vkGetPhysicalDeviceFormatProperties)gpu_vulkan_instance_proc("vkGetPhysicalDeviceFormatProperties", &missing);
    gpu_vk.vkCreateDevice = (PFN_vkCreateDevice)gpu_vulkan_instance_proc("vkCreateDevice", &missing);
    gpu_vk.vkGetDeviceProcAddr = (PFN_vkGetDeviceProcAddr)gpu_vulkan_instance_proc("vkGetDeviceProcAddr", &missing);
    gpu_vk.vkEnumerateDeviceExtensionProperties =
        (PFN_vkEnumerateDeviceExtensionProperties)gpu_vulkan_instance_proc("vkEnumerateDeviceExtensionProperties", &missing);
    if (desc->window) {
        gpu_vk.vkDestroySurfaceKHR = (PFN_vkDestroySurfaceKHR)gpu_vulkan_instance_proc("vkDestroySurfaceKHR", &missing);
        gpu_vk.vkGetPhysicalDeviceSurfaceSupportKHR =
            (PFN_vkGetPhysicalDeviceSurfaceSupportKHR)gpu_vulkan_instance_proc("vkGetPhysicalDeviceSurfaceSupportKHR", &missing);
        gpu_vk.vkGetPhysicalDeviceSurfaceCapabilitiesKHR =
            (PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR)gpu_vulkan_instance_proc("vkGetPhysicalDeviceSurfaceCapabilitiesKHR", &missing);
        gpu_vk.vkGetPhysicalDeviceSurfaceFormatsKHR =
            (PFN_vkGetPhysicalDeviceSurfaceFormatsKHR)gpu_vulkan_instance_proc("vkGetPhysicalDeviceSurfaceFormatsKHR", &missing);
        gpu_vk.vkGetPhysicalDeviceSurfacePresentModesKHR =
            (PFN_vkGetPhysicalDeviceSurfacePresentModesKHR)gpu_vulkan_instance_proc("vkGetPhysicalDeviceSurfacePresentModesKHR", &missing);
#if BMF_OS_WINDOWS
        gpu_vk.vkCreateWin32SurfaceKHR = (PFN_vkCreateWin32SurfaceKHR)gpu_vulkan_instance_proc("vkCreateWin32SurfaceKHR", &missing);
#elif BMF_OS_ANDROID
        gpu_vk.vkCreateAndroidSurfaceKHR = (PFN_vkCreateAndroidSurfaceKHR)gpu_vulkan_instance_proc("vkCreateAndroidSurfaceKHR", &missing);
#else
        if (native->kind == BMF_LINUX_WINDOW_KIND_WAYLAND)
            gpu_vk.vkCreateWaylandSurfaceKHR = (PFN_vkCreateWaylandSurfaceKHR)gpu_vulkan_instance_proc("vkCreateWaylandSurfaceKHR", &missing);
        else
            gpu_vk.vkCreateXlibSurfaceKHR = (PFN_vkCreateXlibSurfaceKHR)gpu_vulkan_instance_proc("vkCreateXlibSurfaceKHR", &missing);
#endif
    }
    if (validation) {
        gpu_vk.vkCreateDebugUtilsMessengerEXT = (PFN_vkCreateDebugUtilsMessengerEXT)gpu_vulkan_instance_proc("vkCreateDebugUtilsMessengerEXT", &missing);
        gpu_vk.vkDestroyDebugUtilsMessengerEXT = (PFN_vkDestroyDebugUtilsMessengerEXT)gpu_vulkan_instance_proc("vkDestroyDebugUtilsMessengerEXT", &missing);
        gpu_vk.vkSetDebugUtilsObjectNameEXT = (PFN_vkSetDebugUtilsObjectNameEXT)gpu_vulkan_instance_proc("vkSetDebugUtilsObjectNameEXT", &missing);
    }
    if (missing) return gpu_vulkan_init_failed(missing, VK_ERROR_INCOMPATIBLE_DRIVER);
    if (validation) {
        result = gpu_vk.vkCreateDebugUtilsMessengerEXT(gpu_vulkan.instance, &messenger_info, 0, &gpu_vulkan.messenger);
        if (result != VK_SUCCESS) return gpu_vulkan_init_failed("vkCreateDebugUtilsMessengerEXT", result);
        gpu_vulkan.validation = 1;
    }
    // The window's surface (3-14; gpu_vulkan_surface_create claims the window, 3-33).
    gpu_vulkan.window = desc->window;
    if (desc->window) {
        result = gpu_vulkan_surface_create(desc->window);
        if (result != VK_SUCCESS) return gpu_vulkan_init_failed("the window surface (vkCreate*SurfaceKHR)", result);
    }
    i64 instance_done = bmf_platform_time_ns();

    // The device: Vulkan 1.1 with a graphics queue (graphics queues also copy); bmf_gpu_desc.software
    // prefers a CPU device, else the best hardware kind. Ties keep the loader's order. With a
    // window (3-14) the queue must present to its surface and the device have VK_KHR_swapchain.
    static const char swapchain_extension[] = "VK_KHR_swapchain";
    VkPhysicalDevice physical_devices[GPU_VULKAN_MAX_PHYSICAL_DEVICES];
    u32 physical_device_count = GPU_VULKAN_MAX_PHYSICAL_DEVICES;
    result = gpu_vk.vkEnumeratePhysicalDevices(gpu_vulkan.instance, &physical_device_count, physical_devices);
    if (result < 0) return gpu_vulkan_init_failed("vkEnumeratePhysicalDevices", result);
    i32 best_score = 0;
    for (u32 d = 0; d < physical_device_count; d++) {
        VkPhysicalDeviceProperties properties;
        gpu_vk.vkGetPhysicalDeviceProperties(physical_devices[d], &properties);
        if (properties.apiVersion < (u32)VK_API_VERSION_1_1) continue;
        VkQueueFamilyProperties families[GPU_VULKAN_MAX_QUEUE_FAMILIES];
        u32 family_count = GPU_VULKAN_MAX_QUEUE_FAMILIES;
        gpu_vk.vkGetPhysicalDeviceQueueFamilyProperties(physical_devices[d], &family_count, families);
        i32 family = -1;
        for (u32 f = 0; f < family_count && family < 0; f++) {
            if (!(families[f].queueFlags & VK_QUEUE_GRAPHICS_BIT) || families[f].queueCount == 0) continue;
            VkBool32 presents = 1;
            if (gpu_vulkan.surface && gpu_vk.vkGetPhysicalDeviceSurfaceSupportKHR(physical_devices[d], f, gpu_vulkan.surface, &presents) != VK_SUCCESS) presents = 0;
            if (presents) family = (i32)f;
        }
        if (family < 0) continue;
        if (gpu_vulkan.surface) {
            static VkExtensionProperties device_extensions[GPU_VULKAN_MAX_EXTENSIONS];
            u32 device_extension_count = GPU_VULKAN_MAX_EXTENSIONS;
            VkResult listed = gpu_vk.vkEnumerateDeviceExtensionProperties(physical_devices[d], 0, &device_extension_count, device_extensions);
            b32 has_swapchain = 0;
            for (u32 e = 0; listed >= 0 && e < device_extension_count; e++) has_swapchain |= bmf_cstr_eq(device_extensions[e].extensionName, swapchain_extension);
            if (!has_swapchain) continue;
        }
        static const i32 hardware_first[5] = { 2, 4, 5, 3, 1 };   // by VkPhysicalDeviceType: other, integrated, discrete, virtual, cpu
        static const i32 software_first[5] = { 1, 3, 4, 2, 5 };
        i32 type = properties.deviceType <= VK_PHYSICAL_DEVICE_TYPE_CPU ? (i32)properties.deviceType : 0;
        i32 score = desc->software ? software_first[type] : hardware_first[type];
        if (score <= best_score) continue;
        best_score = score;
        gpu_vulkan.physical_device = physical_devices[d];
        gpu_vulkan.properties = properties;
        gpu_vulkan.queue_family = (u32)family;
    }
    if (!gpu_vulkan.physical_device)
        return gpu_vulkan_init_failed(gpu_vulkan.surface ? "no Vulkan 1.1 device with a graphics queue that presents to the window (VK_KHR_swapchain)"
                                                         : "no Vulkan 1.1 device with a graphics queue",
                                      VK_SUCCESS);
    // gpu.h's portable limits (3-12): uniform bindings at 256-byte offsets, up to 64 KiB each.
    if (gpu_vulkan.properties.limits.minUniformBufferOffsetAlignment > BMF_GPU_UNIFORM_OFFSET_ALIGNMENT)
        return gpu_vulkan_init_failed("minUniformBufferOffsetAlignment is above gpu.h's 256-byte uniform offsets", VK_SUCCESS);
    if (gpu_vulkan.properties.limits.maxUniformBufferRange < (u32)BMF_GPU_MAX_UNIFORM_BUFFER_SIZE)
        return gpu_vulkan_init_failed("maxUniformBufferRange is below gpu.h's 64 KiB uniform bindings", VK_SUCCESS);
    gpu_vulkan.software = gpu_vulkan.properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU;
    bmf_memcpy(gpu_vulkan.adapter_name, gpu_vulkan.properties.deviceName, VK_MAX_PHYSICAL_DEVICE_NAME_SIZE);
    gpu_vulkan.adapter_name[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE - 1] = 0;
    gpu_vk.vkGetPhysicalDeviceMemoryProperties(gpu_vulkan.physical_device, &gpu_vulkan.memory_properties);

    // Formats: every color format of gpu.h sampled and rendered to; a depth-stencil format.
    static const VkFormat color_formats[4] = { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8_UNORM };
    for (i32 f = 0; f < 4; f++) {
        VkFormatProperties format;
        gpu_vk.vkGetPhysicalDeviceFormatProperties(gpu_vulkan.physical_device, color_formats[f], &format);
        VkFormatFeatureFlags needed = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT;
        if ((format.optimalTilingFeatures & needed) != needed) return gpu_vulkan_init_failed("a color format cannot be sampled and rendered to", VK_ERROR_FORMAT_NOT_SUPPORTED);
    }
    VkFormatProperties depth_format;
    gpu_vk.vkGetPhysicalDeviceFormatProperties(gpu_vulkan.physical_device, VK_FORMAT_D24_UNORM_S8_UINT, &depth_format);
    gpu_vulkan.depth_format = VK_FORMAT_D24_UNORM_S8_UINT;
    if (!(depth_format.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) {
        gpu_vk.vkGetPhysicalDeviceFormatProperties(gpu_vulkan.physical_device, VK_FORMAT_D32_SFLOAT_S8_UINT, &depth_format);
        gpu_vulkan.depth_format = VK_FORMAT_D32_SFLOAT_S8_UINT;
        if (!(depth_format.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT))
            return gpu_vulkan_init_failed("no depth-stencil format (D24_UNORM_S8_UINT, D32_SFLOAT_S8_UINT)", VK_ERROR_FORMAT_NOT_SUPPORTED);
    }
    // The window (3-14): gpu.h's surface format BGRA8_UNORM in the sRGB color space, as D3D11's
    // back buffer (shaders write display values; no encode on write); the present mode by vsync.
    // Android's surfaces offer no BGRA (3-33): R8G8B8A8_UNORM there, which the frontend then
    // reports as bmf_gpu_surface_format (gpu.c), so pipelines for the surface are made for it.
    if (gpu_vulkan.surface) {
        b32 bgra = gpu_vulkan_surface_offers(VK_FORMAT_B8G8R8A8_UNORM);
        b32 rgba = gpu_vulkan_surface_offers(VK_FORMAT_R8G8B8A8_UNORM);
#if defined(BMF_BUILD_TESTS)
        if (gpu_vulkan_test_prefer_rgba && rgba) bgra = 0;
#endif
        if (!bgra && !rgba)
            return gpu_vulkan_init_failed("the window surface has neither B8G8R8A8_UNORM nor R8G8B8A8_UNORM in SRGB_NONLINEAR", VK_ERROR_FORMAT_NOT_SUPPORTED);
        gpu_vulkan.surface_format = bgra ? VK_FORMAT_B8G8R8A8_UNORM : VK_FORMAT_R8G8B8A8_UNORM;
        VkPresentModeKHR modes[GPU_VULKAN_MAX_PRESENT_MODES];
        u32 mode_count = GPU_VULKAN_MAX_PRESENT_MODES;
        result = gpu_vk.vkGetPhysicalDeviceSurfacePresentModesKHR(gpu_vulkan.physical_device, gpu_vulkan.surface, &mode_count, modes);
        b32 has_mailbox = 0, has_immediate = 0;
        for (u32 i = 0; result >= 0 && i < mode_count; i++) {
            has_mailbox |= modes[i] == VK_PRESENT_MODE_MAILBOX_KHR;
            has_immediate |= modes[i] == VK_PRESENT_MODE_IMMEDIATE_KHR;
        }
        // FIFO is always there. Without vsync: MAILBOX (no tearing, newest image), else IMMEDIATE
        // (D3D11's tearing present).
        gpu_vulkan.present_mode = desc->vsync || (!has_mailbox && !has_immediate) ? (VkPresentModeKHR)VK_PRESENT_MODE_FIFO_KHR
                                : has_mailbox                                    ? (VkPresentModeKHR)VK_PRESENT_MODE_MAILBOX_KHR
                                                                                 : (VkPresentModeKHR)VK_PRESENT_MODE_IMMEDIATE_KHR;
        // Readable swapchain images (task 3-27): TRANSFER_SRC when the surface offers it, so `shot`
        // of a windowed run reads the frame it presents (bmf_gpu_surface_readable).
        VkSurfaceCapabilitiesKHR capabilities;
        result = gpu_vk.vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu_vulkan.physical_device, gpu_vulkan.surface, &capabilities);
        gpu_vulkan.surface_readable = result == VK_SUCCESS && (capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
        gpu_vulkan.surface_slot = surface_slot;
        gpu_vulkan.surface_width = desc->surface_width;
        gpu_vulkan.surface_height = desc->surface_height;
        gpu_vulkan.swapchain_stale = 1;
    }

    f32 priority = 1.0f;
    VkDeviceQueueCreateInfo queue_info = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, 0, 0, gpu_vulkan.queue_family, 1, &priority };
    const char* device_extension_names[1] = { swapchain_extension };
    VkDeviceCreateInfo device_info = {
        VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, 0, 0, 1, &queue_info, 0, 0, gpu_vulkan.surface ? 1u : 0u, device_extension_names, 0,
    };
    result = gpu_vk.vkCreateDevice(gpu_vulkan.physical_device, &device_info, 0, &gpu_vulkan.device);
    if (result != VK_SUCCESS) return gpu_vulkan_init_failed("vkCreateDevice", result);
    gpu_vk.vkDestroyDevice = (PFN_vkDestroyDevice)gpu_vulkan_device_proc("vkDestroyDevice", &missing);
    gpu_vk.vkGetDeviceQueue = (PFN_vkGetDeviceQueue)gpu_vulkan_device_proc("vkGetDeviceQueue", &missing);
    gpu_vk.vkDeviceWaitIdle = (PFN_vkDeviceWaitIdle)gpu_vulkan_device_proc("vkDeviceWaitIdle", &missing);
    gpu_vk.vkAllocateMemory = (PFN_vkAllocateMemory)gpu_vulkan_device_proc("vkAllocateMemory", &missing);
    gpu_vk.vkFreeMemory = (PFN_vkFreeMemory)gpu_vulkan_device_proc("vkFreeMemory", &missing);
    gpu_vk.vkMapMemory = (PFN_vkMapMemory)gpu_vulkan_device_proc("vkMapMemory", &missing);
    gpu_vk.vkUnmapMemory = (PFN_vkUnmapMemory)gpu_vulkan_device_proc("vkUnmapMemory", &missing);
    gpu_vk.vkCreateImage = (PFN_vkCreateImage)gpu_vulkan_device_proc("vkCreateImage", &missing);
    gpu_vk.vkDestroyImage = (PFN_vkDestroyImage)gpu_vulkan_device_proc("vkDestroyImage", &missing);
    gpu_vk.vkGetImageMemoryRequirements = (PFN_vkGetImageMemoryRequirements)gpu_vulkan_device_proc("vkGetImageMemoryRequirements", &missing);
    gpu_vk.vkBindImageMemory = (PFN_vkBindImageMemory)gpu_vulkan_device_proc("vkBindImageMemory", &missing);
    gpu_vk.vkCreateImageView = (PFN_vkCreateImageView)gpu_vulkan_device_proc("vkCreateImageView", &missing);
    gpu_vk.vkDestroyImageView = (PFN_vkDestroyImageView)gpu_vulkan_device_proc("vkDestroyImageView", &missing);
    gpu_vk.vkCreateBuffer = (PFN_vkCreateBuffer)gpu_vulkan_device_proc("vkCreateBuffer", &missing);
    gpu_vk.vkDestroyBuffer = (PFN_vkDestroyBuffer)gpu_vulkan_device_proc("vkDestroyBuffer", &missing);
    gpu_vk.vkGetBufferMemoryRequirements = (PFN_vkGetBufferMemoryRequirements)gpu_vulkan_device_proc("vkGetBufferMemoryRequirements", &missing);
    gpu_vk.vkBindBufferMemory = (PFN_vkBindBufferMemory)gpu_vulkan_device_proc("vkBindBufferMemory", &missing);
    gpu_vk.vkCreateCommandPool = (PFN_vkCreateCommandPool)gpu_vulkan_device_proc("vkCreateCommandPool", &missing);
    gpu_vk.vkDestroyCommandPool = (PFN_vkDestroyCommandPool)gpu_vulkan_device_proc("vkDestroyCommandPool", &missing);
    gpu_vk.vkResetCommandPool = (PFN_vkResetCommandPool)gpu_vulkan_device_proc("vkResetCommandPool", &missing);
    gpu_vk.vkAllocateCommandBuffers = (PFN_vkAllocateCommandBuffers)gpu_vulkan_device_proc("vkAllocateCommandBuffers", &missing);
    gpu_vk.vkBeginCommandBuffer = (PFN_vkBeginCommandBuffer)gpu_vulkan_device_proc("vkBeginCommandBuffer", &missing);
    gpu_vk.vkEndCommandBuffer = (PFN_vkEndCommandBuffer)gpu_vulkan_device_proc("vkEndCommandBuffer", &missing);
    gpu_vk.vkCreateFence = (PFN_vkCreateFence)gpu_vulkan_device_proc("vkCreateFence", &missing);
    gpu_vk.vkDestroyFence = (PFN_vkDestroyFence)gpu_vulkan_device_proc("vkDestroyFence", &missing);
    gpu_vk.vkResetFences = (PFN_vkResetFences)gpu_vulkan_device_proc("vkResetFences", &missing);
    gpu_vk.vkWaitForFences = (PFN_vkWaitForFences)gpu_vulkan_device_proc("vkWaitForFences", &missing);
    gpu_vk.vkQueueSubmit = (PFN_vkQueueSubmit)gpu_vulkan_device_proc("vkQueueSubmit", &missing);
    gpu_vk.vkCreateRenderPass = (PFN_vkCreateRenderPass)gpu_vulkan_device_proc("vkCreateRenderPass", &missing);
    gpu_vk.vkDestroyRenderPass = (PFN_vkDestroyRenderPass)gpu_vulkan_device_proc("vkDestroyRenderPass", &missing);
    gpu_vk.vkCreateFramebuffer = (PFN_vkCreateFramebuffer)gpu_vulkan_device_proc("vkCreateFramebuffer", &missing);
    gpu_vk.vkDestroyFramebuffer = (PFN_vkDestroyFramebuffer)gpu_vulkan_device_proc("vkDestroyFramebuffer", &missing);
    gpu_vk.vkCmdBeginRenderPass = (PFN_vkCmdBeginRenderPass)gpu_vulkan_device_proc("vkCmdBeginRenderPass", &missing);
    gpu_vk.vkCmdEndRenderPass = (PFN_vkCmdEndRenderPass)gpu_vulkan_device_proc("vkCmdEndRenderPass", &missing);
    gpu_vk.vkCmdPipelineBarrier = (PFN_vkCmdPipelineBarrier)gpu_vulkan_device_proc("vkCmdPipelineBarrier", &missing);
    gpu_vk.vkCmdCopyImageToBuffer = (PFN_vkCmdCopyImageToBuffer)gpu_vulkan_device_proc("vkCmdCopyImageToBuffer", &missing);
    gpu_vk.vkCmdCopyBuffer = (PFN_vkCmdCopyBuffer)gpu_vulkan_device_proc("vkCmdCopyBuffer", &missing);
    gpu_vk.vkCmdCopyBufferToImage = (PFN_vkCmdCopyBufferToImage)gpu_vulkan_device_proc("vkCmdCopyBufferToImage", &missing);
    gpu_vk.vkCmdFillBuffer = (PFN_vkCmdFillBuffer)gpu_vulkan_device_proc("vkCmdFillBuffer", &missing);
    gpu_vk.vkCreateSampler = (PFN_vkCreateSampler)gpu_vulkan_device_proc("vkCreateSampler", &missing);
    gpu_vk.vkDestroySampler = (PFN_vkDestroySampler)gpu_vulkan_device_proc("vkDestroySampler", &missing);
    gpu_vk.vkCreateDescriptorSetLayout = (PFN_vkCreateDescriptorSetLayout)gpu_vulkan_device_proc("vkCreateDescriptorSetLayout", &missing);
    gpu_vk.vkDestroyDescriptorSetLayout = (PFN_vkDestroyDescriptorSetLayout)gpu_vulkan_device_proc("vkDestroyDescriptorSetLayout", &missing);
    gpu_vk.vkCreateDescriptorPool = (PFN_vkCreateDescriptorPool)gpu_vulkan_device_proc("vkCreateDescriptorPool", &missing);
    gpu_vk.vkDestroyDescriptorPool = (PFN_vkDestroyDescriptorPool)gpu_vulkan_device_proc("vkDestroyDescriptorPool", &missing);
    gpu_vk.vkAllocateDescriptorSets = (PFN_vkAllocateDescriptorSets)gpu_vulkan_device_proc("vkAllocateDescriptorSets", &missing);
    gpu_vk.vkFreeDescriptorSets = (PFN_vkFreeDescriptorSets)gpu_vulkan_device_proc("vkFreeDescriptorSets", &missing);
    gpu_vk.vkUpdateDescriptorSets = (PFN_vkUpdateDescriptorSets)gpu_vulkan_device_proc("vkUpdateDescriptorSets", &missing);
    gpu_vk.vkCreatePipelineLayout = (PFN_vkCreatePipelineLayout)gpu_vulkan_device_proc("vkCreatePipelineLayout", &missing);
    gpu_vk.vkDestroyPipelineLayout = (PFN_vkDestroyPipelineLayout)gpu_vulkan_device_proc("vkDestroyPipelineLayout", &missing);
    gpu_vk.vkCreateEvent = (PFN_vkCreateEvent)gpu_vulkan_device_proc("vkCreateEvent", &missing);
    gpu_vk.vkDestroyEvent = (PFN_vkDestroyEvent)gpu_vulkan_device_proc("vkDestroyEvent", &missing);
    gpu_vk.vkSetEvent = (PFN_vkSetEvent)gpu_vulkan_device_proc("vkSetEvent", &missing);
    gpu_vk.vkCmdWaitEvents = (PFN_vkCmdWaitEvents)gpu_vulkan_device_proc("vkCmdWaitEvents", &missing);
    gpu_vk.vkCreateShaderModule = (PFN_vkCreateShaderModule)gpu_vulkan_device_proc("vkCreateShaderModule", &missing);
    gpu_vk.vkDestroyShaderModule = (PFN_vkDestroyShaderModule)gpu_vulkan_device_proc("vkDestroyShaderModule", &missing);
    gpu_vk.vkCreateGraphicsPipelines = (PFN_vkCreateGraphicsPipelines)gpu_vulkan_device_proc("vkCreateGraphicsPipelines", &missing);
    gpu_vk.vkDestroyPipeline = (PFN_vkDestroyPipeline)gpu_vulkan_device_proc("vkDestroyPipeline", &missing);
    gpu_vk.vkCmdBindPipeline = (PFN_vkCmdBindPipeline)gpu_vulkan_device_proc("vkCmdBindPipeline", &missing);
    gpu_vk.vkCmdBindDescriptorSets = (PFN_vkCmdBindDescriptorSets)gpu_vulkan_device_proc("vkCmdBindDescriptorSets", &missing);
    gpu_vk.vkCmdBindVertexBuffers = (PFN_vkCmdBindVertexBuffers)gpu_vulkan_device_proc("vkCmdBindVertexBuffers", &missing);
    gpu_vk.vkCmdDraw = (PFN_vkCmdDraw)gpu_vulkan_device_proc("vkCmdDraw", &missing);
    gpu_vk.vkCmdSetViewport = (PFN_vkCmdSetViewport)gpu_vulkan_device_proc("vkCmdSetViewport", &missing);
    gpu_vk.vkCmdSetScissor = (PFN_vkCmdSetScissor)gpu_vulkan_device_proc("vkCmdSetScissor", &missing);
    gpu_vk.vkCreateSemaphore = (PFN_vkCreateSemaphore)gpu_vulkan_device_proc("vkCreateSemaphore", &missing);   // task 3-14
    gpu_vk.vkDestroySemaphore = (PFN_vkDestroySemaphore)gpu_vulkan_device_proc("vkDestroySemaphore", &missing);
    gpu_vk.vkCreateQueryPool = (PFN_vkCreateQueryPool)gpu_vulkan_device_proc("vkCreateQueryPool", &missing);   // task 3-15
    gpu_vk.vkDestroyQueryPool = (PFN_vkDestroyQueryPool)gpu_vulkan_device_proc("vkDestroyQueryPool", &missing);
    gpu_vk.vkCmdResetQueryPool = (PFN_vkCmdResetQueryPool)gpu_vulkan_device_proc("vkCmdResetQueryPool", &missing);
    gpu_vk.vkCmdWriteTimestamp = (PFN_vkCmdWriteTimestamp)gpu_vulkan_device_proc("vkCmdWriteTimestamp", &missing);
    gpu_vk.vkGetQueryPoolResults = (PFN_vkGetQueryPoolResults)gpu_vulkan_device_proc("vkGetQueryPoolResults", &missing);
    gpu_vk.vkGetFenceStatus = (PFN_vkGetFenceStatus)gpu_vulkan_device_proc("vkGetFenceStatus", &missing);
    if (gpu_vulkan.surface) {
        gpu_vk.vkCreateSwapchainKHR = (PFN_vkCreateSwapchainKHR)gpu_vulkan_device_proc("vkCreateSwapchainKHR", &missing);
        gpu_vk.vkDestroySwapchainKHR = (PFN_vkDestroySwapchainKHR)gpu_vulkan_device_proc("vkDestroySwapchainKHR", &missing);
        gpu_vk.vkGetSwapchainImagesKHR = (PFN_vkGetSwapchainImagesKHR)gpu_vulkan_device_proc("vkGetSwapchainImagesKHR", &missing);
        gpu_vk.vkAcquireNextImageKHR = (PFN_vkAcquireNextImageKHR)gpu_vulkan_device_proc("vkAcquireNextImageKHR", &missing);
        gpu_vk.vkQueuePresentKHR = (PFN_vkQueuePresentKHR)gpu_vulkan_device_proc("vkQueuePresentKHR", &missing);
    }
    if (missing) {
        if (!gpu_vk.vkDestroyDevice) gpu_vulkan.device = 0;   // cannot even destroy it: leave it to the process exit
        return gpu_vulkan_init_failed(missing, VK_ERROR_INCOMPATIBLE_DRIVER);
    }
    gpu_vk.vkGetDeviceQueue(gpu_vulkan.device, gpu_vulkan.queue_family, 0, &gpu_vulkan.queue);
    i64 device_done = bmf_platform_time_ns();

    // Memory blocks. The device-local block's type must suit every image and buffer that will
    // live in it: probe a color image, a depth image and a buffer for their type bits.
    u32 device_type_bits = ~0u;
    VkImageCreateInfo probe_image = {
        VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, 0, 0, VK_IMAGE_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, { 16, 16, 1 }, 1, 1, VK_SAMPLE_COUNT_1_BIT,
        VK_IMAGE_TILING_OPTIMAL,
        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        VK_SHARING_MODE_EXCLUSIVE, 0, 0, VK_IMAGE_LAYOUT_UNDEFINED,
    };
    for (i32 p = 0; p < 2; p++) {
        if (p == 1) {
            probe_image.format = gpu_vulkan.depth_format;
            probe_image.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
        }
        VkImage image = 0;
        result = gpu_vk.vkCreateImage(gpu_vulkan.device, &probe_image, 0, &image);
        if (result != VK_SUCCESS) return gpu_vulkan_init_failed("vkCreateImage (memory type probe)", result);
        VkMemoryRequirements requirements;
        gpu_vk.vkGetImageMemoryRequirements(gpu_vulkan.device, image, &requirements);
        gpu_vk.vkDestroyImage(gpu_vulkan.device, image, 0);
        device_type_bits &= requirements.memoryTypeBits;
    }
    VkBufferCreateInfo buffer_info = {
        VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, 0, 0, 65536,
        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_SHARING_MODE_EXCLUSIVE, 0, 0,
    };
    VkBuffer probe_buffer = 0;
    result = gpu_vk.vkCreateBuffer(gpu_vulkan.device, &buffer_info, 0, &probe_buffer);
    if (result != VK_SUCCESS) return gpu_vulkan_init_failed("vkCreateBuffer (memory type probe)", result);
    VkMemoryRequirements requirements;
    gpu_vk.vkGetBufferMemoryRequirements(gpu_vulkan.device, probe_buffer, &requirements);
    gpu_vk.vkDestroyBuffer(gpu_vulkan.device, probe_buffer, 0);
    device_type_bits &= requirements.memoryTypeBits;
    // Images and buffers share the block: bufferImageGranularity apart, so every allocation is aligned to it.
    result = gpu_vulkan_block_create(&gpu_vulkan.device_block, "device-local", GPU_VULKAN_DEVICE_BLOCK_SIZE,
                                     (i64)gpu_vulkan.properties.limits.bufferImageGranularity, device_type_bits, 0, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
    if (result != VK_SUCCESS) return gpu_vulkan_init_failed("the device-local block (64 MiB)", result);

    // The ring and the staging block are one buffer each over the whole block.
    for (i32 b = 0; b < 2; b++) {
        b32 ring = b == 0;
        buffer_info.size = (VkDeviceSize)(ring ? GPU_VULKAN_RING_BLOCK_SIZE : GPU_VULKAN_STAGING_BLOCK_SIZE);
        buffer_info.usage = ring ? (VkBufferUsageFlags)(VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT)
                                 : (VkBufferUsageFlags)(VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
        VkBuffer* buffer = ring ? &gpu_vulkan.ring_buffer : &gpu_vulkan.staging_buffer;
        gpu_vulkan_block* block = ring ? &gpu_vulkan.ring_block : &gpu_vulkan.staging_block;
        result = gpu_vk.vkCreateBuffer(gpu_vulkan.device, &buffer_info, 0, buffer);
        if (result != VK_SUCCESS) return gpu_vulkan_init_failed(ring ? "vkCreateBuffer (ring)" : "vkCreateBuffer (staging)", result);
        gpu_vk.vkGetBufferMemoryRequirements(gpu_vulkan.device, *buffer, &requirements);
        // Ring: written by the CPU and read by the GPU every frame (device-local if the CPU can see
        // it); staging: read back by the CPU (cached memory reads fastest).
        result = gpu_vulkan_block_create(block, ring ? "ring" : "staging", (i64)buffer_info.size, 16, requirements.memoryTypeBits,
                                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                                         ring ? (VkMemoryPropertyFlags)VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT : (VkMemoryPropertyFlags)VK_MEMORY_PROPERTY_HOST_CACHED_BIT, 1);
        if (result != VK_SUCCESS) return gpu_vulkan_init_failed(ring ? "the ring block (16 MiB, host-visible coherent)" : "the staging block (16 MiB, host-visible coherent)", result);
        result = gpu_vk.vkBindBufferMemory(gpu_vulkan.device, *buffer, block->memory, 0);
        if (result != VK_SUCCESS) return gpu_vulkan_init_failed("vkBindBufferMemory", result);
    }

    // Command pools (transient: reset as a whole every use), one buffer each, fences.
    for (i32 slot = 0; slot < GPU_VULKAN_FRAMES; slot++) {
        VkCommandPoolCreateInfo pool_info = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, 0, VK_COMMAND_POOL_CREATE_TRANSIENT_BIT, gpu_vulkan.queue_family };
        result = gpu_vk.vkCreateCommandPool(gpu_vulkan.device, &pool_info, 0, &gpu_vulkan.command_pools[slot]);
        if (result != VK_SUCCESS) return gpu_vulkan_init_failed("vkCreateCommandPool", result);
        // Two primary buffers: the frame's commands and its uploads (3-12), reset together with the pool.
        VkCommandBufferAllocateInfo allocate = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, 0, gpu_vulkan.command_pools[slot], VK_COMMAND_BUFFER_LEVEL_PRIMARY, 2 };
        VkCommandBuffer buffers[2] = { 0, 0 };
        result = gpu_vk.vkAllocateCommandBuffers(gpu_vulkan.device, &allocate, buffers);
        if (result != VK_SUCCESS) return gpu_vulkan_init_failed("vkAllocateCommandBuffers", result);
        gpu_vulkan.command_buffers[slot] = buffers[0];
        gpu_vulkan.upload_buffers[slot] = buffers[1];
        VkFenceCreateInfo fence_info = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, 0, 0 };
        result = gpu_vk.vkCreateFence(gpu_vulkan.device, &fence_info, 0, &gpu_vulkan.fences[slot]);
        if (result != VK_SUCCESS) return gpu_vulkan_init_failed("vkCreateFence", result);
    }
    // Bind sets (3-12): one pool of BMF_GPU_MAX_BINDSETS sets, each with room for every slot of a
    // bind set (4 uniform buffers, 8 sampled images, 4 samplers); sets are freed one by one.
    VkDescriptorPoolSize pool_sizes[3] = {
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, BMF_GPU_MAX_BINDSETS * BMF_GPU_MAX_BIND_UNIFORMS },
        { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, BMF_GPU_MAX_BINDSETS * BMF_GPU_MAX_BIND_TEXTURES },
        { VK_DESCRIPTOR_TYPE_SAMPLER, BMF_GPU_MAX_BINDSETS * BMF_GPU_MAX_BIND_SAMPLERS },
    };
    VkDescriptorPoolCreateInfo pool_info = {
        VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, 0, VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT, BMF_GPU_MAX_BINDSETS, 3, pool_sizes,
    };
    result = gpu_vk.vkCreateDescriptorPool(gpu_vulkan.device, &pool_info, 0, &gpu_vulkan.descriptor_pool);
    if (result != VK_SUCCESS) return gpu_vulkan_init_failed("vkCreateDescriptorPool", result);
    for (i32 i = 0; i < GPU_VULKAN_MAX_FRAMEBUFFERS; i++) gpu_vulkan.framebuffers[i].color_slot = -1;
    gpu_vulkan.pass_color_slot = -1;
    i64 memory_done = bmf_platform_time_ns();
    gpu_vulkan.instance_ns = instance_done - start;
    gpu_vulkan.device_ns = device_done - instance_done;
    gpu_vulkan.memory_ns = memory_done - device_done;
    if (gpu_vulkan.surface) {
        gpu_vulkan.image_formats[surface_slot] = gpu_vulkan.surface_format;
        if (!gpu_vulkan_window_minimized()) gpu_vulkan_swapchain_create();   // else (or at another size) before the first frame that can show it
        gpu_vulkan.swapchain_ns = bmf_platform_time_ns() - memory_done;
    }

    const VkPhysicalDeviceProperties* p = &gpu_vulkan.properties;
    static const char* const present_modes[4] = { "immediate", "mailbox", "fifo", "fifo_relaxed" };
    bmf_log(BMF_LOG_INFO, "vulkan: '%s' (%s, Vulkan %u.%u.%u, driver 0x%x), instance %li us, device %li us, memory %li us; memory types: device-local %u, ring %u, staging %u; validation layer %s; %s, swapchain %li us",
            gpu_vulkan.adapter_name, gpu_vulkan.software ? "cpu" : "hardware", p->apiVersion >> 22, (p->apiVersion >> 12) & 0x3FFu, p->apiVersion & 0xFFFu,
            p->driverVersion, gpu_vulkan.instance_ns / 1000, gpu_vulkan.device_ns / 1000, gpu_vulkan.memory_ns / 1000, gpu_vulkan.device_block.memory_type,
            gpu_vulkan.ring_block.memory_type, gpu_vulkan.staging_block.memory_type, gpu_vulkan.validation ? "on" : "off",
            !gpu_vulkan.surface ? "headless" : gpu_vulkan.present_mode < 4 ? present_modes[gpu_vulkan.present_mode] : "present mode ?",
            gpu_vulkan.swapchain_ns / 1000);
    return BMF_OK;
}

static void gpu_vulkan_shutdown(void) {
    gpu_vulkan_wait_idle();
    if (gpu_vulkan.surface_slot >= 0)   // windowed runs: the swapchain's life in one line (3-33: the owner's Android checks read it)
        bmf_log(BMF_LOG_INFO, "vulkan: shutdown: %lu presents, %lu skipped frames, %lu swapchains, %lu surfaces, %lu surface losses, %lu expected SUBOPTIMAL",
                gpu_vulkan.presents, gpu_vulkan.skipped_frames, gpu_vulkan.swapchain_creates, gpu_vulkan.surface_creates, gpu_vulkan.surface_losses,
                gpu_vulkan.suboptimal_ignored);
    gpu_vulkan_release_all();
}

// ---------------------------------------------------------------- textures
static VkFormat gpu_vulkan_format(bmf_gpu_format format) {
    switch (format) {
    case BMF_GPU_FORMAT_RGBA8_UNORM: return VK_FORMAT_R8G8B8A8_UNORM;
    case BMF_GPU_FORMAT_RGBA8_UNORM_SRGB: return VK_FORMAT_R8G8B8A8_SRGB;   // sampling decodes, rendering encodes
    case BMF_GPU_FORMAT_BGRA8_UNORM: return VK_FORMAT_B8G8R8A8_UNORM;
    case BMF_GPU_FORMAT_R8_UNORM: return VK_FORMAT_R8_UNORM;
    case BMF_GPU_FORMAT_DEPTH24_STENCIL8: return gpu_vulkan.depth_format;
    case BMF_GPU_FORMAT_NONE:
    case BMF_GPU_FORMAT_COUNT: break;
    }
    return VK_FORMAT_UNDEFINED;
}

// Copies `desc->data` into the image (task 3-12): bands of rows of at most
// GPU_VULKAN_UPLOAD_BAND_BYTES through staging ranges, recorded as uploads (in front of the
// frame's commands). The image moves to TRANSFER_DST_OPTIMAL first (its old contents discarded).
static void gpu_vulkan_texture_upload(i32 slot, const bmf_gpu_texture_desc* desc) {
    i64 row_bytes = (i64)desc->width * (desc->format == BMF_GPU_FORMAT_R8_UNORM ? 1 : 4);
    i32 band_rows = (i32)(GPU_VULKAN_UPLOAD_BAND_BYTES / row_bytes);   // >= 128: a row is at most 8192 x 4 bytes
    for (i32 row = 0; row < desc->height; row += band_rows) {
        i32 rows = desc->height - row < band_rows ? desc->height - row : band_rows;
        i64 bytes = rows * row_bytes;
        i64 offset = gpu_vulkan_staging_alloc(bytes, desc->label);   // first: it may submit (staging full)
        bmf_memcpy(gpu_vulkan.staging_block.mapped + offset, (const u8*)desc->data + row * row_bytes, bytes);
        VkCommandBuffer cmd = gpu_vulkan_upload_commands();
        gpu_vulkan_transition(cmd, slot, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, row == 0);
        VkBufferImageCopy region = {
            (VkDeviceSize)offset, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { 0, row, 0 }, { (u32)desc->width, (u32)rows, 1 },
        };
        gpu_vk.vkCmdCopyBufferToImage(cmd, gpu_vulkan.staging_buffer, gpu_vulkan.images[slot], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        gpu_vulkan_upload_pending(offset);
    }
}

// Creates the image, its memory in the device-local block and its view. Usage: SAMPLED also
// allows uploads (TRANSFER_DST), RENDER_TARGET is a color or depth attachment, COPY_SRC allows
// readback. Initial data is uploaded (3-12); a SAMPLED texture then rests in
// SHADER_READ_ONLY_OPTIMAL (with or without data), any other starts UNDEFINED or stays in
// TRANSFER_DST_OPTIMAL after its upload.
static void gpu_vulkan_texture_create(i32 slot, const bmf_gpu_texture_desc* desc) {
    b32 depth = desc->format == BMF_GPU_FORMAT_DEPTH24_STENCIL8;
    VkImageUsageFlags usage = 0;
    if (desc->usage & BMF_GPU_TEXTURE_SAMPLED) usage |= VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (desc->usage & BMF_GPU_TEXTURE_RENDER_TARGET) usage |= depth ? (VkImageUsageFlags)VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : (VkImageUsageFlags)VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (desc->usage & BMF_GPU_TEXTURE_COPY_SRC) usage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    VkFormat format = gpu_vulkan_format(desc->format);
    VkImageCreateInfo image_info = {
        VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, 0, 0, VK_IMAGE_TYPE_2D, format, { (u32)desc->width, (u32)desc->height, 1 }, 1, 1, VK_SAMPLE_COUNT_1_BIT,
        VK_IMAGE_TILING_OPTIMAL, usage, VK_SHARING_MODE_EXCLUSIVE, 0, 0, VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VkImage image = 0;
    gpu_vulkan_check(gpu_vk.vkCreateImage(gpu_vulkan.device, &image_info, 0, &image), "vkCreateImage", desc->label);
    VkMemoryRequirements requirements;
    gpu_vk.vkGetImageMemoryRequirements(gpu_vulkan.device, image, &requirements);
    i64 offset = gpu_vulkan_block_alloc(&gpu_vulkan.device_block, requirements, desc->label);
    gpu_vulkan_check(gpu_vk.vkBindImageMemory(gpu_vulkan.device, image, gpu_vulkan.device_block.memory, (VkDeviceSize)offset), "vkBindImageMemory", desc->label);
    VkImageViewCreateInfo view_info = {
        VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, 0, 0, image, VK_IMAGE_VIEW_TYPE_2D, format,
        { VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY, VK_COMPONENT_SWIZZLE_IDENTITY },
        { depth ? (VkImageAspectFlags)VK_IMAGE_ASPECT_DEPTH_BIT : (VkImageAspectFlags)VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 },
    };
    VkImageView view = 0;
    gpu_vulkan_check(gpu_vk.vkCreateImageView(gpu_vulkan.device, &view_info, 0, &view), "vkCreateImageView", desc->label);
    gpu_vulkan_name(VK_OBJECT_TYPE_IMAGE, image, desc->label);
    gpu_vulkan_name(VK_OBJECT_TYPE_IMAGE_VIEW, view, desc->label);
    gpu_vulkan.images[slot] = image;
    gpu_vulkan.views[slot] = view;
    gpu_vulkan.image_offsets[slot] = offset;
    gpu_vulkan.image_formats[slot] = format;
    gpu_vulkan.image_layouts[slot] = VK_IMAGE_LAYOUT_UNDEFINED;
    gpu_vulkan.image_sampled[slot] = (desc->usage & BMF_GPU_TEXTURE_SAMPLED) != 0;
    if (desc->data) gpu_vulkan_texture_upload(slot, desc);
    if (gpu_vulkan.image_sampled[slot]) gpu_vulkan_transition(gpu_vulkan_upload_commands(), slot, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, !desc->data);
}

// Waits until the GPU is done with everything (destroys are rare and outside frames), then drops
// the texture's framebuffers, its view, image and memory.
static void gpu_vulkan_texture_destroy(i32 slot) {
    gpu_vulkan_wait_idle();
    VkDevice device = gpu_vulkan.device;
    for (i32 i = 0; i < GPU_VULKAN_MAX_FRAMEBUFFERS; i++) {
        gpu_vulkan_framebuffer* framebuffer = &gpu_vulkan.framebuffers[i];
        if (framebuffer->color_slot < 0 || (framebuffer->color_slot != slot && framebuffer->depth_slot != slot)) continue;
        gpu_vk.vkDestroyFramebuffer(device, framebuffer->framebuffer, 0);
        framebuffer->framebuffer = 0;
        framebuffer->color_slot = -1;
    }
    gpu_vk.vkDestroyImageView(device, gpu_vulkan.views[slot], 0);
    gpu_vk.vkDestroyImage(device, gpu_vulkan.images[slot], 0);
    gpu_vulkan_block_free(&gpu_vulkan.device_block, gpu_vulkan.image_offsets[slot]);
    gpu_vulkan.views[slot] = 0;
    gpu_vulkan.images[slot] = 0;
    gpu_vulkan.image_offsets[slot] = 0;
    gpu_vulkan.image_formats[slot] = VK_FORMAT_UNDEFINED;
    gpu_vulkan.image_layouts[slot] = VK_IMAGE_LAYOUT_UNDEFINED;
    gpu_vulkan.image_sampled[slot] = 0;
}

// ---------------------------------------------------------------- buffers (task 3-12)
static inline i32 gpu_vulkan_handle_slot(u32 id) { return (i32)(id >> BMF_HANDLE_GENERATION_BITS); }   // gpu.c's gpu_handle_slot

// Copies `size` bytes of `data` to `offset` in a default buffer as uploads, in staging bands of at
// most GPU_VULKAN_UPLOAD_BAND_BYTES.
static void gpu_vulkan_buffer_upload(i32 slot, i64 offset, const u8* data, i64 size, const char* label) {
    for (i64 done = 0; done < size; done += GPU_VULKAN_UPLOAD_BAND_BYTES) {
        i64 bytes = size - done < GPU_VULKAN_UPLOAD_BAND_BYTES ? size - done : GPU_VULKAN_UPLOAD_BAND_BYTES;
        i64 staging = gpu_vulkan_staging_alloc(bytes, label);
        bmf_memcpy(gpu_vulkan.staging_block.mapped + staging, data + done, bytes);
        VkBufferCopy region = { (VkDeviceSize)staging, (VkDeviceSize)(offset + done), (VkDeviceSize)bytes };
        gpu_vk.vkCmdCopyBuffer(gpu_vulkan_upload_commands(), gpu_vulkan.staging_buffer, gpu_vulkan.buffers[slot], 1, &region);
        gpu_vulkan_upload_pending(staging);
    }
}

// Dynamic buffers: two regions in the ring (the contents start as `data` in both, else
// undefined). Default buffers: a VkBuffer in the device-local block, filled with `data` or zeros
// (gpu.h) by uploads.
static void gpu_vulkan_buffer_create(i32 slot, const bmf_gpu_buffer_desc* desc) {
    if (desc->dynamic) {
        i64 region_size = ((i64)desc->size + GPU_VULKAN_RING_ALIGNMENT - 1) / GPU_VULKAN_RING_ALIGNMENT * GPU_VULKAN_RING_ALIGNMENT;
        VkMemoryRequirements requirements = { (VkDeviceSize)(2 * region_size), GPU_VULKAN_RING_ALIGNMENT, 1u << gpu_vulkan.ring_block.memory_type };
        i64 offset = gpu_vulkan_block_alloc(&gpu_vulkan.ring_block, requirements, desc->label);
        gpu_vulkan.buffer_offsets[slot] = offset;
        gpu_vulkan.buffer_region_sizes[slot] = region_size;
        gpu_vulkan.buffer_dynamic[slot] = 1;
        gpu_vulkan.buffer_regions[slot] = 0;
        if (desc->data) {
            bmf_memcpy(gpu_vulkan.ring_block.mapped + offset, desc->data, desc->size);
            bmf_memcpy(gpu_vulkan.ring_block.mapped + offset + region_size, desc->data, desc->size);
        }
        return;
    }
    VkBufferUsageFlags usage = desc->usage == BMF_GPU_BUFFER_UNIFORM ? (VkBufferUsageFlags)VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT : (VkBufferUsageFlags)VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    VkBufferCreateInfo info = {
        VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, 0, 0, (VkDeviceSize)desc->size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        VK_SHARING_MODE_EXCLUSIVE, 0, 0,
    };
    VkBuffer buffer = 0;
    gpu_vulkan_check(gpu_vk.vkCreateBuffer(gpu_vulkan.device, &info, 0, &buffer), "vkCreateBuffer", desc->label);
    VkMemoryRequirements requirements;
    gpu_vk.vkGetBufferMemoryRequirements(gpu_vulkan.device, buffer, &requirements);
    i64 offset = gpu_vulkan_block_alloc(&gpu_vulkan.device_block, requirements, desc->label);
    gpu_vulkan_check(gpu_vk.vkBindBufferMemory(gpu_vulkan.device, buffer, gpu_vulkan.device_block.memory, (VkDeviceSize)offset), "vkBindBufferMemory", desc->label);
    gpu_vulkan_name(VK_OBJECT_TYPE_BUFFER, buffer, desc->label);
    gpu_vulkan.buffers[slot] = buffer;
    gpu_vulkan.buffer_offsets[slot] = offset;
    gpu_vulkan.buffer_region_sizes[slot] = 0;
    gpu_vulkan.buffer_dynamic[slot] = 0;
    gpu_vulkan.buffer_regions[slot] = 0;
    if (desc->data) gpu_vulkan_buffer_upload(slot, 0, (const u8*)desc->data, desc->size, desc->label);
    else gpu_vk.vkCmdFillBuffer(gpu_vulkan_upload_commands(), buffer, 0, (VkDeviceSize)desc->size, 0);
}

// Waits until the GPU is done with everything (destroys are rare and outside frames), then frees
// the buffer and its memory.
static void gpu_vulkan_buffer_destroy(i32 slot) {
    gpu_vulkan_wait_idle();
    if (gpu_vulkan.buffer_dynamic[slot]) {
        gpu_vulkan_block_free(&gpu_vulkan.ring_block, gpu_vulkan.buffer_offsets[slot]);
    } else {
        gpu_vk.vkDestroyBuffer(gpu_vulkan.device, gpu_vulkan.buffers[slot], 0);
        gpu_vulkan_block_free(&gpu_vulkan.device_block, gpu_vulkan.buffer_offsets[slot]);
    }
    gpu_vulkan.buffers[slot] = 0;
    gpu_vulkan.buffer_offsets[slot] = 0;
    gpu_vulkan.buffer_region_sizes[slot] = 0;
    gpu_vulkan.buffer_dynamic[slot] = 0;
    gpu_vulkan.buffer_regions[slot] = 0;
}

// The ring offset of a dynamic buffer's current region.
static inline i64 gpu_vulkan_region_offset(i32 slot) {
    return gpu_vulkan.buffer_offsets[slot] + gpu_vulkan.buffer_regions[slot] * gpu_vulkan.buffer_region_sizes[slot];
}

// `first_in_period`: no earlier write to this buffer since the last end_frame. Dynamic: the first
// write moves to the other region (D3D11's DISCARD; see the header for why the end of the period
// before last is the serial to wait for), later ones append (NO_OVERWRITE); a memcpy into mapped
// coherent memory, visible to the next submit. Default: an upload (in front of the frame's
// commands, so the write lands before every draw of the frame; gpu.h's write-period rule).
static void gpu_vulkan_buffer_write(i32 slot, i32 offset, const void* data, i32 size, b32 first_in_period) {
    if (gpu_vulkan.buffer_dynamic[slot]) {
        if (first_in_period) {
            gpu_vulkan.buffer_regions[slot] ^= 1;
            gpu_vulkan_wait_serial(gpu_vulkan.period_end_serials[0]);
            gpu_vulkan.ring_flips++;
        }
        bmf_memcpy(gpu_vulkan.ring_block.mapped + gpu_vulkan_region_offset(slot) + offset, data, size);
        return;
    }
    gpu_vulkan_buffer_upload(slot, offset, (const u8*)data, size, "buffer write");
}

// ---------------------------------------------------------------- samplers (task 3-12)
// gpu.h's samplers: point or linear for minification and magnification (one mip level, so the mip
// mode does not matter), clamp to edge or repeat on every axis, no anisotropy or compare.
static void gpu_vulkan_sampler_create(i32 slot, const bmf_gpu_sampler_desc* desc) {
    VkFilter filter = desc->filter == BMF_GPU_FILTER_LINEAR ? (VkFilter)VK_FILTER_LINEAR : (VkFilter)VK_FILTER_NEAREST;
    VkSamplerAddressMode address = desc->address == BMF_GPU_ADDRESS_REPEAT ? (VkSamplerAddressMode)VK_SAMPLER_ADDRESS_MODE_REPEAT
                                                                           : (VkSamplerAddressMode)VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSamplerCreateInfo info = {
        VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, 0, 0, filter, filter, VK_SAMPLER_MIPMAP_MODE_NEAREST, address, address, address,
        0.0f, 0, 1.0f, 0, VK_COMPARE_OP_NEVER, 0.0f, VK_LOD_CLAMP_NONE, VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK, 0,
    };
    gpu_vulkan_check(gpu_vk.vkCreateSampler(gpu_vulkan.device, &info, 0, &gpu_vulkan.samplers[slot]), "vkCreateSampler", desc->label);
    gpu_vulkan_name(VK_OBJECT_TYPE_SAMPLER, gpu_vulkan.samplers[slot], desc->label);
}

static void gpu_vulkan_sampler_destroy(i32 slot) {
    gpu_vulkan_wait_idle();
    gpu_vk.vkDestroySampler(gpu_vulkan.device, gpu_vulkan.samplers[slot], 0);
    gpu_vulkan.samplers[slot] = 0;
}

// ---------------------------------------------------------------- shaders and bind sets (task 3-12)
// The generated SPIR-V of a shader id (out/gen/shaders_vulkan.h; tests copy theirs in). An id
// without modules is a panic naming the object (like D3D11's missing bytecode).
static const gpu_vulkan_shader_code* gpu_vulkan_shader(i32 shader, const char* label) {
    const gpu_vulkan_shader_code* code = &gpu_vulkan_shader_codes[shader];
    if (!code->vertex_words || !code->fragment_words) {
        static char message[200];
        bmf_fmt_buf(message, (i32)sizeof message, "bmf_gpu: shader id %i has no SPIR-V modules (Vulkan; '%s')", shader, label ? label : "(no label)");
        bmf_panic(message);
    }
    return code;
}

// Descriptor set 0's layout of a shader and the pipeline layout around it, made on first use from
// the generated per-stage bindings: uniform(N) at binding N (UNIFORM_BUFFER_DYNAMIC: dynamic
// buffers bind a region of the ring by a dynamic offset), texture2d(N) at
// GPU_VULKAN_TEXTURE_BINDING_BASE + N (SAMPLED_IMAGE), sampler(N) at GPU_VULKAN_SAMPLER_BINDING_BASE
// + N (SAMPLER); each visible to the stages that read it. Kept until shutdown (at most 64 shaders).
static void gpu_vulkan_shader_layout(i32 shader, const char* label) {
    if (gpu_vulkan.set_layouts[shader]) return;
    const gpu_vulkan_shader_code* code = gpu_vulkan_shader(shader, label);
    VkDescriptorSetLayoutBinding bindings[BMF_GPU_MAX_BIND_UNIFORMS + BMF_GPU_MAX_BIND_TEXTURES + BMF_GPU_MAX_BIND_SAMPLERS];
    u32 count = 0, vertex_bindings = 0, fragment_bindings = 0;
    for (i32 kind = 0; kind < 3; kind++) {
        i32 slots = kind == 0 ? BMF_GPU_MAX_BIND_UNIFORMS : kind == 1 ? BMF_GPU_MAX_BIND_TEXTURES : BMF_GPU_MAX_BIND_SAMPLERS;
        u32 vertex_mask = kind == 0 ? code->vertex_uniform_mask : kind == 1 ? code->vertex_texture_mask : code->vertex_sampler_mask;
        u32 fragment_mask = kind == 0 ? code->fragment_uniform_mask : kind == 1 ? code->fragment_texture_mask : code->fragment_sampler_mask;
        u32 base = kind == 0 ? 0u : kind == 1 ? (u32)GPU_VULKAN_TEXTURE_BINDING_BASE : (u32)GPU_VULKAN_SAMPLER_BINDING_BASE;
        VkDescriptorType type = kind == 0 ? (VkDescriptorType)VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC
                              : kind == 1 ? (VkDescriptorType)VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : (VkDescriptorType)VK_DESCRIPTOR_TYPE_SAMPLER;
        for (i32 i = 0; i < slots; i++) {
            VkShaderStageFlags stages = ((vertex_mask >> i) & 1u ? (VkShaderStageFlags)VK_SHADER_STAGE_VERTEX_BIT : 0u) |
                                        ((fragment_mask >> i) & 1u ? (VkShaderStageFlags)VK_SHADER_STAGE_FRAGMENT_BIT : 0u);
            if (!stages) continue;
            u32 binding = base + (u32)i;
            bindings[count++] = (VkDescriptorSetLayoutBinding){ binding, type, 1, stages, 0 };
            if (stages & VK_SHADER_STAGE_VERTEX_BIT) vertex_bindings |= 1u << binding;
            if (stages & VK_SHADER_STAGE_FRAGMENT_BIT) fragment_bindings |= 1u << binding;
        }
    }
#if BMF_DEBUG
    // The layout must be the modules' own bindings (their OpDecorate %id Binding N), before the
    // driver sees it: a mismatch is undefined behavior there (crashes without the validation layer).
    u32 decorated[2] = { 0, 0 };
    for (i32 stage = 0; stage < 2; stage++) {
        const u32* words = stage == 0 ? code->vertex_words : code->fragment_words;
        i32 word_count = stage == 0 ? code->vertex_word_count : code->fragment_word_count;
        for (i32 at = 5; at < word_count;) {
            u32 op = words[at] & 0xFFFFu, n = words[at] >> 16;
            if (n == 0) break;
            if (op == 71 && n == 4 && words[at + 2] == 33) decorated[stage] |= 1u << words[at + 3];
            at += (i32)n;
        }
    }
    BMF_ASSERT(decorated[0] == vertex_bindings && decorated[1] == fragment_bindings &&
               "gpu_vulkan_shader_layout: the set layout's bindings differ from the SPIR-V modules' Binding decorations");
#endif
    VkDescriptorSetLayoutCreateInfo set_info = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, 0, 0, count, bindings };
    gpu_vulkan_check(gpu_vk.vkCreateDescriptorSetLayout(gpu_vulkan.device, &set_info, 0, &gpu_vulkan.set_layouts[shader]), "vkCreateDescriptorSetLayout", code->name);
    VkPipelineLayoutCreateInfo layout_info = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, 0, 0, 1, &gpu_vulkan.set_layouts[shader], 0, 0 };
    gpu_vulkan_check(gpu_vk.vkCreatePipelineLayout(gpu_vulkan.device, &layout_info, 0, &gpu_vulkan.pipeline_layouts[shader]), "vkCreatePipelineLayout", code->name);
    gpu_vulkan_name(VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT, gpu_vulkan.set_layouts[shader], code->name);
    gpu_vulkan_name(VK_OBJECT_TYPE_PIPELINE_LAYOUT, gpu_vulkan.pipeline_layouts[shader], code->name);
    gpu_vulkan.set_layout_vertex_bindings[shader] = vertex_bindings;
    gpu_vulkan.set_layout_fragment_bindings[shader] = fragment_bindings;
}

// Debug check for the frontend (gpu.c bmf_gpu_bindset_create, like D3D11's): the shader has SPIR-V
// and the bind set fills exactly the slots its stages read (generated metadata, gpu.h rule).
static inline b32 gpu_vulkan_bindset_fits_shader(const bmf_gpu_bindset_desc* desc) {
    const gpu_vulkan_shader_code* code = &gpu_vulkan_shader_codes[desc->shader];
    if (!code->vertex_words) return 0;
    u32 uniform_mask = 0, texture_mask = 0, sampler_mask = 0;
    for (i32 i = 0; i < BMF_GPU_MAX_BIND_UNIFORMS; i++) if (desc->uniforms[i].buffer.id != 0) uniform_mask |= 1u << i;
    for (i32 i = 0; i < BMF_GPU_MAX_BIND_TEXTURES; i++) if (desc->textures[i].id != 0) texture_mask |= 1u << i;
    for (i32 i = 0; i < BMF_GPU_MAX_BIND_SAMPLERS; i++) if (desc->samplers[i].id != 0) sampler_mask |= 1u << i;
    return uniform_mask == (code->vertex_uniform_mask | code->fragment_uniform_mask) && texture_mask == (code->vertex_texture_mask | code->fragment_texture_mask) &&
           sampler_mask == (code->vertex_sampler_mask | code->fragment_sampler_mask);
}

// A descriptor set from the pool, written once: uniform bindings name the buffer (dynamic ones the
// ring buffer, at the binding's offset inside a region: the draw adds the current region as a
// dynamic offset), textures their view in SHADER_READ_ONLY_OPTIMAL (where SAMPLED textures rest),
// samplers their sampler.
static void gpu_vulkan_bindset_create(i32 slot, const bmf_gpu_bindset_desc* desc) {
    gpu_vulkan_shader_layout(desc->shader, desc->label);
    VkDescriptorSetAllocateInfo allocate = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, 0, gpu_vulkan.descriptor_pool, 1, &gpu_vulkan.set_layouts[desc->shader] };
    VkDescriptorSet set = 0;
    gpu_vulkan_check(gpu_vk.vkAllocateDescriptorSets(gpu_vulkan.device, &allocate, &set), "vkAllocateDescriptorSets", desc->label);
    gpu_vulkan_name(VK_OBJECT_TYPE_DESCRIPTOR_SET, set, desc->label);
    VkWriteDescriptorSet writes[BMF_GPU_MAX_BIND_UNIFORMS + BMF_GPU_MAX_BIND_TEXTURES + BMF_GPU_MAX_BIND_SAMPLERS];
    VkDescriptorBufferInfo buffer_infos[BMF_GPU_MAX_BIND_UNIFORMS];
    VkDescriptorImageInfo image_infos[BMF_GPU_MAX_BIND_TEXTURES + BMF_GPU_MAX_BIND_SAMPLERS];
    u32 write_count = 0, bindings = 0;
    i32 image_count = 0;
    for (i32 i = 0; i < BMF_GPU_MAX_BIND_UNIFORMS; i++) {
        gpu_vulkan.bindset_uniform_buffers[slot][i] = -1;
        if (desc->uniforms[i].buffer.id == 0) continue;
        i32 buffer = gpu_vulkan_handle_slot(desc->uniforms[i].buffer.id);
        b32 dynamic = gpu_vulkan.buffer_dynamic[buffer];
        buffer_infos[i] = (VkDescriptorBufferInfo){ dynamic ? gpu_vulkan.ring_buffer : gpu_vulkan.buffers[buffer], (VkDeviceSize)desc->uniforms[i].offset,
                                                    (VkDeviceSize)desc->uniforms[i].size };
        writes[write_count++] = (VkWriteDescriptorSet){ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, 0, set, (u32)i, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
                                                        0, &buffer_infos[i], 0 };
        gpu_vulkan.bindset_uniform_buffers[slot][i] = buffer;
        bindings |= 1u << i;
    }
    for (i32 i = 0; i < BMF_GPU_MAX_BIND_TEXTURES; i++) {
        gpu_vulkan.bindset_texture_slots[slot][i] = desc->textures[i].id ? gpu_vulkan_handle_slot(desc->textures[i].id) : -1;
        if (desc->textures[i].id == 0) continue;
        u32 binding = (u32)GPU_VULKAN_TEXTURE_BINDING_BASE + (u32)i;
        image_infos[image_count] = (VkDescriptorImageInfo){ 0, gpu_vulkan.views[gpu_vulkan_handle_slot(desc->textures[i].id)], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        writes[write_count++] = (VkWriteDescriptorSet){ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, 0, set, binding, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                                                        &image_infos[image_count++], 0, 0 };
        bindings |= 1u << binding;
    }
    for (i32 i = 0; i < BMF_GPU_MAX_BIND_SAMPLERS; i++) {
        if (desc->samplers[i].id == 0) continue;
        u32 binding = (u32)GPU_VULKAN_SAMPLER_BINDING_BASE + (u32)i;
        image_infos[image_count] = (VkDescriptorImageInfo){ gpu_vulkan.samplers[gpu_vulkan_handle_slot(desc->samplers[i].id)], 0, VK_IMAGE_LAYOUT_UNDEFINED };
        writes[write_count++] = (VkWriteDescriptorSet){ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, 0, set, binding, 0, 1, VK_DESCRIPTOR_TYPE_SAMPLER,
                                                        &image_infos[image_count++], 0, 0 };
        bindings |= 1u << binding;
    }
    if (write_count) gpu_vk.vkUpdateDescriptorSets(gpu_vulkan.device, write_count, writes, 0, 0);
    gpu_vulkan.descriptor_sets[slot] = set;
    gpu_vulkan.bindset_shaders[slot] = desc->shader;
    gpu_vulkan.bindset_bindings[slot] = bindings;
}

// Waits until the GPU is done with everything (the set may be bound by the frame in flight), then
// returns the set to the pool.
static void gpu_vulkan_bindset_destroy(i32 slot) {
    gpu_vulkan_wait_idle();
    gpu_vulkan_check(gpu_vk.vkFreeDescriptorSets(gpu_vulkan.device, gpu_vulkan.descriptor_pool, 1, &gpu_vulkan.descriptor_sets[slot]), "vkFreeDescriptorSets",
                     "bind set");
    gpu_vulkan.descriptor_sets[slot] = 0;
    gpu_vulkan.bindset_bindings[slot] = 0;
}

// ---------------------------------------------------------------- frames and passes
// Starts recording the frame's commands after the slot's previous frame finished: the GPU runs at
// most one frame while the CPU records the next (D3D11's frame latency 1, SPEC §12.3; the debug
// check below). With a window (3-14): a stale swapchain is made again first (it waits for the
// GPU, so before this frame records), then an image is acquired unless one is still held.
// Returns 1 when the surface can be rendered and presented this frame; 0 headless, minimized
// (without waiting, like D3D11's IsIconic path), while the window's size differs from the
// surface's, after OUT_OF_DATE (made again next frame) or when no image came within 1 s. Without
// a surface (3-33: the window is gone or the surface was lost) it is made again first when a
// window is there.
static b32 gpu_vulkan_begin_frame(void) {
    b32 usable = 0;
    if (gpu_vulkan.surface_slot >= 0 && !gpu_vulkan.surface) gpu_vulkan_surface_restore();   // 3-33: after a loss, once a window is there
    if (gpu_vulkan.surface && !gpu_vulkan_window_minimized()) usable = !gpu_vulkan.swapchain_stale || gpu_vulkan_swapchain_create();
    gpu_vulkan_commands();
    u64 in_flight = gpu_vulkan.submitted_serial - gpu_vulkan.completed_serial;
    if (in_flight > gpu_vulkan.frames_in_flight_max) gpu_vulkan.frames_in_flight_max = in_flight;
    BMF_ASSERT(in_flight <= 1 && "gpu_vulkan_begin_frame: more than one frame in flight (the CPU must wait for the frame before the previous one)");
    if (usable && gpu_vulkan.image_index < 0) usable = gpu_vulkan_acquire();
    if (gpu_vulkan.surface_slot >= 0 && !usable) gpu_vulkan.skipped_frames++;
    return usable;
}

// Submits the frame. The write period ends here: its last submit is the serial a dynamic buffer
// waits for two periods later before writing the region again. `present` (a pass rendered to the
// window, 3-14): the image moves to PRESENT_SRC, the submit signals its render semaphore and
// vkQueuePresentKHR waits on it; SUBOPTIMAL (unless expected, 3-33) and OUT_OF_DATE make the
// swapchain again before the next frame; SURFACE_LOST releases swapchain and surface (3-33: made
// again later); any other failure panics (device lost).
static void gpu_vulkan_end_frame(b32 present) {
    present =present && gpu_vulkan.swapchain && gpu_vulkan.image_index >= 0;   // 3-33: the surface may have been lost after a pass to it
    if (present) {
        gpu_vulkan_transition(gpu_vulkan_commands(), gpu_vulkan.surface_slot, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, 0);
        gpu_vulkan.surface_recorded = 1;
        gpu_vulkan.present_pending = 1;
    }
    gpu_vulkan_submit();
    gpu_vulkan.period_end_serials[0] = gpu_vulkan.period_end_serials[1];
    gpu_vulkan.period_end_serials[1] = gpu_vulkan.submitted_serial;
    if (gpu_vulkan.timing_slot >= 0) gpu_vulkan.timing_serials[gpu_vulkan.timing_slot] = gpu_vulkan.submitted_serial;   // its stamps are in it or before
    gpu_vulkan.timing_slot = -1;
    if (!present) return;
    u32 index = (u32)gpu_vulkan.image_index;
    VkPresentInfoKHR info = { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, 0, 1, &gpu_vulkan.render_semaphores[index], 1, &gpu_vulkan.swapchain, &index, 0 };
    VkResult result = gpu_vulkan_result(gpu_vk.vkQueuePresentKHR(gpu_vulkan.queue, &info), "vkQueuePresentKHR");
    gpu_vulkan.swapchain_layouts[index] = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    gpu_vulkan.image_index = -1;
    if (result >= 0) gpu_vulkan.presents++;
    if (result == VK_SUBOPTIMAL_KHR && gpu_vulkan.swapchain_suboptimal_expected) gpu_vulkan.suboptimal_ignored++;   // 3-33: the identity pre-transform
    else if (result == VK_SUBOPTIMAL_KHR || result == VK_ERROR_OUT_OF_DATE_KHR) gpu_vulkan.swapchain_stale = 1;
    else if (result == VK_ERROR_SURFACE_LOST_KHR) gpu_vulkan_window_lost();   // 3-33: made again at a later frame
    else gpu_vulkan_check(result, "vkQueuePresentKHR", "surface");
}

// The render pass for these formats and load actions, made on first use. Attachments start and
// end in their attachment layouts (gpu_vulkan_transition moves images there before the pass);
// depth and stencil load and store together. Every variant of one format pair is compatible, so
// a framebuffer made with one serves them all.
static VkRenderPass gpu_vulkan_render_pass_get(VkFormat color_format, VkFormat depth_format, bmf_gpu_load color_load, bmf_gpu_load depth_load) {
    for (i32 i = 0; i < gpu_vulkan.render_pass_count; i++) {
        const gpu_vulkan_render_pass* r = &gpu_vulkan.render_passes[i];
        if (r->color_format == color_format && r->depth_format == depth_format && r->color_load == color_load &&
            (depth_format == VK_FORMAT_UNDEFINED || r->depth_load == depth_load))
            return r->render_pass;
    }
    if (gpu_vulkan.render_pass_count == GPU_VULKAN_MAX_RENDER_PASSES) bmf_panic("bmf_gpu: Vulkan render pass cache full (GPU_VULKAN_MAX_RENDER_PASSES)");
    VkAttachmentLoadOp color_op = color_load == BMF_GPU_LOAD_CLEAR ? (VkAttachmentLoadOp)VK_ATTACHMENT_LOAD_OP_CLEAR : (VkAttachmentLoadOp)VK_ATTACHMENT_LOAD_OP_LOAD;
    VkAttachmentLoadOp depth_op = depth_load == BMF_GPU_LOAD_CLEAR ? (VkAttachmentLoadOp)VK_ATTACHMENT_LOAD_OP_CLEAR : (VkAttachmentLoadOp)VK_ATTACHMENT_LOAD_OP_LOAD;
    VkAttachmentDescription attachments[2] = {
        { 0, color_format, VK_SAMPLE_COUNT_1_BIT, color_op, VK_ATTACHMENT_STORE_OP_STORE, VK_ATTACHMENT_LOAD_OP_DONT_CARE,
          VK_ATTACHMENT_STORE_OP_DONT_CARE, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL },
        { 0, depth_format, VK_SAMPLE_COUNT_1_BIT, depth_op, VK_ATTACHMENT_STORE_OP_STORE, depth_op, VK_ATTACHMENT_STORE_OP_STORE,
          VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL },
    };
    VkAttachmentReference color_reference = { 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkAttachmentReference depth_reference = { 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };
    b32 has_depth = depth_format != VK_FORMAT_UNDEFINED;
    VkSubpassDescription subpass = { 0, VK_PIPELINE_BIND_POINT_GRAPHICS, 0, 0, 1, &color_reference, 0, has_depth ? &depth_reference : 0, 0, 0 };
    VkRenderPassCreateInfo info = { VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, 0, 0, has_depth ? 2u : 1u, attachments, 1, &subpass, 0, 0 };
    gpu_vulkan_render_pass* r = &gpu_vulkan.render_passes[gpu_vulkan.render_pass_count];
    gpu_vulkan_check(gpu_vk.vkCreateRenderPass(gpu_vulkan.device, &info, 0, &r->render_pass), "vkCreateRenderPass", "render pass");
    r->color_format = color_format;
    r->depth_format = depth_format;
    r->color_load = color_load;
    r->depth_load = depth_load;
    gpu_vulkan.render_pass_count++;
    return r->render_pass;
}

// The framebuffer of a (color, depth) target pair, made on first use; destroyed with either texture
// (the window's: one per swapchain image, by view, destroyed with the swapchain).
static VkFramebuffer gpu_vulkan_framebuffer_get(i32 color_slot, i32 depth_slot, i32 width, i32 height) {
    i32 free_entry = -1;
    VkImageView color_view = gpu_vulkan.views[color_slot];
    for (i32 i = 0; i < GPU_VULKAN_MAX_FRAMEBUFFERS; i++) {
        const gpu_vulkan_framebuffer* f = &gpu_vulkan.framebuffers[i];
        if (f->color_slot == color_slot && f->depth_slot == depth_slot && f->color_view == color_view) return f->framebuffer;
        if (f->color_slot < 0 && free_entry < 0) free_entry = i;
    }
    if (free_entry < 0) bmf_panic("bmf_gpu: Vulkan framebuffer cache full (GPU_VULKAN_MAX_FRAMEBUFFERS target pairs)");
    VkFormat depth_format = depth_slot >= 0 ? gpu_vulkan.image_formats[depth_slot] : (VkFormat)VK_FORMAT_UNDEFINED;
    VkRenderPass render_pass = gpu_vulkan_render_pass_get(gpu_vulkan.image_formats[color_slot], depth_format, BMF_GPU_LOAD_CLEAR, BMF_GPU_LOAD_CLEAR);
    VkImageView views[2] = { gpu_vulkan.views[color_slot], depth_slot >= 0 ? gpu_vulkan.views[depth_slot] : 0 };
    VkFramebufferCreateInfo info = {
        VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, 0, 0, render_pass, depth_slot >= 0 ? 2u : 1u, views, (u32)width, (u32)height, 1,
    };
    gpu_vulkan_framebuffer* f = &gpu_vulkan.framebuffers[free_entry];
    gpu_vulkan_check(gpu_vk.vkCreateFramebuffer(gpu_vulkan.device, &info, 0, &f->framebuffer), "vkCreateFramebuffer", "framebuffer");
    f->color_slot = color_slot;
    f->depth_slot = depth_slot;
    f->color_view = color_view;
    return f->framebuffer;
}

// Moves the targets into their attachment layouts (a CLEAR load discards the old contents) and
// begins the render pass over the whole target with the clear values. The clear color is linear:
// an sRGB target encodes it like rendered output (gpu.h).
static void gpu_vulkan_begin_pass(i32 color_slot, i32 depth_slot, i32 width, i32 height, const bmf_gpu_pass_desc* desc) {
    VkCommandBuffer cmd = gpu_vulkan_commands();
    gpu_vulkan_transition(cmd, color_slot, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, desc->color_load == BMF_GPU_LOAD_CLEAR);
    if (depth_slot >= 0) gpu_vulkan_transition(cmd, depth_slot, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, desc->depth_load == BMF_GPU_LOAD_CLEAR);
    VkFormat depth_format = depth_slot >= 0 ? gpu_vulkan.image_formats[depth_slot] : (VkFormat)VK_FORMAT_UNDEFINED;
    VkRenderPass render_pass = gpu_vulkan_render_pass_get(gpu_vulkan.image_formats[color_slot], depth_format, desc->color_load, desc->depth_load);
    VkFramebuffer framebuffer = gpu_vulkan_framebuffer_get(color_slot, depth_slot, width, height);
    VkClearValue clears[2];
    bmf_memset(clears, 0, sizeof clears);
    clears[0].color.float32[0] = desc->clear_color.x;
    clears[0].color.float32[1] = desc->clear_color.y;
    clears[0].color.float32[2] = desc->clear_color.z;
    clears[0].color.float32[3] = desc->clear_color.w;
    clears[1].depthStencil.depth = desc->clear_depth;
    VkRenderPassBeginInfo begin = {
        VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, 0, render_pass, framebuffer, { { 0, 0 }, { (u32)width, (u32)height } }, depth_slot >= 0 ? 2u : 1u, clears,
    };
    gpu_vk.vkCmdBeginRenderPass(cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
    gpu_vulkan.in_render_pass = 1;
    gpu_vulkan.pass_color_slot = color_slot;
    if (color_slot == gpu_vulkan.surface_slot) gpu_vulkan.surface_recorded = 1;   // this submit waits on the acquire semaphore
    // gpu.h's clip space is D3D's (y up): the negative height flips it (Vulkan 1.1 core), so NDC
    // y = 1 is row 0 and NDC y = -1 the bottom row; the scissor is in target pixels, y down, and
    // starts as the whole target (off, gpu.h).
    VkViewport viewport = { 0.0f, (f32)height, (f32)width, -(f32)height, 0.0f, 1.0f };
    gpu_vk.vkCmdSetViewport(cmd, 0, 1, &viewport);
    VkRect2D whole = { { 0, 0 }, { (u32)width, (u32)height } };
    gpu_vk.vkCmdSetScissor(cmd, 0, 1, &whole);
    gpu_vulkan.bound_pipeline = -1;
    gpu_vulkan.bound_shader = -1;
    gpu_vulkan.bound_bindset = -1;
    for (i32 b = 0; b < BMF_GPU_MAX_VERTEX_BUFFERS; b++) {
        gpu_vulkan.bound_vertex_buffers[b] = 0;
        gpu_vulkan.bound_vertex_offsets[b] = -1;
    }
}

// Ends the render pass; a SAMPLED color target goes back to SHADER_READ_ONLY_OPTIMAL, where later
// passes sample it (no barrier is allowed inside their render passes).
static void gpu_vulkan_end_pass(void) {
    VkCommandBuffer cmd = gpu_vulkan.command_buffers[gpu_vulkan.slot];
    gpu_vk.vkCmdEndRenderPass(cmd);
    gpu_vulkan.in_render_pass = 0;
    i32 color = gpu_vulkan.pass_color_slot;
    if (gpu_vulkan.image_sampled[color]) gpu_vulkan_transition(cmd, color, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0);
    gpu_vulkan.pass_color_slot = -1;
}

// ---------------------------------------------------------------- pipelines and draws (task 3-13)
static VkFormat gpu_vulkan_vertex_format(bmf_gpu_vertex_format format) {
    switch (format) {
    case BMF_GPU_VERTEX_F32: return VK_FORMAT_R32_SFLOAT;
    case BMF_GPU_VERTEX_F32X2: return VK_FORMAT_R32G32_SFLOAT;
    case BMF_GPU_VERTEX_F32X3: return VK_FORMAT_R32G32B32_SFLOAT;
    case BMF_GPU_VERTEX_F32X4: return VK_FORMAT_R32G32B32A32_SFLOAT;
    case BMF_GPU_VERTEX_U32: return VK_FORMAT_R32_UINT;
    case BMF_GPU_VERTEX_U8X4_UNORM: return VK_FORMAT_R8G8B8A8_UNORM;   // the shader sees float4 in [0, 1]
    }
    return VK_FORMAT_UNDEFINED;
}

// The shader's vertex and fragment modules (entry point "main"), made on first use from the
// generated SPIR-V (already through shader.exe's structural checker) and kept until shutdown.
static void gpu_vulkan_shader_modules(i32 shader, const char* label) {
    if (gpu_vulkan.vertex_modules[shader]) return;
    const gpu_vulkan_shader_code* code = gpu_vulkan_shader(shader, label);
    VkShaderModuleCreateInfo vertex_info = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, 0, 0, (u64)code->vertex_word_count * 4, code->vertex_words };
    gpu_vulkan_check(gpu_vk.vkCreateShaderModule(gpu_vulkan.device, &vertex_info, 0, &gpu_vulkan.vertex_modules[shader]), "vkCreateShaderModule", code->name);
    VkShaderModuleCreateInfo fragment_info = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, 0, 0, (u64)code->fragment_word_count * 4, code->fragment_words };
    gpu_vulkan_check(gpu_vk.vkCreateShaderModule(gpu_vulkan.device, &fragment_info, 0, &gpu_vulkan.fragment_modules[shader]), "vkCreateShaderModule", code->name);
    gpu_vulkan_name(VK_OBJECT_TYPE_SHADER_MODULE, gpu_vulkan.vertex_modules[shader], code->name);
    gpu_vulkan_name(VK_OBJECT_TYPE_SHADER_MODULE, gpu_vulkan.fragment_modules[shader], code->name);
}

// Every state of the pipeline is baked in here (none at draw time) but the viewport and scissor
// (dynamic). Vertex attribute location L = the shader's attr(L); per-instance layouts step once
// per instance. Blend presets (premultiplied colors everywhere): OPAQUE off; PREMULTIPLIED src
// ONE, dst ONE_MINUS_SRC_ALPHA; ADDITIVE ONE, ONE; alpha the same as color. Front faces are
// counter-clockwise in NDC (the flipped viewport keeps that orientation on the screen). Depth:
// test = LESS_OR_EQUAL, write without test = ALWAYS, neither = off; depth clamp off (D3D's depth
// clip), stencil off. Made against the render pass of the pipeline's formats (every load variant
// of it is compatible).
static void gpu_vulkan_pipeline_create(i32 slot, const bmf_gpu_pipeline_desc* desc) {
    gpu_vulkan_shader_layout(desc->shader, desc->label);
    gpu_vulkan_shader_modules(desc->shader, desc->label);
    VkPipelineShaderStageCreateInfo stages[2] = {
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_VERTEX_BIT, gpu_vulkan.vertex_modules[desc->shader], "main", 0 },
        { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, 0, 0, VK_SHADER_STAGE_FRAGMENT_BIT, gpu_vulkan.fragment_modules[desc->shader], "main", 0 },
    };
    VkVertexInputBindingDescription bindings[BMF_GPU_MAX_VERTEX_BUFFERS];
    VkVertexInputAttributeDescription attributes[BMF_GPU_MAX_VERTEX_BUFFERS * BMF_GPU_MAX_VERTEX_ATTRIBUTES];
    u32 attribute_count = 0;
    for (i32 b = 0; b < desc->vertex_buffer_count; b++) {
        const bmf_gpu_vertex_layout* layout = &desc->vertex_buffers[b];
        bindings[b] = (VkVertexInputBindingDescription){ (u32)b, (u32)layout->stride,
                                                         layout->step == BMF_GPU_STEP_INSTANCE ? (VkVertexInputRate)VK_VERTEX_INPUT_RATE_INSTANCE
                                                                                               : (VkVertexInputRate)VK_VERTEX_INPUT_RATE_VERTEX };
        for (i32 a = 0; a < layout->attribute_count; a++) {
            const bmf_gpu_vertex_attribute* attribute = &layout->attributes[a];
            attributes[attribute_count++] = (VkVertexInputAttributeDescription){ (u32)attribute->location, (u32)b, gpu_vulkan_vertex_format(attribute->format),
                                                                                 (u32)attribute->offset };
        }
    }
    VkPipelineVertexInputStateCreateInfo vertex_input = {
        VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, 0, 0, (u32)desc->vertex_buffer_count, bindings, attribute_count, attributes,
    };
    VkPrimitiveTopology topology = desc->topology == BMF_GPU_TOPOLOGY_TRIANGLE_STRIP ? (VkPrimitiveTopology)VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP
                                 : desc->topology == BMF_GPU_TOPOLOGY_LINE_LIST      ? (VkPrimitiveTopology)VK_PRIMITIVE_TOPOLOGY_LINE_LIST
                                                                                     : (VkPrimitiveTopology)VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineInputAssemblyStateCreateInfo assembly = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, 0, 0, topology, 0 };
    VkPipelineViewportStateCreateInfo viewport = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, 0, 0, 1, 0, 1, 0 };
    VkCullModeFlags cull = desc->cull == BMF_GPU_CULL_BACK ? (VkCullModeFlags)VK_CULL_MODE_BACK_BIT
                         : desc->cull == BMF_GPU_CULL_FRONT ? (VkCullModeFlags)VK_CULL_MODE_FRONT_BIT : (VkCullModeFlags)VK_CULL_MODE_NONE;
    VkPipelineRasterizationStateCreateInfo rasterization = {
        VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, 0, 0, 0, 0, VK_POLYGON_MODE_FILL, cull, VK_FRONT_FACE_COUNTER_CLOCKWISE, 0, 0.0f, 0.0f, 0.0f, 1.0f,
    };
    VkPipelineMultisampleStateCreateInfo multisample = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, 0, 0, VK_SAMPLE_COUNT_1_BIT, 0, 0.0f, 0, 0, 0 };
    VkStencilOpState keep = { VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0, 0, 0 };
    VkPipelineDepthStencilStateCreateInfo depth = {
        VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, 0, 0, desc->depth_test || desc->depth_write, desc->depth_write != 0,
        desc->depth_test ? (VkCompareOp)VK_COMPARE_OP_LESS_OR_EQUAL : (VkCompareOp)VK_COMPARE_OP_ALWAYS, 0, 0, keep, keep, 0.0f, 1.0f,
    };
    VkBlendFactor destination = desc->blend == BMF_GPU_BLEND_ADDITIVE        ? (VkBlendFactor)VK_BLEND_FACTOR_ONE
                              : desc->blend == BMF_GPU_BLEND_PREMULTIPLIED   ? (VkBlendFactor)VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA
                                                                             : (VkBlendFactor)VK_BLEND_FACTOR_ZERO;
    VkPipelineColorBlendAttachmentState blend = {
        desc->blend != BMF_GPU_BLEND_OPAQUE, VK_BLEND_FACTOR_ONE, destination, VK_BLEND_OP_ADD, VK_BLEND_FACTOR_ONE, destination, VK_BLEND_OP_ADD,
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT,
    };
    VkPipelineColorBlendStateCreateInfo blend_state = {
        VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, 0, 0, 0, VK_LOGIC_OP_COPY, 1, &blend, { 0.0f, 0.0f, 0.0f, 0.0f },
    };
    static const VkDynamicState dynamic_states[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dynamic = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, 0, 0, 2, dynamic_states };
    VkFormat depth_format = desc->depth_format == BMF_GPU_FORMAT_DEPTH24_STENCIL8 ? gpu_vulkan.depth_format : (VkFormat)VK_FORMAT_UNDEFINED;
    VkRenderPass render_pass = gpu_vulkan_render_pass_get(gpu_vulkan_format(desc->color_format), depth_format, BMF_GPU_LOAD_CLEAR, BMF_GPU_LOAD_CLEAR);
    VkGraphicsPipelineCreateInfo info = {
        VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, 0, 0, 2, stages, &vertex_input, &assembly, 0, &viewport, &rasterization, &multisample, &depth,
        &blend_state, &dynamic, gpu_vulkan.pipeline_layouts[desc->shader], render_pass, 0, 0, -1,
    };
    gpu_vulkan_check(gpu_vk.vkCreateGraphicsPipelines(gpu_vulkan.device, 0, 1, &info, 0, &gpu_vulkan.pipelines[slot]), "vkCreateGraphicsPipelines", desc->label);
    gpu_vulkan_name(VK_OBJECT_TYPE_PIPELINE, gpu_vulkan.pipelines[slot], desc->label);
    gpu_vulkan.pipeline_shaders[slot] = desc->shader;
    gpu_vulkan.pipeline_vertex_buffer_counts[slot] = desc->vertex_buffer_count;
}

// Waits until the GPU is done with everything (destroys are rare and outside frames).
static void gpu_vulkan_pipeline_destroy(i32 slot) {
    gpu_vulkan_wait_idle();
    gpu_vk.vkDestroyPipeline(gpu_vulkan.device, gpu_vulkan.pipelines[slot], 0);
    gpu_vulkan.pipelines[slot] = 0;
    gpu_vulkan.pipeline_shaders[slot] = 0;
    gpu_vulkan.pipeline_vertex_buffer_counts[slot] = 0;
}

// Binds what changed since the previous draw of the pass, then draws. `bindset_slot` is -1 for
// none (the shader binds nothing). A pipeline of another shader has another pipeline layout, so
// its set is bound again; a bind set is bound again too when a dynamic buffer moved to its other
// region since (ring_flips: its dynamic offsets changed). Vertex buffers are compared by buffer
// and offset (a dynamic buffer's offset includes its current region).
static void gpu_vulkan_draw(i32 pipeline_slot, i32 bindset_slot, const i32* vertex_buffer_slots, const bmf_gpu_draw_desc* desc) {
    VkCommandBuffer cmd = gpu_vulkan.command_buffers[gpu_vulkan.slot];
    if (pipeline_slot != gpu_vulkan.bound_pipeline) {
        gpu_vk.vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gpu_vulkan.pipelines[pipeline_slot]);
        gpu_vulkan.bound_pipeline = pipeline_slot;
        if (gpu_vulkan.pipeline_shaders[pipeline_slot] != gpu_vulkan.bound_shader) {
            gpu_vulkan.bound_shader = gpu_vulkan.pipeline_shaders[pipeline_slot];
            gpu_vulkan.bound_bindset = -1;
        }
    }
    if (bindset_slot >= 0 && (bindset_slot != gpu_vulkan.bound_bindset || gpu_vulkan.ring_flips != gpu_vulkan.bound_ring_flips)) {
#if BMF_DEBUG
        // Sampled textures rest in SHADER_READ_ONLY_OPTIMAL (no barrier is allowed inside a render pass).
        for (i32 i = 0; i < BMF_GPU_MAX_BIND_TEXTURES; i++) {
            i32 texture = gpu_vulkan.bindset_texture_slots[bindset_slot][i];
            BMF_ASSERT((texture < 0 || gpu_vulkan.image_layouts[texture] == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) &&
                       "gpu_vulkan_draw: a sampled texture is not in SHADER_READ_ONLY_OPTIMAL (a missing transition)");
        }
#endif
        u32 offsets[BMF_GPU_MAX_BIND_UNIFORMS];
        u32 offset_count = 0;
        for (i32 i = 0; i < BMF_GPU_MAX_BIND_UNIFORMS; i++) {
            i32 buffer = gpu_vulkan.bindset_uniform_buffers[bindset_slot][i];
            if (buffer < 0) continue;
            offsets[offset_count++] = gpu_vulkan.buffer_dynamic[buffer] ? (u32)gpu_vulkan_region_offset(buffer) : 0u;
        }
        gpu_vk.vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gpu_vulkan.pipeline_layouts[gpu_vulkan.bound_shader], 0, 1,
                                       &gpu_vulkan.descriptor_sets[bindset_slot], offset_count, offsets);
        gpu_vulkan.bound_bindset = bindset_slot;
        gpu_vulkan.bound_ring_flips = gpu_vulkan.ring_flips;
    }
    for (i32 b = 0; b < gpu_vulkan.pipeline_vertex_buffer_counts[pipeline_slot]; b++) {
        i32 buffer_slot = vertex_buffer_slots[b];
        b32 dynamic = gpu_vulkan.buffer_dynamic[buffer_slot];
        VkBuffer buffer = dynamic ? gpu_vulkan.ring_buffer : gpu_vulkan.buffers[buffer_slot];
        i64 offset = (dynamic ? gpu_vulkan_region_offset(buffer_slot) : 0) + desc->vertex_buffer_offsets[b];
        if (buffer == gpu_vulkan.bound_vertex_buffers[b] && offset == gpu_vulkan.bound_vertex_offsets[b]) continue;
        VkDeviceSize device_offset = (VkDeviceSize)offset;
        gpu_vk.vkCmdBindVertexBuffers(cmd, (u32)b, 1, &buffer, &device_offset);
        gpu_vulkan.bound_vertex_buffers[b] = buffer;
        gpu_vulkan.bound_vertex_offsets[b] = offset;
    }
    gpu_vk.vkCmdDraw(cmd, (u32)desc->vertex_count, (u32)desc->instance_count, (u32)desc->first_vertex, (u32)desc->first_instance);
}

// Sets the scissor rectangle for the following draws of the pass (the frontend calls it only when
// the rectangle changes; off arrives as the whole target). Target pixels, y down from the top row:
// Vulkan's framebuffer coordinates, which the flipped viewport does not change.
static void gpu_vulkan_scissor(const bmf_gpu_scissor* scissor) {
    VkRect2D rect = { { scissor->x, scissor->y }, { (u32)scissor->w, (u32)scissor->h } };
    gpu_vk.vkCmdSetScissor(gpu_vulkan.command_buffers[gpu_vulkan.slot], 0, 1, &rect);
}

// ---------------------------------------------------------------- timing (task 3-15)
// Creates the query pool when the queue has timestamps. Returns 0 (gpu_vulkan_timing_unavailable
// says why) when it has none (timestampValidBits 0: some phones) or no usable timestampPeriod.
static b32 gpu_vulkan_timing_init(void) {
    VkQueueFamilyProperties families[GPU_VULKAN_MAX_QUEUE_FAMILIES];
    u32 family_count = GPU_VULKAN_MAX_QUEUE_FAMILIES;
    gpu_vk.vkGetPhysicalDeviceQueueFamilyProperties(gpu_vulkan.physical_device, &family_count, families);
    u32 valid_bits = gpu_vulkan.queue_family < family_count ? families[gpu_vulkan.queue_family].timestampValidBits : 0u;
#if defined(BMF_BUILD_TESTS)
    if (gpu_vulkan_test_no_timestamps) valid_bits = 0;
#endif
    f32 period = gpu_vulkan.properties.limits.timestampPeriod;   // nanoseconds per tick
    if (valid_bits == 0) {
        gpu_vulkan_timing_unavailable = "the Vulkan queue has no timestamps (timestampValidBits 0)";
        return 0;
    }
    if (!(period > 0.0f)) {
        gpu_vulkan_timing_unavailable = "the Vulkan device reports no timestampPeriod";
        return 0;
    }
    gpu_vulkan.timing_frequency = (u64)(1.0e9 / (f64)period + 0.5);   // 52.083 ns (Intel) -> 19.2 MHz; exact for whole-Hz clocks
    gpu_vulkan.timing_mask = valid_bits >= 64 ? ~0ull : (1ull << valid_bits) - 1;
    VkQueryPoolCreateInfo info = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, 0, 0, VK_QUERY_TYPE_TIMESTAMP, BMF_GPU_TIMING_FRAMES * BMF_GPU_TIMING_PASSES * 2, 0 };
    gpu_vulkan_check(gpu_vk.vkCreateQueryPool(gpu_vulkan.device, &info, 0, &gpu_vulkan.timing_pool), "vkCreateQueryPool", "timing");
    return 1;
}

// The frame in ring `slot` is timed: its queries are reset in its command buffer (outside a render
// pass; the frontend reuses a slot only after its result was read).
static void gpu_vulkan_timing_frame_begin(i32 slot) {
    gpu_vk.vkCmdResetQueryPool(gpu_vulkan_commands(), gpu_vulkan.timing_pool, (u32)(slot * BMF_GPU_TIMING_PASSES * 2), BMF_GPU_TIMING_PASSES * 2);
    gpu_vulkan.timing_slot = slot;
}

// Stamp `index` of the frame in `slot` (2p before pass p, 2p + 1 after it): written when every
// command recorded before it has finished (BOTTOM_OF_PIPE), as D3D11's timestamp query.
static void gpu_vulkan_timing_stamp(i32 slot, i32 index) {
    gpu_vk.vkCmdWriteTimestamp(gpu_vulkan_commands(), VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, gpu_vulkan.timing_pool, (u32)(slot * BMF_GPU_TIMING_PASSES * 2 + index));
}

// Reads the 2 * pass_count stamps of the frame in `slot` (gpu.h GPU_TIMING_READ_*). Pending until
// the frame's last submit is done: its fence is polled without waiting (`flush`: waited for, by
// bmf_gpu_timing_finish outside frames). Never earlier, or the queries could still hold the
// slot's previous frame (the reset runs on the GPU).
static i32 gpu_vulkan_timing_read(i32 slot, i32 pass_count, u64* ticks, u64* frequency, b32 flush) {
    u64 serial = gpu_vulkan.timing_serials[slot];
    if (serial > gpu_vulkan.completed_serial) {
        i32 fence_slot = (i32)((serial - 1) % GPU_VULKAN_FRAMES);   // not reused yet: a reuse first waits for it
        if (flush) {
            gpu_vulkan_wait_serial(serial);
        } else {
            VkResult status = gpu_vk.vkGetFenceStatus(gpu_vulkan.device, gpu_vulkan.fences[fence_slot]);
            gpu_vulkan_check(status, "vkGetFenceStatus", "frame fence");
            if (status != VK_SUCCESS) return GPU_TIMING_READ_PENDING;
            gpu_vulkan.completed_serial = serial;
        }
    }
    VkResult result = gpu_vk.vkGetQueryPoolResults(gpu_vulkan.device, gpu_vulkan.timing_pool, (u32)(slot * BMF_GPU_TIMING_PASSES * 2), (u32)(pass_count * 2),
                                                   (u64)pass_count * 2 * sizeof(u64), ticks, sizeof(u64), VK_QUERY_RESULT_64_BIT);
    gpu_vulkan_check(result, "vkGetQueryPoolResults", "timing");
    if (result == VK_NOT_READY) return GPU_TIMING_READ_PENDING;
    for (i32 i = 0; i < pass_count * 2; i++) ticks[i] &= gpu_vulkan.timing_mask;
    *frequency = gpu_vulkan.timing_frequency;
    return GPU_TIMING_READ_OK;
}

// ---------------------------------------------------------------- readback
// Records the copy of rows [read_row, read_row + band) into the staging range and submits it.
static void gpu_vulkan_read_band(void) {
    VkCommandBuffer cmd = gpu_vulkan_commands();
    i32 slot = gpu_vulkan.read_slot;
    i32 rows = gpu_vulkan.read_height - gpu_vulkan.read_row < gpu_vulkan.read_band_rows ? gpu_vulkan.read_height - gpu_vulkan.read_row : gpu_vulkan.read_band_rows;
    gpu_vulkan_transition(cmd, slot, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, 0);
    VkBufferImageCopy region = {
        (VkDeviceSize)gpu_vulkan.read_offset, 0, 0, { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, { 0, gpu_vulkan.read_row, 0 },
        { (u32)gpu_vulkan.read_width, (u32)rows, 1 },
    };
    gpu_vk.vkCmdCopyImageToBuffer(cmd, gpu_vulkan.images[slot], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, gpu_vulkan.staging_buffer, 1, &region);
    // After the last band a SAMPLED texture goes back to where it rests.
    if (gpu_vulkan.read_row + rows >= gpu_vulkan.read_height && gpu_vulkan.image_sampled[slot])
        gpu_vulkan_transition(cmd, slot, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, 0);
    VkBufferMemoryBarrier to_host = {
        VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
        gpu_vulkan.staging_buffer, (VkDeviceSize)gpu_vulkan.read_offset, (VkDeviceSize)((i64)rows * gpu_vulkan.read_width * 4),
    };
    gpu_vk.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, 0, 1, &to_host, 0, 0);
    gpu_vulkan_submit();
    gpu_vulkan.read_serial = gpu_vulkan.submitted_serial;
}

// Starts a read: a staging range for up to GPU_VULKAN_READBACK_BAND_BYTES of rows and the first
// band's copy, submitted at once (inside a frame, this submits the frame's commands so far).
static void gpu_vulkan_read_begin(i32 slot, i32 width, i32 height, bmf_gpu_format format) {
    i32 row_bytes = width * 4;
    i32 band_rows = GPU_VULKAN_READBACK_BAND_BYTES / row_bytes;
    if (band_rows > height) band_rows = height;
    gpu_vulkan.read_offset = gpu_vulkan_staging_alloc((i64)band_rows * row_bytes, "readback");
    gpu_vulkan.read_slot = slot;
    gpu_vulkan.read_width = width;
    gpu_vulkan.read_height = height;
    gpu_vulkan.read_bgra = format == BMF_GPU_FORMAT_BGRA8_UNORM;
    gpu_vulkan.read_band_rows = band_rows;
    gpu_vulkan.read_row = 0;
    gpu_vulkan_read_band();
}

// Finishes the read: waits for each band, writes its rows to `out` as RGBA, copies the next band.
// Always finishes (never BMF_ERR_PENDING), like D3D11.
static void gpu_vulkan_read_end(u8* out) {
    i32 row_bytes = gpu_vulkan.read_width * 4;
    for (;;) {
        gpu_vulkan_wait_serial(gpu_vulkan.read_serial);
        i32 rows = gpu_vulkan.read_height - gpu_vulkan.read_row < gpu_vulkan.read_band_rows ? gpu_vulkan.read_height - gpu_vulkan.read_row : gpu_vulkan.read_band_rows;
        const u8* src = gpu_vulkan.staging_block.mapped + gpu_vulkan.read_offset;
        u8* dst = out + (i64)gpu_vulkan.read_row * row_bytes;
        i64 bytes = (i64)rows * row_bytes;
        if (gpu_vulkan.read_bgra) {
            for (i64 i = 0; i < bytes; i += 4) {
                dst[i + 0] = src[i + 2];
                dst[i + 1] = src[i + 1];
                dst[i + 2] = src[i + 0];
                dst[i + 3] = src[i + 3];
            }
        } else {
            bmf_memcpy(dst, src, bytes);
        }
        gpu_vulkan.read_row += rows;
        if (gpu_vulkan.read_row >= gpu_vulkan.read_height) break;
        gpu_vulkan_read_band();
    }
    gpu_vulkan_block_free(&gpu_vulkan.staging_block, gpu_vulkan.read_offset);
}

#if defined(BMF_BUILD_TESTS)
// ---------------------------------------------------------------- tests only (task 3-12)
// Reads the first `size` bytes of a buffer as the GPU sees them (a dynamic buffer: its current
// region) through a staging copy, and waits. Outside a render pass.
static void gpu_vulkan_test_read_buffer(i32 slot, void* out, i32 size) {
    i64 staging = gpu_vulkan_staging_alloc(size, "test readback");
    VkCommandBuffer cmd = gpu_vulkan_commands();
    b32 dynamic = gpu_vulkan.buffer_dynamic[slot];
    VkBufferCopy region = { (VkDeviceSize)(dynamic ? gpu_vulkan_region_offset(slot) : 0), (VkDeviceSize)staging, (VkDeviceSize)size };
    gpu_vk.vkCmdCopyBuffer(cmd, dynamic ? gpu_vulkan.ring_buffer : gpu_vulkan.buffers[slot], gpu_vulkan.staging_buffer, 1, &region);
    VkMemoryBarrier to_host = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT };
    gpu_vk.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &to_host, 0, 0, 0, 0);
    gpu_vulkan_wait_idle();
    bmf_memcpy(out, gpu_vulkan.staging_block.mapped + staging, size);
    gpu_vulkan_block_free(&gpu_vulkan.staging_block, staging);
}

// A GPU copy of a buffer's first `size` bytes (a dynamic buffer: its current region) into a
// staging range, recorded into the frame's commands and not waited for: the buffer is in use by
// submitted work, as after a draw. `held`: the copy first waits for a host event, set by
// gpu_vulkan_test_buffer_copy_release, with the host's writes made visible to it, so it reads the
// memory as it is then (a write to the region it reads, made after the submit and before the
// release, shows up in the copy: reuse of an in-flight range becomes deterministic).
static struct {
    i64 staging;
    i32 size;
    VkEvent event;
} gpu_vulkan_test_copy;

static void gpu_vulkan_test_buffer_copy(i32 slot, i32 size, b32 held) {
    gpu_vulkan_test_copy.staging = gpu_vulkan_staging_alloc(size, "test copy");
    gpu_vulkan_test_copy.size = size;
    VkCommandBuffer cmd = gpu_vulkan_commands();
    if (held) {
        VkEventCreateInfo info = { VK_STRUCTURE_TYPE_EVENT_CREATE_INFO, 0, 0 };
        gpu_vulkan_check(gpu_vk.vkCreateEvent(gpu_vulkan.device, &info, 0, &gpu_vulkan_test_copy.event), "vkCreateEvent", "test event");
        VkMemoryBarrier host_writes = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, 0, VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT };
        gpu_vk.vkCmdWaitEvents(cmd, 1, &gpu_vulkan_test_copy.event, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 1, &host_writes, 0, 0, 0, 0);
    }
    b32 dynamic = gpu_vulkan.buffer_dynamic[slot];
    VkBufferCopy region = { (VkDeviceSize)(dynamic ? gpu_vulkan_region_offset(slot) : 0), (VkDeviceSize)gpu_vulkan_test_copy.staging, (VkDeviceSize)size };
    gpu_vk.vkCmdCopyBuffer(cmd, dynamic ? gpu_vulkan.ring_buffer : gpu_vulkan.buffers[slot], gpu_vulkan.staging_buffer, 1, &region);
    VkMemoryBarrier to_host = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, 0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_HOST_READ_BIT };
    gpu_vk.vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &to_host, 0, 0, 0, 0);
}

// Lets a held copy run (vkSetEvent from the host).
static void gpu_vulkan_test_buffer_copy_release(void) {
    gpu_vulkan_check(gpu_vk.vkSetEvent(gpu_vulkan.device, gpu_vulkan_test_copy.event), "vkSetEvent", "test event");
}

// Waits for the copy (released first if held) and returns what it read.
static void gpu_vulkan_test_buffer_copy_result(void* out) {
    gpu_vulkan_wait_idle();
    bmf_memcpy(out, gpu_vulkan.staging_block.mapped + gpu_vulkan_test_copy.staging, gpu_vulkan_test_copy.size);
    gpu_vulkan_block_free(&gpu_vulkan.staging_block, gpu_vulkan_test_copy.staging);
    if (gpu_vulkan_test_copy.event) gpu_vk.vkDestroyEvent(gpu_vulkan.device, gpu_vulkan_test_copy.event, 0);
    bmf_memset(&gpu_vulkan_test_copy, 0, sizeof gpu_vulkan_test_copy);
}

// The backend's live objects (Vulkan has no live-object query without the validation layer):
// buffers, images, views, samplers, descriptor sets, framebuffers, the suballocations of the
// three blocks, and the swapchain's own (3-14: the swapchain, its views and semaphores; the surface
// slot only points at one of its images).
static i32 gpu_vulkan_test_object_count(void) {
    i32 count = gpu_vulkan.device_block.count + gpu_vulkan.ring_block.count + gpu_vulkan.staging_block.count;
    count += gpu_vulkan.swapchain != 0;
    for (i32 i = 0; i < GPU_VULKAN_MAX_SWAPCHAIN_IMAGES; i++) count += (gpu_vulkan.swapchain_views[i] != 0) + (gpu_vulkan.render_semaphores[i] != 0);
    for (i32 i = 0; i < GPU_VULKAN_ACQUIRE_SEMAPHORES; i++) count += gpu_vulkan.acquire_semaphores[i] != 0;
    for (i32 i = 0; i < BMF_GPU_MAX_BUFFERS; i++) count += gpu_vulkan.buffers[i] != 0;
    for (i32 i = 0; i < BMF_GPU_MAX_TEXTURES; i++) count += i == gpu_vulkan.surface_slot ? 0 : (gpu_vulkan.images[i] != 0) + (gpu_vulkan.views[i] != 0);
    for (i32 i = 0; i < BMF_GPU_MAX_SAMPLERS; i++) count += gpu_vulkan.samplers[i] != 0;
    for (i32 i = 0; i < BMF_GPU_MAX_BINDSETS; i++) count += gpu_vulkan.descriptor_sets[i] != 0;
    for (i32 i = 0; i < BMF_GPU_MAX_PIPELINES; i++) count += gpu_vulkan.pipelines[i] != 0;
    for (i32 i = 0; i < GPU_VULKAN_MAX_FRAMEBUFFERS; i++) count += gpu_vulkan.framebuffers[i].framebuffer != 0;
    return count;
}
#endif
