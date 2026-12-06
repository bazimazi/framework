// vk_api.h: hand-written declarations of the Vulkan 1.1 types, constants and entry points the
// Vulkan backend uses (task 3-11, D-03: no vulkan.h anywhere; Khronos' headers are third-party
// code, R1). Every name is the specification's, so each one can be looked up in the Vulkan
// specification directly; constants keep their VK_ prefix (no leak risk into game code).
//
// Rules for this file:
// - Add only what is used (or what the next M20 task needs). 64-bit targets only: non-dispatchable
//   handles are u64 (the size of the specification's pointer typedefs there), dispatchable ones
//   are pointers to opaque structs. One calling convention on win64 and on x86-64/arm64 Linux, so
//   no VKAPI_CALL annotations.
// - Struct sizes and the offsets of the members that matter most are pinned by BMF_STATIC_ASSERT
//   below. Host check `vk_layout` (tests/test_vk_layout.c, optional under A-18) compares every
//   struct's size and every member's offset with the system `vulkan_core.h` when one is installed
//   (WSL libvulkan-dev, the Vulkan SDK, or BMF_VULKAN_INCLUDE).
// - Entry points are function pointer types (PFN_vk*), loaded at run time: vkGetInstanceProcAddr
//   from vulkan-1.dll (System32) or libvulkan.so.1, then every other one through it
//   (gpu_vulkan.c's function table). Nothing links against the loader.
#ifndef BMF_VK_API_H
#define BMF_VK_API_H

#include "../../bmf.h"

// ================================================================ basic types
typedef u32 VkFlags;
typedef u32 VkBool32;
typedef u64 VkDeviceSize;
typedef i32 VkResult;

typedef struct VkInstance_T* VkInstance;               // dispatchable handles
typedef struct VkPhysicalDevice_T* VkPhysicalDevice;
typedef struct VkDevice_T* VkDevice;
typedef struct VkQueue_T* VkQueue;
typedef struct VkCommandBuffer_T* VkCommandBuffer;
typedef u64 VkDeviceMemory;                            // non-dispatchable handles (64-bit)
typedef u64 VkImage;
typedef u64 VkImageView;
typedef u64 VkBuffer;
typedef u64 VkCommandPool;
typedef u64 VkFence;
typedef u64 VkRenderPass;
typedef u64 VkFramebuffer;
typedef u64 VkDebugUtilsMessengerEXT;
typedef u64 VkSampler;                                 // task 3-12
typedef u64 VkDescriptorSetLayout;
typedef u64 VkDescriptorPool;
typedef u64 VkDescriptorSet;
typedef u64 VkPipelineLayout;
typedef u64 VkEvent;                                   // tests only (gpu.vulkan_buffers holds a copy back)
typedef u64 VkShaderModule;                            // task 3-13
typedef u64 VkPipeline;
typedef u64 VkPipelineCache;
typedef u64 VkSemaphore;                               // task 3-14
typedef u64 VkSurfaceKHR;
typedef u64 VkSwapchainKHR;
typedef u64 VkQueryPool;                               // task 3-15

typedef u32 VkStructureType;
typedef u32 VkFormat;
typedef u32 VkImageLayout;
typedef u32 VkPhysicalDeviceType;
typedef u32 VkImageType;
typedef u32 VkImageTiling;
typedef u32 VkImageViewType;
typedef u32 VkSharingMode;
typedef u32 VkComponentSwizzle;
typedef u32 VkCommandBufferLevel;
typedef u32 VkAttachmentLoadOp;
typedef u32 VkAttachmentStoreOp;
typedef u32 VkPipelineBindPoint;
typedef u32 VkSubpassContents;
typedef u32 VkObjectType;
typedef u32 VkFilter;                                  // task 3-12
typedef u32 VkSamplerMipmapMode;
typedef u32 VkSamplerAddressMode;
typedef u32 VkBorderColor;
typedef u32 VkCompareOp;
typedef u32 VkDescriptorType;
typedef u32 VkVertexInputRate;                         // task 3-13
typedef u32 VkPrimitiveTopology;
typedef u32 VkPolygonMode;
typedef u32 VkFrontFace;
typedef u32 VkBlendFactor;
typedef u32 VkBlendOp;
typedef u32 VkStencilOp;
typedef u32 VkLogicOp;
typedef u32 VkDynamicState;
typedef VkFlags VkInstanceCreateFlags;
typedef VkFlags VkDeviceCreateFlags;
typedef VkFlags VkDeviceQueueCreateFlags;
typedef VkFlags VkQueueFlags;
typedef VkFlags VkMemoryPropertyFlags;
typedef VkFlags VkMemoryHeapFlags;
typedef VkFlags VkSampleCountFlags;
typedef VkFlags VkSampleCountFlagBits;
typedef VkFlags VkImageCreateFlags;
typedef VkFlags VkImageUsageFlags;
typedef VkFlags VkImageViewCreateFlags;
typedef VkFlags VkImageAspectFlags;
typedef VkFlags VkBufferCreateFlags;
typedef VkFlags VkBufferUsageFlags;
typedef VkFlags VkFormatFeatureFlags;
typedef VkFlags VkCommandPoolCreateFlags;
typedef VkFlags VkCommandPoolResetFlags;
typedef VkFlags VkCommandBufferUsageFlags;
typedef VkFlags VkFenceCreateFlags;
typedef VkFlags VkMemoryMapFlags;
typedef VkFlags VkPipelineStageFlags;
typedef VkFlags VkAccessFlags;
typedef VkFlags VkDependencyFlags;
typedef VkFlags VkRenderPassCreateFlags;
typedef VkFlags VkAttachmentDescriptionFlags;
typedef VkFlags VkSubpassDescriptionFlags;
typedef VkFlags VkFramebufferCreateFlags;
typedef VkFlags VkDebugUtilsMessengerCreateFlagsEXT;
typedef VkFlags VkDebugUtilsMessengerCallbackDataFlagsEXT;
typedef VkFlags VkDebugUtilsMessageSeverityFlagsEXT;
typedef VkFlags VkDebugUtilsMessageTypeFlagsEXT;
typedef VkFlags VkSamplerCreateFlags;                  // task 3-12
typedef VkFlags VkShaderStageFlags;
typedef VkFlags VkDescriptorSetLayoutCreateFlags;
typedef VkFlags VkDescriptorPoolCreateFlags;
typedef VkFlags VkPipelineLayoutCreateFlags;
typedef VkFlags VkEventCreateFlags;
typedef VkFlags VkShaderModuleCreateFlags;             // task 3-13
typedef VkFlags VkPipelineCreateFlags;
typedef VkFlags VkPipelineShaderStageCreateFlags;
typedef VkFlags VkPipelineVertexInputStateCreateFlags;
typedef VkFlags VkPipelineInputAssemblyStateCreateFlags;
typedef VkFlags VkPipelineViewportStateCreateFlags;
typedef VkFlags VkPipelineRasterizationStateCreateFlags;
typedef VkFlags VkPipelineMultisampleStateCreateFlags;
typedef VkFlags VkPipelineDepthStencilStateCreateFlags;
typedef VkFlags VkPipelineColorBlendStateCreateFlags;
typedef VkFlags VkPipelineDynamicStateCreateFlags;
typedef VkFlags VkCullModeFlags;
typedef VkFlags VkColorComponentFlags;
typedef u32 VkColorSpaceKHR;                           // task 3-14 (VK_KHR_surface, VK_KHR_swapchain, VK_KHR_win32_surface)
typedef u32 VkPresentModeKHR;
typedef VkFlags VkSemaphoreCreateFlags;
typedef VkFlags VkSurfaceTransformFlagsKHR;
typedef VkFlags VkSurfaceTransformFlagBitsKHR;
typedef VkFlags VkCompositeAlphaFlagsKHR;
typedef VkFlags VkCompositeAlphaFlagBitsKHR;
typedef VkFlags VkSwapchainCreateFlagsKHR;
typedef VkFlags VkWin32SurfaceCreateFlagsKHR;
typedef VkFlags VkXlibSurfaceCreateFlagsKHR;                 // task 3-27 (VK_KHR_xlib_surface)
typedef VkFlags VkWaylandSurfaceCreateFlagsKHR;              // task 3-27 (VK_KHR_wayland_surface)
typedef VkFlags VkAndroidSurfaceCreateFlagsKHR;              // task 3-33 (VK_KHR_android_surface)
typedef u32 VkQueryType;                               // task 3-15
typedef VkFlags VkQueryPoolCreateFlags;
typedef VkFlags VkQueryPipelineStatisticFlags;
typedef VkFlags VkQueryResultFlags;

// ================================================================ constants
#define VK_QUEUE_FAMILY_IGNORED (~0u)
#define VK_SUBPASS_EXTERNAL (~0u)
#define VK_WHOLE_SIZE (~0ull)
#define VK_MAX_PHYSICAL_DEVICE_NAME_SIZE 256
#define VK_UUID_SIZE 16
#define VK_MAX_EXTENSION_NAME_SIZE 256
#define VK_MAX_DESCRIPTION_SIZE 256
#define VK_MAX_MEMORY_TYPES 32
#define VK_MAX_MEMORY_HEAPS 16
#define VK_LOD_CLAMP_NONE 1000.0f

enum {
    VK_API_VERSION_1_0 = (1 << 22),                    // VK_MAKE_API_VERSION(0, 1, 0, 0)
    VK_API_VERSION_1_1 = (1 << 22) | (1 << 12),        // VK_MAKE_API_VERSION(0, 1, 1, 0)
};

// VkResult
enum {
    VK_SUCCESS = 0,
    VK_NOT_READY = 1,
    VK_TIMEOUT = 2,
    VK_EVENT_SET = 3,
    VK_EVENT_RESET = 4,
    VK_INCOMPLETE = 5,
    VK_ERROR_OUT_OF_HOST_MEMORY = -1,
    VK_ERROR_OUT_OF_DEVICE_MEMORY = -2,
    VK_ERROR_INITIALIZATION_FAILED = -3,
    VK_ERROR_DEVICE_LOST = -4,
    VK_ERROR_MEMORY_MAP_FAILED = -5,
    VK_ERROR_LAYER_NOT_PRESENT = -6,
    VK_ERROR_EXTENSION_NOT_PRESENT = -7,
    VK_ERROR_FEATURE_NOT_PRESENT = -8,
    VK_ERROR_INCOMPATIBLE_DRIVER = -9,
    VK_ERROR_TOO_MANY_OBJECTS = -10,
    VK_ERROR_FORMAT_NOT_SUPPORTED = -11,
    VK_ERROR_FRAGMENTED_POOL = -12,
    VK_ERROR_UNKNOWN = -13,
    VK_ERROR_OUT_OF_POOL_MEMORY = -1000069000,
    VK_ERROR_SURFACE_LOST_KHR = -1000000000,
    VK_ERROR_NATIVE_WINDOW_IN_USE_KHR = -1000000001,
    VK_SUBOPTIMAL_KHR = 1000001003,
    VK_ERROR_OUT_OF_DATE_KHR = -1000001004,
};

// VkStructureType
enum {
    VK_STRUCTURE_TYPE_APPLICATION_INFO = 0,
    VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO = 1,
    VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO = 2,
    VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO = 3,
    VK_STRUCTURE_TYPE_SUBMIT_INFO = 4,
    VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO = 5,
    VK_STRUCTURE_TYPE_FENCE_CREATE_INFO = 8,
    VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO = 9,           // task 3-14
    VK_STRUCTURE_TYPE_EVENT_CREATE_INFO = 10,
    VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO = 11,         // task 3-15
    VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO = 12,
    VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO = 14,
    VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO = 15,
    VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO = 16,
    VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO = 18,
    VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO = 19,
    VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO = 20,
    VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO = 22,
    VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO = 23,
    VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO = 24,
    VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO = 25,
    VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO = 26,
    VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO = 27,
    VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO = 28,
    VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO = 30,
    VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO = 31,
    VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO = 32,
    VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO = 33,
    VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO = 34,
    VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET = 35,
    VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO = 37,
    VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO = 38,
    VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO = 39,
    VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO = 40,
    VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO = 42,
    VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO = 43,
    VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER = 44,
    VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER = 45,
    VK_STRUCTURE_TYPE_MEMORY_BARRIER = 46,
    VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR = 1000001000,      // task 3-14
    VK_STRUCTURE_TYPE_PRESENT_INFO_KHR = 1000001001,
    VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR = 1000004000,   // task 3-27
    VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR = 1000006000,
    VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR = 1000008000,   // task 3-33
    VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR = 1000009000,
    VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT = 1000128000,
    VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CALLBACK_DATA_EXT = 1000128003,
    VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT = 1000128004,
};

// VkFormat
enum {
    VK_FORMAT_UNDEFINED = 0,
    VK_FORMAT_R8_UNORM = 9,
    VK_FORMAT_R32_UINT = 98,                           // vertex attributes (task 3-13)
    VK_FORMAT_R32_SFLOAT = 100,
    VK_FORMAT_R32G32_SFLOAT = 103,
    VK_FORMAT_R32G32B32_SFLOAT = 106,
    VK_FORMAT_R32G32B32A32_SFLOAT = 109,
    VK_FORMAT_R8G8B8A8_UNORM = 37,
    VK_FORMAT_R8G8B8A8_SRGB = 43,
    VK_FORMAT_B8G8R8A8_UNORM = 44,
    VK_FORMAT_D24_UNORM_S8_UINT = 129,
    VK_FORMAT_D32_SFLOAT_S8_UINT = 130,
};

// VkImageLayout
enum {
    VK_IMAGE_LAYOUT_UNDEFINED = 0,
    VK_IMAGE_LAYOUT_GENERAL = 1,
    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL = 2,
    VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL = 3,
    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL = 5,
    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL = 6,
    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL = 7,
    VK_IMAGE_LAYOUT_PRESENT_SRC_KHR = 1000001002,      // task 3-14
};

// VkPhysicalDeviceType
enum {
    VK_PHYSICAL_DEVICE_TYPE_OTHER = 0,
    VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU = 1,
    VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU = 2,
    VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU = 3,
    VK_PHYSICAL_DEVICE_TYPE_CPU = 4,
};

// Bits
enum {
    VK_QUEUE_GRAPHICS_BIT = 0x1,

    VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT = 0x1,
    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT = 0x2,
    VK_MEMORY_PROPERTY_HOST_COHERENT_BIT = 0x4,
    VK_MEMORY_PROPERTY_HOST_CACHED_BIT = 0x8,

    VK_SAMPLE_COUNT_1_BIT = 0x1,

    VK_IMAGE_USAGE_TRANSFER_SRC_BIT = 0x1,
    VK_IMAGE_USAGE_TRANSFER_DST_BIT = 0x2,
    VK_IMAGE_USAGE_SAMPLED_BIT = 0x4,
    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT = 0x10,
    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT = 0x20,

    VK_BUFFER_USAGE_TRANSFER_SRC_BIT = 0x1,
    VK_BUFFER_USAGE_TRANSFER_DST_BIT = 0x2,
    VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT = 0x10,
    VK_BUFFER_USAGE_VERTEX_BUFFER_BIT = 0x80,

    VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT = 0x1,
    VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT = 0x80,
    VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT = 0x100,
    VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT = 0x200,
    VK_FORMAT_FEATURE_TRANSFER_SRC_BIT = 0x4000,   // Vulkan 1.1 core
    VK_FORMAT_FEATURE_TRANSFER_DST_BIT = 0x8000,

    VK_IMAGE_ASPECT_COLOR_BIT = 0x1,
    VK_IMAGE_ASPECT_DEPTH_BIT = 0x2,
    VK_IMAGE_ASPECT_STENCIL_BIT = 0x4,

    VK_COMMAND_POOL_CREATE_TRANSIENT_BIT = 0x1,
    VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT = 0x1,
    VK_FENCE_CREATE_SIGNALED_BIT = 0x1,

    VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT = 0x1,
    VK_PIPELINE_STAGE_VERTEX_INPUT_BIT = 0x4,
    VK_PIPELINE_STAGE_VERTEX_SHADER_BIT = 0x8,
    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT = 0x80,
    VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT = 0x100,
    VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT = 0x200,
    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT = 0x400,
    VK_PIPELINE_STAGE_TRANSFER_BIT = 0x1000,
    VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT = 0x2000,
    VK_PIPELINE_STAGE_HOST_BIT = 0x4000,

    VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT = 0x4,
    VK_ACCESS_UNIFORM_READ_BIT = 0x8,
    VK_ACCESS_SHADER_READ_BIT = 0x20,
    VK_ACCESS_COLOR_ATTACHMENT_READ_BIT = 0x80,
    VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT = 0x100,
    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT = 0x200,
    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT = 0x400,
    VK_ACCESS_TRANSFER_READ_BIT = 0x800,
    VK_ACCESS_TRANSFER_WRITE_BIT = 0x1000,
    VK_ACCESS_HOST_READ_BIT = 0x2000,
    VK_ACCESS_HOST_WRITE_BIT = 0x4000,

    VK_SHADER_STAGE_VERTEX_BIT = 0x1,
    VK_SHADER_STAGE_FRAGMENT_BIT = 0x10,
    VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT = 0x1,

    VK_CULL_MODE_NONE = 0,                             // task 3-13
    VK_CULL_MODE_FRONT_BIT = 0x1,
    VK_CULL_MODE_BACK_BIT = 0x2,
    VK_COLOR_COMPONENT_R_BIT = 0x1,
    VK_COLOR_COMPONENT_G_BIT = 0x2,
    VK_COLOR_COMPONENT_B_BIT = 0x4,
    VK_COLOR_COMPONENT_A_BIT = 0x8,

    VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT = 0x1,
    VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT = 0x10,
    VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT = 0x100,
    VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT = 0x1000,
    VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT = 0x1,
    VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT = 0x2,
    VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT = 0x4,
};

// Small enums
enum {
    VK_IMAGE_TYPE_2D = 1,
    VK_IMAGE_TILING_OPTIMAL = 0,
    VK_IMAGE_VIEW_TYPE_2D = 1,
    VK_SHARING_MODE_EXCLUSIVE = 0,
    VK_COMPONENT_SWIZZLE_IDENTITY = 0,
    VK_COMMAND_BUFFER_LEVEL_PRIMARY = 0,
    VK_ATTACHMENT_LOAD_OP_LOAD = 0,
    VK_ATTACHMENT_LOAD_OP_CLEAR = 1,
    VK_ATTACHMENT_LOAD_OP_DONT_CARE = 2,
    VK_ATTACHMENT_STORE_OP_STORE = 0,
    VK_ATTACHMENT_STORE_OP_DONT_CARE = 1,
    VK_PIPELINE_BIND_POINT_GRAPHICS = 0,
    VK_SUBPASS_CONTENTS_INLINE = 0,
    VK_OBJECT_TYPE_BUFFER = 9,
    VK_OBJECT_TYPE_IMAGE = 10,
    VK_OBJECT_TYPE_IMAGE_VIEW = 14,
    VK_OBJECT_TYPE_PIPELINE_LAYOUT = 17,
    VK_OBJECT_TYPE_RENDER_PASS = 18,
    VK_OBJECT_TYPE_DESCRIPTOR_SET_LAYOUT = 20,
    VK_OBJECT_TYPE_SAMPLER = 21,
    VK_OBJECT_TYPE_DESCRIPTOR_SET = 23,
    VK_OBJECT_TYPE_FRAMEBUFFER = 24,
    VK_FILTER_NEAREST = 0,
    VK_FILTER_LINEAR = 1,
    VK_SAMPLER_MIPMAP_MODE_NEAREST = 0,
    VK_SAMPLER_ADDRESS_MODE_REPEAT = 0,
    VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE = 2,
    VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK = 0,
    VK_COMPARE_OP_NEVER = 0,
    VK_COMPARE_OP_LESS_OR_EQUAL = 3,
    VK_COMPARE_OP_ALWAYS = 7,
    VK_DESCRIPTOR_TYPE_SAMPLER = 0,
    VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE = 2,
    VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC = 8,
    VK_OBJECT_TYPE_SHADER_MODULE = 15,                 // task 3-13
    VK_OBJECT_TYPE_PIPELINE = 19,
    VK_VERTEX_INPUT_RATE_VERTEX = 0,
    VK_VERTEX_INPUT_RATE_INSTANCE = 1,
    VK_PRIMITIVE_TOPOLOGY_LINE_LIST = 1,
    VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST = 3,
    VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP = 4,
    VK_POLYGON_MODE_FILL = 0,
    VK_FRONT_FACE_COUNTER_CLOCKWISE = 0,
    VK_FRONT_FACE_CLOCKWISE = 1,
    VK_BLEND_FACTOR_ZERO = 0,
    VK_BLEND_FACTOR_ONE = 1,
    VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA = 7,
    VK_BLEND_OP_ADD = 0,
    VK_STENCIL_OP_KEEP = 0,
    VK_LOGIC_OP_COPY = 3,
    VK_DYNAMIC_STATE_VIEWPORT = 0,
    VK_DYNAMIC_STATE_SCISSOR = 1,
    VK_COLOR_SPACE_SRGB_NONLINEAR_KHR = 0,             // task 3-14
    VK_PRESENT_MODE_IMMEDIATE_KHR = 0,
    VK_PRESENT_MODE_MAILBOX_KHR = 1,
    VK_PRESENT_MODE_FIFO_KHR = 2,
    VK_PRESENT_MODE_FIFO_RELAXED_KHR = 3,
    VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR = 0x1,
    VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR = 0x2,   // task 3-33 (a phone held against its natural orientation)
    VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR = 0x1,
    VK_QUERY_TYPE_TIMESTAMP = 2,                       // task 3-15
    VK_QUERY_RESULT_64_BIT = 0x1,
    VK_QUERY_RESULT_WAIT_BIT = 0x2,
};

// ================================================================ structs (64-bit layouts)
typedef struct VkExtent2D { u32 width; u32 height; } VkExtent2D;
typedef struct VkExtent3D { u32 width; u32 height; u32 depth; } VkExtent3D;
typedef struct VkOffset2D { i32 x; i32 y; } VkOffset2D;
typedef struct VkOffset3D { i32 x; i32 y; i32 z; } VkOffset3D;
typedef struct VkRect2D { VkOffset2D offset; VkExtent2D extent; } VkRect2D;

typedef struct VkApplicationInfo {
    VkStructureType sType;
    const void* pNext;
    const char* pApplicationName;
    u32 applicationVersion;
    const char* pEngineName;
    u32 engineVersion;
    u32 apiVersion;
} VkApplicationInfo;

typedef struct VkInstanceCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkInstanceCreateFlags flags;
    const VkApplicationInfo* pApplicationInfo;
    u32 enabledLayerCount;
    const char* const* ppEnabledLayerNames;
    u32 enabledExtensionCount;
    const char* const* ppEnabledExtensionNames;
} VkInstanceCreateInfo;

typedef struct VkLayerProperties {
    char layerName[VK_MAX_EXTENSION_NAME_SIZE];
    u32 specVersion;
    u32 implementationVersion;
    char description[VK_MAX_DESCRIPTION_SIZE];
} VkLayerProperties;

typedef struct VkExtensionProperties {
    char extensionName[VK_MAX_EXTENSION_NAME_SIZE];
    u32 specVersion;
} VkExtensionProperties;

typedef struct VkPhysicalDeviceLimits {
    u32 maxImageDimension1D;
    u32 maxImageDimension2D;
    u32 maxImageDimension3D;
    u32 maxImageDimensionCube;
    u32 maxImageArrayLayers;
    u32 maxTexelBufferElements;
    u32 maxUniformBufferRange;
    u32 maxStorageBufferRange;
    u32 maxPushConstantsSize;
    u32 maxMemoryAllocationCount;
    u32 maxSamplerAllocationCount;
    VkDeviceSize bufferImageGranularity;
    VkDeviceSize sparseAddressSpaceSize;
    u32 maxBoundDescriptorSets;
    u32 maxPerStageDescriptorSamplers;
    u32 maxPerStageDescriptorUniformBuffers;
    u32 maxPerStageDescriptorStorageBuffers;
    u32 maxPerStageDescriptorSampledImages;
    u32 maxPerStageDescriptorStorageImages;
    u32 maxPerStageDescriptorInputAttachments;
    u32 maxPerStageResources;
    u32 maxDescriptorSetSamplers;
    u32 maxDescriptorSetUniformBuffers;
    u32 maxDescriptorSetUniformBuffersDynamic;
    u32 maxDescriptorSetStorageBuffers;
    u32 maxDescriptorSetStorageBuffersDynamic;
    u32 maxDescriptorSetSampledImages;
    u32 maxDescriptorSetStorageImages;
    u32 maxDescriptorSetInputAttachments;
    u32 maxVertexInputAttributes;
    u32 maxVertexInputBindings;
    u32 maxVertexInputAttributeOffset;
    u32 maxVertexInputBindingStride;
    u32 maxVertexOutputComponents;
    u32 maxTessellationGenerationLevel;
    u32 maxTessellationPatchSize;
    u32 maxTessellationControlPerVertexInputComponents;
    u32 maxTessellationControlPerVertexOutputComponents;
    u32 maxTessellationControlPerPatchOutputComponents;
    u32 maxTessellationControlTotalOutputComponents;
    u32 maxTessellationEvaluationInputComponents;
    u32 maxTessellationEvaluationOutputComponents;
    u32 maxGeometryShaderInvocations;
    u32 maxGeometryInputComponents;
    u32 maxGeometryOutputComponents;
    u32 maxGeometryOutputVertices;
    u32 maxGeometryTotalOutputComponents;
    u32 maxFragmentInputComponents;
    u32 maxFragmentOutputAttachments;
    u32 maxFragmentDualSrcAttachments;
    u32 maxFragmentCombinedOutputResources;
    u32 maxComputeSharedMemorySize;
    u32 maxComputeWorkGroupCount[3];
    u32 maxComputeWorkGroupInvocations;
    u32 maxComputeWorkGroupSize[3];
    u32 subPixelPrecisionBits;
    u32 subTexelPrecisionBits;
    u32 mipmapPrecisionBits;
    u32 maxDrawIndexedIndexValue;
    u32 maxDrawIndirectCount;
    f32 maxSamplerLodBias;
    f32 maxSamplerAnisotropy;
    u32 maxViewports;
    u32 maxViewportDimensions[2];
    f32 viewportBoundsRange[2];
    u32 viewportSubPixelBits;
    u64 minMemoryMapAlignment;                         // size_t
    VkDeviceSize minTexelBufferOffsetAlignment;
    VkDeviceSize minUniformBufferOffsetAlignment;
    VkDeviceSize minStorageBufferOffsetAlignment;
    i32 minTexelOffset;
    u32 maxTexelOffset;
    i32 minTexelGatherOffset;
    u32 maxTexelGatherOffset;
    f32 minInterpolationOffset;
    f32 maxInterpolationOffset;
    u32 subPixelInterpolationOffsetBits;
    u32 maxFramebufferWidth;
    u32 maxFramebufferHeight;
    u32 maxFramebufferLayers;
    VkSampleCountFlags framebufferColorSampleCounts;
    VkSampleCountFlags framebufferDepthSampleCounts;
    VkSampleCountFlags framebufferStencilSampleCounts;
    VkSampleCountFlags framebufferNoAttachmentsSampleCounts;
    u32 maxColorAttachments;
    VkSampleCountFlags sampledImageColorSampleCounts;
    VkSampleCountFlags sampledImageIntegerSampleCounts;
    VkSampleCountFlags sampledImageDepthSampleCounts;
    VkSampleCountFlags sampledImageStencilSampleCounts;
    VkSampleCountFlags storageImageSampleCounts;
    u32 maxSampleMaskWords;
    VkBool32 timestampComputeAndGraphics;
    f32 timestampPeriod;
    u32 maxClipDistances;
    u32 maxCullDistances;
    u32 maxCombinedClipAndCullDistances;
    u32 discreteQueuePriorities;
    f32 pointSizeRange[2];
    f32 lineWidthRange[2];
    f32 pointSizeGranularity;
    f32 lineWidthGranularity;
    VkBool32 strictLines;
    VkBool32 standardSampleLocations;
    VkDeviceSize optimalBufferCopyOffsetAlignment;
    VkDeviceSize optimalBufferCopyRowPitchAlignment;
    VkDeviceSize nonCoherentAtomSize;
} VkPhysicalDeviceLimits;

typedef struct VkPhysicalDeviceSparseProperties {
    VkBool32 residencyStandard2DBlockShape;
    VkBool32 residencyStandard2DMultisampleBlockShape;
    VkBool32 residencyStandard3DBlockShape;
    VkBool32 residencyAlignedMipSize;
    VkBool32 residencyNonResidentStrict;
} VkPhysicalDeviceSparseProperties;

typedef struct VkPhysicalDeviceProperties {
    u32 apiVersion;
    u32 driverVersion;
    u32 vendorID;
    u32 deviceID;
    VkPhysicalDeviceType deviceType;
    char deviceName[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE];
    u8 pipelineCacheUUID[VK_UUID_SIZE];
    VkPhysicalDeviceLimits limits;
    VkPhysicalDeviceSparseProperties sparseProperties;
} VkPhysicalDeviceProperties;

typedef struct VkQueueFamilyProperties {
    VkQueueFlags queueFlags;
    u32 queueCount;
    u32 timestampValidBits;
    VkExtent3D minImageTransferGranularity;
} VkQueueFamilyProperties;

typedef struct VkMemoryType {
    VkMemoryPropertyFlags propertyFlags;
    u32 heapIndex;
} VkMemoryType;

typedef struct VkMemoryHeap {
    VkDeviceSize size;
    VkMemoryHeapFlags flags;
} VkMemoryHeap;

typedef struct VkPhysicalDeviceMemoryProperties {
    u32 memoryTypeCount;
    VkMemoryType memoryTypes[VK_MAX_MEMORY_TYPES];
    u32 memoryHeapCount;
    VkMemoryHeap memoryHeaps[VK_MAX_MEMORY_HEAPS];
} VkPhysicalDeviceMemoryProperties;

typedef struct VkFormatProperties {
    VkFormatFeatureFlags linearTilingFeatures;
    VkFormatFeatureFlags optimalTilingFeatures;
    VkFormatFeatureFlags bufferFeatures;
} VkFormatProperties;

typedef struct VkDeviceQueueCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkDeviceQueueCreateFlags flags;
    u32 queueFamilyIndex;
    u32 queueCount;
    const f32* pQueuePriorities;
} VkDeviceQueueCreateInfo;

typedef struct VkDeviceCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkDeviceCreateFlags flags;
    u32 queueCreateInfoCount;
    const VkDeviceQueueCreateInfo* pQueueCreateInfos;
    u32 enabledLayerCount;                             // deprecated: ignored by Vulkan 1.1 loaders
    const char* const* ppEnabledLayerNames;
    u32 enabledExtensionCount;
    const char* const* ppEnabledExtensionNames;
    const void* pEnabledFeatures;                      // const VkPhysicalDeviceFeatures*; 0 = none
} VkDeviceCreateInfo;

typedef struct VkMemoryAllocateInfo {
    VkStructureType sType;
    const void* pNext;
    VkDeviceSize allocationSize;
    u32 memoryTypeIndex;
} VkMemoryAllocateInfo;

typedef struct VkMemoryRequirements {
    VkDeviceSize size;
    VkDeviceSize alignment;
    u32 memoryTypeBits;
} VkMemoryRequirements;

typedef struct VkImageCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkImageCreateFlags flags;
    VkImageType imageType;
    VkFormat format;
    VkExtent3D extent;
    u32 mipLevels;
    u32 arrayLayers;
    VkSampleCountFlagBits samples;
    VkImageTiling tiling;
    VkImageUsageFlags usage;
    VkSharingMode sharingMode;
    u32 queueFamilyIndexCount;
    const u32* pQueueFamilyIndices;
    VkImageLayout initialLayout;
} VkImageCreateInfo;

typedef struct VkComponentMapping {
    VkComponentSwizzle r;
    VkComponentSwizzle g;
    VkComponentSwizzle b;
    VkComponentSwizzle a;
} VkComponentMapping;

typedef struct VkImageSubresourceRange {
    VkImageAspectFlags aspectMask;
    u32 baseMipLevel;
    u32 levelCount;
    u32 baseArrayLayer;
    u32 layerCount;
} VkImageSubresourceRange;

typedef struct VkImageViewCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkImageViewCreateFlags flags;
    VkImage image;
    VkImageViewType viewType;
    VkFormat format;
    VkComponentMapping components;
    VkImageSubresourceRange subresourceRange;
} VkImageViewCreateInfo;

typedef struct VkBufferCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkBufferCreateFlags flags;
    VkDeviceSize size;
    VkBufferUsageFlags usage;
    VkSharingMode sharingMode;
    u32 queueFamilyIndexCount;
    const u32* pQueueFamilyIndices;
} VkBufferCreateInfo;

typedef struct VkCommandPoolCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkCommandPoolCreateFlags flags;
    u32 queueFamilyIndex;
} VkCommandPoolCreateInfo;

typedef struct VkCommandBufferAllocateInfo {
    VkStructureType sType;
    const void* pNext;
    VkCommandPool commandPool;
    VkCommandBufferLevel level;
    u32 commandBufferCount;
} VkCommandBufferAllocateInfo;

typedef struct VkCommandBufferBeginInfo {
    VkStructureType sType;
    const void* pNext;
    VkCommandBufferUsageFlags flags;
    const void* pInheritanceInfo;                      // const VkCommandBufferInheritanceInfo*; primary buffers: 0
} VkCommandBufferBeginInfo;

typedef struct VkFenceCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkFenceCreateFlags flags;
} VkFenceCreateInfo;

typedef struct VkSubmitInfo {
    VkStructureType sType;
    const void* pNext;
    u32 waitSemaphoreCount;
    const VkSemaphore* pWaitSemaphores;
    const VkPipelineStageFlags* pWaitDstStageMask;
    u32 commandBufferCount;
    const VkCommandBuffer* pCommandBuffers;
    u32 signalSemaphoreCount;
    const VkSemaphore* pSignalSemaphores;
} VkSubmitInfo;

typedef struct VkAttachmentDescription {
    VkAttachmentDescriptionFlags flags;
    VkFormat format;
    VkSampleCountFlagBits samples;
    VkAttachmentLoadOp loadOp;
    VkAttachmentStoreOp storeOp;
    VkAttachmentLoadOp stencilLoadOp;
    VkAttachmentStoreOp stencilStoreOp;
    VkImageLayout initialLayout;
    VkImageLayout finalLayout;
} VkAttachmentDescription;

typedef struct VkAttachmentReference {
    u32 attachment;
    VkImageLayout layout;
} VkAttachmentReference;

typedef struct VkSubpassDescription {
    VkSubpassDescriptionFlags flags;
    VkPipelineBindPoint pipelineBindPoint;
    u32 inputAttachmentCount;
    const VkAttachmentReference* pInputAttachments;
    u32 colorAttachmentCount;
    const VkAttachmentReference* pColorAttachments;
    const VkAttachmentReference* pResolveAttachments;
    const VkAttachmentReference* pDepthStencilAttachment;
    u32 preserveAttachmentCount;
    const u32* pPreserveAttachments;
} VkSubpassDescription;

typedef struct VkSubpassDependency {
    u32 srcSubpass;
    u32 dstSubpass;
    VkPipelineStageFlags srcStageMask;
    VkPipelineStageFlags dstStageMask;
    VkAccessFlags srcAccessMask;
    VkAccessFlags dstAccessMask;
    VkDependencyFlags dependencyFlags;
} VkSubpassDependency;

typedef struct VkRenderPassCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkRenderPassCreateFlags flags;
    u32 attachmentCount;
    const VkAttachmentDescription* pAttachments;
    u32 subpassCount;
    const VkSubpassDescription* pSubpasses;
    u32 dependencyCount;
    const VkSubpassDependency* pDependencies;
} VkRenderPassCreateInfo;

typedef struct VkFramebufferCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkFramebufferCreateFlags flags;
    VkRenderPass renderPass;
    u32 attachmentCount;
    const VkImageView* pAttachments;
    u32 width;
    u32 height;
    u32 layers;
} VkFramebufferCreateInfo;

typedef union VkClearColorValue {
    f32 float32[4];
    i32 int32[4];
    u32 uint32[4];
} VkClearColorValue;

typedef struct VkClearDepthStencilValue {
    f32 depth;
    u32 stencil;
} VkClearDepthStencilValue;

typedef union VkClearValue {
    VkClearColorValue color;
    VkClearDepthStencilValue depthStencil;
} VkClearValue;

typedef struct VkRenderPassBeginInfo {
    VkStructureType sType;
    const void* pNext;
    VkRenderPass renderPass;
    VkFramebuffer framebuffer;
    VkRect2D renderArea;
    u32 clearValueCount;
    const VkClearValue* pClearValues;
} VkRenderPassBeginInfo;

typedef struct VkImageMemoryBarrier {
    VkStructureType sType;
    const void* pNext;
    VkAccessFlags srcAccessMask;
    VkAccessFlags dstAccessMask;
    VkImageLayout oldLayout;
    VkImageLayout newLayout;
    u32 srcQueueFamilyIndex;
    u32 dstQueueFamilyIndex;
    VkImage image;
    VkImageSubresourceRange subresourceRange;
} VkImageMemoryBarrier;

typedef struct VkBufferMemoryBarrier {
    VkStructureType sType;
    const void* pNext;
    VkAccessFlags srcAccessMask;
    VkAccessFlags dstAccessMask;
    u32 srcQueueFamilyIndex;
    u32 dstQueueFamilyIndex;
    VkBuffer buffer;
    VkDeviceSize offset;
    VkDeviceSize size;
} VkBufferMemoryBarrier;

typedef struct VkImageSubresourceLayers {
    VkImageAspectFlags aspectMask;
    u32 mipLevel;
    u32 baseArrayLayer;
    u32 layerCount;
} VkImageSubresourceLayers;

typedef struct VkBufferImageCopy {
    VkDeviceSize bufferOffset;
    u32 bufferRowLength;
    u32 bufferImageHeight;
    VkImageSubresourceLayers imageSubresource;
    VkOffset3D imageOffset;
    VkExtent3D imageExtent;
} VkBufferImageCopy;

typedef struct VkMemoryBarrier {
    VkStructureType sType;
    const void* pNext;
    VkAccessFlags srcAccessMask;
    VkAccessFlags dstAccessMask;
} VkMemoryBarrier;

typedef struct VkBufferCopy {
    VkDeviceSize srcOffset;
    VkDeviceSize dstOffset;
    VkDeviceSize size;
} VkBufferCopy;

// Task 3-12: samplers, descriptor sets, pipeline layouts (and events for the tests).
typedef struct VkSamplerCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkSamplerCreateFlags flags;
    VkFilter magFilter;
    VkFilter minFilter;
    VkSamplerMipmapMode mipmapMode;
    VkSamplerAddressMode addressModeU;
    VkSamplerAddressMode addressModeV;
    VkSamplerAddressMode addressModeW;
    f32 mipLodBias;
    VkBool32 anisotropyEnable;
    f32 maxAnisotropy;
    VkBool32 compareEnable;
    VkCompareOp compareOp;
    f32 minLod;
    f32 maxLod;
    VkBorderColor borderColor;
    VkBool32 unnormalizedCoordinates;
} VkSamplerCreateInfo;

typedef struct VkDescriptorSetLayoutBinding {
    u32 binding;
    VkDescriptorType descriptorType;
    u32 descriptorCount;
    VkShaderStageFlags stageFlags;
    const VkSampler* pImmutableSamplers;
} VkDescriptorSetLayoutBinding;

typedef struct VkDescriptorSetLayoutCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkDescriptorSetLayoutCreateFlags flags;
    u32 bindingCount;
    const VkDescriptorSetLayoutBinding* pBindings;
} VkDescriptorSetLayoutCreateInfo;

typedef struct VkDescriptorPoolSize {
    VkDescriptorType type;
    u32 descriptorCount;
} VkDescriptorPoolSize;

typedef struct VkDescriptorPoolCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkDescriptorPoolCreateFlags flags;
    u32 maxSets;
    u32 poolSizeCount;
    const VkDescriptorPoolSize* pPoolSizes;
} VkDescriptorPoolCreateInfo;

typedef struct VkDescriptorSetAllocateInfo {
    VkStructureType sType;
    const void* pNext;
    VkDescriptorPool descriptorPool;
    u32 descriptorSetCount;
    const VkDescriptorSetLayout* pSetLayouts;
} VkDescriptorSetAllocateInfo;

typedef struct VkDescriptorImageInfo {
    VkSampler sampler;
    VkImageView imageView;
    VkImageLayout imageLayout;
} VkDescriptorImageInfo;

typedef struct VkDescriptorBufferInfo {
    VkBuffer buffer;
    VkDeviceSize offset;
    VkDeviceSize range;
} VkDescriptorBufferInfo;

typedef struct VkWriteDescriptorSet {
    VkStructureType sType;
    const void* pNext;
    VkDescriptorSet dstSet;
    u32 dstBinding;
    u32 dstArrayElement;
    u32 descriptorCount;
    VkDescriptorType descriptorType;
    const VkDescriptorImageInfo* pImageInfo;
    const VkDescriptorBufferInfo* pBufferInfo;
    const u64* pTexelBufferView;                       // const VkBufferView*
} VkWriteDescriptorSet;

typedef struct VkPushConstantRange {
    VkShaderStageFlags stageFlags;
    u32 offset;
    u32 size;
} VkPushConstantRange;

typedef struct VkPipelineLayoutCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkPipelineLayoutCreateFlags flags;
    u32 setLayoutCount;
    const VkDescriptorSetLayout* pSetLayouts;
    u32 pushConstantRangeCount;
    const VkPushConstantRange* pPushConstantRanges;
} VkPipelineLayoutCreateInfo;

typedef struct VkEventCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkEventCreateFlags flags;
} VkEventCreateInfo;

// Task 3-13: shader modules and graphics pipelines, viewport.
typedef struct VkShaderModuleCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkShaderModuleCreateFlags flags;
    u64 codeSize;                                      // size_t: bytes
    const u32* pCode;
} VkShaderModuleCreateInfo;

typedef struct VkSpecializationInfo VkSpecializationInfo;              // only pointed to

typedef struct VkPipelineShaderStageCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkPipelineShaderStageCreateFlags flags;
    VkShaderStageFlags stage;                          // VkShaderStageFlagBits
    VkShaderModule module;
    const char* pName;
    const VkSpecializationInfo* pSpecializationInfo;
} VkPipelineShaderStageCreateInfo;

typedef struct VkVertexInputBindingDescription {
    u32 binding;
    u32 stride;
    VkVertexInputRate inputRate;
} VkVertexInputBindingDescription;

typedef struct VkVertexInputAttributeDescription {
    u32 location;
    u32 binding;
    VkFormat format;
    u32 offset;
} VkVertexInputAttributeDescription;

typedef struct VkPipelineVertexInputStateCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkPipelineVertexInputStateCreateFlags flags;
    u32 vertexBindingDescriptionCount;
    const VkVertexInputBindingDescription* pVertexBindingDescriptions;
    u32 vertexAttributeDescriptionCount;
    const VkVertexInputAttributeDescription* pVertexAttributeDescriptions;
} VkPipelineVertexInputStateCreateInfo;

typedef struct VkPipelineInputAssemblyStateCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkPipelineInputAssemblyStateCreateFlags flags;
    VkPrimitiveTopology topology;
    VkBool32 primitiveRestartEnable;
} VkPipelineInputAssemblyStateCreateInfo;

typedef struct VkViewport {
    f32 x;
    f32 y;
    f32 width;
    f32 height;
    f32 minDepth;
    f32 maxDepth;
} VkViewport;

typedef struct VkPipelineViewportStateCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkPipelineViewportStateCreateFlags flags;
    u32 viewportCount;
    const VkViewport* pViewports;
    u32 scissorCount;
    const VkRect2D* pScissors;
} VkPipelineViewportStateCreateInfo;

typedef struct VkPipelineRasterizationStateCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkPipelineRasterizationStateCreateFlags flags;
    VkBool32 depthClampEnable;
    VkBool32 rasterizerDiscardEnable;
    VkPolygonMode polygonMode;
    VkCullModeFlags cullMode;
    VkFrontFace frontFace;
    VkBool32 depthBiasEnable;
    f32 depthBiasConstantFactor;
    f32 depthBiasClamp;
    f32 depthBiasSlopeFactor;
    f32 lineWidth;
} VkPipelineRasterizationStateCreateInfo;

typedef struct VkPipelineMultisampleStateCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkPipelineMultisampleStateCreateFlags flags;
    VkSampleCountFlagBits rasterizationSamples;
    VkBool32 sampleShadingEnable;
    f32 minSampleShading;
    const u32* pSampleMask;                            // const VkSampleMask*
    VkBool32 alphaToCoverageEnable;
    VkBool32 alphaToOneEnable;
} VkPipelineMultisampleStateCreateInfo;

typedef struct VkStencilOpState {
    VkStencilOp failOp;
    VkStencilOp passOp;
    VkStencilOp depthFailOp;
    VkCompareOp compareOp;
    u32 compareMask;
    u32 writeMask;
    u32 reference;
} VkStencilOpState;

typedef struct VkPipelineDepthStencilStateCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkPipelineDepthStencilStateCreateFlags flags;
    VkBool32 depthTestEnable;
    VkBool32 depthWriteEnable;
    VkCompareOp depthCompareOp;
    VkBool32 depthBoundsTestEnable;
    VkBool32 stencilTestEnable;
    VkStencilOpState front;
    VkStencilOpState back;
    f32 minDepthBounds;
    f32 maxDepthBounds;
} VkPipelineDepthStencilStateCreateInfo;

typedef struct VkPipelineColorBlendAttachmentState {
    VkBool32 blendEnable;
    VkBlendFactor srcColorBlendFactor;
    VkBlendFactor dstColorBlendFactor;
    VkBlendOp colorBlendOp;
    VkBlendFactor srcAlphaBlendFactor;
    VkBlendFactor dstAlphaBlendFactor;
    VkBlendOp alphaBlendOp;
    VkColorComponentFlags colorWriteMask;
} VkPipelineColorBlendAttachmentState;

typedef struct VkPipelineColorBlendStateCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkPipelineColorBlendStateCreateFlags flags;
    VkBool32 logicOpEnable;
    VkLogicOp logicOp;
    u32 attachmentCount;
    const VkPipelineColorBlendAttachmentState* pAttachments;
    f32 blendConstants[4];
} VkPipelineColorBlendStateCreateInfo;

typedef struct VkPipelineDynamicStateCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkPipelineDynamicStateCreateFlags flags;
    u32 dynamicStateCount;
    const VkDynamicState* pDynamicStates;
} VkPipelineDynamicStateCreateInfo;

typedef struct VkGraphicsPipelineCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkPipelineCreateFlags flags;
    u32 stageCount;
    const VkPipelineShaderStageCreateInfo* pStages;
    const VkPipelineVertexInputStateCreateInfo* pVertexInputState;
    const VkPipelineInputAssemblyStateCreateInfo* pInputAssemblyState;
    const void* pTessellationState;                    // const VkPipelineTessellationStateCreateInfo*
    const VkPipelineViewportStateCreateInfo* pViewportState;
    const VkPipelineRasterizationStateCreateInfo* pRasterizationState;
    const VkPipelineMultisampleStateCreateInfo* pMultisampleState;
    const VkPipelineDepthStencilStateCreateInfo* pDepthStencilState;
    const VkPipelineColorBlendStateCreateInfo* pColorBlendState;
    const VkPipelineDynamicStateCreateInfo* pDynamicState;
    VkPipelineLayout layout;
    VkRenderPass renderPass;
    u32 subpass;
    VkPipeline basePipelineHandle;
    i32 basePipelineIndex;
} VkGraphicsPipelineCreateInfo;

// VK_EXT_debug_utils (instance extension; with the Khronos validation layer only, A-18)
typedef struct VkDebugUtilsLabelEXT VkDebugUtilsLabelEXT;              // only pointed to
typedef struct VkDebugUtilsObjectNameInfoEXT {
    VkStructureType sType;
    const void* pNext;
    VkObjectType objectType;
    u64 objectHandle;
    const char* pObjectName;
} VkDebugUtilsObjectNameInfoEXT;

typedef struct VkDebugUtilsMessengerCallbackDataEXT {
    VkStructureType sType;
    const void* pNext;
    VkDebugUtilsMessengerCallbackDataFlagsEXT flags;
    const char* pMessageIdName;
    i32 messageIdNumber;
    const char* pMessage;
    u32 queueLabelCount;
    const VkDebugUtilsLabelEXT* pQueueLabels;
    u32 cmdBufLabelCount;
    const VkDebugUtilsLabelEXT* pCmdBufLabels;
    u32 objectCount;
    const VkDebugUtilsObjectNameInfoEXT* pObjects;
} VkDebugUtilsMessengerCallbackDataEXT;

typedef VkBool32 (*PFN_vkDebugUtilsMessengerCallbackEXT)(VkDebugUtilsMessageSeverityFlagsEXT messageSeverity,
                                                          VkDebugUtilsMessageTypeFlagsEXT messageTypes,
                                                          const VkDebugUtilsMessengerCallbackDataEXT* pCallbackData, void* pUserData);

typedef struct VkDebugUtilsMessengerCreateInfoEXT {
    VkStructureType sType;
    const void* pNext;
    VkDebugUtilsMessengerCreateFlagsEXT flags;
    VkDebugUtilsMessageSeverityFlagsEXT messageSeverity;
    VkDebugUtilsMessageTypeFlagsEXT messageType;
    PFN_vkDebugUtilsMessengerCallbackEXT pfnUserCallback;
    void* pUserData;
} VkDebugUtilsMessengerCreateInfoEXT;

// Task 3-14: semaphores, VK_KHR_surface, VK_KHR_swapchain, VK_KHR_win32_surface.
typedef struct VkSemaphoreCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkSemaphoreCreateFlags flags;
} VkSemaphoreCreateInfo;

typedef struct VkSurfaceCapabilitiesKHR {
    u32 minImageCount;
    u32 maxImageCount;                                 // 0 = no limit
    VkExtent2D currentExtent;                          // 0xFFFFFFFF x 0xFFFFFFFF = the swapchain decides
    VkExtent2D minImageExtent;
    VkExtent2D maxImageExtent;
    u32 maxImageArrayLayers;
    VkSurfaceTransformFlagsKHR supportedTransforms;
    VkSurfaceTransformFlagBitsKHR currentTransform;
    VkCompositeAlphaFlagsKHR supportedCompositeAlpha;
    VkImageUsageFlags supportedUsageFlags;
} VkSurfaceCapabilitiesKHR;

typedef struct VkSurfaceFormatKHR {
    VkFormat format;
    VkColorSpaceKHR colorSpace;
} VkSurfaceFormatKHR;

typedef struct VkSwapchainCreateInfoKHR {
    VkStructureType sType;
    const void* pNext;
    VkSwapchainCreateFlagsKHR flags;
    VkSurfaceKHR surface;
    u32 minImageCount;
    VkFormat imageFormat;
    VkColorSpaceKHR imageColorSpace;
    VkExtent2D imageExtent;
    u32 imageArrayLayers;
    VkImageUsageFlags imageUsage;
    VkSharingMode imageSharingMode;
    u32 queueFamilyIndexCount;
    const u32* pQueueFamilyIndices;
    VkSurfaceTransformFlagBitsKHR preTransform;
    VkCompositeAlphaFlagBitsKHR compositeAlpha;
    VkPresentModeKHR presentMode;
    VkBool32 clipped;
    VkSwapchainKHR oldSwapchain;
} VkSwapchainCreateInfoKHR;

typedef struct VkPresentInfoKHR {
    VkStructureType sType;
    const void* pNext;
    u32 waitSemaphoreCount;
    const VkSemaphore* pWaitSemaphores;
    u32 swapchainCount;
    const VkSwapchainKHR* pSwapchains;
    const u32* pImageIndices;
    VkResult* pResults;
} VkPresentInfoKHR;

// Task 3-15: timestamp queries.
typedef struct VkQueryPoolCreateInfo {
    VkStructureType sType;
    const void* pNext;
    VkQueryPoolCreateFlags flags;
    VkQueryType queryType;
    u32 queryCount;
    VkQueryPipelineStatisticFlags pipelineStatistics;
} VkQueryPoolCreateInfo;

// vulkan_win32.h (not vulkan_core.h: host check vk_layout cannot include it without windows.h, so
// this one struct is pinned by the static assert below only). HINSTANCE and HWND are pointers.
typedef struct VkWin32SurfaceCreateInfoKHR {
    VkStructureType sType;
    const void* pNext;
    VkWin32SurfaceCreateFlagsKHR flags;
    void* hinstance;                                   // HINSTANCE
    void* hwnd;                                        // HWND
} VkWin32SurfaceCreateInfoKHR;

// vulkan_xlib.h and vulkan_wayland.h (task 3-27; like vulkan_win32.h they need the window
// system's headers, so these two are pinned by the static asserts below only). Display*,
// wl_display* and wl_surface* are pointers; an X11 Window is an XID (unsigned long: 64 bits on LP64).
typedef struct VkXlibSurfaceCreateInfoKHR {
    VkStructureType sType;
    const void* pNext;
    VkXlibSurfaceCreateFlagsKHR flags;
    void* dpy;                                         // Display*
    u64 window;                                        // Window
} VkXlibSurfaceCreateInfoKHR;

typedef struct VkWaylandSurfaceCreateInfoKHR {
    VkStructureType sType;
    const void* pNext;
    VkWaylandSurfaceCreateFlagsKHR flags;
    void* display;                                     // struct wl_display*
    void* surface;                                     // struct wl_surface*
} VkWaylandSurfaceCreateInfoKHR;

// vulkan_android.h (task 3-33; like the others it needs the platform's own header for its window
// type, so it is pinned by the static assert below only). ANativeWindow* is a pointer.
typedef struct VkAndroidSurfaceCreateInfoKHR {
    VkStructureType sType;
    const void* pNext;
    VkAndroidSurfaceCreateFlagsKHR flags;
    void* window;                                      // struct ANativeWindow*
} VkAndroidSurfaceCreateInfoKHR;

// Layouts (64-bit), checked against the specification's member order when written; host check
// vk_layout compares all of them with vulkan_core.h where it is installed.
BMF_STATIC_ASSERT(sizeof(VkApplicationInfo) == 48 && offsetof(VkApplicationInfo, apiVersion) == 44, "VkApplicationInfo");
BMF_STATIC_ASSERT(sizeof(VkInstanceCreateInfo) == 64 && offsetof(VkInstanceCreateInfo, ppEnabledExtensionNames) == 56, "VkInstanceCreateInfo");
BMF_STATIC_ASSERT(sizeof(VkLayerProperties) == 520 && sizeof(VkExtensionProperties) == 260, "VkLayerProperties, VkExtensionProperties");
BMF_STATIC_ASSERT(sizeof(VkPhysicalDeviceLimits) == 504 && offsetof(VkPhysicalDeviceLimits, bufferImageGranularity) == 48 &&
                  offsetof(VkPhysicalDeviceLimits, minMemoryMapAlignment) == 304 && offsetof(VkPhysicalDeviceLimits, timestampPeriod) == 424 &&
                  offsetof(VkPhysicalDeviceLimits, nonCoherentAtomSize) == 496, "VkPhysicalDeviceLimits");
BMF_STATIC_ASSERT(sizeof(VkPhysicalDeviceProperties) == 824 && offsetof(VkPhysicalDeviceProperties, limits) == 296 &&
                  offsetof(VkPhysicalDeviceProperties, sparseProperties) == 800, "VkPhysicalDeviceProperties");
BMF_STATIC_ASSERT(sizeof(VkQueueFamilyProperties) == 24, "VkQueueFamilyProperties");
BMF_STATIC_ASSERT(sizeof(VkPhysicalDeviceMemoryProperties) == 520 && offsetof(VkPhysicalDeviceMemoryProperties, memoryHeaps) == 264,
                  "VkPhysicalDeviceMemoryProperties");
BMF_STATIC_ASSERT(sizeof(VkDeviceQueueCreateInfo) == 40 && sizeof(VkDeviceCreateInfo) == 72 && offsetof(VkDeviceCreateInfo, pEnabledFeatures) == 64,
                  "VkDeviceQueueCreateInfo, VkDeviceCreateInfo");
BMF_STATIC_ASSERT(sizeof(VkMemoryAllocateInfo) == 32 && sizeof(VkMemoryRequirements) == 24, "VkMemoryAllocateInfo, VkMemoryRequirements");
BMF_STATIC_ASSERT(sizeof(VkImageCreateInfo) == 88 && offsetof(VkImageCreateInfo, extent) == 28 && offsetof(VkImageCreateInfo, usage) == 56 &&
                  offsetof(VkImageCreateInfo, initialLayout) == 80, "VkImageCreateInfo");
BMF_STATIC_ASSERT(sizeof(VkImageViewCreateInfo) == 80 && offsetof(VkImageViewCreateInfo, subresourceRange) == 56, "VkImageViewCreateInfo");
BMF_STATIC_ASSERT(sizeof(VkBufferCreateInfo) == 56 && offsetof(VkBufferCreateInfo, usage) == 32, "VkBufferCreateInfo");
BMF_STATIC_ASSERT(sizeof(VkCommandPoolCreateInfo) == 24 && sizeof(VkCommandBufferAllocateInfo) == 32 && sizeof(VkCommandBufferBeginInfo) == 32 &&
                  sizeof(VkFenceCreateInfo) == 24, "command pool, buffer, fence infos");
BMF_STATIC_ASSERT(sizeof(VkSubmitInfo) == 72 && offsetof(VkSubmitInfo, pCommandBuffers) == 48, "VkSubmitInfo");
BMF_STATIC_ASSERT(sizeof(VkAttachmentDescription) == 36 && sizeof(VkSubpassDescription) == 72 && sizeof(VkSubpassDependency) == 28 &&
                  sizeof(VkRenderPassCreateInfo) == 64 && sizeof(VkFramebufferCreateInfo) == 64, "render pass and framebuffer infos");
BMF_STATIC_ASSERT(sizeof(VkClearValue) == 16 && sizeof(VkRenderPassBeginInfo) == 64 && offsetof(VkRenderPassBeginInfo, renderArea) == 32,
                  "VkRenderPassBeginInfo");
BMF_STATIC_ASSERT(sizeof(VkImageMemoryBarrier) == 72 && offsetof(VkImageMemoryBarrier, image) == 40 && sizeof(VkBufferMemoryBarrier) == 56,
                  "memory barriers");
BMF_STATIC_ASSERT(sizeof(VkBufferImageCopy) == 56 && offsetof(VkBufferImageCopy, imageExtent) == 44, "VkBufferImageCopy");
BMF_STATIC_ASSERT(sizeof(VkDebugUtilsObjectNameInfoEXT) == 40 && sizeof(VkDebugUtilsMessengerCallbackDataEXT) == 96 &&
                  offsetof(VkDebugUtilsMessengerCallbackDataEXT, pMessage) == 40 && sizeof(VkDebugUtilsMessengerCreateInfoEXT) == 48,
                  "VK_EXT_debug_utils structs");
BMF_STATIC_ASSERT(sizeof(VkMemoryBarrier) == 24 && sizeof(VkBufferCopy) == 24, "VkMemoryBarrier, VkBufferCopy");
BMF_STATIC_ASSERT(sizeof(VkSamplerCreateInfo) == 80 && offsetof(VkSamplerCreateInfo, magFilter) == 20 && offsetof(VkSamplerCreateInfo, mipLodBias) == 44 &&
                  offsetof(VkSamplerCreateInfo, maxLod) == 68 && offsetof(VkSamplerCreateInfo, unnormalizedCoordinates) == 76, "VkSamplerCreateInfo");
BMF_STATIC_ASSERT(sizeof(VkDescriptorSetLayoutBinding) == 24 && sizeof(VkDescriptorSetLayoutCreateInfo) == 32 &&
                  offsetof(VkDescriptorSetLayoutCreateInfo, pBindings) == 24, "descriptor set layout infos");
BMF_STATIC_ASSERT(sizeof(VkDescriptorPoolSize) == 8 && sizeof(VkDescriptorPoolCreateInfo) == 40 && offsetof(VkDescriptorPoolCreateInfo, pPoolSizes) == 32 &&
                  sizeof(VkDescriptorSetAllocateInfo) == 40 && offsetof(VkDescriptorSetAllocateInfo, pSetLayouts) == 32, "descriptor pool infos");
BMF_STATIC_ASSERT(sizeof(VkDescriptorImageInfo) == 24 && sizeof(VkDescriptorBufferInfo) == 24 && sizeof(VkWriteDescriptorSet) == 64 &&
                  offsetof(VkWriteDescriptorSet, descriptorType) == 36 && offsetof(VkWriteDescriptorSet, pBufferInfo) == 48, "VkWriteDescriptorSet");
BMF_STATIC_ASSERT(sizeof(VkPushConstantRange) == 12 && sizeof(VkPipelineLayoutCreateInfo) == 48 &&
                  offsetof(VkPipelineLayoutCreateInfo, pPushConstantRanges) == 40 && sizeof(VkEventCreateInfo) == 24, "VkPipelineLayoutCreateInfo, VkEventCreateInfo");
BMF_STATIC_ASSERT(sizeof(VkShaderModuleCreateInfo) == 40 && offsetof(VkShaderModuleCreateInfo, pCode) == 32 && sizeof(VkPipelineShaderStageCreateInfo) == 48 &&
                  offsetof(VkPipelineShaderStageCreateInfo, module) == 24 && offsetof(VkPipelineShaderStageCreateInfo, pName) == 32, "shader stage infos");
BMF_STATIC_ASSERT(sizeof(VkVertexInputBindingDescription) == 12 && sizeof(VkVertexInputAttributeDescription) == 16 &&
                  sizeof(VkPipelineVertexInputStateCreateInfo) == 48 && offsetof(VkPipelineVertexInputStateCreateInfo, pVertexAttributeDescriptions) == 40 &&
                  sizeof(VkPipelineInputAssemblyStateCreateInfo) == 32, "vertex input and input assembly infos");
BMF_STATIC_ASSERT(sizeof(VkViewport) == 24 && sizeof(VkPipelineViewportStateCreateInfo) == 48 && offsetof(VkPipelineViewportStateCreateInfo, pScissors) == 40,
                  "viewport infos");
BMF_STATIC_ASSERT(sizeof(VkPipelineRasterizationStateCreateInfo) == 64 && offsetof(VkPipelineRasterizationStateCreateInfo, cullMode) == 32 &&
                  offsetof(VkPipelineRasterizationStateCreateInfo, lineWidth) == 56 && sizeof(VkPipelineMultisampleStateCreateInfo) == 48 &&
                  offsetof(VkPipelineMultisampleStateCreateInfo, pSampleMask) == 32, "rasterization and multisample infos");
BMF_STATIC_ASSERT(sizeof(VkStencilOpState) == 28 && sizeof(VkPipelineDepthStencilStateCreateInfo) == 104 &&
                  offsetof(VkPipelineDepthStencilStateCreateInfo, front) == 40 && offsetof(VkPipelineDepthStencilStateCreateInfo, maxDepthBounds) == 100,
                  "depth stencil infos");
BMF_STATIC_ASSERT(sizeof(VkPipelineColorBlendAttachmentState) == 32 && sizeof(VkPipelineColorBlendStateCreateInfo) == 56 &&
                  offsetof(VkPipelineColorBlendStateCreateInfo, blendConstants) == 40 && sizeof(VkPipelineDynamicStateCreateInfo) == 32, "blend and dynamic infos");
BMF_STATIC_ASSERT(sizeof(VkGraphicsPipelineCreateInfo) == 144 && offsetof(VkGraphicsPipelineCreateInfo, layout) == 104 &&
                  offsetof(VkGraphicsPipelineCreateInfo, subpass) == 120 && offsetof(VkGraphicsPipelineCreateInfo, basePipelineIndex) == 136,
                  "VkGraphicsPipelineCreateInfo");
BMF_STATIC_ASSERT(sizeof(VkSemaphoreCreateInfo) == 24 && sizeof(VkSurfaceCapabilitiesKHR) == 52 && offsetof(VkSurfaceCapabilitiesKHR, currentExtent) == 8 &&
                  offsetof(VkSurfaceCapabilitiesKHR, currentTransform) == 40 && offsetof(VkSurfaceCapabilitiesKHR, supportedUsageFlags) == 48 &&
                  sizeof(VkSurfaceFormatKHR) == 8, "surface infos");
BMF_STATIC_ASSERT(sizeof(VkSwapchainCreateInfoKHR) == 104 && offsetof(VkSwapchainCreateInfoKHR, surface) == 24 &&
                  offsetof(VkSwapchainCreateInfoKHR, imageExtent) == 44 && offsetof(VkSwapchainCreateInfoKHR, pQueueFamilyIndices) == 72 &&
                  offsetof(VkSwapchainCreateInfoKHR, presentMode) == 88 && offsetof(VkSwapchainCreateInfoKHR, oldSwapchain) == 96, "VkSwapchainCreateInfoKHR");
BMF_STATIC_ASSERT(sizeof(VkPresentInfoKHR) == 64 && offsetof(VkPresentInfoKHR, pSwapchains) == 40 && offsetof(VkPresentInfoKHR, pResults) == 56,
                  "VkPresentInfoKHR");
BMF_STATIC_ASSERT(sizeof(VkQueryPoolCreateInfo) == 32 && offsetof(VkQueryPoolCreateInfo, queryCount) == 24, "VkQueryPoolCreateInfo");
BMF_STATIC_ASSERT(sizeof(VkWin32SurfaceCreateInfoKHR) == 40 && offsetof(VkWin32SurfaceCreateInfoKHR, hinstance) == 24 &&
                  offsetof(VkWin32SurfaceCreateInfoKHR, hwnd) == 32, "VkWin32SurfaceCreateInfoKHR (vulkan_win32.h)");
BMF_STATIC_ASSERT(sizeof(VkXlibSurfaceCreateInfoKHR) == 40 && offsetof(VkXlibSurfaceCreateInfoKHR, dpy) == 24 &&
                  offsetof(VkXlibSurfaceCreateInfoKHR, window) == 32, "VkXlibSurfaceCreateInfoKHR (vulkan_xlib.h)");
BMF_STATIC_ASSERT(sizeof(VkWaylandSurfaceCreateInfoKHR) == 40 && offsetof(VkWaylandSurfaceCreateInfoKHR, display) == 24 &&
                  offsetof(VkWaylandSurfaceCreateInfoKHR, surface) == 32, "VkWaylandSurfaceCreateInfoKHR (vulkan_wayland.h)");
BMF_STATIC_ASSERT(sizeof(VkAndroidSurfaceCreateInfoKHR) == 32 && offsetof(VkAndroidSurfaceCreateInfoKHR, flags) == 16 &&
                  offsetof(VkAndroidSurfaceCreateInfoKHR, window) == 24, "VkAndroidSurfaceCreateInfoKHR (vulkan_android.h)");

// ================================================================ entry points
// Global (loader) level: vkGetInstanceProcAddr(0, name).
typedef void (*PFN_vkVoidFunction)(void);
typedef PFN_vkVoidFunction (*PFN_vkGetInstanceProcAddr)(VkInstance instance, const char* pName);
typedef VkResult (*PFN_vkEnumerateInstanceVersion)(u32* pApiVersion);
typedef VkResult (*PFN_vkEnumerateInstanceLayerProperties)(u32* pPropertyCount, VkLayerProperties* pProperties);
typedef VkResult (*PFN_vkEnumerateInstanceExtensionProperties)(const char* pLayerName, u32* pPropertyCount, VkExtensionProperties* pProperties);
typedef VkResult (*PFN_vkCreateInstance)(const VkInstanceCreateInfo* pCreateInfo, const void* pAllocator, VkInstance* pInstance);

// Instance level: vkGetInstanceProcAddr(instance, name).
typedef void (*PFN_vkDestroyInstance)(VkInstance instance, const void* pAllocator);
typedef VkResult (*PFN_vkEnumeratePhysicalDevices)(VkInstance instance, u32* pPhysicalDeviceCount, VkPhysicalDevice* pPhysicalDevices);
typedef void (*PFN_vkGetPhysicalDeviceProperties)(VkPhysicalDevice physicalDevice, VkPhysicalDeviceProperties* pProperties);
typedef void (*PFN_vkGetPhysicalDeviceQueueFamilyProperties)(VkPhysicalDevice physicalDevice, u32* pQueueFamilyPropertyCount,
                                                             VkQueueFamilyProperties* pQueueFamilyProperties);
typedef void (*PFN_vkGetPhysicalDeviceMemoryProperties)(VkPhysicalDevice physicalDevice, VkPhysicalDeviceMemoryProperties* pMemoryProperties);
typedef void (*PFN_vkGetPhysicalDeviceFormatProperties)(VkPhysicalDevice physicalDevice, VkFormat format, VkFormatProperties* pFormatProperties);
typedef VkResult (*PFN_vkCreateDevice)(VkPhysicalDevice physicalDevice, const VkDeviceCreateInfo* pCreateInfo, const void* pAllocator, VkDevice* pDevice);
typedef PFN_vkVoidFunction (*PFN_vkGetDeviceProcAddr)(VkDevice device, const char* pName);
typedef VkResult (*PFN_vkCreateDebugUtilsMessengerEXT)(VkInstance instance, const VkDebugUtilsMessengerCreateInfoEXT* pCreateInfo,
                                                       const void* pAllocator, VkDebugUtilsMessengerEXT* pMessenger);
typedef void (*PFN_vkDestroyDebugUtilsMessengerEXT)(VkInstance instance, VkDebugUtilsMessengerEXT messenger, const void* pAllocator);
typedef VkResult (*PFN_vkSetDebugUtilsObjectNameEXT)(VkDevice device, const VkDebugUtilsObjectNameInfoEXT* pNameInfo);
// Task 3-14 (instance level).
typedef VkResult (*PFN_vkEnumerateDeviceExtensionProperties)(VkPhysicalDevice physicalDevice, const char* pLayerName, u32* pPropertyCount,
                                                            VkExtensionProperties* pProperties);
typedef void (*PFN_vkDestroySurfaceKHR)(VkInstance instance, VkSurfaceKHR surface, const void* pAllocator);
typedef VkResult (*PFN_vkGetPhysicalDeviceSurfaceSupportKHR)(VkPhysicalDevice physicalDevice, u32 queueFamilyIndex, VkSurfaceKHR surface, VkBool32* pSupported);
typedef VkResult (*PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR)(VkPhysicalDevice physicalDevice, VkSurfaceKHR surface,
                                                                 VkSurfaceCapabilitiesKHR* pSurfaceCapabilities);
typedef VkResult (*PFN_vkGetPhysicalDeviceSurfaceFormatsKHR)(VkPhysicalDevice physicalDevice, VkSurfaceKHR surface, u32* pSurfaceFormatCount,
                                                            VkSurfaceFormatKHR* pSurfaceFormats);
typedef VkResult (*PFN_vkGetPhysicalDeviceSurfacePresentModesKHR)(VkPhysicalDevice physicalDevice, VkSurfaceKHR surface, u32* pPresentModeCount,
                                                                 VkPresentModeKHR* pPresentModes);
typedef VkResult (*PFN_vkCreateWin32SurfaceKHR)(VkInstance instance, const VkWin32SurfaceCreateInfoKHR* pCreateInfo, const void* pAllocator,
                                               VkSurfaceKHR* pSurface);
typedef VkResult (*PFN_vkCreateXlibSurfaceKHR)(VkInstance instance, const VkXlibSurfaceCreateInfoKHR* pCreateInfo, const void* pAllocator,
                                              VkSurfaceKHR* pSurface);   // task 3-27
typedef VkResult (*PFN_vkCreateWaylandSurfaceKHR)(VkInstance instance, const VkWaylandSurfaceCreateInfoKHR* pCreateInfo, const void* pAllocator,
                                                 VkSurfaceKHR* pSurface);
typedef VkResult (*PFN_vkCreateAndroidSurfaceKHR)(VkInstance instance, const VkAndroidSurfaceCreateInfoKHR* pCreateInfo, const void* pAllocator,
                                                 VkSurfaceKHR* pSurface);   // task 3-33

// Device level: vkGetDeviceProcAddr(device, name).
typedef void (*PFN_vkDestroyDevice)(VkDevice device, const void* pAllocator);
typedef void (*PFN_vkGetDeviceQueue)(VkDevice device, u32 queueFamilyIndex, u32 queueIndex, VkQueue* pQueue);
typedef VkResult (*PFN_vkDeviceWaitIdle)(VkDevice device);
typedef VkResult (*PFN_vkAllocateMemory)(VkDevice device, const VkMemoryAllocateInfo* pAllocateInfo, const void* pAllocator, VkDeviceMemory* pMemory);
typedef void (*PFN_vkFreeMemory)(VkDevice device, VkDeviceMemory memory, const void* pAllocator);
typedef VkResult (*PFN_vkMapMemory)(VkDevice device, VkDeviceMemory memory, VkDeviceSize offset, VkDeviceSize size, VkMemoryMapFlags flags, void** ppData);
typedef void (*PFN_vkUnmapMemory)(VkDevice device, VkDeviceMemory memory);
typedef VkResult (*PFN_vkCreateImage)(VkDevice device, const VkImageCreateInfo* pCreateInfo, const void* pAllocator, VkImage* pImage);
typedef void (*PFN_vkDestroyImage)(VkDevice device, VkImage image, const void* pAllocator);
typedef void (*PFN_vkGetImageMemoryRequirements)(VkDevice device, VkImage image, VkMemoryRequirements* pMemoryRequirements);
typedef VkResult (*PFN_vkBindImageMemory)(VkDevice device, VkImage image, VkDeviceMemory memory, VkDeviceSize memoryOffset);
typedef VkResult (*PFN_vkCreateImageView)(VkDevice device, const VkImageViewCreateInfo* pCreateInfo, const void* pAllocator, VkImageView* pView);
typedef void (*PFN_vkDestroyImageView)(VkDevice device, VkImageView imageView, const void* pAllocator);
typedef VkResult (*PFN_vkCreateBuffer)(VkDevice device, const VkBufferCreateInfo* pCreateInfo, const void* pAllocator, VkBuffer* pBuffer);
typedef void (*PFN_vkDestroyBuffer)(VkDevice device, VkBuffer buffer, const void* pAllocator);
typedef void (*PFN_vkGetBufferMemoryRequirements)(VkDevice device, VkBuffer buffer, VkMemoryRequirements* pMemoryRequirements);
typedef VkResult (*PFN_vkBindBufferMemory)(VkDevice device, VkBuffer buffer, VkDeviceMemory memory, VkDeviceSize memoryOffset);
typedef VkResult (*PFN_vkCreateCommandPool)(VkDevice device, const VkCommandPoolCreateInfo* pCreateInfo, const void* pAllocator, VkCommandPool* pCommandPool);
typedef void (*PFN_vkDestroyCommandPool)(VkDevice device, VkCommandPool commandPool, const void* pAllocator);
typedef VkResult (*PFN_vkResetCommandPool)(VkDevice device, VkCommandPool commandPool, VkCommandPoolResetFlags flags);
typedef VkResult (*PFN_vkAllocateCommandBuffers)(VkDevice device, const VkCommandBufferAllocateInfo* pAllocateInfo, VkCommandBuffer* pCommandBuffers);
typedef VkResult (*PFN_vkBeginCommandBuffer)(VkCommandBuffer commandBuffer, const VkCommandBufferBeginInfo* pBeginInfo);
typedef VkResult (*PFN_vkEndCommandBuffer)(VkCommandBuffer commandBuffer);
typedef VkResult (*PFN_vkCreateFence)(VkDevice device, const VkFenceCreateInfo* pCreateInfo, const void* pAllocator, VkFence* pFence);
typedef void (*PFN_vkDestroyFence)(VkDevice device, VkFence fence, const void* pAllocator);
typedef VkResult (*PFN_vkResetFences)(VkDevice device, u32 fenceCount, const VkFence* pFences);
typedef VkResult (*PFN_vkWaitForFences)(VkDevice device, u32 fenceCount, const VkFence* pFences, VkBool32 waitAll, u64 timeout);
typedef VkResult (*PFN_vkQueueSubmit)(VkQueue queue, u32 submitCount, const VkSubmitInfo* pSubmits, VkFence fence);
typedef VkResult (*PFN_vkCreateRenderPass)(VkDevice device, const VkRenderPassCreateInfo* pCreateInfo, const void* pAllocator, VkRenderPass* pRenderPass);
typedef void (*PFN_vkDestroyRenderPass)(VkDevice device, VkRenderPass renderPass, const void* pAllocator);
typedef VkResult (*PFN_vkCreateFramebuffer)(VkDevice device, const VkFramebufferCreateInfo* pCreateInfo, const void* pAllocator, VkFramebuffer* pFramebuffer);
typedef void (*PFN_vkDestroyFramebuffer)(VkDevice device, VkFramebuffer framebuffer, const void* pAllocator);
typedef void (*PFN_vkCmdBeginRenderPass)(VkCommandBuffer commandBuffer, const VkRenderPassBeginInfo* pRenderPassBegin, VkSubpassContents contents);
typedef void (*PFN_vkCmdEndRenderPass)(VkCommandBuffer commandBuffer);
typedef void (*PFN_vkCmdPipelineBarrier)(VkCommandBuffer commandBuffer, VkPipelineStageFlags srcStageMask, VkPipelineStageFlags dstStageMask,
                                         VkDependencyFlags dependencyFlags, u32 memoryBarrierCount, const VkMemoryBarrier* pMemoryBarriers,
                                         u32 bufferMemoryBarrierCount, const VkBufferMemoryBarrier* pBufferMemoryBarriers,
                                         u32 imageMemoryBarrierCount, const VkImageMemoryBarrier* pImageMemoryBarriers);
typedef void (*PFN_vkCmdCopyImageToBuffer)(VkCommandBuffer commandBuffer, VkImage srcImage, VkImageLayout srcImageLayout, VkBuffer dstBuffer,
                                           u32 regionCount, const VkBufferImageCopy* pRegions);
// Task 3-13.
typedef VkResult (*PFN_vkCreateShaderModule)(VkDevice device, const VkShaderModuleCreateInfo* pCreateInfo, const void* pAllocator, VkShaderModule* pShaderModule);
typedef void (*PFN_vkDestroyShaderModule)(VkDevice device, VkShaderModule shaderModule, const void* pAllocator);
typedef VkResult (*PFN_vkCreateGraphicsPipelines)(VkDevice device, VkPipelineCache pipelineCache, u32 createInfoCount, const VkGraphicsPipelineCreateInfo* pCreateInfos,
                                                  const void* pAllocator, VkPipeline* pPipelines);
typedef void (*PFN_vkDestroyPipeline)(VkDevice device, VkPipeline pipeline, const void* pAllocator);
typedef void (*PFN_vkCmdBindPipeline)(VkCommandBuffer commandBuffer, VkPipelineBindPoint pipelineBindPoint, VkPipeline pipeline);
typedef void (*PFN_vkCmdBindDescriptorSets)(VkCommandBuffer commandBuffer, VkPipelineBindPoint pipelineBindPoint, VkPipelineLayout layout, u32 firstSet,
                                            u32 descriptorSetCount, const VkDescriptorSet* pDescriptorSets, u32 dynamicOffsetCount, const u32* pDynamicOffsets);
typedef void (*PFN_vkCmdBindVertexBuffers)(VkCommandBuffer commandBuffer, u32 firstBinding, u32 bindingCount, const VkBuffer* pBuffers, const VkDeviceSize* pOffsets);
typedef void (*PFN_vkCmdDraw)(VkCommandBuffer commandBuffer, u32 vertexCount, u32 instanceCount, u32 firstVertex, u32 firstInstance);
typedef void (*PFN_vkCmdSetViewport)(VkCommandBuffer commandBuffer, u32 firstViewport, u32 viewportCount, const VkViewport* pViewports);
typedef void (*PFN_vkCmdSetScissor)(VkCommandBuffer commandBuffer, u32 firstScissor, u32 scissorCount, const VkRect2D* pScissors);
// Task 3-12.
typedef void (*PFN_vkCmdCopyBuffer)(VkCommandBuffer commandBuffer, VkBuffer srcBuffer, VkBuffer dstBuffer, u32 regionCount, const VkBufferCopy* pRegions);
typedef void (*PFN_vkCmdCopyBufferToImage)(VkCommandBuffer commandBuffer, VkBuffer srcBuffer, VkImage dstImage, VkImageLayout dstImageLayout,
                                           u32 regionCount, const VkBufferImageCopy* pRegions);
typedef void (*PFN_vkCmdFillBuffer)(VkCommandBuffer commandBuffer, VkBuffer dstBuffer, VkDeviceSize dstOffset, VkDeviceSize size, u32 data);
typedef VkResult (*PFN_vkCreateSampler)(VkDevice device, const VkSamplerCreateInfo* pCreateInfo, const void* pAllocator, VkSampler* pSampler);
typedef void (*PFN_vkDestroySampler)(VkDevice device, VkSampler sampler, const void* pAllocator);
typedef VkResult (*PFN_vkCreateDescriptorSetLayout)(VkDevice device, const VkDescriptorSetLayoutCreateInfo* pCreateInfo, const void* pAllocator,
                                                    VkDescriptorSetLayout* pSetLayout);
typedef void (*PFN_vkDestroyDescriptorSetLayout)(VkDevice device, VkDescriptorSetLayout descriptorSetLayout, const void* pAllocator);
typedef VkResult (*PFN_vkCreateDescriptorPool)(VkDevice device, const VkDescriptorPoolCreateInfo* pCreateInfo, const void* pAllocator,
                                               VkDescriptorPool* pDescriptorPool);
typedef void (*PFN_vkDestroyDescriptorPool)(VkDevice device, VkDescriptorPool descriptorPool, const void* pAllocator);
typedef VkResult (*PFN_vkAllocateDescriptorSets)(VkDevice device, const VkDescriptorSetAllocateInfo* pAllocateInfo, VkDescriptorSet* pDescriptorSets);
typedef VkResult (*PFN_vkFreeDescriptorSets)(VkDevice device, VkDescriptorPool descriptorPool, u32 descriptorSetCount, const VkDescriptorSet* pDescriptorSets);
typedef void (*PFN_vkUpdateDescriptorSets)(VkDevice device, u32 descriptorWriteCount, const VkWriteDescriptorSet* pDescriptorWrites,
                                           u32 descriptorCopyCount, const void* pDescriptorCopies);   // const VkCopyDescriptorSet*
typedef VkResult (*PFN_vkCreatePipelineLayout)(VkDevice device, const VkPipelineLayoutCreateInfo* pCreateInfo, const void* pAllocator,
                                               VkPipelineLayout* pPipelineLayout);
typedef void (*PFN_vkDestroyPipelineLayout)(VkDevice device, VkPipelineLayout pipelineLayout, const void* pAllocator);
typedef VkResult (*PFN_vkCreateEvent)(VkDevice device, const VkEventCreateInfo* pCreateInfo, const void* pAllocator, VkEvent* pEvent);
typedef void (*PFN_vkDestroyEvent)(VkDevice device, VkEvent event, const void* pAllocator);
typedef VkResult (*PFN_vkSetEvent)(VkDevice device, VkEvent event);
typedef void (*PFN_vkCmdWaitEvents)(VkCommandBuffer commandBuffer, u32 eventCount, const VkEvent* pEvents, VkPipelineStageFlags srcStageMask,
                                    VkPipelineStageFlags dstStageMask, u32 memoryBarrierCount, const VkMemoryBarrier* pMemoryBarriers,
                                    u32 bufferMemoryBarrierCount, const VkBufferMemoryBarrier* pBufferMemoryBarriers,
                                    u32 imageMemoryBarrierCount, const VkImageMemoryBarrier* pImageMemoryBarriers);
// Task 3-14 (device level).
typedef VkResult (*PFN_vkCreateSemaphore)(VkDevice device, const VkSemaphoreCreateInfo* pCreateInfo, const void* pAllocator, VkSemaphore* pSemaphore);
typedef void (*PFN_vkDestroySemaphore)(VkDevice device, VkSemaphore semaphore, const void* pAllocator);
typedef VkResult (*PFN_vkCreateSwapchainKHR)(VkDevice device, const VkSwapchainCreateInfoKHR* pCreateInfo, const void* pAllocator, VkSwapchainKHR* pSwapchain);
typedef void (*PFN_vkDestroySwapchainKHR)(VkDevice device, VkSwapchainKHR swapchain, const void* pAllocator);
typedef VkResult (*PFN_vkGetSwapchainImagesKHR)(VkDevice device, VkSwapchainKHR swapchain, u32* pSwapchainImageCount, VkImage* pSwapchainImages);
typedef VkResult (*PFN_vkAcquireNextImageKHR)(VkDevice device, VkSwapchainKHR swapchain, u64 timeout, VkSemaphore semaphore, VkFence fence, u32* pImageIndex);
typedef VkResult (*PFN_vkQueuePresentKHR)(VkQueue queue, const VkPresentInfoKHR* pPresentInfo);
// Task 3-15 (device level).
typedef VkResult (*PFN_vkCreateQueryPool)(VkDevice device, const VkQueryPoolCreateInfo* pCreateInfo, const void* pAllocator, VkQueryPool* pQueryPool);
typedef void (*PFN_vkDestroyQueryPool)(VkDevice device, VkQueryPool queryPool, const void* pAllocator);
typedef void (*PFN_vkCmdResetQueryPool)(VkCommandBuffer commandBuffer, VkQueryPool queryPool, u32 firstQuery, u32 queryCount);
typedef void (*PFN_vkCmdWriteTimestamp)(VkCommandBuffer commandBuffer, VkPipelineStageFlags pipelineStage, VkQueryPool queryPool, u32 query);   // VkPipelineStageFlagBits
typedef VkResult (*PFN_vkGetQueryPoolResults)(VkDevice device, VkQueryPool queryPool, u32 firstQuery, u32 queryCount, u64 dataSize, void* pData,
                                              VkDeviceSize stride, VkQueryResultFlags flags);   // dataSize: size_t
typedef VkResult (*PFN_vkGetFenceStatus)(VkDevice device, VkFence fence);

#endif // BMF_VK_API_H
