// gpu_metal_options.h: the MTLCompileOptions the Metal backend (gpu_metal.c, task 3-43) compiles
// every generated MSL library with, as data, so the rule is unit-tested on every OS (the test
// gpu.metal_compile_options; compiled into every test runner, like apple_objc.h's tables).
//
// D-14 as amended 2026-12-06 (docs/decisions.md): Apple has no shader compiler on Windows, so the
// Metal backend compiles the generated MSL source at startup (newLibraryWithSource:options:error:)
// and the result must be IEEE, like every other backend's (the golden images' parity tolerance
// assumes it; 3-05's MSL notes): fast math off. MTLCompileOptions has `mathMode` (macOS 15, iOS 18;
// MTLMathModeSafe = 0) with `mathFloatingPointFunctions` (MTLMathFloatingPointFunctionsPrecise = 1)
// where the OS has them, else the older `fastMathEnabled` (NO = 0). The language version is MSL
// 2.3 (MTLLanguageVersion2_3 = (2 << 16) + 3), what tools/shader writes (`-std=macos-metal2.3`).
// `when_available`: set only where the options object responds to the setter (respondsToSelector:);
// `exclusive_with`: an entry set only where the one it names was not (the old switch where the
// new mode exists).

typedef struct gpu_metal_compile_option {
    const char* setter;          // the selector's name
    u64 value;                   // NSUInteger or BOOL value
    b32 when_available;          // 1: only where respondsToSelector: says yes
    i32 exclusive_with;          // index of the entry that replaces this one where it was set, or -1
} gpu_metal_compile_option;

enum { GPU_METAL_LANGUAGE_VERSION = (2 << 16) + 3, GPU_METAL_MATH_MODE_SAFE = 0, GPU_METAL_FUNCTIONS_PRECISE = 1 };

static const gpu_metal_compile_option GPU_METAL_COMPILE_OPTIONS[4] = {
    { "setLanguageVersion:", GPU_METAL_LANGUAGE_VERSION, 0, -1 },
    { "setMathMode:", GPU_METAL_MATH_MODE_SAFE, 1, -1 },
    { "setMathFloatingPointFunctions:", GPU_METAL_FUNCTIONS_PRECISE, 1, -1 },
    { "setFastMathEnabled:", 0, 0, 1 },   // NO; only where setMathMode: is missing (it is deprecated there)
};
enum { GPU_METAL_COMPILE_OPTION_COUNT = (i32)(sizeof GPU_METAL_COMPILE_OPTIONS / sizeof GPU_METAL_COMPILE_OPTIONS[0]) };
