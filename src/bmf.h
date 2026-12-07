// bmf.h: the public API of bmf, the bazimazi framework (SPEC §16, task 1A-24).
//
// The only header a game includes. A game is one C file (games/<name>/game.c, D-11) that includes
// this header and defines bmf_game() (see "The game model", the last section). Everything else
// under src/ is internal to the engine and may change at any time; API.md is generated from this
// file (signatures and contract comments).
//
// Conventions (SPEC §16):
// - Names: functions bmf_<module>_<verb>[_<noun>], types bmf_<noun>, enum values
//   BMF_<MODULE>_<VALUE>, constants BMF_<NAME>.
// - Contracts: every function has a contract comment directly above it, or above the group of
//   declarations it belongs to (no blank line in between): what it does, preconditions,
//   ownership and lifetime, cost, and whether it is allowed in tick. A rule stated in a section's
//   introduction applies to every function of that section.
// - "Allowed in tick" means the function is deterministic (bit-identical on every target, D-37)
//   and may be called from the game's tick, directly or indirectly. A function whose contract or
//   section does not say so must not be called from tick.
// - Threads: pure functions (math, SIMD, hashing, sorting, strings, an RNG on its own state) may
//   run on any thread. Everything else is main thread only; game callbacks run on the main thread.
// - Errors: functions that can fail because of the outside world return bmf_err and write
//   results through out-params (last). Programmer errors (bad index, broken precondition) are
//   BMF_ASSERTs, checked in debug builds.
// - Structs up to 16 bytes are passed by value, larger ones by const pointer.
// - Counts and indices are i32; handles, bit sets and hashes are u32/u64 (D-15).
// - Compatibility (API version 1): the API is what API.md and its module files show; declarations
//   marked "Engine side" are not API. Structs named *_desc may gain fields at their end (zero keeps
//   the earlier behavior): fill them with designated initializers ({ .field = x }, { 0 }) or their
//   _default() constructor, never positionally (`build test` checks every game). Every other
//   struct has a fixed layout. A breaking change bumps BMF_API_VERSION, with a migration note.
#ifndef BMF_H
#define BMF_H

#include <stddef.h>   // offsetof, size_t (compiler-provided freestanding header, D-02)

// Version of the public API a game was compiled against (bmf_game_desc.api_version; the runtime
// refuses a game built against another). 1 since the Phase 2 freeze; additive changes keep it (R7).
#define BMF_API_VERSION 1

// ================================================================================================
// Types, platform macros, asserts (SPEC §5.1, D-15)
// ================================================================================================
// ---------------------------------------------------------------- types (SPEC §5.1)
// No C runtime: struct copies, `= { 0 }` and large initializers may compile to memcpy, memset,
// memmove or memcmp calls, which bmf defines on every target, so games may rely on them; no
// other libc function exists. Varargs wrappers use __builtin_va_list / __builtin_va_start /
// __builtin_va_end with bmf_fmt_va (no stdarg.h).
typedef signed char        i8;
typedef short              i16;
typedef int                i32;
typedef long long          i64;
typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned           u32;
typedef unsigned long long u64;
typedef float              f32;
typedef double             f64;
typedef i32                b32;

// Result of a function that can fail (SPEC §16). Results go through out-params. Closed enum:
// modules add values here, never their own error types.
typedef enum bmf_err {
    BMF_OK = 0,
    BMF_ERR_INVALID = 1,     // malformed input (parse error, bad argument value from outside)
    BMF_ERR_RANGE = 2,       // well-formed but out of the representable range
    BMF_ERR_NOT_FOUND = 3,   // a file or path does not exist
    BMF_ERR_IO = 4,          // the OS refused or failed a file operation (access denied, disk full, locked)
    BMF_ERR_UNSUPPORTED = 5, // the active backend or device cannot do this (e.g. a GPU readback on the null backend)
    BMF_ERR_PENDING = 6,     // an asynchronous operation has not finished yet; call again later
} bmf_err;

#define BMF_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)

BMF_STATIC_ASSERT(sizeof(i8) == 1 && sizeof(u8) == 1, "8-bit types");
BMF_STATIC_ASSERT(sizeof(i16) == 2 && sizeof(u16) == 2, "16-bit types");
BMF_STATIC_ASSERT(sizeof(i32) == 4 && sizeof(u32) == 4, "32-bit types");
BMF_STATIC_ASSERT(sizeof(i64) == 8 && sizeof(u64) == 8, "64-bit types");
BMF_STATIC_ASSERT(sizeof(f32) == 4 && sizeof(f64) == 8, "float types");

// ---------------------------------------------------------------- platform and architecture
// Build macros, each 0 or 1 (the preprocessor blocks that set them are left out of API.md):
// BMF_OS_WINDOWS, BMF_OS_WEB, BMF_OS_LINUX, BMF_OS_ANDROID, BMF_OS_MACOS, BMF_OS_IOS and
// BMF_ARCH_X64, BMF_ARCH_WASM32, BMF_ARCH_ARM64 name the target (BMF_OS_LINUX is 0 on Android,
// BMF_OS_MACOS is 0 on iOS); BMF_DEBUG is 1 in debug builds,
// BMF_SANITIZE in sanitizer builds. BMF_EXPORT marks a function exported from the game DLL (bmf_game).

#if defined(_WIN32)
#define BMF_OS_WINDOWS 1
#elif defined(__wasm__)
#define BMF_OS_WEB 1
#elif defined(__ANDROID__)
#define BMF_OS_ANDROID 1
#elif defined(__linux__) && !defined(__ANDROID__)
#define BMF_OS_LINUX 1
#elif defined(__APPLE__) && defined(__ENVIRONMENT_IPHONE_OS_VERSION_MIN_REQUIRED__)
#define BMF_OS_IOS 1
#elif defined(__APPLE__) && defined(__ENVIRONMENT_MAC_OS_X_VERSION_MIN_REQUIRED__)
#define BMF_OS_MACOS 1
#else
#error "bmf: unsupported OS"
#endif
#ifndef BMF_OS_WINDOWS
#define BMF_OS_WINDOWS 0
#endif
#ifndef BMF_OS_WEB
#define BMF_OS_WEB 0
#endif
#ifndef BMF_OS_LINUX
#define BMF_OS_LINUX 0
#endif
#ifndef BMF_OS_ANDROID
#define BMF_OS_ANDROID 0
#endif
#ifndef BMF_OS_MACOS
#define BMF_OS_MACOS 0
#endif
#ifndef BMF_OS_IOS
#define BMF_OS_IOS 0
#endif

#if defined(__x86_64__)
#define BMF_ARCH_X64 1
#elif defined(__wasm32__)
#define BMF_ARCH_WASM32 1
#elif defined(__aarch64__)
#define BMF_ARCH_ARM64 1
#else
#error "bmf: unsupported architecture"
#endif
#ifndef BMF_ARCH_X64
#define BMF_ARCH_X64 0
#endif
#ifndef BMF_ARCH_WASM32
#define BMF_ARCH_WASM32 0
#endif
#ifndef BMF_ARCH_ARM64
#define BMF_ARCH_ARM64 0
#endif

#ifndef BMF_DEBUG
#define BMF_DEBUG 0
#endif
// BMF_AGENT=1 keeps the agent tools (control protocol, profiler zones, the full log) in a release
// build (perf testing, SPEC §11); debug builds always have them. BMF_TOOLS_ENABLED says which.
#ifndef BMF_AGENT
#define BMF_AGENT 0
#endif
#define BMF_TOOLS_ENABLED (BMF_DEBUG || BMF_AGENT)
#ifndef BMF_SANITIZE
#define BMF_SANITIZE 0
#endif

#if BMF_OS_WINDOWS
#define BMF_EXPORT __declspec(dllexport)
#else
#define BMF_EXPORT __attribute__((visibility("default")))
#endif

// ---------------------------------------------------------------- fatal errors and asserts
// Engine side (games do not call it; left out of API.md): the fatal-error hook behind BMF_ASSERT
// and bmf_panic. Reports `what` with file and line (plus the crash dump in debug and BMF_AGENT
// runtimes) and returns; the caller traps. Any thread.
void bmf_platform_fatal(const char* file, i32 line, const char* kind, const char* what);

// Reports a failed assert and stops the process (called by BMF_ASSERT). Never returns. Any thread.
// O(1) plus writing the report.
static inline __attribute__((noreturn, noinline, cold)) void bmf_assert_fail(const char* file, i32 line, const char* expr) {
    bmf_platform_fatal(file, line, "assert", expr);
    __builtin_trap();
}

// Reports an unrecoverable runtime error (corrupt data, out of memory: not programmer errors,
// which are BMF_ASSERTs) and stops the process, in debug and release. Never returns. Any thread.
// The crash report carries the return address instead of a file and line. O(1) plus the report.
static inline __attribute__((noreturn, noinline, cold)) void bmf_panic(const char* message) {
    bmf_platform_fatal("?", 0, "panic", message);
    __builtin_trap();
}

// BMF_ASSERT(cond) checks programmer errors in debug builds and compiles to nothing in release.
#if BMF_DEBUG
#define BMF_ASSERT(cond) ((cond) ? (void)0 : bmf_assert_fail(__FILE__, __LINE__, #cond))
#else
#define BMF_ASSERT(cond) ((void)0)
#endif

// ================================================================================================
// Memory: arenas, scratch arenas, pools (SPEC §5.2, D-16, D-39)
// ================================================================================================
// Games get two arenas from the engine (bmf_ctx.level, bmf_ctx.frame) and allocate from them;
// they never reserve memory themselves. An arena or pool is used by one thread at a time.
// Allocating is allowed in tick (arena memory is not part of the state block; data derived from
// the state may live there, D-21), but nothing in the state block may point into an arena.
// ---------------------------------------------------------------- arena
// Linear allocator over a reserved address range. Memory is committed on demand in 64 KiB
// granules and stays committed after pop/reset. One never-committed guard granule follows the
// reserved range, so running off the end faults instead of corrupting the next arena.
// Debug builds fill pushed bytes with 0xCD and popped/reset bytes with 0xDD. Games read the
// fields and never write them.
typedef struct bmf_arena {
    u8* base;
    i64 reserved;     // usable bytes (guard granule not included)
    i64 committed;
    i64 used;
    i64 high_water;   // max `used` ever reached (reported by the `mem` protocol command)
    const char* name;
} bmf_arena;

// Returns `size` bytes aligned to `align` (power of two, 1..4096). Contents are undefined
// (0xCD in debug); use bmf_arena_push_zero for zeroed memory. Panics when the arena's reserve
// is exhausted (a memory budget error, D-39). O(1) plus commit cost on growth.
void* bmf_arena_push_aligned(bmf_arena* a, i64 size, i64 align);

// bmf_arena_push_aligned with 16-byte alignment (the default). O(1) plus commit cost on growth.
void* bmf_arena_push(bmf_arena* a, i64 size);

// Like bmf_arena_push_aligned, but zero-filled. O(size).
void* bmf_arena_push_zero(bmf_arena* a, i64 size, i64 align);

// Current position, for bmf_arena_pop_to. O(1).
i64 bmf_arena_mark(const bmf_arena* a);

// Frees everything pushed after `mark`. O(1) (O(popped bytes) in debug for the 0xDD fill).
void bmf_arena_pop_to(bmf_arena* a, i64 mark);

// Frees everything. Keeps memory committed. O(1) (O(used bytes) in debug for the 0xDD fill).
void bmf_arena_reset(bmf_arena* a);

// ---------------------------------------------------------------- scratch arenas
// Two scratch arenas so a function can use scratch memory while its caller holds the other one:
// pass the arena your caller gave you as `conflict` and you get the other. Always pair
// bmf_scratch_begin with bmf_scratch_end.
// Main thread only (job workers have no scratch arenas).
typedef struct bmf_scratch {
    bmf_arena* arena;
    i64 mark;
} bmf_scratch;

// Starts using a scratch arena: the one that is not `conflict` (0 when the caller holds none).
// Returns the arena and its current mark. O(1).
bmf_scratch bmf_scratch_begin(const bmf_arena* conflict);

// Frees everything pushed onto s.arena since the matching bmf_scratch_begin. O(1) (O(freed
// bytes) in debug).
void bmf_scratch_end(bmf_scratch s);

// ---------------------------------------------------------------- memory budget (D-16, D-39)
// Arena sizes a game asks for (bmf_game_desc.memory), in bytes; 0 = the default. The engine
// reserves them at startup; running past one is a fatal memory-budget error naming the arena.
// The same sizes on every target. On the web a reservation costs real memory (wasm memory has no
// holes), so ask for what the game uses: the protocol's `mem` shows each arena's high water. The
// engine's own arenas in `mem` (game_state's address range, replay.*) are not in this budget and
// commit only what they use; the engine does not use the game's scratch arenas.
typedef struct bmf_memory_desc {
    i64 permanent;   // default 8 MiB
    i64 level;       // default 16 MiB
    i64 frame;       // default 12 MiB (draw2d takes 56 bytes per instance of its capacity every
                     // frame, 3.7 MiB for the default 65 536, plus up to 64 bytes per instance drawn while it sorts)
    i64 scratch;     // each of the two; default 4 MiB
    i32 max_draw_instances;   // shapes, glyph strokes and sprites per frame; default 65 536 (task 2-05).
                              // Past it submits are dropped; size `frame` to about 120 bytes per instance
} bmf_memory_desc;

// ---------------------------------------------------------------- pool (pointer-free)
// Fixed-capacity slot allocator with generational handles. It allocates slot indices only: the
// caller keeps item data in its own arrays indexed by slot index. All state is in `bmf_pool` plus
// one caller-owned `bmf_pool_slot[capacity]` array, so a pool can live inside the game state block.
typedef u32 bmf_handle;   // index:20 | generation:12. 0 is never a valid handle.

enum { BMF_POOL_MAX_CAPACITY = (1 << 20) - 1, BMF_HANDLE_GENERATION_BITS = 12 };

typedef struct bmf_pool_slot {
    u32 generation;   // 1..4095 while in use or after first use; bit 31 = alive
    i32 link;         // alive: position in the dense list; free: next free slot (-1 = end)
    i32 dense;        // dense list element at this position: slot index of a live item
} bmf_pool_slot;

typedef struct bmf_pool {
    i32 capacity;
    i32 live_count;   // dense list length
    i32 free_head;    // first free slot, -1 when full
    i32 high_water;   // max live_count ever reached
} bmf_pool;

// Prepares a pool of `capacity` slots (1..BMF_POOL_MAX_CAPACITY). O(capacity).
void bmf_pool_init(bmf_pool* p, bmf_pool_slot* slots, i32 capacity);

// Takes a free slot. Returns its handle, or 0 when the pool is full. O(1).
bmf_handle bmf_pool_alloc(bmf_pool* p, bmf_pool_slot* slots);

// Releases a live handle (asserts it is valid). Its generation advances, so copies of the handle
// become stale. O(1). Changes the dense order (the last live item moves into the hole).
void bmf_pool_free(bmf_pool* p, bmf_pool_slot* slots, bmf_handle h);

// True if `h` refers to a live slot of this pool. O(1).
// Limit: 12-bit generations wrap after 4095 reuses of one slot, after which a very old stale
// handle to that slot compares valid again.
b32 bmf_pool_valid(const bmf_pool* p, const bmf_pool_slot* slots, bmf_handle h);

// Slot index of a live handle (asserts it is valid). O(1).
i32 bmf_pool_index(const bmf_pool* p, const bmf_pool_slot* slots, bmf_handle h);

// Dense iteration: for (i32 i = 0; i < p->live_count; i++) { i32 slot = bmf_pool_dense_slot(slots, i); ... }
// The order depends only on the sequence of alloc/free calls (deterministic). O(1).
static inline i32 bmf_pool_dense_slot(const bmf_pool_slot* slots, i32 i) { return slots[i].dense; }

// Handle of the live item in `slot`. O(1).
bmf_handle bmf_pool_handle_of(const bmf_pool_slot* slots, i32 slot);

// ================================================================================================
// Deterministic math: scalars, vectors, rotations, transforms, rectangles, colors (SPEC §5.3, D-17, D-37)
// ================================================================================================
// Every function in this section returns bit-identical results on every target (x64 SSE, wasm32, arm64)
// and at every optimization level. They use only IEEE basic operations (+ - * / sqrt), the
// exact rounding instructions (floor/ceil/trunc), compares and integer arithmetic. Transcendental
// functions compute in f64 and round to f32 once at the end. All are O(1) and allowed in `tick`.
//
// Accuracy: every transcendental function is faithfully rounded (max error < 1 ULP); sqrt, floor,
// ceil, round, trunc, fabs, fmin, fmax and fmod are exact.
//
// Domain rules: NaN and Inf MUST NOT reach the state block (D-37 rule 11). The functions follow
// C99 Annex F for special inputs (NaN in gives NaN out, sin(Inf) is NaN, log(0) is -Inf, and so
// on), so callers must keep inputs inside the documented domain.
//
// Large worlds (f32 far from the origin): positions are f32 everywhere (state, physics, draw2d,
// the GPU), and the step between neighboring f32 values grows with the magnitude: 0.001 at 10^4,
// 0.0078 at 10^5, 0.0625 at 10^6 (1/16 px when the unit is a pixel), 1 at 10^7; above 2^24
// (16 777 216) not every integer exists. A sum smaller than half a step is lost (at 10^6, a body
// creeping 0.03 units per tick stops), and draw shapes snap and jitter. Keep every position below
// about 10^5 units with origin rebasing per region (no wider types, D-37): keep an i32 region
// counter in the state; when the focus (player or camera target) passes +-R from the origin
// (R a power of two, e.g. 4096 units), subtract the same whole R from every position in the
// state on that tick (bodies with bmf_phys_body_set_transform; the camera and particles in the
// presentation block) and add 1 to the counter. It is deterministic like any tick code (the
// subtraction is exact for positions within [R/2, 2R]); the true position is region * R + x,
// computed in i32 or f64 where it is shown (distance, score), never fed back into the state.
#define BMF_PI      3.14159265358979323846f
#define BMF_TAU      6.28318530717958647692f
#define BMF_HALF_PI  1.57079632679489661923f
#define BMF_F32_MAX  3.40282346638528859812e+38f
#define BMF_F32_EPSILON 1.1920928955078125e-07f   // 2^-23: the gap between 1 and the next f32

// ---------------------------------------------------------------- bit access
// Reinterprets the bits of a float as an unsigned integer and back. O(1). Allowed in tick.
static inline u32 bmf_f32_bits(f32 x) { u32 u; __builtin_memcpy(&u, &x, 4); return u; }
static inline f32 bmf_f32_from_bits(u32 u) { f32 x; __builtin_memcpy(&x, &u, 4); return x; }
static inline u64 bmf_f64_bits(f64 x) { u64 u; __builtin_memcpy(&u, &x, 8); return u; }
static inline f64 bmf_f64_from_bits(u64 u) { f64 x; __builtin_memcpy(&x, &u, 8); return x; }

// ---------------------------------------------------------------- exact operations (inline)

// Square root, the IEEE instruction (sqrtss / f32.sqrt): correctly rounded. Domain x >= 0
// (sqrt(-0) is -0; negative x gives NaN). O(1). Allowed in tick.
static inline f32 bmf_sqrtf(f32 x) { return __builtin_sqrtf(x); }

// |x|, by clearing the sign bit. Exact. O(1). Allowed in tick.
static inline f32 bmf_fabsf(f32 x) { return bmf_f32_from_bits(bmf_f32_bits(x) & 0x7FFFFFFFu); }

// Rounding to an integral value, exact. floor/ceil/trunc compile to one instruction (roundss with
// SSE4.1, part of x86-64-v2; f32.floor/ceil/trunc on wasm). Signed zeros and large values pass
// through unchanged. O(1). Allowed in tick.
static inline f32 bmf_floorf(f32 x) { return __builtin_floorf(x); }
static inline f32 bmf_ceilf(f32 x)  { return __builtin_ceilf(x); }
static inline f32 bmf_truncf(f32 x) { return __builtin_truncf(x); }

// Rounds half away from zero (C roundf): 0.5 -> 1, -0.5 -> -1, 0.49999997 -> 0. Exact. O(1).
// Allowed in tick.
static inline f32 bmf_roundf(f32 x) {
    if (!(bmf_fabsf(x) < 8388608.0f)) return x;   // |x| >= 2^23 is already integral; also Inf, NaN
    f32 t = __builtin_truncf(x);
    f32 d = x - t;                                  // the fractional part, exact
    f32 adjust = (d >= 0.5f ? 1.0f : 0.0f) - (d <= -0.5f ? 1.0f : 0.0f);   // selects, no branches
    f32 r = t + adjust;
    return bmf_f32_from_bits(bmf_f32_bits(r) | (bmf_f32_bits(x) & 0x80000000u));   // sign of x (round(-0.3) = -0)
}

// The smaller / larger of a and b with defined edge cases: -0 is smaller than +0, and if one
// operand is NaN the other is returned. Unlike minss/f32.min these agree on every target. O(1).
// Allowed in tick.
static inline f32 bmf_fminf(f32 a, f32 b) {
    if (a < b) return a;
    if (b < a) return b;
    if (a == b) return bmf_f32_from_bits(bmf_f32_bits(a) | bmf_f32_bits(b));   // min(-0, +0) = -0
    return a != a ? b : a;
}
static inline f32 bmf_fmaxf(f32 a, f32 b) {
    if (a > b) return a;
    if (b > a) return b;
    if (a == b) return bmf_f32_from_bits(bmf_f32_bits(a) & bmf_f32_bits(b));   // max(-0, +0) = +0
    return a != a ? b : a;
}

// Float to int, truncating toward zero and saturating: values >= 2^31 give INT32_MAX, values
// <= -2^31 give INT32_MIN, NaN gives 0. The ONLY allowed float-to-int conversion in simulation
// code (D-37 rule 12): a raw cast of an out-of-range value differs between x64 and wasm. O(1).
// Allowed in tick.
static inline i32 bmf_f32_to_i32(f32 x) {
    if (x != x) return 0;
    if (x >= 2147483648.0f) return 2147483647;
    if (x <= -2147483648.0f) return -2147483647 - 1;
    return (i32)x;   // in range: identical on every target
}

// ---------------------------------------------------------------- transcendental functions
// All: faithfully rounded (max error < 1 ULP), O(1), allowed in tick. Cost is a few tens of
// f64 operations; numbers are in src/base/README.md.

// sin, cos, tan of x radians, any finite x (exact range reduction, also for |x| up to 3.4e38).
// Inf or NaN gives NaN. bmf_sincosf returns exactly bmf_sinf(x) and bmf_cosf(x) at lower cost.
f32 bmf_sinf(f32 x);
f32 bmf_cosf(f32 x);
void bmf_sincosf(f32 x, f32* sin_out, f32* cos_out);
f32 bmf_tanf(f32 x);

// Inverse trigonometric functions, in radians. asin: [-pi/2, pi/2], acos: [0, pi], domain
// [-1, 1] (outside gives NaN). atan: (-pi/2, pi/2), any x.
f32 bmf_asinf(f32 x);
f32 bmf_acosf(f32 x);
f32 bmf_atanf(f32 x);

// Angle of the vector (x, y) in [-pi, pi]. atan2(0, 0) is 0, atan2(+-0, -0) is +-pi (C99).
f32 bmf_atan2f(f32 y, f32 x);

// e^x and 2^x. Overflow (x > 88.72 for exp, x >= 128 for exp2) gives +Inf, large negative x
// gives 0, results in the denormal range are rounded correctly. exp2 of an integer is exact.
f32 bmf_expf(f32 x);
f32 bmf_exp2f(f32 x);

// Natural and base-2 logarithm. Domain x > 0 (denormals included). log(0) is -Inf, negative x
// gives NaN. log2 of a power of two is exact.
f32 bmf_logf(f32 x);
f32 bmf_log2f(f32 x);

// x^y with C99 special cases (pow(x, 0) = 1, pow(1, y) = 1, negative x needs an integer y or
// gives NaN, pow(0, negative) = +Inf). Exact for exact powers such as pow(2, 10) or pow(4, 0.5).
f32 bmf_powf(f32 x, f32 y);

// Remainder of x / y with the sign of x (C fmodf), computed exactly. y == 0, x = Inf or NaN
// gives NaN.
f32 bmf_fmodf(f32 x, f32 y);

// sqrt(x^2 + y^2) without intermediate overflow or underflow. Inf if either is Inf.
f32 bmf_hypotf(f32 x, f32 y);

// ---------------------------------------------------------------- scalar helpers (1A-04b)
// All: O(1), exact operation order as written (deterministic), allowed in tick.

// a + (b - a) * t. Exact at t = 0; at t = 1 it can differ from b by rounding.
static inline f32 bmf_lerpf(f32 a, f32 b, f32 t) { return a + (b - a) * t; }

// x limited to [lo, hi] (lo <= hi). NaN gives lo.
static inline f32 bmf_clampf(f32 x, f32 lo, f32 hi) { return bmf_fminf(bmf_fmaxf(x, lo), hi); }
static inline f32 bmf_saturatef(f32 x) { return bmf_clampf(x, 0.0f, 1.0f); }
static inline i32 bmf_clamp_i32(i32 x, i32 lo, i32 hi) { return x < lo ? lo : x > hi ? hi : x; }
static inline i32 bmf_min_i32(i32 a, i32 b) { return a < b ? a : b; }
static inline i32 bmf_max_i32(i32 a, i32 b) { return a > b ? a : b; }

// Hermite step: 0 for x <= edge0, 1 for x >= edge1, t*t*(3 - 2t) between. edge0 != edge1.
static inline f32 bmf_smoothstepf(f32 edge0, f32 edge1, f32 x) {
    f32 t = bmf_saturatef((x - edge0) / (edge1 - edge0));
    return t * t * (3.0f - 2.0f * t);
}

// ---------------------------------------------------------------- vectors (1A-04b)
// Plain structs passed by value; every operation is a static inline function with a fixed
// operation order. All: O(1), allowed in tick. Lengths use the sqrt instruction, never rsqrt.

typedef struct bmf_v2 { f32 x, y; } bmf_v2;
typedef struct bmf_v3 { f32 x, y, z; } bmf_v3;
typedef struct bmf_v4 { f32 x, y, z, w; } bmf_v4;

// Construction and component-wise arithmetic (mul: per component; div: real division, s != 0).
static inline bmf_v2 bmf_v2_make(f32 x, f32 y) { bmf_v2 r = { x, y }; return r; }
static inline bmf_v2 bmf_v2_add(bmf_v2 a, bmf_v2 b) { bmf_v2 r = { a.x + b.x, a.y + b.y }; return r; }
static inline bmf_v2 bmf_v2_sub(bmf_v2 a, bmf_v2 b) { bmf_v2 r = { a.x - b.x, a.y - b.y }; return r; }
static inline bmf_v2 bmf_v2_mul(bmf_v2 a, bmf_v2 b) { bmf_v2 r = { a.x * b.x, a.y * b.y }; return r; }   // per component
static inline bmf_v2 bmf_v2_scale(bmf_v2 a, f32 s) { bmf_v2 r = { a.x * s, a.y * s }; return r; }
static inline bmf_v2 bmf_v2_div(bmf_v2 a, f32 s) { bmf_v2 r = { a.x / s, a.y / s }; return r; }       // real division, s != 0
static inline bmf_v2 bmf_v2_neg(bmf_v2 a) { bmf_v2 r = { -a.x, -a.y }; return r; }
// a + b * s (two roundings: no FMA).
static inline bmf_v2 bmf_v2_add_scaled(bmf_v2 a, bmf_v2 b, f32 s) { bmf_v2 r = { a.x + b.x * s, a.y + b.y * s }; return r; }
static inline f32 bmf_v2_dot(bmf_v2 a, bmf_v2 b) { return a.x * b.x + a.y * b.y; }
// z of the 3D cross product: positive when b is counter-clockwise from a.
static inline f32 bmf_v2_cross(bmf_v2 a, bmf_v2 b) { return a.x * b.y - a.y * b.x; }
// Rotated 90 degrees counter-clockwise: (-y, x).
static inline bmf_v2 bmf_v2_perp(bmf_v2 a) { bmf_v2 r = { -a.y, a.x }; return r; }
static inline f32 bmf_v2_length_sq(bmf_v2 a) { return a.x * a.x + a.y * a.y; }
static inline f32 bmf_v2_length(bmf_v2 a) { return bmf_sqrtf(a.x * a.x + a.y * a.y); }
static inline f32 bmf_v2_distance_sq(bmf_v2 a, bmf_v2 b) { return bmf_v2_length_sq(bmf_v2_sub(a, b)); }
static inline f32 bmf_v2_distance(bmf_v2 a, bmf_v2 b) { return bmf_v2_length(bmf_v2_sub(a, b)); }
// a / |a|, or (0, 0) when |a| is 0 (no NaN). Overflows to Inf/NaN for |a| > 1.8e19 (length_sq overflow).
static inline bmf_v2 bmf_v2_normalize_or_zero(bmf_v2 a) {
    f32 len = bmf_v2_length(a);
    if (len == 0.0f) return bmf_v2_make(0.0f, 0.0f);
    return bmf_v2_div(a, len);
}
static inline bmf_v2 bmf_v2_lerp(bmf_v2 a, bmf_v2 b, f32 t) { return bmf_v2_make(bmf_lerpf(a.x, b.x, t), bmf_lerpf(a.y, b.y, t)); }
static inline bmf_v2 bmf_v2_min(bmf_v2 a, bmf_v2 b) { return bmf_v2_make(bmf_fminf(a.x, b.x), bmf_fminf(a.y, b.y)); }
static inline bmf_v2 bmf_v2_max(bmf_v2 a, bmf_v2 b) { return bmf_v2_make(bmf_fmaxf(a.x, b.x), bmf_fmaxf(a.y, b.y)); }
static inline bmf_v2 bmf_v2_abs(bmf_v2 a) { return bmf_v2_make(bmf_fabsf(a.x), bmf_fabsf(a.y)); }
static inline bmf_v2 bmf_v2_clamp(bmf_v2 a, bmf_v2 lo, bmf_v2 hi) { return bmf_v2_make(bmf_clampf(a.x, lo.x, hi.x), bmf_clampf(a.y, lo.y, hi.y)); }
// Exact component equality (+0 == -0).
static inline b32 bmf_v2_equal(bmf_v2 a, bmf_v2 b) { return a.x == b.x && a.y == b.y; }

// bmf_v3: the bmf_v2 operations in 3D, plus the cross product.
static inline bmf_v3 bmf_v3_make(f32 x, f32 y, f32 z) { bmf_v3 r = { x, y, z }; return r; }
static inline bmf_v3 bmf_v3_add(bmf_v3 a, bmf_v3 b) { bmf_v3 r = { a.x + b.x, a.y + b.y, a.z + b.z }; return r; }
static inline bmf_v3 bmf_v3_sub(bmf_v3 a, bmf_v3 b) { bmf_v3 r = { a.x - b.x, a.y - b.y, a.z - b.z }; return r; }
static inline bmf_v3 bmf_v3_mul(bmf_v3 a, bmf_v3 b) { bmf_v3 r = { a.x * b.x, a.y * b.y, a.z * b.z }; return r; }
static inline bmf_v3 bmf_v3_scale(bmf_v3 a, f32 s) { bmf_v3 r = { a.x * s, a.y * s, a.z * s }; return r; }
static inline bmf_v3 bmf_v3_div(bmf_v3 a, f32 s) { bmf_v3 r = { a.x / s, a.y / s, a.z / s }; return r; }
static inline bmf_v3 bmf_v3_neg(bmf_v3 a) { bmf_v3 r = { -a.x, -a.y, -a.z }; return r; }
static inline f32 bmf_v3_dot(bmf_v3 a, bmf_v3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline bmf_v3 bmf_v3_cross(bmf_v3 a, bmf_v3 b) {
    bmf_v3 r = { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
    return r;
}
static inline f32 bmf_v3_length_sq(bmf_v3 a) { return bmf_v3_dot(a, a); }
static inline f32 bmf_v3_length(bmf_v3 a) { return bmf_sqrtf(bmf_v3_dot(a, a)); }
static inline bmf_v3 bmf_v3_normalize_or_zero(bmf_v3 a) {
    f32 len = bmf_v3_length(a);
    if (len == 0.0f) return bmf_v3_make(0.0f, 0.0f, 0.0f);
    return bmf_v3_div(a, len);
}
static inline bmf_v3 bmf_v3_lerp(bmf_v3 a, bmf_v3 b, f32 t) {
    return bmf_v3_make(bmf_lerpf(a.x, b.x, t), bmf_lerpf(a.y, b.y, t), bmf_lerpf(a.z, b.z, t));
}
static inline bmf_v3 bmf_v3_min(bmf_v3 a, bmf_v3 b) { return bmf_v3_make(bmf_fminf(a.x, b.x), bmf_fminf(a.y, b.y), bmf_fminf(a.z, b.z)); }
static inline bmf_v3 bmf_v3_max(bmf_v3 a, bmf_v3 b) { return bmf_v3_make(bmf_fmaxf(a.x, b.x), bmf_fmaxf(a.y, b.y), bmf_fmaxf(a.z, b.z)); }

// bmf_v4: component-wise arithmetic, dot product and lerp.
static inline bmf_v4 bmf_v4_make(f32 x, f32 y, f32 z, f32 w) { bmf_v4 r = { x, y, z, w }; return r; }
static inline bmf_v4 bmf_v4_add(bmf_v4 a, bmf_v4 b) { bmf_v4 r = { a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w }; return r; }
static inline bmf_v4 bmf_v4_sub(bmf_v4 a, bmf_v4 b) { bmf_v4 r = { a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w }; return r; }
static inline bmf_v4 bmf_v4_mul(bmf_v4 a, bmf_v4 b) { bmf_v4 r = { a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w }; return r; }
static inline bmf_v4 bmf_v4_scale(bmf_v4 a, f32 s) { bmf_v4 r = { a.x * s, a.y * s, a.z * s, a.w * s }; return r; }
static inline f32 bmf_v4_dot(bmf_v4 a, bmf_v4 b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
static inline bmf_v4 bmf_v4_lerp(bmf_v4 a, bmf_v4 b, f32 t) {
    return bmf_v4_make(bmf_lerpf(a.x, b.x, t), bmf_lerpf(a.y, b.y, t), bmf_lerpf(a.z, b.z, t), bmf_lerpf(a.w, b.w, t));
}

// ---------------------------------------------------------------- rotation (1A-04b)
// A 2D rotation stored as its cosine and sine, so applying it needs no trig. Composing many
// rotations drifts from unit length slowly; re-create from an angle or call bmf_rot_normalize.
typedef struct bmf_rot { f32 c, s; } bmf_rot;

// No rotation (cos 1, sin 0).
static inline bmf_rot bmf_rot_identity(void) { bmf_rot r = { 1.0f, 0.0f }; return r; }
// From an angle in radians (counter-clockwise), via bmf_sincosf.
static inline bmf_rot bmf_rot_from_angle(f32 radians) { bmf_rot r; bmf_sincosf(radians, &r.s, &r.c); return r; }
// The angle in (-pi, pi], via bmf_atan2f.
static inline f32 bmf_rot_angle(bmf_rot r) { return bmf_atan2f(r.s, r.c); }
// Rotation by a then b (angles add).
static inline bmf_rot bmf_rot_mul(bmf_rot a, bmf_rot b) {
    bmf_rot r = { a.c * b.c - a.s * b.s, a.s * b.c + a.c * b.s };
    return r;
}
static inline bmf_rot bmf_rot_inverse(bmf_rot r) { bmf_rot i = { r.c, -r.s }; return i; }
// Back to unit length; the identity if both parts are 0.
static inline bmf_rot bmf_rot_normalize(bmf_rot r) {
    f32 len = bmf_sqrtf(r.c * r.c + r.s * r.s);
    if (len == 0.0f) return bmf_rot_identity();
    bmf_rot n = { r.c / len, r.s / len };
    return n;
}
static inline bmf_v2 bmf_rot_apply(bmf_rot r, bmf_v2 v) {
    bmf_v2 o = { r.c * v.x - r.s * v.y, r.s * v.x + r.c * v.y };
    return o;
}
static inline bmf_v2 bmf_rot_apply_inverse(bmf_rot r, bmf_v2 v) {
    bmf_v2 o = { r.c * v.x + r.s * v.y, r.c * v.y - r.s * v.x };
    return o;
}

// ---------------------------------------------------------------- 2D affine transform (1A-04b)
// p' = x_axis * p.x + y_axis * p.y + origin (column vectors: the images of (1,0), (0,1) and the
// origin). bmf_m3x2_mul(a, b) applies b first, then a.
typedef struct bmf_m3x2 { bmf_v2 x_axis, y_axis, origin; } bmf_m3x2;

// The identity and a pure translation by `t`.
static inline bmf_m3x2 bmf_m3x2_identity(void) { bmf_m3x2 m = { { 1.0f, 0.0f }, { 0.0f, 1.0f }, { 0.0f, 0.0f } }; return m; }
static inline bmf_m3x2 bmf_m3x2_translation(bmf_v2 t) { bmf_m3x2 m = { { 1.0f, 0.0f }, { 0.0f, 1.0f }, t }; return m; }
// Translate * rotate * scale: scales first, then rotates, then moves to `position`.
static inline bmf_m3x2 bmf_m3x2_trs(bmf_v2 position, bmf_rot rotation, bmf_v2 scale) {
    bmf_m3x2 m;
    m.x_axis = bmf_v2_make(rotation.c * scale.x, rotation.s * scale.x);
    m.y_axis = bmf_v2_make(-rotation.s * scale.y, rotation.c * scale.y);
    m.origin = position;
    return m;
}
static inline bmf_v2 bmf_m3x2_apply_point(bmf_m3x2 m, bmf_v2 p) {
    bmf_v2 r = { m.x_axis.x * p.x + m.y_axis.x * p.y + m.origin.x, m.x_axis.y * p.x + m.y_axis.y * p.y + m.origin.y };
    return r;
}
// Direction: no translation.
static inline bmf_v2 bmf_m3x2_apply_vector(bmf_m3x2 m, bmf_v2 v) {
    bmf_v2 r = { m.x_axis.x * v.x + m.y_axis.x * v.y, m.x_axis.y * v.x + m.y_axis.y * v.y };
    return r;
}
static inline bmf_m3x2 bmf_m3x2_mul(bmf_m3x2 a, bmf_m3x2 b) {
    bmf_m3x2 m;
    m.x_axis = bmf_m3x2_apply_vector(a, b.x_axis);
    m.y_axis = bmf_m3x2_apply_vector(a, b.y_axis);
    m.origin = bmf_m3x2_apply_point(a, b.origin);
    return m;
}
static inline f32 bmf_m3x2_determinant(bmf_m3x2 m) { return m.x_axis.x * m.y_axis.y - m.y_axis.x * m.x_axis.y; }
// Inverse transform. Precondition: determinant != 0 (asserted in debug).
static inline bmf_m3x2 bmf_m3x2_inverse(bmf_m3x2 m) {
    f32 det = bmf_m3x2_determinant(m);
    BMF_ASSERT(det != 0.0f);
    f32 inv = 1.0f / det;
    bmf_m3x2 r;
    r.x_axis = bmf_v2_make(m.y_axis.y * inv, -m.x_axis.y * inv);
    r.y_axis = bmf_v2_make(-m.y_axis.x * inv, m.x_axis.x * inv);
    r.origin = bmf_v2_neg(bmf_m3x2_apply_vector(r, m.origin));
    return r;
}

// ---------------------------------------------------------------- rectangles (1A-04b)
// bmf_rect: position and size, half-open [x, x + w) x [y, y + h) (pixels, UV rects, UI).
// bmf_aabb: closed box [min, max] (geometry, physics). Touching boxes overlap.
typedef struct bmf_rect { f32 x, y, w, h; } bmf_rect;
typedef struct bmf_aabb { bmf_v2 min, max; } bmf_aabb;

// Construction, half-open point test, center, and the closed box with the same extent.
static inline bmf_rect bmf_rect_make(f32 x, f32 y, f32 w, f32 h) { bmf_rect r = { x, y, w, h }; return r; }
static inline b32 bmf_rect_contains(bmf_rect r, bmf_v2 p) { return p.x >= r.x && p.x < r.x + r.w && p.y >= r.y && p.y < r.y + r.h; }
static inline bmf_v2 bmf_rect_center(bmf_rect r) { return bmf_v2_make(r.x + r.w * 0.5f, r.y + r.h * 0.5f); }
static inline bmf_aabb bmf_rect_to_aabb(bmf_rect r) { bmf_aabb b = { { r.x, r.y }, { r.x + r.w, r.y + r.h } }; return b; }

// A box from its corners (min <= max per axis).
static inline bmf_aabb bmf_aabb_make(bmf_v2 min, bmf_v2 max) { bmf_aabb b = { min, max }; return b; }
// The box of a circle or of a center with half extents.
static inline bmf_aabb bmf_aabb_from_center(bmf_v2 center, bmf_v2 half_extents) {
    bmf_aabb b = { bmf_v2_sub(center, half_extents), bmf_v2_add(center, half_extents) };
    return b;
}
static inline b32 bmf_aabb_overlaps(bmf_aabb a, bmf_aabb b) {
    return a.min.x <= b.max.x && b.min.x <= a.max.x && a.min.y <= b.max.y && b.min.y <= a.max.y;
}
static inline b32 bmf_aabb_contains_point(bmf_aabb a, bmf_v2 p) { return p.x >= a.min.x && p.x <= a.max.x && p.y >= a.min.y && p.y <= a.max.y; }
// True if `inner` lies entirely inside `outer` (used by broadphase fat boxes).
static inline b32 bmf_aabb_contains(bmf_aabb outer, bmf_aabb inner) {
    return inner.min.x >= outer.min.x && inner.min.y >= outer.min.y && inner.max.x <= outer.max.x && inner.max.y <= outer.max.y;
}
static inline bmf_aabb bmf_aabb_union(bmf_aabb a, bmf_aabb b) { return bmf_aabb_make(bmf_v2_min(a.min, b.min), bmf_v2_max(a.max, b.max)); }
static inline bmf_aabb bmf_aabb_expand(bmf_aabb a, f32 margin) {
    return bmf_aabb_make(bmf_v2_make(a.min.x - margin, a.min.y - margin), bmf_v2_make(a.max.x + margin, a.max.y + margin));
}
static inline bmf_v2 bmf_aabb_center(bmf_aabb a) { return bmf_v2_make((a.min.x + a.max.x) * 0.5f, (a.min.y + a.max.y) * 0.5f); }
static inline bmf_v2 bmf_aabb_half_extents(bmf_aabb a) { return bmf_v2_make((a.max.x - a.min.x) * 0.5f, (a.max.y - a.min.y) * 0.5f); }
// 2 (w + h): the surface-area heuristic cost in 2D.
static inline f32 bmf_aabb_perimeter(bmf_aabb a) { return 2.0f * ((a.max.x - a.min.x) + (a.max.y - a.min.y)); }

// ---------------------------------------------------------------- colors (1A-04b)
// 0xRRGGBBAA in sRGB (SPEC §7); blending is premultiplied alpha in sRGB space.
typedef u32 bmf_color;

// Packs four 0..255 channels / reads one channel back.
static inline bmf_color bmf_color_rgba(u8 r, u8 g, u8 b, u8 a) { return ((u32)r << 24) | ((u32)g << 16) | ((u32)b << 8) | (u32)a; }
static inline u8 bmf_color_r(bmf_color c) { return (u8)(c >> 24); }
static inline u8 bmf_color_g(bmf_color c) { return (u8)(c >> 16); }
static inline u8 bmf_color_b(bmf_color c) { return (u8)(c >> 8); }
static inline u8 bmf_color_a(bmf_color c) { return (u8)c; }
// Channels as floats in [0, 1] (channel / 255).
static inline bmf_v4 bmf_color_to_v4(bmf_color c) {
    return bmf_v4_make((f32)bmf_color_r(c) / 255.0f, (f32)bmf_color_g(c) / 255.0f, (f32)bmf_color_b(c) / 255.0f, (f32)bmf_color_a(c) / 255.0f);
}
// Floats clamped to [0, 1], scaled to 0..255 and rounded to nearest (NaN gives 0).
// bmf_color_from_v4(bmf_color_to_v4(c)) == c for every c.
static inline bmf_color bmf_color_from_v4(bmf_v4 v) {
    u32 r = (u32)bmf_f32_to_i32(bmf_saturatef(v.x) * 255.0f + 0.5f);
    u32 g = (u32)bmf_f32_to_i32(bmf_saturatef(v.y) * 255.0f + 0.5f);
    u32 b = (u32)bmf_f32_to_i32(bmf_saturatef(v.z) * 255.0f + 0.5f);
    u32 a = (u32)bmf_f32_to_i32(bmf_saturatef(v.w) * 255.0f + 0.5f);
    return (r << 24) | (g << 16) | (b << 8) | a;
}
// rgb * a / 255, rounded to nearest (integer arithmetic, exact).
static inline bmf_color bmf_color_premultiply(bmf_color c) {
    u32 a = bmf_color_a(c);
    u32 r = ((u32)bmf_color_r(c) * a + 127u) / 255u;
    u32 g = ((u32)bmf_color_g(c) * a + 127u) / 255u;
    u32 b = ((u32)bmf_color_b(c) * a + 127u) / 255u;
    return (r << 24) | (g << 16) | (b << 8) | a;
}

// ---------------------------------------------------------------- fast tier (1A-04c, D-17)
// Lower-precision f32 versions for render and audio code. NEVER use them in simulation code
// (anything reachable from tick, D-37 rule 4): their precision may change in any release, which
// would change game state. All: O(1), inline. NOT allowed in tick.

// Names that simulation code must never use (D-37 rules 4, 9, 10). The determinism lint (1A-41)
// searches the simulation modules for every entry. 0-terminated.
static const char* const BMF_SIMULATION_FORBIDDEN[] = {
    "bmf_fast_", "_mm_rsqrt", "_mm_rcp", "_mm_setcsr", "__builtin_ia32_rsqrt", "__builtin_ia32_rcp",
    "__builtin_fma", "fmaf(", "relaxed_", "__int128", "long double", 0,
};

// sin and cos of x. Domain |x| <= 8192 (3-part f32 reduction); max abs error 2e-7 there.
static inline void bmf_fast_sincosf(f32 x, f32* sin_out, f32* cos_out) {
    f32 k = bmf_floorf(x * 0x1.45f306p-1f + 0.5f);                  // nearest multiple of pi/2
    f32 r = ((x - k * 0x1.92p+0f) - k * 0x1.fb4p-12f) - k * 0x1.4442d2p-24f;   // 11 + 11 + 24 bits of pi/2
    i32 q = bmf_f32_to_i32(k) & 3;
    f32 r2 = r * r;
    f32 s = r + r * r2 * (-1.0f / 6.0f + r2 * (1.0f / 120.0f + r2 * (-1.0f / 5040.0f + r2 * (1.0f / 362880.0f))));
    f32 c = 1.0f + r2 * (-0.5f + r2 * (1.0f / 24.0f + r2 * (-1.0f / 720.0f + r2 * (1.0f / 40320.0f))));
    u32 swap = 0u - (u32)(q & 1);                                    // all ones in odd quadrants
    u32 s_bits = bmf_f32_bits(s), c_bits = bmf_f32_bits(c);
    u32 sin_bits = (s_bits & ~swap) | (c_bits & swap);               // bit selects: no branches
    u32 cos_bits = (c_bits & ~swap) | (s_bits & swap);
    *sin_out = bmf_f32_from_bits(sin_bits ^ ((u32)(q & 2) << 30));   // negate in quadrants 2, 3
    *cos_out = bmf_f32_from_bits(cos_bits ^ ((u32)((q + 1) & 2) << 30));   // and in 1, 2
}
static inline f32 bmf_fast_sinf(f32 x) { f32 s, c; bmf_fast_sincosf(x, &s, &c); return s; }
static inline f32 bmf_fast_cosf(f32 x) { f32 s, c; bmf_fast_sincosf(x, &s, &c); return c; }

// Angle of (x, y) in [-pi, pi]; finite inputs. Max abs error 3e-7 rad.
static inline f32 bmf_fast_atan2f(f32 y, f32 x) {
    f32 ax = bmf_fabsf(x), ay = bmf_fabsf(y);
    f32 hi = ax > ay ? ax : ay, lo = ax > ay ? ay : ax;
    f32 t = hi > 0.0f ? lo / hi : 0.0f;                              // [0, 1]
    b32 shift = t > 0x1.126146p-2f;                                  // tan(pi/12)
    f32 u = shift ? (t * 0x1.bb67aep+0f - 1.0f) / (t + 0x1.bb67aep+0f) : t;
    f32 u2 = u * u;
    f32 a = u + u * u2 * (-1.0f / 3.0f + u2 * (1.0f / 5.0f + u2 * (-1.0f / 7.0f + u2 * (1.0f / 9.0f))));
    if (shift) a += 0x1.0c1524p-1f;                                  // pi/6
    if (ay > ax) a = 0x1.921fb6p+0f - a;                             // pi/2
    if (bmf_f32_bits(x) >> 31) a = 0x1.921fb6p+1f - a;               // pi
    return (bmf_f32_bits(y) >> 31) ? -a : a;
}

// 2^x. Max relative error 3e-7. x >= 127.5 gives +Inf, x < -126 gives 0 (no denormals).
static inline f32 bmf_fast_exp2f(f32 x) {
    if (x >= 127.5f) return bmf_f32_from_bits(0x7F800000u);
    if (x < -126.0f) return 0.0f;
    f32 k = bmf_floorf(x + 0.5f);
    f32 u = (x - k) * 0x1.62e430p-1f;                                // (x - k) ln 2, |u| <= 0.35
    f32 p = 1.0f + u * (1.0f + u * (0.5f + u * (1.0f / 6.0f + u * (1.0f / 24.0f + u * (1.0f / 120.0f + u * (1.0f / 720.0f))))));
    return p * bmf_f32_from_bits((u32)(bmf_f32_to_i32(k) + 127) << 23);
}
// e^x = 2^(x log2 e). Max relative error 1e-6 for |x| <= 10, 6e-6 near the range ends.
static inline f32 bmf_fast_expf(f32 x) { return bmf_fast_exp2f(x * 0x1.715476p+0f); }

// log2(x) for positive normal x (denormals, 0, negatives and NaN give garbage, no crash).
// Max error 2e-7 * (1 + |log2 x|) (the f32 result itself cannot be closer for large results).
static inline f32 bmf_fast_log2f(f32 x) {
    u32 bits = bmf_f32_bits(x);
    i32 e = (i32)(bits >> 23) - 127;
    u32 m_bits = (bits & 0x007FFFFFu) | 0x3F800000u;
    if (m_bits > 0x3FB504F3u) { m_bits -= 0x00800000u; e += 1; }      // m in [sqrt(1/2), sqrt(2)]
    f32 m = bmf_f32_from_bits(m_bits);
    f32 s = (m - 1.0f) / (m + 1.0f);
    f32 s2 = s * s;
    f32 log_m = 2.0f * s * (1.0f + s2 * (1.0f / 3.0f + s2 * (1.0f / 5.0f + s2 * (1.0f / 7.0f))));
    return (f32)e + log_m * 0x1.715476p+0f;
}
static inline f32 bmf_fast_logf(f32 x) { return bmf_fast_log2f(x) * 0x1.62e430p-1f; }

// x^y for x > 0 as 2^(y log2 x). Relative error about 1e-6 * (1 + |y log2 x|).
static inline f32 bmf_fast_powf(f32 x, f32 y) { return bmf_fast_exp2f(y * bmf_fast_log2f(x)); }

// ================================================================================================
// SIMD: portable 4-lane vectors (D-06)
// ================================================================================================
// Portable 4-lane SIMD through clang ext_vector_type: one code path for x64 SSE, wasm simd128 and
// NEON. Every operation is O(1), allowed in tick (see Determinism) and safe on any thread.
//
// Determinism (D-37 rules 7 and 9): every operation here gives the same bits as the scalar code
// written next to it, on every target. Therefore:
// - There is deliberately NO reciprocal or reciprocal-sqrt estimate: use `/` and bmf_f32x4_sqrt.
// - min/max are defined as compare+select (`a < b ? a : b`), not as the target's min/max
//   instruction: x64 minps and wasm f32x4.min disagree on NaN and on -0 vs +0.
// - Arithmetic uses the plain operators (+ - * /), which are IEEE-exact lanewise. With
//   -ffp-contract=off (D-09) clang never fuses them.
typedef f32 bmf_f32x4 __attribute__((ext_vector_type(4)));
typedef i32 bmf_i32x4 __attribute__((ext_vector_type(4)));
typedef u32 bmf_u32x4 __attribute__((ext_vector_type(4)));

// Arithmetic: use the operators directly: a + b, a - b, a * b, a / b (also with a scalar,
// which is splatted), and & | ^ ~ << >> on the integer types. Comparisons (a < b, a == b, ...)
// return a bmf_i32x4 mask with -1 (all bits set) for true and 0 for false.

// ---------------------------------------------------------------- construction and memory
// All lanes = v (splat) / lanes = x, y, z, w (set).
static inline bmf_f32x4 bmf_f32x4_splat(f32 v) { bmf_f32x4 r = { v, v, v, v }; return r; }
static inline bmf_f32x4 bmf_f32x4_set(f32 x, f32 y, f32 z, f32 w) { bmf_f32x4 r = { x, y, z, w }; return r; }
static inline bmf_i32x4 bmf_i32x4_splat(i32 v) { bmf_i32x4 r = { v, v, v, v }; return r; }
static inline bmf_u32x4 bmf_u32x4_splat(u32 v) { bmf_u32x4 r = { v, v, v, v }; return r; }

// Loads 4 floats from a 16-byte-aligned address (asserted in debug).
static inline bmf_f32x4 bmf_f32x4_load(const f32* p) {
    BMF_ASSERT(((u64)p & 15u) == 0);
    return *(const bmf_f32x4*)p;
}
// Loads 4 floats from any address.
static inline bmf_f32x4 bmf_f32x4_load_unaligned(const f32* p) {
    bmf_f32x4 r;
    __builtin_memcpy(&r, p, sizeof r);
    return r;
}
// Stores 4 floats to a 16-byte-aligned address (asserted in debug) / to any address.
static inline void bmf_f32x4_store(f32* p, bmf_f32x4 v) {
    BMF_ASSERT(((u64)p & 15u) == 0);
    *(bmf_f32x4*)p = v;
}
static inline void bmf_f32x4_store_unaligned(f32* p, bmf_f32x4 v) { __builtin_memcpy(p, &v, sizeof v); }

// The same loads and stores for i32 lanes (aligned: 16 bytes, asserted in debug).
static inline bmf_i32x4 bmf_i32x4_load(const i32* p) {
    BMF_ASSERT(((u64)p & 15u) == 0);
    return *(const bmf_i32x4*)p;
}
static inline bmf_i32x4 bmf_i32x4_load_unaligned(const i32* p) {
    bmf_i32x4 r;
    __builtin_memcpy(&r, p, sizeof r);
    return r;
}
static inline void bmf_i32x4_store(i32* p, bmf_i32x4 v) {
    BMF_ASSERT(((u64)p & 15u) == 0);
    *(bmf_i32x4*)p = v;
}
static inline void bmf_i32x4_store_unaligned(i32* p, bmf_i32x4 v) { __builtin_memcpy(p, &v, sizeof v); }

// Unaligned load and store for u32 lanes.
static inline bmf_u32x4 bmf_u32x4_load_unaligned(const u32* p) {
    bmf_u32x4 r;
    __builtin_memcpy(&r, p, sizeof r);
    return r;
}
static inline void bmf_u32x4_store_unaligned(u32* p, bmf_u32x4 v) { __builtin_memcpy(p, &v, sizeof v); }

// ---------------------------------------------------------------- bit casts (no conversion)
// The same 128 bits as another lane type (no value conversion).
static inline bmf_i32x4 bmf_f32x4_as_i32x4(bmf_f32x4 v) { return (bmf_i32x4)v; }
static inline bmf_f32x4 bmf_i32x4_as_f32x4(bmf_i32x4 v) { return (bmf_f32x4)v; }
static inline bmf_u32x4 bmf_i32x4_as_u32x4(bmf_i32x4 v) { return (bmf_u32x4)v; }
static inline bmf_i32x4 bmf_u32x4_as_i32x4(bmf_u32x4 v) { return (bmf_i32x4)v; }

// ---------------------------------------------------------------- select, min, max, abs, sqrt
// Lanewise mask ? a : b. `mask` lanes must be 0 or -1 (as produced by comparisons).
static inline bmf_f32x4 bmf_f32x4_select(bmf_i32x4 mask, bmf_f32x4 a, bmf_f32x4 b) {
    return (bmf_f32x4)((mask & (bmf_i32x4)a) | (~mask & (bmf_i32x4)b));
}
static inline bmf_i32x4 bmf_i32x4_select(bmf_i32x4 mask, bmf_i32x4 a, bmf_i32x4 b) {
    return (mask & a) | (~mask & b);
}

// Lanewise a < b ? a : b. Equals the scalar expression bit for bit (b is returned when equal).
static inline bmf_f32x4 bmf_f32x4_min(bmf_f32x4 a, bmf_f32x4 b) { return bmf_f32x4_select(a < b, a, b); }
// Lanewise a > b ? a : b. Equals the scalar expression bit for bit (b is returned when equal).
static inline bmf_f32x4 bmf_f32x4_max(bmf_f32x4 a, bmf_f32x4 b) { return bmf_f32x4_select(a > b, a, b); }
static inline bmf_i32x4 bmf_i32x4_min(bmf_i32x4 a, bmf_i32x4 b) { return bmf_i32x4_select(a < b, a, b); }
static inline bmf_i32x4 bmf_i32x4_max(bmf_i32x4 a, bmf_i32x4 b) { return bmf_i32x4_select(a > b, a, b); }

// Clears the sign bit (exact).
static inline bmf_f32x4 bmf_f32x4_abs(bmf_f32x4 v) { return (bmf_f32x4)((bmf_i32x4)v & bmf_i32x4_splat(0x7FFFFFFF)); }

// Correctly rounded IEEE square root per lane (sqrtps / f32x4.sqrt).
static inline bmf_f32x4 bmf_f32x4_sqrt(bmf_f32x4 v) { return __builtin_elementwise_sqrt(v); }

// ---------------------------------------------------------------- reductions (fixed order)
// ((x + y) + z) + w: the same order as the scalar loop over the 4 lanes.
static inline f32 bmf_f32x4_sum(bmf_f32x4 v) { return ((v.x + v.y) + v.z) + v.w; }
// True if any lane of a comparison mask is set.
static inline b32 bmf_i32x4_any(bmf_i32x4 mask) { return (mask.x | mask.y | mask.z | mask.w) != 0; }

// ================================================================================================
// Hashing (SPEC §5.4)
// ================================================================================================
// 64-bit hash, one-shot and streaming. Deterministic on every target (the same bits everywhere),
// allowed in tick, any thread. The bmf hash is an own 4-lane design (see
// src/base/README.md), not cryptographic; one-shot and streaming give identical results.

typedef struct bmf_hasher {
    u64 lanes[4];
    u8  buffer[32];
    i32 buffer_len;
    i64 total_len;
    u64 seed;
} bmf_hasher;

// Streaming form: bmf_hasher_init, then bmf_hasher_update any number of times, then
// bmf_hasher_final. bmf_hash is the one-shot form of the same function.
void bmf_hasher_init(bmf_hasher* h, u64 seed);                    // O(1)
void bmf_hasher_update(bmf_hasher* h, const void* data, i64 len); // O(len)
u64  bmf_hasher_final(const bmf_hasher* h);                       // O(1); does not modify h
u64  bmf_hash(const void* data, i64 len, u64 seed);               // O(len)

// Engine side (PNG and zlib checksums; games hash with bmf_hash; left out of API.md). CRC-32 (IEEE
// 802.3, reflected polynomial 0xEDB88320): start with crc = 0 and pass the previous result to
// continue. Adler-32 (RFC 1950): start with adler = 1. O(len) each.
u32 bmf_crc32(u32 crc, const void* data, i64 len);
u32 bmf_adler32(u32 adler, const void* data, i64 len);

// ================================================================================================
// Random numbers: PCG32 (SPEC §5.4, D-37 rule 3)
// ================================================================================================
// PCG32 random number generator (O'Neill 2014, XSH-RR 64/32). The state is 16 bytes, pointer-free, and lives in the game state
// block (SPEC §5.4, D-37 rule 3). Every function is deterministic on every target and allowed in
// tick; a generator is used by one thread at a time.
//
// Draw at most ONE random number per full expression. C leaves the evaluation order of function
// arguments and of operands unspecified, and clang evaluates them in different orders on win64
// and wasm32: `bmf_v2_make(bmf_rng_f32(r), bmf_rng_f32(r))` gives swapped x/y across targets.
// Use one statement per draw.
typedef struct bmf_rng {
    u64 state;
    u64 inc;      // stream selector, always odd
} bmf_rng;

// Seeds the generator. `stream` selects one of 2^63 independent sequences. O(1). Allowed in tick.
static inline u32 bmf_rng_next_u32(bmf_rng* r);
static inline void bmf_rng_seed(bmf_rng* r, u64 seed, u64 stream) {
    r->state = 0;
    r->inc = (stream << 1) | 1u;
    bmf_rng_next_u32(r);
    r->state += seed;
    bmf_rng_next_u32(r);
}

// Next uniformly distributed u32. O(1). Allowed in tick.
static inline u32 bmf_rng_next_u32(bmf_rng* r) {
    u64 old = r->state;
    r->state = old * 6364136223846793005ull + r->inc;
    u32 xorshifted = (u32)(((old >> 18) ^ old) >> 27);
    u32 rot = (u32)(old >> 59);
    return (xorshifted >> rot) | (xorshifted << ((0u - rot) & 31u));
}

// Uniform f32 in [0, 1) with 24 random bits (every value is exactly representable). O(1).
static inline f32 bmf_rng_f32(bmf_rng* r) {
    return (f32)(bmf_rng_next_u32(r) >> 8) * (1.0f / 16777216.0f);
}

// Uniform integer in [lo, hi] (inclusive; lo <= hi), unbiased (rejection). Expected O(1).
static inline i32 bmf_rng_range_i32(bmf_rng* r, i32 lo, i32 hi) {
    BMF_ASSERT(lo <= hi);
    u32 bound = (u32)((i64)hi - (i64)lo) + 1u;   // 0 means the full 2^32 range
    if (bound == 0) return (i32)bmf_rng_next_u32(r);
    u32 threshold = (0u - bound) % bound;        // values below this would bias the modulo
    for (;;) {
        u32 x = bmf_rng_next_u32(r);
        if (x >= threshold) return (i32)((i64)lo + (i64)(x % bound));
    }
}

// Uniform f32 in [lo, hi). O(1).
static inline f32 bmf_rng_range_f32(bmf_rng* r, f32 lo, f32 hi) {
    return lo + (hi - lo) * bmf_rng_f32(r);
}

// Standard normal sample (mean 0, variance 1) by the Box-Muller transform, using the
// deterministic bmf_logf/bmf_cosf/bmf_sqrtf. Consumes two u32. u1 is in (0, 1], so the result is
// finite and |result| <= sqrt(-2 ln 2^-24) = 5.77. O(1). Allowed in tick.
static inline f32 bmf_rng_normal(bmf_rng* r) {
    f32 u1 = (f32)((bmf_rng_next_u32(r) >> 8) + 1u) * (1.0f / 16777216.0f);
    f32 u2 = bmf_rng_f32(r);
    return bmf_sqrtf(-2.0f * bmf_logf(u1)) * bmf_cosf(BMF_TAU * u2);
}

// ================================================================================================
// Sorting (SPEC §5.4)
// ================================================================================================
// Stable sorts for integer keys with u32 payloads. Used by draw2d (sort keys), physics (pair and
// cell keys) and the baker. Results depend only on the input, never on addresses (D-37 rule 5).
// Allowed in tick; any thread.

// Sorts keys[0..n) ascending, moving payload[i] with keys[i]. Stable: equal keys keep their input
// order. `payload` may be 0 (keys only). `keys_tmp` and `payload_tmp` are caller scratch of n
// elements (payload_tmp may be 0 when payload is 0). The result is in keys/payload.
// LSD radix sort with 8-bit digits; a pass is skipped when every key has the same digit there.
// n <= 32 uses insertion sort. O(n * passes), passes <= 4.
void bmf_sort_u32(u32* keys, u32* payload, i32 n, u32* keys_tmp, u32* payload_tmp);

// As bmf_sort_u32 for u64 keys. O(n * passes), passes <= 8.
void bmf_sort_u64(u64* keys, u32* payload, i32 n, u64* keys_tmp, u32* payload_tmp);

// Engine side (left out of API.md; task 2-06): bmf_sort_u64 with a pre-pass that finds the digits
// where keys differ (an OR over k ^ keys[0]) and histograms and scatters only those. Same contract
// and the same result, bit for bit. Faster when most digits are shared (draw2d keys: layer,
// pipeline, clip and texture bits mostly equal), slower when few are (broadphase cell and pair
// keys): each caller picks by measurement. O(n * (1 + varying digits)).
void bmf_sort_u64_varying_digits(u64* keys, u32* payload, i32 n, u64* keys_tmp, u32* payload_tmp);

// Engine side (left out of API.md; the radix sorts above use insertion sort below 33 keys): stable
// insertion sorts for any n, O(n^2); the tests' reference.
void bmf_insertion_sort_u32(u32* keys, u32* payload, i32 n);
void bmf_insertion_sort_u64(u64* keys, u32* payload, i32 n);

// ================================================================================================
// Strings and formatting (SPEC §5.4)
// ================================================================================================
// bmf_str is a pointer and a length; it is never NUL-terminated by contract (SPEC §5.1). The
// functions here never allocate except bmf_fmt_arena, which pushes onto the given arena.
// Everything is deterministic (no locale, no platform calls), so it is allowed in tick unless a
// comment says otherwise; formatting floats or parsing is still slow work, keep it out of hot loops.
//
// Float text: bmf_fmt "%f" prints the SHORTEST decimal that parses back to the
// same f32 (round-trip exact, ties to the closest), in JavaScript Number notation: "0.1", "100",
// "1e+21", "1.5e-7", "-0". bmf_parse_f32 is correctly rounded (ties to even) for any input length.
typedef struct bmf_str { const u8* ptr; i32 len; } bmf_str;

// ---------------------------------------------------------------- C strings
// Length of a NUL-terminated string. O(n).
i32 bmf_cstr_len(const char* s);
// Byte equality of two NUL-terminated strings (0 pointers compare equal only to each other). O(n).
b32 bmf_cstr_eq(const char* a, const char* b);

// ---------------------------------------------------------------- bmf_str
// All O(1) unless noted; none allocate. Slices point into the original bytes.
static inline bmf_str bmf_str_make(const void* ptr, i32 len) { bmf_str s = { (const u8*)ptr, len }; return s; }
// Wraps a NUL-terminated string (not including the NUL). O(n).
static inline bmf_str bmf_str_from_cstr(const char* s) { return bmf_str_make(s, s ? bmf_cstr_len(s) : 0); }
// Bytes [start, end) with both clamped to [0, len].
bmf_str bmf_str_slice(bmf_str s, i32 start, i32 end);
// Byte equality. O(n).
b32 bmf_str_eq(bmf_str a, bmf_str b);
b32 bmf_str_eq_cstr(bmf_str a, const char* b);
b32 bmf_str_starts_with(bmf_str s, bmf_str prefix);
b32 bmf_str_ends_with(bmf_str s, bmf_str suffix);
// Index of the first occurrence of `needle` at or after `from`, or -1. An empty needle matches
// at `from`. O(n * m) worst case.
i32 bmf_str_find(bmf_str s, bmf_str needle, i32 from);
// Index of the first byte equal to `byte` at or after `from`, or -1. O(n).
i32 bmf_str_find_byte(bmf_str s, u8 byte, i32 from);
// Without leading/trailing ASCII whitespace (space, \t, \n, \r, \v, \f). O(n).
bmf_str bmf_str_trim(bmf_str s);

// Splits on a separator byte: "a,,b" gives "a", "", "b"; "" gives one empty piece.
//   bmf_str_splitter it = bmf_str_split(s, ','); bmf_str piece;
//   while (bmf_str_split_next(&it, &piece)) { ... }
typedef struct bmf_str_splitter { bmf_str rest; u8 separator; b32 done; } bmf_str_splitter;
static inline bmf_str_splitter bmf_str_split(bmf_str s, u8 separator) { bmf_str_splitter it = { s, separator, 0 }; return it; }
// Writes the next piece and returns 1, or returns 0 when there are no more pieces. O(piece).
b32 bmf_str_split_next(bmf_str_splitter* it, bmf_str* piece);

// ---------------------------------------------------------------- UTF-8
// Decodes the code point starting at byte `at` (0 <= at < s.len). Returns the number of bytes
// consumed (1..4). Invalid or truncated sequences, overlong forms, surrogates and values above
// U+10FFFF decode as U+FFFD and consume 1 byte. O(1).
i32 bmf_utf8_decode(bmf_str s, i32 at, u32* codepoint);
// Encodes one code point into out[0..3] and returns the byte count (1..4). Surrogates and values
// above U+10FFFF encode U+FFFD. O(1).
i32 bmf_utf8_encode(u32 codepoint, u8* out);
// ---------------------------------------------------------------- formatting
// printf-like formatting. Specifiers:
//   %i %u %x       i32, u32, u32 as lowercase hex (no prefix)
//   %li %lu %lx    the same for i64 / u64
//   %f             a float (f32 or f64 argument, printed as f32): shortest round-trip text
//   %.Nf           fixed N decimals (N = 0..9), exactly rounded half to even: "%.2f" of 0.125 -> "0.12"
//   %a %la         exact hex float as C's %a (no precision): %a an f32 like %f ("0x1.99999ap-4" for
//                  0.1f, "0x1p-149" for the smallest subnormal), %la an f64 ("0x1.999999999999ap-4";
//                  subnormals "0x0.0000000000001p-1022"); "0x0p+0", "-0x0p+0", "nan", "inf", "-inf";
//                  "%012a" pads with zeros after the "0x"
//   %c             one byte (int argument)
//   %s             const char* (0 prints "(null)")
//   %S             bmf_str, by value
//   %v2            bmf_v2, by value, printed as "[x,y]" with shortest floats
//   %%             a percent sign
// Flags and width for every specifier: "%5i" pads left with spaces, "%-5i" pads right, "%05i" pads
// with zeros after the sign, "%016lx". An unknown specifier is a programmer error (asserted) and
// prints as written. Argument types must match exactly (varargs are not type-checked).
//
// bmf_fmt_buf writes at most capacity - 1 bytes plus a NUL (capacity > 0) and returns the full
// length the text needs (excluding the NUL): a result >= capacity means it was truncated.
// O(output length). Allowed in tick (deterministic) but slow-ish for floats (~100 ns each).
i32 bmf_fmt_buf(char* buf, i32 capacity, const char* fmt, ...);
i32 bmf_fmt_va(char* buf, i32 capacity, const char* fmt, __builtin_va_list args);
// Formats onto an arena (exact size plus a NUL that is not counted in the returned length).
// The text lives as long as the arena allocation. O(output length).
bmf_str bmf_fmt_arena(bmf_arena* arena, const char* fmt, ...);

// Engine side (left out of API.md; games print floats with bmf_fmt_buf's %f, the same text).
// Shortest round-trip text of an f32 into buf (at most 22 bytes, e.g. "-100000000000000000000",
// plus NUL: capacity >= 23 never truncates). Returns the length. NaN prints "nan", infinities
// "inf" / "-inf". O(1).
i32 bmf_f32_to_text(f32 x, char* buf, i32 capacity);

// ---------------------------------------------------------------- parsing
// The whole string must be the number: no surrounding whitespace (trim first), no trailing
// characters. On error *out is unchanged unless stated. O(s.len).
// Integers: optional + or -, decimal digits. BMF_ERR_RANGE when the value does not fit.
bmf_err bmf_parse_i32(bmf_str s, i32* out);
bmf_err bmf_parse_i64(bmf_str s, i64* out);
// Floats: [+-] digits [. digits] [e|E [+-] digits], at least one digit in the significand
// (".5" and "5." are accepted), or "inf", "infinity", "nan" (any case, optional sign).
// Correctly rounded to nearest, ties to even, for any number of digits. Overflow writes +-Inf to
// *out and returns BMF_ERR_RANGE; underflow rounds to 0 or a denormal and is BMF_OK.
bmf_err bmf_parse_f32(bmf_str s, f32* out);

// ================================================================================================
// Keys (SPEC §10)
// ================================================================================================
// Physical key positions, named after the US layout (like the web `KeyboardEvent.code`): BMF_KEY_Q
// is the key left of W whatever the layout prints on it. Text input comes separately
// (bmf_input.text). Every key is a binding for input actions (bmf_action.bindings).
typedef enum bmf_key {
    BMF_KEY_NONE = 0,
    BMF_KEY_A, BMF_KEY_B, BMF_KEY_C, BMF_KEY_D, BMF_KEY_E, BMF_KEY_F, BMF_KEY_G, BMF_KEY_H, BMF_KEY_I,
    BMF_KEY_J, BMF_KEY_K, BMF_KEY_L, BMF_KEY_M, BMF_KEY_N, BMF_KEY_O, BMF_KEY_P, BMF_KEY_Q, BMF_KEY_R,
    BMF_KEY_S, BMF_KEY_T, BMF_KEY_U, BMF_KEY_V, BMF_KEY_W, BMF_KEY_X, BMF_KEY_Y, BMF_KEY_Z,
    BMF_KEY_0, BMF_KEY_1, BMF_KEY_2, BMF_KEY_3, BMF_KEY_4, BMF_KEY_5, BMF_KEY_6, BMF_KEY_7, BMF_KEY_8, BMF_KEY_9,
    BMF_KEY_ESCAPE, BMF_KEY_ENTER, BMF_KEY_TAB, BMF_KEY_BACKSPACE, BMF_KEY_SPACE,
    BMF_KEY_MINUS, BMF_KEY_EQUAL, BMF_KEY_LEFT_BRACKET, BMF_KEY_RIGHT_BRACKET, BMF_KEY_BACKSLASH,
    BMF_KEY_SEMICOLON, BMF_KEY_APOSTROPHE, BMF_KEY_GRAVE, BMF_KEY_COMMA, BMF_KEY_PERIOD, BMF_KEY_SLASH,
    BMF_KEY_INTL_BACKSLASH,   // the extra key right of left Shift on ISO keyboards
    BMF_KEY_CAPS_LOCK, BMF_KEY_SCROLL_LOCK, BMF_KEY_NUM_LOCK, BMF_KEY_PRINT_SCREEN, BMF_KEY_PAUSE,
    BMF_KEY_F1, BMF_KEY_F2, BMF_KEY_F3, BMF_KEY_F4, BMF_KEY_F5, BMF_KEY_F6, BMF_KEY_F7, BMF_KEY_F8,
    BMF_KEY_F9, BMF_KEY_F10, BMF_KEY_F11, BMF_KEY_F12, BMF_KEY_F13, BMF_KEY_F14, BMF_KEY_F15, BMF_KEY_F16,
    BMF_KEY_F17, BMF_KEY_F18, BMF_KEY_F19, BMF_KEY_F20, BMF_KEY_F21, BMF_KEY_F22, BMF_KEY_F23, BMF_KEY_F24,
    BMF_KEY_INSERT, BMF_KEY_DELETE, BMF_KEY_HOME, BMF_KEY_END, BMF_KEY_PAGE_UP, BMF_KEY_PAGE_DOWN,
    BMF_KEY_LEFT, BMF_KEY_RIGHT, BMF_KEY_UP, BMF_KEY_DOWN,
    BMF_KEY_KP_0, BMF_KEY_KP_1, BMF_KEY_KP_2, BMF_KEY_KP_3, BMF_KEY_KP_4, BMF_KEY_KP_5, BMF_KEY_KP_6,
    BMF_KEY_KP_7, BMF_KEY_KP_8, BMF_KEY_KP_9, BMF_KEY_KP_DECIMAL, BMF_KEY_KP_DIVIDE, BMF_KEY_KP_MULTIPLY,
    BMF_KEY_KP_SUBTRACT, BMF_KEY_KP_ADD, BMF_KEY_KP_ENTER,
    BMF_KEY_LEFT_SHIFT, BMF_KEY_RIGHT_SHIFT, BMF_KEY_LEFT_CTRL, BMF_KEY_RIGHT_CTRL,
    BMF_KEY_LEFT_ALT, BMF_KEY_RIGHT_ALT, BMF_KEY_LEFT_SUPER, BMF_KEY_RIGHT_SUPER, BMF_KEY_MENU,
    BMF_KEY_COUNT
} bmf_key;
BMF_STATIC_ASSERT(BMF_KEY_COUNT <= 128, "key state is kept in two u64 bitsets");

// ================================================================================================
// Drawing: cameras, shapes, text (SPEC §12.2, D-19)
// ================================================================================================
// Games draw from their draw callback only: every function here appends to the frame the engine
// is rendering. Not allowed in tick (rendering is presentation, SPEC §8.3) unless the contract
// says so (the pure camera math is).
//
// Order: each call names a layer (0..255). Layers draw in order; within a layer, shapes keep
// submission order.
//
// Coordinates (D-19): positions, sizes and lengths are in the layer's current camera space: a
// WORLD camera (y up, meters; the default for every layer: 64 logical pixels per meter, world
// origin at the view center) or a SCREEN camera (y down, logical pixels, origin top-left). Each
// layer has a camera stack (bmf_draw_camera_push/pop) that is reset every frame. Angles are
// radians, counter-clockwise on screen positive, in every camera space.
// Colors are bmf_color (0xRRGGBBAA sRGB, straight alpha).
enum {
    BMF_DRAW_CAMERA_STACK_DEPTH = 8,             // per layer, pushed cameras
};

// The default world scale (D-19): logical pixels per meter.
static const f32 BMF_DRAW_WORLD_PIXELS_PER_METER = 64.0f;

// ---------------------------------------------------------------- cameras
// A fixed virtual canvas letterboxed into any view (e.g. a 640 x 360 UI): bmf_ui_canvas_fit and
// its camera (API-ui.md), in tick from in->view_width/height and in draw from cx->view_size.

typedef enum bmf_camera_space {
    BMF_CAMERA_WORLD = 0,    // y up, meters; `position` is the world point at the view center
    BMF_CAMERA_SCREEN = 1,   // y down, logical pixels; `position` is the point at the top-left corner
} bmf_camera_space;

// A view onto a camera space. `rotation` turns the view counter-clockwise (the content appears
// turned clockwise by it), around the view center (WORLD) or the top-left corner (SCREEN).
typedef struct bmf_camera {
    bmf_camera_space space;
    bmf_v2 position;
    f32 pixels_per_unit;     // logical pixels per meter (WORLD) or per logical pixel (SCREEN); > 0
    f32 rotation;            // radians
} bmf_camera;

// The default world camera: origin at the view center, BMF_DRAW_WORLD_PIXELS_PER_METER, no
// rotation. O(1). Allowed in tick.
bmf_camera bmf_camera_world_default(void);

// The identity screen camera: logical pixels, origin top-left. O(1). Allowed in tick.
bmf_camera bmf_camera_screen_default(void);

// Camera space to screen logical pixels (y down, origin top-left of a view of `view_size`
// logical pixels). Deterministic math (bmf_sincosf), so input mapping may use it in tick.
// O(1). Allowed in tick.
bmf_v2 bmf_camera_world_to_screen(const bmf_camera* camera, bmf_v2 view_size, bmf_v2 point);

// The inverse of bmf_camera_world_to_screen (screen logical pixels to camera space), e.g. for
// pointer positions. O(1). Allowed in tick.
bmf_v2 bmf_camera_screen_to_world(const bmf_camera* camera, bmf_v2 view_size, bmf_v2 screen);

// Makes `camera` the current camera of `layer` for the following submits, on top of the
// layer's stack (at most BMF_DRAW_CAMERA_STACK_DEPTH deep). From the draw callback. O(1).
void bmf_draw_camera_push(i32 layer, const bmf_camera* camera);

// Returns `layer` to the camera below the top (the default world camera when the stack becomes
// empty). The stack must not be empty. O(1).
void bmf_draw_camera_pop(i32 layer);

// ---------------------------------------------------------------- shapes
// Every call adds one shape to the frame (O(1)), from the draw callback. Past the per-frame
// limit (bmf_memory_desc.max_draw_instances shapes and glyph strokes, default 65 536) shapes are dropped and counted. `layer` is 0..255.
// Positions, sizes and lengths are in the layer's current camera space; lengths scale with the
// camera, and rotations are counter-clockwise on screen.

// Axis-aligned or rotated filled rectangle: `center`, full `size`, `rotation` (radians, CCW).
void bmf_draw_rect(i32 layer, bmf_v2 center, bmf_v2 size, f32 rotation, bmf_color color);

// Blend of the shapes, text and sprites submitted after this call in the current frame (from
// draw): NORMAL composites over what is below (premultiplied alpha, D-19); ADD adds light, like
// canvas "lighter" (glows, sparks, lasers, trails). Within a layer everything NORMAL is drawn
// before everything ADD (the blend is part of the sort key, above the texture), so additive light
// lands on top of its layer. Every frame starts NORMAL. O(1).
typedef enum bmf_draw_blend {
    BMF_DRAW_BLEND_NORMAL = 0,
    BMF_DRAW_BLEND_ADD = 1,
} bmf_draw_blend;
void bmf_draw_set_blend(bmf_draw_blend blend);

// The frame's background (what the target is cleared to before the shapes), from draw, for this
// frame; every frame starts with the engine's dark grey (0.06, 0.07, 0.09). O(1).
void bmf_draw_set_clear_color(bmf_color color);

// Rectangle with rounded corners; `corner_radius` is clamped by the shader to half the shorter side.
void bmf_draw_rect_rounded(i32 layer, bmf_v2 center, bmf_v2 size, f32 rotation, f32 corner_radius, bmf_color color);

// Filled circle.
void bmf_draw_circle(i32 layer, bmf_v2 center, f32 radius, bmf_color color);

// Ring: the band of width `thickness` inside `radius` (outer edge at `radius`).
void bmf_draw_ring(i32 layer, bmf_v2 center, f32 radius, f32 thickness, bmf_color color);

// Line from `a` to `b`, `thickness` wide, with round caps (a capsule).
void bmf_draw_line(i32 layer, bmf_v2 a, bmf_v2 b, f32 thickness, bmf_color color);

// Filled ellipse of half axes `radii` (x along `rotation`, radians CCW), and the elliptical ring:
// the band of width `thickness` inside it (as bmf_draw_ring). The edge is antialiased from a
// first-order distance (exact for circles, within a fraction of a pixel along thin rings).
// Nothing is drawn unless both radii are > 0.
void bmf_draw_ellipse(i32 layer, bmf_v2 center, bmf_v2 radii, f32 rotation, bmf_color color);
void bmf_draw_ellipse_ring(i32 layer, bmf_v2 center, bmf_v2 radii, f32 rotation, f32 thickness, bmf_color color);

// Arc stroke: the circle of `radius` around `center` from angle `start` to `end` (radians, CCW on
// screen from +x; end < start runs clockwise; one full turn at most), `thickness` wide, centered
// on the circle, with round caps (as bmf_draw_line's). Nothing is drawn unless radius and
// thickness are > 0.
void bmf_draw_arc(i32 layer, bmf_v2 center, f32 radius, f32 start, f32 end, f32 thickness, bmf_color color);

// Filled triangle (any winding).
void bmf_draw_triangle(i32 layer, bmf_v2 a, bmf_v2 b, bmf_v2 c, bmf_color color);

// Clips the shapes, text and sprites submitted to `layer` after this call (earlier ones keep
// theirs) to `rect` (w, h >= 0): its corners are positions in the layer's current camera space,
// mapped to pixels now and rounded outward to the pixel box around them (a rotated camera clips
// to that box). Stays until changed, like the blend; every frame starts unclipped. Order within a
// layer and blend: unclipped shapes first, then each clip box's shapes in the order the box was
// first set this frame, so overlap between clip groups is not shape call order (use layers).
// Each clip group costs a draw call. Past 255 distinct boxes per frame the call fails: the
// layer's following shapes are dropped (counted, no assert). Put clipped content (a scrolled list)
// on a layer of its own, and set the clip again on any overlay layer that marks its rows. O(clips this frame).
void bmf_draw_set_clip(i32 layer, bmf_rect rect);

// Shapes submitted to `layer` after this call are unclipped again. O(1).
void bmf_draw_clear_clip(i32 layer);

// ---------------------------------------------------------------- text (built-in stroke font)
// Glyphs for ASCII 32..126 are line segments drawn as capsules, so text is sharp at every size and needs no assets. Metrics, as fractions of the font size
// `size` (the line height): caps and ascenders 0.6875, lowercase x-height 0.5, descenders 0.1875
// below the baseline, baseline 0.75 below the line top. Digits share one advance.
typedef enum bmf_text_align {
    BMF_TEXT_ALIGN_LEFT = 0,     // `position` is the left edge of every line
    BMF_TEXT_ALIGN_CENTER = 1,   // ... the center of every line
    BMF_TEXT_ALIGN_RIGHT = 2,    // ... the right edge of every line
    BMF_TEXT_ALIGN_MIDDLE = 4,   // OR'ed in: `position` is the vertical middle from the first line's cap top to the
                                 // last line's baseline (0.40625 x size below the top for one line), e.g. a button label
} bmf_text_align;

// The stroke width bmf_draw_text uses for stroke_width 0, as a fraction of the font size.
static const f32 BMF_TEXT_DEFAULT_STROKE = 0.08f;
// Up to this stroke width (fraction of the font size), every glyph's ink lies inside the box
// bmf_text_measure returns (before antialiasing, which adds up to 1 target pixel).
static const f32 BMF_TEXT_MAX_CONTAINED_STROKE = 0.09375f;

// The box `text` (UTF-8) takes when drawn at font size `size` (> 0), in the same units as `size`:
// width = the widest line's advance sum, height = line count * size. "\n" starts a line (an
// empty text is one empty line); "\r" takes no space; every other code point, and each byte of
// invalid UTF-8, takes its glyph's advance (the replacement glyph outside 32..126).
// bmf_draw_text lays out with exactly these advances. Deterministic. O(text.len).
// Allowed in tick.
bmf_v2 bmf_text_measure(f32 size, bmf_str text);

// Draws `text` (UTF-8) with the built-in stroke font, laid out as bmf_text_measure describes.
// Code points outside 32..126 (and invalid UTF-8 bytes) draw the replacement glyph, a box;
// "\r" draws nothing. `position` (camera space) is the top of the first line's box, at its left
// edge, center or right edge per `align`; each line is aligned on its own and the next line
// starts `size` further down the screen. Text is upright on screen when the layer's camera is
// not rotated, and turns with the camera. `size` and `stroke_width` are camera-space lengths;
// stroke_width 0 means BMF_TEXT_DEFAULT_STROKE * size. Costs one shape per stroke segment (about
// 9 per visible character; spaces cost nothing) against the per-frame limit. Same frame rules as
// the shape calls. O(text.len).
void bmf_draw_text(i32 layer, bmf_v2 position, f32 size, f32 stroke_width, bmf_color color, bmf_text_align align, bmf_str text);

// bmf_draw_text wrapped to `max_width` (> 0, camera-space length) at spaces: a line breaks before
// the word that would cross it (a longer word stays whole on its own line), "\n" still breaks, the
// spaces at a wrap are dropped. Lines are `line_height` x size apart (0 = 1). Advances add up, so
// a line is as wide as bmf_text_measure says. Returns the box: (widest line, (lines - 1) x
// line_height x size + size). bmf_text_measure_box gives the same box without drawing (allowed in
// tick). O(text.len).
bmf_v2 bmf_draw_text_box(i32 layer, bmf_v2 position, f32 size, f32 stroke_width, bmf_color color, bmf_text_align align, f32 max_width,
                         f32 line_height, bmf_str text);
bmf_v2 bmf_text_measure_box(f32 size, f32 max_width, f32 line_height, bmf_str text);

// ---------------------------------------------------------------- text with fonts (assets/font/*.ttf)
// A TrueType file in assets/font/ is baked into distance-field glyphs (sharp at any size and
// rotation; id BMF_ASSET_FONT_<NAME>): code points 32..126 and 160..255 that the font has; other
// code points and invalid UTF-8 bytes draw its replacement glyph. `size` is the em size (the font
// size of other tools) in camera units. A line is the font's line height tall (ascent + descent +
// line gap, often about 1.2 x size); kerning comes from the font. An unknown font id asserts.

// The box of `text` (UTF-8) with `font` at `size`: (the widest line's advance sum with kerning,
// line count x line height). "\n" starts a line, "\r" takes no space; bmf_draw_text_font lays out
// with exactly these advances. Deterministic for a given pak; allowed in tick (a changed font
// changes the result). O(text.len log glyphs).
bmf_v2 bmf_text_measure_font(u32 font, f32 size, bmf_str text);

// Draws `text` with `font`, laid out as bmf_text_measure_font says, placed like bmf_draw_text:
// `position` is the top of the first line's box at its left edge, center or right edge per
// `align` (| MIDDLE: the middle from the first line's cap top to the last line's baseline); upright
// on screen, turning with the camera. One instance per glyph with ink (spaces cost nothing).
// Glyphs batch by atlas page, so their overlap order with shapes and sprites in one layer is not
// call order: use layers. O(text.len log glyphs).
void bmf_draw_text_font(i32 layer, u32 font, bmf_v2 position, f32 size, bmf_color color, bmf_text_align align, bmf_str text);

// bmf_draw_text_font wrapped to `max_width` (> 0) by bmf_draw_text_box's rules; lines are
// `line_height` x the font's line height apart (0 = 1). Returns the box: (widest line, (lines - 1)
// x that spacing + the line height). bmf_text_measure_font_box gives it without drawing (allowed
// in tick). O(text.len log glyphs).
bmf_v2 bmf_draw_text_font_box(i32 layer, u32 font, bmf_v2 position, f32 size, bmf_color color, bmf_text_align align, f32 max_width,
                              f32 line_height, bmf_str text);
bmf_v2 bmf_text_measure_font_box(u32 font, f32 size, f32 max_width, f32 line_height, bmf_str text);

// ================================================================================================
// Input: actions, bindings, the per-tick bmf_input (SPEC §10, D-24)
// ================================================================================================
// Simulation never sees devices, only actions. A game declares a table of named actions with
// default bindings (bmf_action, bmf_game_desc.actions). The engine samples them once per tick into
// a bmf_input, the only input tick gets (replays store it per tick).
//
// Edges are per tick: `pressed`/`released` describe the change since the previous tick, so no
// press is lost when a frame runs 0 ticks or several. A press released again before the next tick
// is still down (and pressed) on exactly one tick, and released on the next one. Every press
// counts: two taps within one frame give pressed, released, pressed, released on four ticks.
//
// Thread rule: main thread only. Not allowed in tick unless the contract says so: tick reads only
// the bmf_input it is given (D-37 rule 8), which includes the view size (view_width/height);
// bmf_ctx.view_size is draw-only.
// ---------------------------------------------------------------- actions and bindings
typedef enum bmf_action_type {
    BMF_ACTION_BUTTON = 0,    // digital: one bit of bmf_input.down/pressed/released
    BMF_ACTION_AXIS2 = 1,     // a vector in bmf_input.axis[]: length <= 1, +x right, +y up
    BMF_ACTION_POINTER = 2,   // the game reads bmf_input.pointer[] (without one, pointers stay 0); no bindings
    // As AXIS2 (the same bindings and axis[] slots), but x and y are each clamped to -1..1 instead
    // of the length to 1: A + W gives (-1, 1), not (-0.707, 0.707), and a stick's corner keeps its
    // full x. For axes that must each reach +-1 alone (steering plus lift); also in the protocol's `axis`.
    BMF_ACTION_AXIS2_SQUARE = 3,
    BMF_ACTION_TYPE_COUNT
} bmf_action_type;

enum {
    BMF_INPUT_MAX_BUTTONS = 64,             // BUTTON actions (bits of a u64)
    BMF_INPUT_MAX_AXES = 8,                 // AXIS2 and AXIS2_SQUARE actions together
    BMF_INPUT_MAX_POINTER_ACTIONS = 1,
    BMF_INPUT_MAX_ACTIONS = BMF_INPUT_MAX_BUTTONS + BMF_INPUT_MAX_AXES + BMF_INPUT_MAX_POINTER_ACTIONS,
    BMF_INPUT_MAX_POINTERS = 4,             // bmf_input.pointer slots
    BMF_INPUT_MAX_TEXT = 8,                 // codepoints per tick
    BMF_INPUT_TEXT_QUEUE = 64,              // codepoints waiting for ticks; more are dropped
    BMF_INPUT_MAX_PENDING_PRESSES = 15,     // presses waiting for ticks per button or pointer; more are merged
    BMF_ACTION_MAX_BINDINGS = 8,
    BMF_ACTION_NAME_MAX = 31,               // bytes
};

// A binding is a u16: a source in bits 0..11 and, for AXIS2 actions, a direction in bits 12..14
// that makes a digital source push the axis one way (BMF_KEY_I | BMF_AXIS_UP).
// Every bmf_key value (1 .. BMF_KEY_COUNT - 1) is a binding for that physical key.
enum {
    // Digital sources (BUTTON actions, or AXIS2 with a direction):
    BMF_MOUSE_LEFT = 0x100, BMF_MOUSE_RIGHT, BMF_MOUSE_MIDDLE, BMF_MOUSE_X1, BMF_MOUSE_X2,
    // The mouse wheel (BUTTON actions only): every notch (or touchpad equivalent) is one press,
    // released again, so a fast scroll is several presses on consecutive ticks. UP = away from the user.
    BMF_MOUSE_WHEEL_UP, BMF_MOUSE_WHEEL_DOWN, BMF_MOUSE_WHEEL_LEFT, BMF_MOUSE_WHEEL_RIGHT,
    // Gamepad buttons (Xbox names and positions). Any connected gamepad counts.
    BMF_PAD_A = 0x200, BMF_PAD_B, BMF_PAD_X, BMF_PAD_Y, BMF_PAD_LEFT_SHOULDER, BMF_PAD_RIGHT_SHOULDER,
    BMF_PAD_BACK, BMF_PAD_START, BMF_PAD_LEFT_STICK_PRESS, BMF_PAD_RIGHT_STICK_PRESS,
    BMF_PAD_DPAD_UP, BMF_PAD_DPAD_DOWN, BMF_PAD_DPAD_LEFT, BMF_PAD_DPAD_RIGHT,
    BMF_PAD_LEFT_TRIGGER, BMF_PAD_RIGHT_TRIGGER,   // down at BMF_INPUT_TRIGGER_DOWN or more
    // Two-dimensional sources (AXIS2 only, no direction). The sticks use the gamepad whose stick
    // is pushed furthest (the lowest index on a tie).
    BMF_KEYS_WASD = 0x300, BMF_KEYS_ARROWS, BMF_PAD_LEFT_STICK, BMF_PAD_RIGHT_STICK, BMF_PAD_DPAD,
    // Directions, OR'ed onto a digital source in an AXIS2 action.
    BMF_AXIS_UP = 0x1000, BMF_AXIS_DOWN = 0x2000, BMF_AXIS_LEFT = 0x3000, BMF_AXIS_RIGHT = 0x4000,
    BMF_BINDING_SOURCE_MASK = 0x0FFF,
    BMF_BINDING_DIRECTION_MASK = 0x7000,
};

// Trigger value (0..1, after the platform threshold) at which BMF_PAD_*_TRIGGER counts as down.
static const f32 BMF_INPUT_TRIGGER_DOWN = 0.5f;

// One entry of the game's action table, e.g.
//   { "jump", BMF_ACTION_BUTTON, { BMF_KEY_SPACE, BMF_PAD_A } },
//   { "move", BMF_ACTION_AXIS2,  { BMF_KEYS_WASD, BMF_PAD_LEFT_STICK } },
//   { "aim",  BMF_ACTION_POINTER },
// BUTTON actions get the bits 0, 1, 2, ... of bmf_input.down/pressed/released in table order
// (counting BUTTON actions only); AXIS2 and AXIS2_SQUARE actions get bmf_input.axis[0], [1], ...
// the same way (one count for both). Below, "AXIS2" includes AXIS2_SQUARE.
typedef struct bmf_action {
    const char* name;                         // unique, 1..31 bytes of a-z A-Z 0-9 _ . - (a protocol token)
    bmf_action_type type;
    u16 bindings[BMF_ACTION_MAX_BINDINGS];    // default bindings; 0 = unused slot
} bmf_action;

// ---------------------------------------------------------------- the per-tick input
// Pointer slot rules: the mouse is slot 0 (id 1; down = left button), also while it only hovers
// (down 0). Touch and pen contacts take the lowest free slot (slot 0 too, while the mouse button
// is up; mouse motion is ignored for slot 0 until that contact ends) and get ids 2, 3, ... in
// contact order: id 1 is the mouse, ids >= 2 are touch or pen. More contacts than slots are ignored.
// After the mouse leaves the view, slot 0 keeps id 1 and its last position, with HOVER cleared.
// Hover-to-focus: act on a slot whose flags have both MOVED and HOVER.
typedef enum bmf_pointer_flag {
    // screen differs from this slot's previous tick, or the slot's id is new (a contact's first
    // tick, the mouse taking slot 0 back). Resizing the view alone never sets it.
    BMF_POINTER_FLAG_MOVED = 1,
    // the mouse (id 1) is over the view: from its first move inside until the platform reports
    // that it left (desktop windows, the web page's canvas) or, while a button holds it, it is
    // outside the view. Never for touch, pen or the protocol's touch-like pointers.
    BMF_POINTER_FLAG_HOVER = 2,
} bmf_pointer_flag;

typedef struct bmf_pointer {
    bmf_v2 world;      // position in the pointer camera's space (bmf_input_set_pointer_camera; default world, y up)
    bmf_v2 screen;     // logical pixels, y down, origin top-left
    u32 id;            // 0 = no pointer in this slot; stays the same while the contact lasts
    u8 down, pressed, released;
    u8 flags;          // bmf_pointer_flag bits (recorded with the input; 0 in replays made before them)
} bmf_pointer;
BMF_STATIC_ASSERT(sizeof(bmf_pointer) == 24, "bmf_pointer has no implicit padding");

typedef struct bmf_input {
    u64 down, pressed, released;                 // bit per BUTTON action
    bmf_v2 axis[BMF_INPUT_MAX_AXES];             // AXIS2 actions
    bmf_pointer pointer[BMF_INPUT_MAX_POINTERS];
    u32 text[BMF_INPUT_MAX_TEXT];                // text typed since the previous tick (UTF-32, no control characters)
    i32 text_len;
    u16 view_width, view_height;                 // the view in logical pixels when this tick's input was
                                                 // sampled (saturated to 65535; 0 x 0 without a view, and
                                                 // in replays recorded before task 2-03). Recorded like
                                                 // every input, so tick may lay out window-anchored
                                                 // controls from it (D-37 rule 8)
} bmf_input;
BMF_STATIC_ASSERT(sizeof(bmf_input) == 224, "bmf_input has no implicit padding (replays compare bytes)");

// Bit `button` (0..63) of in->down / pressed / released. O(1). Allowed in tick.
static inline b32 bmf_input_down(const bmf_input* in, i32 button)     { return (b32)((in->down >> button) & 1u); }
static inline b32 bmf_input_pressed(const bmf_input* in, i32 button)  { return (b32)((in->pressed >> button) & 1u); }
static inline b32 bmf_input_released(const bmf_input* in, i32 button) { return (b32)((in->released >> button) & 1u); }

// ---------------------------------------------------------------- virtual touch controls (SPEC §10)
// On-screen sticks and buttons for touch screens, as plain helpers over bmf_input.pointer[]: no
// engine state, so they are deterministic and replay like any input (allowed in tick). Positions
// are in the pointer camera's space (bmf_pointer.world). Anchor controls either in a space that
// does not depend on the window size (a camera that fits a fixed field, as games/hello's) or to
// the window from in->view_width/height (recorded, so replays at another size read them the
// same; games/_touch, with the screen camera as pointer camera: stick values are then y down, so
// flip y to move in a y-up world and draw the raw value). Draw them from draw with the same camera
// (bmf_draw_touch_stick / _button), from values the tick kept in the state. Window-anchored
// controls plus world aim: keep the screen camera as pointer camera and map pointer.screen with
// bmf_camera_screen_to_world and the game's camera (rebuilt in tick from in->view_width/height).
// Every helper sees the mouse too (id 1): skip it where only touch should count.
typedef struct bmf_touch_button_state {
    b32 down;          // a pointer is down inside the circle
    b32 pressed;       // a pointer went down inside it this tick
    b32 released;      // a pointer inside it went up this tick
} bmf_touch_button_state;

// The stick's value from the first pointer slot that is down within 1.5 x `radius` of `center`:
// (pointer - center) / radius, clamped to length 1 (axes as the camera space's; a world camera
// has +y up). (0, 0) when no pointer is down there. O(pointers).
bmf_v2 bmf_touch_stick(const bmf_input* in, bmf_v2 center, f32 radius);

// A round button at `center` with `radius`: its state from every pointer slot. O(pointers).
bmf_touch_button_state bmf_touch_button(const bmf_input* in, bmf_v2 center, f32 radius);

// Pointer ownership (task 2-03), for several controls touched at once: a pointer that goes down
// on a control belongs to it until it is lifted, wherever it moves, and other controls ignore it.
// Keep a bmf_touch_owners in the state (pointer-free, zero = nothing owned). Each tick: update
// once, then claim per control (in priority order), then read the owned values. Controls are
// numbered by the game, > 0. A pointer nobody owns (control[slot] == 0) is free for steering.
typedef struct bmf_touch_owners {
    i32 control[BMF_INPUT_MAX_POINTERS];      // owning control per pointer slot, 0 = none
    u32 pointer_id[BMF_INPUT_MAX_POINTERS];   // the owned pointer's id (a new contact in the slot is not owned)
} bmf_touch_owners;

// Frees the slots whose pointer is gone or is another contact now (an owned pointer stays owned
// on the tick it is released, so its control sees the release). First call of the tick. O(pointers).
void bmf_touch_owners_update(bmf_touch_owners* owners, const bmf_input* in);

// Gives `control` (> 0) every unowned pointer that went down this tick inside the circle.
// Returns whether `control` owns a pointer now. O(pointers).
b32 bmf_touch_claim(bmf_touch_owners* owners, const bmf_input* in, i32 control, bmf_v2 center, f32 radius);

// As bmf_touch_button, but from the pointers `control` owns only, wherever they are now (a
// finger sliding off the button keeps it down). O(pointers).
bmf_touch_button_state bmf_touch_button_owned(const bmf_touch_owners* owners, const bmf_input* in, i32 control);

// As bmf_touch_stick, but from the first pointer `control` owns that is down, at any distance
// (clamped to length 1). (0, 0) when it owns none. O(pointers).
bmf_v2 bmf_touch_stick_owned(const bmf_touch_owners* owners, const bmf_input* in, i32 control, bmf_v2 center, f32 radius);

// Draws a stick (a ring at `center`, a knob at center + value * radius) or a button (a disc,
// brighter while `down`) in the layer's camera space, translucent `color`. From draw. O(1).
void bmf_draw_touch_stick(i32 layer, bmf_v2 center, f32 radius, bmf_v2 value, bmf_color color);
void bmf_draw_touch_button(i32 layer, bmf_v2 center, f32 radius, b32 down, bmf_color color);

// ---------------------------------------------------------------- fullscreen (web and Android builds)
// Asks the browser to show the canvas fullscreen (mobile: hides the address bar). Browsers allow
// it only shortly after a user gesture: call it from tick when the player taps a button (it is
// tried at once and again at the next pointer or key event; the browser may still refuse, and
// Escape or a back gesture leaves). In an Android app it hides the system bars (immersive mode:
// a swipe from the edge shows them for a moment). Presentation only: no state changes, nothing
// is recorded. On desktops it does nothing (windows are resized by the player). O(1).
void bmf_request_fullscreen(void);

// Vibrates the phone for `ms` milliseconds (1..1000): in an Android app, on iPhone (a tap whose
// strength stands for the length: UIImpactFeedbackGenerator's light, medium or heavy style), and
// on the web where the browser allows it (Android Chrome; not iPhone Safari). Presentation only: from tick (on an
// event) or draw; respect the player's haptics setting. On desktops it does nothing. O(1).
void bmf_vibrate(i32 ms);

// ---------------------------------------------------------------- actions at run time
// The camera that bmf_pointer.world positions are mapped with (usually the game's world camera,
// set from draw; the default world camera until set, so set it in init when the first ticks need
// it). Copied; stays until changed or the game restarts. camera->pixels_per_unit > 0. O(1).
void bmf_input_set_pointer_camera(const bmf_camera* camera);

// Index of the action named `name` in the current table, or -1. O(actions x name length).
i32 bmf_input_action_find(bmf_str name);

// The action's type and its slot: the bit (BUTTON), the axis index (AXIS2) or 0 (POINTER).
// 0 <= action < action count. O(1). Allowed in tick.
bmf_action_type bmf_input_action_type(i32 action);
i32 bmf_input_action_slot(i32 action);

// Rebinding. Replaces binding `slot` (0..BMF_ACTION_MAX_BINDINGS-1) of `action`; 0 clears it.
// Takes effect at the next event or gamepad update (a held key that is unbound stays down until
// then). Errors: BMF_ERR_RANGE (action or slot out of range), BMF_ERR_INVALID (binding not valid
// for the action's type, e.g. a stick on a BUTTON). Allowed in tick: bindings only change how
// later ticks are sampled, and replays store the sampled bmf_input. O(1).
bmf_err bmf_input_bind(i32 action, i32 slot, u16 binding);

// Binding `slot` of `action` (0 = empty). Both in range. O(1). Allowed in tick.
u16 bmf_input_binding(i32 action, i32 slot);

// Restores every action's default bindings from the table. Allowed in tick. O(actions).
void bmf_input_reset_bindings(void);

// ================================================================================================
// Mouse capture, focus and rebinding (SPEC §10)
// ================================================================================================
// For mouse-look and settings screens. With every tick's bmf_input the engine samples a second
// record, which replays store too: the mouse's relative motion, whether the window has the focus
// and holds the mouse capture, and the next key, mouse button or pad button pressed. Tick (and
// present) read it through the functions below, passing the `in` they were given (a copy of the
// bmf_input does not carry it). Replays recorded before it read no motion, focused, not captured,
// nothing pressed.
//
// Mouse-look: when the player clicks into the game view, call bmf_mouse_capture(1) from tick; the
// window hides the cursor and holds it, and later ticks see bmf_mouse_captured. Turn by
// bmf_mouse_delta while captured, and keep a way to play without the capture (keys, a stick, the
// cursor's position). The capture ends at focus loss, when the platform ends it (Escape in a
// browser) and with bmf_mouse_capture(0): pause the game on the tick bmf_mouse_captured or
// bmf_input_focused turns 0.
// ---------------------------------------------------------------- the second per-tick record
// The mouse's motion since the previous tick in counts (+x right, +y down), not stopped by the
// screen's edge: raw and unaccelerated where the system gives it (Windows raw input, X11 raw
// events, Wayland's unaccelerated relative motion), else the cursor's motion in pixels (a
// browser's movementX/Y, macOS); about one count per pixel at default settings, so scale it by a
// sensitivity setting. Reported while the window has the focus, captured or not (without the
// capture a browser reports motion only over the canvas); (0, 0) while unfocused, on phones and
// tablets and in replays older than it. Multiples of 1/256 (the recorded precision), the same on
// every target. O(1). Allowed in tick.
bmf_v2 bmf_mouse_delta(const bmf_input* in);

// 1 while the window holds the mouse capture: the cursor is hidden and held (pointer[0] keeps its
// position; its buttons still press). O(1). Allowed in tick.
b32 bmf_mouse_captured(const bmf_input* in);

// 0 while the window does not have the keyboard focus (the player switched away; keys and buttons
// held then were released first), else 1, also in runs without a window. O(1). Allowed in tick.
b32 bmf_input_focused(const bmf_input* in);

// For "press the new key" rebinding: the next source pressed, as a binding value (a bmf_key, a
// BMF_MOUSE_* button or wheel direction, a BMF_PAD_* button or trigger), 0 when none. One per tick:
// presses wait in order, so two keys pressed in one frame come on two ticks. Every source counts,
// Escape and the clicks on the screen too. Give it to bmf_input_bind. O(1). Allowed in tick.
u16 bmf_input_pressed_binding(const bmf_input* in);

// ---------------------------------------------------------------- requests (presentation only)
// Asks the window to capture the mouse (1) or to let it go (0). Nothing in the state changes; the
// answer comes back as bmf_mouse_captured on later ticks. Call it from tick on the click that
// starts mouse-look (browsers need a user gesture: it is tried at once and again at the next
// pointer or key event), or from draw. A request lasts until the capture ends (focus loss, Escape
// in a browser, 0): request again to capture again. Ignored while unfocused and while a replay
// plays. Runs without a window (--headless) grant it at once, so scripts drive it as players do;
// phones and tablets never capture. O(1).
void bmf_mouse_capture(b32 capture);

// Shows (1, the default) or hides (0) the cursor while it is over the window, e.g. for a cursor of
// the game's own drawn at pointer[0]. A capture hides it anyway. Presentation only, from tick or
// draw. O(1).
void bmf_mouse_show_cursor(b32 show);

// A binding's source as text for a settings screen ("Space", "Left Shift", "Left Mouse", "Wheel
// Up", "Pad A", "Pad LT", "WASD", "Left Stick"); keys by their US-layout legend (bmf_key positions);
// direction bits are ignored; "" for 0, "?" for a value that is no source. Static text. O(1).
// Allowed in tick.
const char* bmf_binding_name(u16 binding);

// ================================================================================================
// UI helpers (SPEC §10, §12.2)
// ================================================================================================
// For menu screens (titles, settings, lists, dialogs) that work with keys, gamepads, the mouse and
// touch at any view size; games/emberdeck and games/gyrewatch use them on every screen.
//
// The pattern: lay the screens out on a fixed canvas (e.g. 640 x 360) letterboxed into the view
// (bmf_ui_canvas_fit). One layout function of the game fills a bmf_ui_layout from the state: the
// widgets of the current screen or overlay as (rect, id, arg, flags, column) in canvas units. Tick
// builds it for hit tests and navigation; present and draw build it again for drawing (with the
// shown scroll), so what is drawn is what is hit. A bmf_ui_state in the state block keeps the focus
// as (id, arg), so it survives rebuilds; zero is a valid start (no focus, nothing pressed). The
// functions report what happened (a navigation, a pointer event) and the game acts on it: it
// activates the widget, steps a value, plays a sound.
//
// Tick, in this order: build and bmf_ui_fix_focus; bmf_ui_pointer (act on its event); build and fix
// again; bmf_ui_navigate(bmf_ui_nav_read(...)); the game's confirm action activates the focused
// widget (bmf_ui_find), its back action closes an overlay or leaves the screen. Build and fix again
// after anything that changes the state. Everything is integers and deterministic math over the
// state and the bmf_input: every function of this section is allowed in tick and allocates nothing.
// ---------------------------------------------------------------- the canvas
// A fixed canvas fitted into a view: canvas point = (screen point - offset) / scale.
typedef struct bmf_ui_canvas {
    f32 scale;       // view logical pixels per canvas unit
    bmf_v2 offset;   // the canvas's top-left corner in the view (logical pixels)
} bmf_ui_canvas;

// The largest scale at which a canvas of `size` fits into a view of `view` logical pixels, centered
// (letterboxed). Tick passes (in->view_width, in->view_height), draw cx->view_size, so both agree;
// scale 1 and offset 0 for an empty view. O(1).
bmf_ui_canvas bmf_ui_canvas_fit(bmf_v2 size, bmf_v2 view);

// A screen point (pointer.screen) in canvas units. O(1).
bmf_v2 bmf_ui_canvas_point(bmf_ui_canvas canvas, bmf_v2 screen);

// The SCREEN camera that draws canvas units into the view (push it on the UI's layers). O(1).
bmf_camera bmf_ui_canvas_camera(bmf_ui_canvas canvas);

// ---------------------------------------------------------------- widgets and the layout
typedef enum bmf_ui_widget_flag {
    BMF_UI_WIDGET_DISABLED = 1,    // skipped by navigation, hover and focus repair; a tap still reports it
    BMF_UI_WIDGET_ADJUST = 2,      // left/right step its value (a slider, option chips, a count)
    BMF_UI_WIDGET_AT_MIN = 4,      // ADJUST: the value cannot step left now
    BMF_UI_WIDGET_AT_MAX = 8,      // ADJUST: the value cannot step right now
    BMF_UI_WIDGET_DEFAULT = 16,    // bmf_ui_fix_focus prefers it when the focused widget is gone
    BMF_UI_WIDGET_GAME = 0x10000,  // this bit and the ones above are the game's (e.g. a "locked" look)
} bmf_ui_widget_flag;

typedef struct bmf_ui_widget {
    bmf_rect rect;   // canvas units: top-left corner and size
    i32 id;          // the kind of widget, 1 and up (0 = none); (id, arg) is unique in a layout
    i32 arg;         // which one: a list row, a card in a hand
    u32 flags;       // bmf_ui_widget_flag bits
    i32 column;      // navigation group (0 by default): wrap stays in it; see bmf_ui_navigate
} bmf_ui_widget;

// One screen's widgets, built from the state each time they are needed (a local of tick, present or
// draw; never kept in the state: it points to the caller's array). Later widgets are on top.
// The optional scroll list: rows of one height, a widget each (id list_id, arg = the row), drawn
// clipped to list_view and scrolled by bmf_ui_state.scroll; a row is hit only inside the view.
typedef struct bmf_ui_layout {
    bmf_ui_widget* widgets;   // the caller's array of `capacity` widgets
    i32 capacity, count;
    i32 dropped;              // bmf_ui_add calls refused because the array was full (size it so this stays 0)
    i32 column;               // the column bmf_ui_add gives the next widgets (0 after begin)
    b32 wrap;                 // up from a column's top goes to its bottom, down from its bottom to its top
    i32 list_id;              // the list rows' widget id; 0 = no list (bmf_ui_set_list)
    i32 list_rows;
    bmf_rect list_view;       // the visible, clipped part of the list
    f32 list_row_height;      // from one row's top to the next one's
    f32 list_pad;             // space above the first row and below the last
} bmf_ui_layout;

// Starts an empty layout over `widgets` (capacity >= 1): no widgets, no list, column 0, no wrap.
// O(1).
void bmf_ui_layout_begin(bmf_ui_layout* layout, bmf_ui_widget* widgets, i32 capacity);

// Appends a widget in layout->column. Returns its index, or -1 when the array is full (counted in
// `dropped`). O(1).
i32 bmf_ui_add(bmf_ui_layout* layout, bmf_rect rect, i32 id, i32 arg, u32 flags);

// Declares the layout's scroll list: rows `id` (arg 0 .. rows - 1) in `view`, `row_height` apart,
// `pad` above the first and below the last (content height = row_height * rows + 2 * pad). Add the
// rows with bmf_ui_add at y = bmf_ui_list_row_top. O(1).
void bmf_ui_set_list(bmf_ui_layout* layout, i32 id, bmf_rect view, f32 row_height, f32 pad, i32 rows);

// The canvas y of row `row`'s top at scroll `scroll` (the state's in tick, the shown one in draw):
// view.y + pad + row_height * row - scroll. O(1).
f32 bmf_ui_list_row_top(const bmf_ui_layout* layout, i32 row, f32 scroll);

// The index of widget (id, arg), or -1. O(widgets).
i32 bmf_ui_find(const bmf_ui_layout* layout, i32 id, i32 arg);

// The index of the topmost widget containing canvas point `point` (disabled ones too; list rows only
// inside the list view), or -1. O(widgets).
i32 bmf_ui_hit(const bmf_ui_layout* layout, bmf_v2 point);

// ---------------------------------------------------------------- the state: focus and overlays
// Lives in the game's state block (plain integers, no pointers); give the fields scripts check
// (focus_id, focus_arg, scroll) field table entries. Fixed layout. Zero is a valid start.
typedef struct bmf_ui_state {
    i32 focus_id, focus_arg;               // the focused widget; id 0 = none
    i32 saved_focus_id, saved_focus_arg;   // the screen's focus while an overlay is open
    i32 scroll;                            // the list's scroll in canvas units, 0 .. bmf_ui_scroll_max
    i32 nav_dir, nav_hold_ticks;           // bmf_ui_nav_read: the held direction, and for how long
    i32 press_active;                      // a pointer press is in progress
    i32 press_id, press_arg;               // the widget it began on (id 0: none)
    i32 press_was_focused;                 // that widget had the focus when it began
    i32 press_in_list;                     // it began inside the list view (a drag scrolls the list)
    i32 press_scroll;                      // the scroll when it began
    i32 dragging;                          // it moved more than BMF_UI_DRAG_DISTANCE
    u32 press_pointer;                     // its bmf_pointer.id
    bmf_v2 press_pos, drag_pos;            // canvas points: where it began, where it is
} bmf_ui_state;

// Moves the focus. O(1).
void bmf_ui_set_focus(bmf_ui_state* ui, i32 id, i32 arg);

// 1 when `widget` has the focus. O(1).
static inline b32 bmf_ui_focused(const bmf_ui_state* ui, const bmf_ui_widget* widget) {
    return widget->id == ui->focus_id && widget->arg == ui->focus_arg;
}

// Keeps the focus on an enabled widget of the layout: when (focus_id, focus_arg) is gone or
// disabled it moves to the enabled widget with the same id and the nearest arg (a played card's
// neighbour), else to the first enabled DEFAULT widget, else to the first enabled widget; with no
// enabled widget it stays. Returns 1 when it moved. O(widgets).
b32 bmf_ui_fix_focus(bmf_ui_state* ui, const bmf_ui_layout* layout);

// Ends the pointer press in progress (press_active and dragging 0), e.g. when the screen changes.
// O(1).
void bmf_ui_cancel_press(bmf_ui_state* ui);

// An overlay (a pause menu, a dialog) opens over the screen: saves the focus, ends the press and
// focuses the overlay's (focus_id, focus_arg). bmf_ui_overlay_close restores the saved focus and
// ends the press. One level: for a second overlay over the first (a confirmation over the pause
// menu) only move the focus (bmf_ui_set_focus), so closing returns to the screen's focus. O(1).
void bmf_ui_overlay_open(bmf_ui_state* ui, i32 focus_id, i32 focus_arg);
void bmf_ui_overlay_close(bmf_ui_state* ui);

// ---------------------------------------------------------------- keys and gamepads
typedef enum bmf_ui_direction {
    BMF_UI_DIRECTION_NONE = 0, BMF_UI_DIRECTION_UP = 1, BMF_UI_DIRECTION_DOWN = 2,
    BMF_UI_DIRECTION_LEFT = 3, BMF_UI_DIRECTION_RIGHT = 4,
} bmf_ui_direction;

// The game's navigation actions: BUTTON bits (of bmf_input.down) and an AXIS2 index (-1: none).
typedef struct bmf_ui_nav_actions { i32 up, down, left, right, stick; } bmf_ui_nav_actions;

// Hold-to-repeat in seconds, counted in whole ticks of the game's rate (60 and 120 Hz agree).
static const f32 BMF_UI_REPEAT_DELAY = 0.30f;
static const f32 BMF_UI_REPEAT_PERIOD = 0.09f;

// This tick's navigation direction from the buttons (up, down, left, right: the first one held
// wins) or else the stick (pushed past half way: its larger component). A direction comes on the
// tick it is pressed (a new button press or a new direction; nav_hold_ticks is 0 then) and, while
// held, again after BMF_UI_REPEAT_DELAY and then every BMF_UI_REPEAT_PERIOD, in ticks of
// `tick_rate` (cx->tick_rate; at least one). Call it every tick, also when nothing is held. O(1).
bmf_ui_direction bmf_ui_nav_read(bmf_ui_state* ui, const bmf_input* in, const bmf_ui_nav_actions* actions, i32 tick_rate);

typedef enum bmf_ui_nav_kind {
    BMF_UI_NAV_NONE = 0,     // nothing happened
    BMF_UI_NAV_MOVED = 1,    // the focus moved to widget `index` (play a sound)
    BMF_UI_NAV_ADJUST = 2,   // the focused ADJUST widget `index` steps by `step` (-1 left, +1 right)
} bmf_ui_nav_kind;

typedef struct bmf_ui_nav { bmf_ui_nav_kind kind; i32 index, step; } bmf_ui_nav;

// Moves the focus in direction `dir` to the nearest enabled widget that way (the distance along it
// plus twice the distance across, center to center); with layout->wrap, up past the top of the
// focused widget's column goes to the bottom of that column and down past its bottom to its top.
// Left and right on an ADJUST widget step it instead, except on a fresh press (not a repeat) while
// it is AT_MIN (left) or AT_MAX (right) and a widget of another column lies that way: then the
// focus moves there, so a column of sliders never traps the arrows. A focus moved onto a list row
// scrolls it into view (bmf_ui_scroll_to). Nothing while a pointer press is active. O(widgets).
bmf_ui_nav bmf_ui_navigate(bmf_ui_state* ui, const bmf_ui_layout* layout, bmf_ui_direction dir);

// ---------------------------------------------------------------- pointers (mouse and touch)
// Canvas units a press moves before it is a drag (a drag never taps).
static const f32 BMF_UI_DRAG_DISTANCE = 6.0f;

typedef enum bmf_ui_pointer_kind {
    BMF_UI_POINTER_NONE = 0,
    BMF_UI_POINTER_HOVER = 1,      // the mouse moved onto enabled widget `index`: it has the focus now
    BMF_UI_POINTER_DRAG = 2,       // a dragging press is held at `position` (every tick); one that
                                   // began in the list view has scrolled the list
    BMF_UI_POINTER_TAP = 3,        // released without a drag over the widget `index` it began on:
                                   // activate it (a disabled one too: play a "denied" sound)
    BMF_UI_POINTER_DRAG_END = 4,   // a dragging press was released at `position` (press_id and
                                   // press_arg say what was dragged, e.g. a card to play)
    BMF_UI_POINTER_RELEASE = 5,    // released anywhere else: nothing to do
} bmf_ui_pointer_kind;

typedef struct bmf_ui_pointer_event {
    bmf_ui_pointer_kind kind;
    i32 index;          // HOVER, TAP: the widget
    bmf_v2 position;    // the pointer in canvas units
    b32 instant;        // TAP: a mouse click, or a touch on the widget that had the focus (a first
                        // touch on a card or a row only focuses it)
} bmf_ui_pointer_event;

// Follows the pointers of `in` (mapped through `canvas`) for one tick and reports what happened.
// One press at a time: the first contact that went down, followed by its id until it is released or
// gone. Without a press, the mouse moving (flags MOVED and HOVER) onto an enabled widget focuses
// it. A press records press_*; held past BMF_UI_DRAG_DISTANCE it drags, and a drag begun in the
// list view scrolls the list (clamped). Build the layout again after a release. O(widgets).
bmf_ui_pointer_event bmf_ui_pointer(bmf_ui_state* ui, const bmf_ui_layout* layout, const bmf_input* in, bmf_ui_canvas canvas);

// ---------------------------------------------------------------- the scroll list
// The list's largest scroll: content height - view height, rounded up; 0 without a list or when
// everything fits. O(1).
i32 bmf_ui_scroll_max(const bmf_ui_layout* layout);

// Scrolls the list just enough that row `row` (from its top to the next row's top plus the padding
// of both ends) is in view, then clamps to 0 .. bmf_ui_scroll_max. O(1).
void bmf_ui_scroll_to(bmf_ui_state* ui, const bmf_ui_layout* layout, i32 row);

// Page keys: moves the focus `pages` pages (a page = the rows the view shows, less one) from row
// `from_row` (clamped to the rows), scrolls the list by as much and then to the focused row.
// Returns the new row. O(1).
i32 bmf_ui_scroll_page(bmf_ui_state* ui, const bmf_ui_layout* layout, i32 from_row, i32 pages);

// The mouse wheel: scrolls the list three rows per notch (+ down, - up), clamped; the focus stays.
// O(1).
void bmf_ui_scroll_wheel(bmf_ui_state* ui, const bmf_ui_layout* layout, i32 notches);

// A scroll bar's thumb beside the list view at scroll `scroll`: (top y, length), the length being
// the view's share of the content but at least `min_length`; (0, 0) when the list cannot scroll.
// O(1).
bmf_v2 bmf_ui_scroll_thumb(const bmf_ui_layout* layout, f32 scroll, f32 min_length);

// ---------------------------------------------------------------- values, animation, text
// A slider's value under pointer x, its track running from x0 (min) to x1 (max): the nearest step,
// clamped to min .. max. O(1).
i32 bmf_ui_slider_value(f32 x, f32 x0, f32 x1, i32 min, i32 max);

// Option chips of equal width from x0 to x1, one per value min .. max: the value of the chip under
// x (clamped). O(1).
i32 bmf_ui_option_value(f32 x, f32 x0, f32 x1, i32 min, i32 max);

// For the presentation block (the present callback, dt = cx->dt): moves a shown rectangle (the
// focus cursor) toward `target`, exponentially at BMF_UI_PRESENT_RATE per second; it jumps there
// when `snap` (the screen changed) or when nothing is shown yet (shown.w <= 0). O(1).
static const f32 BMF_UI_PRESENT_RATE = 18.0f;
bmf_rect bmf_ui_present_rect(bmf_rect shown, bmf_rect target, b32 snap, f32 dt);

// The same for the list's shown scroll toward the state's `scroll`; within 0.05 it lands. O(1).
f32 bmf_ui_present_scroll(f32 shown, i32 scroll, b32 snap, f32 dt);

// The largest stroke-font size up to `size` at which `text` fits in `width` (a button's label).
// O(text.len).
f32 bmf_ui_text_fit(f32 size, f32 width, bmf_str text);

// ================================================================================================
// Profiling and logging (SPEC §11.3)
// ================================================================================================
// Zones time named stretches of code on the main thread; the protocol's `profile` reports them.
// The engine times its own (below BMF_ZONE_ENGINE_COUNT: the five below, and inside them the steps
// of bmf_phys_step and of the draw2d flush, reported as phys_* and draw2d_* zones that perf.budget
// lines may name too); a game uses BMF_ZONE_GAME_FIRST + 0..31
// and may name them in bmf_game_desc.zone_names. Zones must nest: every bmf_zone_end closes the
// zone opened last (debug builds assert otherwise; a zone left open in tick is caught when the
// engine closes its tick zone). Without BMF_TOOLS_ENABLED both calls compile to nothing.
// Timing never changes the state: zones are allowed in tick.
typedef enum bmf_zone {
    BMF_ZONE_TICK = 0,          // the game's tick
    BMF_ZONE_DRAW = 1,          // the game's draw
    BMF_ZONE_DRAW2D_FLUSH = 2,  // sorting, batching and submitting the frame's 2D draws
    BMF_ZONE_GPU_END_FRAME = 3, // ending the GPU frame (present)
    BMF_ZONE_DEBUG_HOOKS = 4,   // per-tick recording, checkpoints and watches (debug and agent builds)
    BMF_ZONE_ENGINE_COUNT = 16,
    BMF_ZONE_GAME_FIRST = 32,   // a game's zones: BMF_ZONE_GAME_FIRST + 0 .. 31
    BMF_ZONE_COUNT = 64,
} bmf_zone;

// Engine side (left out of API.md): the engine's sub-zones (task 2-06), so `profile` shows which
// kernel is hot. Physics, inside bmf_phys_step (main thread; workers run inside them): the step,
// the broadphase pairs, the narrowphase manifolds and contact merge, island build and wake, the
// solver (constraint setup, substeps, restitution), continuous collision, sleeping. Draw2d, inside
// BMF_ZONE_DRAW2D_FLUSH: the key sort, the gather into sorted order, the ring upload, the
// per-run draws. Names in src/debug/profile.c.
enum {
    BMF_ZONE_PHYS_STEP = 5,
    BMF_ZONE_PHYS_BROADPHASE = 6,
    BMF_ZONE_PHYS_NARROWPHASE = 7,
    BMF_ZONE_PHYS_ISLANDS = 8,
    BMF_ZONE_PHYS_SOLVER = 9,
    BMF_ZONE_PHYS_TOI = 10,
    BMF_ZONE_PHYS_SLEEP = 11,
    BMF_ZONE_DRAW2D_SORT = 12,
    BMF_ZONE_DRAW2D_GATHER = 13,
    BMF_ZONE_DRAW2D_UPLOAD = 14,
    BMF_ZONE_DRAW2D_BATCH = 15,
};

// Engine side of bmf_zone_begin/end (call those instead; left out of API.md). 0 <= zone <
// BMF_ZONE_COUNT. Main thread. O(1): a timestamp and a stack push or pop.
void bmf_profile_zone_begin(i32 zone);
void bmf_profile_zone_end(i32 zone);

// Opens / closes a zone (see above). Main thread. O(1). Allowed in tick.
static inline void bmf_zone_begin(i32 zone) {
#if BMF_TOOLS_ENABLED
    bmf_profile_zone_begin(zone);
#else
    (void)zone;
#endif
}
static inline void bmf_zone_end(i32 zone) {
#if BMF_TOOLS_ENABLED
    bmf_profile_zone_end(zone);
#else
    (void)zone;
#endif
}

// Log levels. Release builds without BMF_AGENT drop debug and info messages and only count warn
// and error ones.
typedef enum bmf_log_level {
    BMF_LOG_DEBUG = 0,
    BMF_LOG_INFO = 1,
    BMF_LOG_WARN = 2,
    BMF_LOG_ERROR = 3,
    BMF_LOG_LEVEL_COUNT = 4,
} bmf_log_level;

// Engine side of bmf_log (call that instead; left out of API.md). Any thread. O(message length).
void bmf_log_va(bmf_log_level level, const char* fmt, __builtin_va_list args);

// Engine side of bmf_log in release builds without BMF_AGENT (left out of API.md): counts a
// message of `level` without storing it. Any thread. O(1).
void bmf_log_count(bmf_log_level level);

// Logs one message: bmf_fmt rules (%i %li %u %lu %x %lx %f %a %s %S, widths) into the log ring (256
// messages of up to 255 bytes; the oldest is dropped and counted when it is full), stamped with
// the tick; the protocol's `log` drains them, and in --control mode each is also written to stderr
// as {"event":"log",...} (main thread only). Any thread. Allowed in tick: messages are not state.
// O(message length).
static inline void bmf_log(bmf_log_level level, const char* fmt, ...) {
#if BMF_TOOLS_ENABLED
    __builtin_va_list args;
    __builtin_va_start(args, fmt);
    bmf_log_va(level, fmt, args);
    __builtin_va_end(args);
#else
    (void)fmt;
    if (level >= BMF_LOG_WARN) bmf_log_count(level);
#endif
}

// ================================================================================================
// Physics 2D (SPEC §14.1, D-30, D-40)
// ================================================================================================
// Deterministic rigid bodies in meters, kilograms, seconds and radians (counter-clockwise), y up.
// Shapes are body-local; a bmf_phys_transform places them. Everything here is simulation code:
// bit-identical results on every target for the same calls, allowed in init and tick; the
// read-only functions (a const world: getters, queries, debug draw) and the pure helpers
// (transforms, hulls, polygons, geometry) also in draw and present. Handles passed in must be
// valid (asserted). O(1) unless a contract says otherwise.

// ---------------------------------------------------------------- geometry
// Contact slop in meters (hull points closer than this weld); tuned for objects of 0.1 to 10 m.
#define BMF_PHYS_LINEAR_SLOP 0.005f
#define BMF_PHYS_MAX_POLYGON_VERTICES 8   // vertices of a polygon or hull
#define BMF_PHYS_HULL_MAX_INPUT 64        // points bmf_phys_hull_compute takes

// A rigid transform: world = rotation * local + position.
typedef struct bmf_phys_transform { bmf_v2 position; bmf_rot rotation; } bmf_phys_transform;

// Identity; from a position and an angle (radians); local point to world; world point to local.
static inline bmf_phys_transform bmf_phys_transform_identity(void) {
    bmf_phys_transform t = { { 0.0f, 0.0f }, { 1.0f, 0.0f } };
    return t;
}
static inline bmf_phys_transform bmf_phys_transform_make(bmf_v2 position, f32 angle) {
    bmf_phys_transform t = { position, bmf_rot_from_angle(angle) };
    return t;
}
static inline bmf_v2 bmf_phys_transform_point(bmf_phys_transform t, bmf_v2 p) {
    return bmf_v2_add(bmf_rot_apply(t.rotation, p), t.position);
}
static inline bmf_v2 bmf_phys_transform_point_inverse(bmf_phys_transform t, bmf_v2 p) {
    return bmf_rot_apply_inverse(t.rotation, bmf_v2_sub(p, t.position));
}

// Shape types. Segments and chain segments have no area: static bodies only. Chain segments are
// one-sided, solid on the left of point1 -> point2 (a ground drawn left to right is solid from
// above); ghost1/ghost2 are their chain neighbors (bmf_phys_chain_create makes them).
typedef enum bmf_phys_shape_type {
    BMF_PHYS_SHAPE_CIRCLE = 0,
    BMF_PHYS_SHAPE_CAPSULE = 1,        // segment center1..center2 swept by radius (centers apart by > slop)
    BMF_PHYS_SHAPE_POLYGON = 2,        // 3..8 CCW vertices, optionally rounded by radius
    BMF_PHYS_SHAPE_SEGMENT = 3,
    BMF_PHYS_SHAPE_CHAIN_SEGMENT = 4,
    BMF_PHYS_SHAPE_TYPE_COUNT = 5,
} bmf_phys_shape_type;

typedef struct bmf_phys_circle { bmf_v2 center; f32 radius; } bmf_phys_circle;
typedef struct bmf_phys_capsule { bmf_v2 center1, center2; f32 radius; } bmf_phys_capsule;
// Build polygons with bmf_phys_polygon_make* only (convex, CCW, unit outward edge normals).
typedef struct bmf_phys_polygon {
    bmf_v2 vertices[BMF_PHYS_MAX_POLYGON_VERTICES];
    bmf_v2 normals[BMF_PHYS_MAX_POLYGON_VERTICES];   // normals[i]: edge vertices[i] -> vertices[i + 1]
    bmf_v2 centroid;   // of the core (radius 0)
    f32 radius;        // rounding, >= 0
    i32 count;         // 3..8
} bmf_phys_polygon;
typedef struct bmf_phys_segment { bmf_v2 point1, point2; } bmf_phys_segment;
typedef struct bmf_phys_chain_segment { bmf_v2 ghost1; bmf_phys_segment segment; bmf_v2 ghost2; } bmf_phys_chain_segment;

// Any shape's geometry, tagged by bmf_phys_shape_type (build with bmf_phys_geometry_*).
typedef struct bmf_phys_geometry {
    i32 type;
    union {
        bmf_phys_circle circle;
        bmf_phys_capsule capsule;
        bmf_phys_polygon polygon;
        bmf_phys_segment segment;
        bmf_phys_chain_segment chain_segment;
    };
} bmf_phys_geometry;

// Up to 8 points, counter-clockwise; count 0 = no valid hull.
typedef struct bmf_phys_hull {
    bmf_v2 points[BMF_PHYS_MAX_POLYGON_VERTICES];
    i32 count;
} bmf_phys_hull;

// The convex hull of 3..BMF_PHYS_HULL_MAX_INPUT points: points within the slop weld, nearly
// collinear vertices drop; count 0 when a point is not finite or fewer than 3 or more than 8
// vertices remain. Independent of the input order. O(n^2).
bmf_phys_hull bmf_phys_hull_compute(const bmf_v2* points, i32 count);

// Polygons: from a valid hull with rounding radius >= 0 (O(n)); a box centered on the origin
// (half extents > 0); the same box rounded (outer size = half extents + radius); a box centered
// at `center` and rotated by `angle`.
bmf_phys_polygon bmf_phys_polygon_make(const bmf_phys_hull* hull, f32 radius);
bmf_phys_polygon bmf_phys_polygon_make_box(f32 half_width, f32 half_height);
bmf_phys_polygon bmf_phys_polygon_make_rounded_box(f32 half_width, f32 half_height, f32 radius);
bmf_phys_polygon bmf_phys_polygon_make_offset_box(f32 half_width, f32 half_height, bmf_v2 center, f32 angle);

// ---------------------------------------------------------------- mass
// Mass properties of one shape with uniform density (kg / m^2): mass, the center of mass in the
// shape's (body-local) frame and the rotational inertia about that center (kg m^2).
typedef struct bmf_phys_mass_data {
    f32 mass;
    bmf_v2 center;
    f32 rotational_inertia;
} bmf_phys_mass_data;

// ---------------------------------------------------------------- world storage (D-30)
// A world lives inside the game state block (D-21): declare it with BMF_PHYS_DECL, which is a
// struct type holding the world header and its storage, and name the field yourself:
//   typedef struct game_state { ...; BMF_PHYS_DECL(256, 512, 16, 1024) phys; } game_state;
//   bmf_phys_world_desc desc = bmf_phys_world_desc_default();
//   desc.max_bodies = 256; desc.max_shapes = 512; desc.max_joints = 16; desc.max_contacts = 1024;
//   bmf_phys_init(&s->phys.world, sizeof s->phys, &desc);   // in init
//   bmf_phys_step(&s->phys.world, cx->dt);                   // in tick
// The capacities given to BMF_PHYS_DECL and to the desc must match (bmf_phys_init asserts the
// size). Storage holds no pointers: arrays are found by offsets from the header, so the state
// block can be copied, hashed, snapshotted and reloaded at any address. Bodies, shapes and joints
// are generational bmf_handle values (0 = none); a destroyed handle never becomes valid again
// until its slot was reused 4095 times. Outcomes depend on dt: a golden replay runs at the game's
// rate and at 120 Hz, so a scripted solution must work at both.
enum {
    BMF_PHYS_BODY_BYTES = 192,       // storage per body (all its arrays)
    BMF_PHYS_SHAPE_BYTES = 320,      // per shape
    BMF_PHYS_JOINT_BYTES = 192,      // per joint
    BMF_PHYS_CONTACT_BYTES = 192,    // per contact (the contact and room for two events)
    BMF_PHYS_STORAGE_SLACK = 4096,   // array alignment
    BMF_PHYS_ARRAY_MAX = 48,         // internal: storage arrays per world
};

// The world header: internal fields, read them only through the functions below.
typedef struct __attribute__((aligned(64))) bmf_phys_world {
    u32 magic;
    i32 max_bodies, max_shapes, max_joints, max_contacts;
    i64 storage_size;
    bmf_v2 gravity;
    i32 substeps;
    f32 cell_size;
    f32 hit_speed;
    f32 contact_hertz, contact_damping_ratio, contact_push_speed, restitution_threshold;
    f32 joint_hertz, joint_damping_ratio;
    f32 time_to_sleep;
    bmf_pool bodies, shapes, joints;
    i32 contact_count, event_count;
    i32 contacts_dropped, events_dropped;
    i32 offsets[BMF_PHYS_ARRAY_MAX];   // array byte offsets from the header
    u64 step_count;
} bmf_phys_world;

#define BMF_PHYS_DECL(max_bodies, max_shapes, max_joints, max_contacts) \
    struct { bmf_phys_world world; u8 storage[(max_bodies) * BMF_PHYS_BODY_BYTES + (max_shapes) * BMF_PHYS_SHAPE_BYTES + \
             (max_joints) * BMF_PHYS_JOINT_BYTES + (max_contacts) * BMF_PHYS_CONTACT_BYTES + BMF_PHYS_STORAGE_SLACK]; }

typedef struct bmf_phys_world_desc {
    i32 max_bodies, max_shapes;    // >= 1, as in BMF_PHYS_DECL
    i32 max_joints, max_contacts;  // >= 0, as in BMF_PHYS_DECL
    bmf_v2 gravity;                // m/s^2; default (0, -10)
    i32 substeps;                  // solver substeps per step, 1..16; default 4
    f32 cell_size;                 // broadphase grid cell (m); 0 = twice the median shape size, each step
    f32 hit_speed;                 // m/s: a contact that begins touching this fast also gives a hit event; default 1
    // Solver (soft constraints). Contacts: stiffness in Hz (default 30, at most a quarter of the
    // substep rate), damping ratio (default 10), the fastest overlap push-out in m/s (default 3),
    // and the approach speed below which restitution is ignored (m/s, default 1). Joints: 60 Hz, 2.
    f32 contact_hertz, contact_damping_ratio, contact_push_speed, restitution_threshold;
    f32 joint_hertz, joint_damping_ratio;
    // Sleeping: an island (bodies linked by touching contacts and joints) whose bodies all moved
    // slower than 0.05 m/s and 2 degrees/s for this many seconds sleeps (default 0.5; 0 = never).
    f32 time_to_sleep;
} bmf_phys_world_desc;

// Defaults for every field (capacities 0: set them).
static inline bmf_phys_world_desc bmf_phys_world_desc_default(void) {
    bmf_phys_world_desc d = { .gravity = { 0.0f, -10.0f }, .substeps = 4, .hit_speed = 1.0f, .contact_hertz = 30.0f,
                              .contact_damping_ratio = 10.0f, .contact_push_speed = 3.0f, .restitution_threshold = 1.0f,
                              .joint_hertz = 60.0f, .joint_damping_ratio = 2.0f, .time_to_sleep = 0.5f };
    return d;
}

// Prepares an empty world in the storage of a BMF_PHYS_DECL struct of `decl_size` bytes
// (sizeof the field) whose capacities are those in `desc` (asserted, like the 64-byte alignment
// the declaration gives). Overwrites everything. O(capacities).
void bmf_phys_init(bmf_phys_world* world, i64 decl_size, const bmf_phys_world_desc* desc);

// Advances the world by dt seconds (> 0, normally cx->dt): contacts and events at the current
// positions (only pairs with a dynamic body: kinematic and static shapes never touch each other), then `substeps` rounds of the soft-step solver (gravity * gravity_scale, forces and
// damping, contacts with friction, positions), restitution, and forces cleared. Kinematic bodies
// move with their velocity. O(bodies + contacts x substeps).
void bmf_phys_step(bmf_phys_world* world, f32 dt);

// World gravity in m/s^2. O(1).
void bmf_phys_set_gravity(bmf_phys_world* world, bmf_v2 gravity);
bmf_v2 bmf_phys_gravity(const bmf_phys_world* world);

// ---------------------------------------------------------------- bodies
typedef enum bmf_phys_body_type {
    BMF_PHYS_BODY_STATIC = 0,      // never moves (ground, walls)
    BMF_PHYS_BODY_KINEMATIC = 1,   // moves only by its velocity, pushes dynamic bodies
    BMF_PHYS_BODY_DYNAMIC = 2,     // moved by forces, contacts and joints
} bmf_phys_body_type;

typedef struct bmf_phys_body_desc {
    bmf_phys_body_type type;
    bmf_v2 position;            // body origin, meters
    f32 angle;                  // radians, counter-clockwise
    bmf_v2 velocity;            // m/s
    f32 angular_velocity;       // rad/s
    f32 gravity_scale;          // default 1
    f32 linear_damping;         // 1/s, >= 0
    f32 angular_damping;        // 1/s, >= 0
    b32 fixed_rotation;         // never rotates (infinite inertia)
    b32 bullet;                 // also swept against moving bodies (every fast body is swept against static shapes)
    u32 user_data;              // anything the game wants back (an entity index)
} bmf_phys_body_desc;

// Defaults: dynamic at the origin, at rest, gravity scale 1, no damping.
static inline bmf_phys_body_desc bmf_phys_body_desc_default(void) {
    bmf_phys_body_desc d = { .type = BMF_PHYS_BODY_DYNAMIC, .gravity_scale = 1.0f };
    return d;
}

// Creates a body (no shapes yet: a dynamic body without shapes has mass 1 and inertia 1 until
// shapes with density are added). Returns its handle, or 0 when max_bodies are alive. O(1).
bmf_handle bmf_phys_body_create(bmf_phys_world* world, const bmf_phys_body_desc* desc);
// Destroys the body, its shapes and every joint attached to it. O(shapes + joints).
void bmf_phys_body_destroy(bmf_phys_world* world, bmf_handle body);
// 1 when `body` is alive in this world. O(1).
b32 bmf_phys_body_valid(const bmf_phys_world* world, bmf_handle body);
// Alive bodies and the i-th of them (0 <= i < count) in creation order, holes filled by the last
// body: deterministic. O(1).
i32 bmf_phys_body_count(const bmf_phys_world* world);
bmf_handle bmf_phys_body_at(const bmf_phys_world* world, i32 i);

// Body state (positions of the origin unless named otherwise). O(1) each.
bmf_phys_body_type bmf_phys_body_type_of(const bmf_phys_world* world, bmf_handle body);
bmf_v2 bmf_phys_body_position(const bmf_phys_world* world, bmf_handle body);        // origin
f32 bmf_phys_body_angle(const bmf_phys_world* world, bmf_handle body);              // (-pi, pi]
bmf_phys_transform bmf_phys_body_transform(const bmf_phys_world* world, bmf_handle body);
bmf_v2 bmf_phys_body_world_center(const bmf_phys_world* world, bmf_handle body);    // center of mass
bmf_v2 bmf_phys_body_velocity(const bmf_phys_world* world, bmf_handle body);        // of the center of mass
f32 bmf_phys_body_angular_velocity(const bmf_phys_world* world, bmf_handle body);
bmf_phys_mass_data bmf_phys_body_mass(const bmf_phys_world* world, bmf_handle body);  // center body-local
u32 bmf_phys_body_user_data(const bmf_phys_world* world, bmf_handle body);

// Teleports the body (origin and angle); velocities are kept. O(shapes of the body).
void bmf_phys_body_set_transform(bmf_phys_world* world, bmf_handle body, bmf_v2 position, f32 angle);
void bmf_phys_body_set_velocity(bmf_phys_world* world, bmf_handle body, bmf_v2 velocity);
void bmf_phys_body_set_angular_velocity(bmf_phys_world* world, bmf_handle body, f32 angular_velocity);
// Replaces the mass computed from the shapes (mass > 0, inertia >= 0 about `center`, body-local);
// adding or removing shapes afterwards keeps the override. Dynamic bodies only.
void bmf_phys_body_set_mass(bmf_phys_world* world, bmf_handle body, bmf_phys_mass_data mass);
void bmf_phys_body_set_gravity_scale(bmf_phys_world* world, bmf_handle body, f32 scale);
void bmf_phys_body_set_damping(bmf_phys_world* world, bmf_handle body, f32 linear, f32 angular);
void bmf_phys_body_set_bullet(bmf_phys_world* world, bmf_handle body, b32 bullet);
void bmf_phys_body_set_user_data(bmf_phys_world* world, bmf_handle body, u32 user_data);
// Force (N) at the center of mass and torque (N m) for the next step only; impulses (N s, at a
// world point) change the velocity at once. Dynamic bodies only (ignored otherwise).
void bmf_phys_body_apply_force(bmf_phys_world* world, bmf_handle body, bmf_v2 force);
void bmf_phys_body_apply_torque(bmf_phys_world* world, bmf_handle body, f32 torque);
void bmf_phys_body_apply_impulse(bmf_phys_world* world, bmf_handle body, bmf_v2 impulse, bmf_v2 world_point);
// Sleeping bodies are not simulated (no integration, contacts kept as they were). They wake with
// their whole island when an awake body or a moving kinematic one touches it, and at once on any
// change through this API (transform, velocities, mass, gravity scale, forces, impulses, their
// shapes and joints, world gravity, a touching body destroyed or teleported). set_awake(0) puts a
// dynamic body to sleep now (velocities zeroed); a touching awake body wakes it again. O(1).
b32 bmf_phys_body_awake(const bmf_phys_world* world, bmf_handle body);
void bmf_phys_body_set_awake(bmf_phys_world* world, bmf_handle body, b32 awake);
// Awake dynamic bodies. O(bodies).
i32 bmf_phys_awake_body_count(const bmf_phys_world* world);

// ---------------------------------------------------------------- shapes
// Collision filter: two shapes may touch when (a.category & b.mask) and (b.category & a.mask) are
// both nonzero, except that equal nonzero groups decide alone: positive always touch, negative
// never do.
typedef struct bmf_phys_filter { u32 category, mask; i32 group; } bmf_phys_filter;

typedef struct bmf_phys_shape_desc {
    bmf_phys_geometry geometry;  // body-local; segments and chain segments on static bodies only
    f32 density;                 // kg/m^2, >= 0; default 1
    f32 friction;                // >= 0; default 0.6 (pairs: geometric mean)
    f32 restitution;             // 0..1; default 0 (pairs: maximum)
    bmf_phys_filter filter;      // default category 1, mask all, group 0
    b32 sensor;                  // detects overlaps, never collides
    u32 user_data;
    f32 rolling_resistance;      // >= 0; default 0 (none). Circles and capsules only (ignored on other
                                 // shapes): rolling on a contact is braked by a torque up to
                                 // rolling_resistance x radius x the normal force, so a disc rolling on
                                 // flat ground decelerates at 2/3 x rolling_resistance x g and stops
                                 // (0.02..0.1: a marble on wood); spin in the air is not braked. Pairs:
                                 // the larger rolling_resistance x radius of the two shapes
} bmf_phys_shape_desc;

// Defaults: no geometry (set it), density 1, friction 0.6, restitution 0, category 1, mask all.
static inline bmf_phys_shape_desc bmf_phys_shape_desc_default(void) {
    bmf_phys_shape_desc d;
    __builtin_memset(&d, 0, sizeof d);
    d.density = 1.0f;
    d.friction = 0.6f;
    d.filter.category = 1u;
    d.filter.mask = 0xFFFFFFFFu;
    return d;
}

// Geometry builders for bmf_phys_shape_desc.geometry.
static inline bmf_phys_geometry bmf_phys_geometry_circle(bmf_v2 center, f32 radius) {
    bmf_phys_geometry g; __builtin_memset(&g, 0, sizeof g); g.type = BMF_PHYS_SHAPE_CIRCLE; g.circle.center = center; g.circle.radius = radius; return g;
}
static inline bmf_phys_geometry bmf_phys_geometry_capsule(bmf_v2 center1, bmf_v2 center2, f32 radius) {
    bmf_phys_geometry g; __builtin_memset(&g, 0, sizeof g); g.type = BMF_PHYS_SHAPE_CAPSULE; g.capsule.center1 = center1; g.capsule.center2 = center2; g.capsule.radius = radius; return g;
}
static inline bmf_phys_geometry bmf_phys_geometry_polygon(bmf_phys_polygon polygon) {
    bmf_phys_geometry g; __builtin_memset(&g, 0, sizeof g); g.type = BMF_PHYS_SHAPE_POLYGON; g.polygon = polygon; return g;
}
static inline bmf_phys_geometry bmf_phys_geometry_segment(bmf_v2 point1, bmf_v2 point2) {
    bmf_phys_geometry g; __builtin_memset(&g, 0, sizeof g); g.type = BMF_PHYS_SHAPE_SEGMENT; g.segment.point1 = point1; g.segment.point2 = point2; return g;
}

// Adds a shape to a body and updates the body's mass (unless overridden). Returns the shape, or 0
// when max_shapes are alive. O(shapes of the body).
bmf_handle bmf_phys_shape_create(bmf_phys_world* world, bmf_handle body, const bmf_phys_shape_desc* desc);
// Adds the segments of the chain through points[0..count) (count >= 2 open, >= 3 loop) to a
// static body as chain-segment shapes with desc's material (desc's geometry is ignored). Returns
// the number of shapes made (count - 1 open, count loop), or 0 when they do not all fit (then
// none is made). O(count).
i32 bmf_phys_chain_create(bmf_phys_world* world, bmf_handle body, const bmf_v2* points, i32 count, b32 loop, const bmf_phys_shape_desc* desc);
void bmf_phys_shape_destroy(bmf_phys_world* world, bmf_handle shape);
b32 bmf_phys_shape_valid(const bmf_phys_world* world, bmf_handle shape);
bmf_handle bmf_phys_shape_body(const bmf_phys_world* world, bmf_handle shape);
// The shapes of a body: count, and the i-th (newest first). O(shapes of the body).
i32 bmf_phys_body_shape_count(const bmf_phys_world* world, bmf_handle body);
bmf_handle bmf_phys_body_shape(const bmf_phys_world* world, bmf_handle body, i32 i);
bmf_aabb bmf_phys_shape_aabb(const bmf_phys_world* world, bmf_handle shape);   // world space, as of the last step or change

// The shape's description (geometry, density, friction, restitution, filter, sensor, user data,
// rolling resistance).
bmf_phys_shape_desc bmf_phys_shape_get(const bmf_phys_world* world, bmf_handle shape);
u32 bmf_phys_shape_user_data(const bmf_phys_world* world, bmf_handle shape);   // its desc's user_data; O(1)
// Changes everything but the geometry (ignored) and updates the body's mass. O(shapes of the body).
void bmf_phys_shape_set(bmf_phys_world* world, bmf_handle shape, const bmf_phys_shape_desc* desc);

// ---------------------------------------------------------------- joints
// Soft constraints solved each substep after the contacts. Rigid = the world's joint_hertz; hertz > 0
// = a spring. Revolute and weld angles are relative to the bodies' angles at creation.
typedef enum bmf_phys_joint_type {
    BMF_PHYS_JOINT_DISTANCE = 0,   // anchors `length` apart (rod, or spring); enable_limit: within
                                   // [min_length, max_length], free between them when hertz is 0. Rope:
                                   // enable_limit, hertz 0, min_length 0, max_length = rope (length > 0, unused)
    BMF_PHYS_JOINT_REVOLUTE = 1,   // anchors pinned, free rotation; limits, motor, spring (hertz)
    BMF_PHYS_JOINT_WELD = 2,       // anchors and relative angle pinned
    BMF_PHYS_JOINT_MOUSE = 3,      // pulls body_b's anchor to `target`, at most max_force (body_a may be 0)
} bmf_phys_joint_type;

typedef struct bmf_phys_joint_desc {
    bmf_phys_joint_type type;
    bmf_handle body_a, body_b;
    bmf_v2 local_anchor_a, local_anchor_b;   // body-local
    f32 length;                // distance: rest length (> 0)
    f32 min_length, max_length;   // distance limits (enable_limit; 0 <= min_length <= max_length)
    f32 hertz, damping_ratio;  // spring stiffness (0 = rigid) and damping
    f32 lower_angle, upper_angle;   // revolute limits (enable_limit; lower <= upper, within [-pi, pi])
    b32 enable_limit;
    f32 motor_speed, max_motor_torque;   // revolute motor (enable_motor)
    b32 enable_motor;
    bmf_v2 target;             // mouse: world target
    f32 max_force;             // mouse: N
    b32 collide_connected;     // the two bodies still collide
    u32 user_data;
} bmf_phys_joint_desc;

// Creates a joint between two live bodies (not the same). Returns it, or 0 when max_joints are
// alive. O(1).
bmf_handle bmf_phys_joint_create(bmf_phys_world* world, const bmf_phys_joint_desc* desc);
void bmf_phys_joint_destroy(bmf_phys_world* world, bmf_handle joint);
b32 bmf_phys_joint_valid(const bmf_phys_world* world, bmf_handle joint);
bmf_phys_joint_desc bmf_phys_joint_get(const bmf_phys_world* world, bmf_handle joint);   // as created, target updated
void bmf_phys_joint_set_target(bmf_phys_world* world, bmf_handle joint, bmf_v2 target);    // mouse joints
// The joint's anchors in world space at the bodies' current poses: *anchor_a on body_a (a mouse
// joint without body_a: its target), *anchor_b on body_b; e.g. to draw a rope. Read-only (draw and
// present too). O(1).
void bmf_phys_joint_world_anchors(const bmf_phys_world* world, bmf_handle joint, bmf_v2* anchor_a, bmf_v2* anchor_b);

// ---------------------------------------------------------------- contacts and events
// Each step first updates the contacts: every broadphase pair (shapes whose boxes come within
// the speculative distance, 0.02 m) is a contact; it touches while its manifold has points
// (surfaces within 0.02 m; sensors: overlapping). The step's events, in contact order:
typedef enum bmf_phys_event_type {
    BMF_PHYS_EVENT_BEGIN_TOUCH = 0,   // shape_a and shape_b started touching
    BMF_PHYS_EVENT_END_TOUCH = 1,     // stopped touching (also when one is destroyed: then at once)
    BMF_PHYS_EVENT_HIT = 2,           // began touching at approach_speed >= hit_speed (after its BEGIN)
    BMF_PHYS_EVENT_SENSOR_BEGIN = 3,  // shape_a is the sensor, shape_b entered it
    BMF_PHYS_EVENT_SENSOR_END = 4,    // shape_b left sensor shape_a
} bmf_phys_event_type;

typedef struct bmf_phys_event {
    bmf_phys_event_type type;
    bmf_handle shape_a, shape_b;
    bmf_v2 point, normal;   // touch and hit: the first contact point and the normal from shape_a to shape_b
    f32 approach_speed;     // hit: m/s along the normal
} bmf_phys_event;

// Events since the start of the last step (at most 2 x max_contacts; more are dropped and
// counted, see the protocol's phys.events_dropped). O(1).
i32 bmf_phys_event_count(const bmf_phys_world* world);
bmf_phys_event bmf_phys_event_at(const bmf_phys_world* world, i32 i);
// Touching contacts after the last step (sensors not counted). O(contacts).
i32 bmf_phys_contact_count(const bmf_phys_world* world);

// ---------------------------------------------------------------- queries
// Read-only questions about the world as the last step left it (or as created since), allowed in
// tick and draw. A query takes a filter tested against each shape's filter like a shape pair
// (bmf_phys_query_filter_all() sees everything). Results are written to the caller's array in a
// deterministic order (by fraction, then shape slot; overlaps by shape slot), at most `capacity`
// of them (the first in that order); the return value is the total number of matches. Each scans
// every live shape (box test first): O(shapes + matches x capacity).
typedef struct bmf_phys_query_hit {
    bmf_handle shape, body;
    bmf_v2 point;      // world: where the ray or the cast shape first touches the shape
    bmf_v2 normal;     // world unit normal of the hit shape's surface there, toward the caster
    f32 fraction;      // of the translation, 0..1
} bmf_phys_query_hit;

// A query filter that passes every shape whose own mask is not 0.
static inline bmf_phys_filter bmf_phys_query_filter_all(void) { bmf_phys_filter f = { 0xFFFFFFFFu, 0xFFFFFFFFu, 0 }; return f; }

// Shapes the segment origin -> origin + translation enters (sensors skipped). A ray starting inside
// a shape does not hit it; chain segments are hit only from their solid side. Exact (analytic).
i32 bmf_phys_raycast(const bmf_phys_world* world, bmf_v2 origin, bmf_v2 translation, bmf_phys_filter filter,
                     bmf_phys_query_hit* hits, i32 capacity);
// The first hit of bmf_phys_raycast (1 when there is one, else 0 and *hit untouched).
b32 bmf_phys_raycast_closest(const bmf_phys_world* world, bmf_v2 origin, bmf_v2 translation, bmf_phys_filter filter, bmf_phys_query_hit* hit);
// Shapes the geometry, placed by `transform` and moved by `translation` (no rotation), touches
// (sensors skipped; chain segments only from their solid side). A shape it already touches at the
// start is a hit at fraction 0. Conservative advancement: a hit is never past the contact and the
// surfaces are within BMF_PHYS_LINEAR_SLOP / 4 of each other at its fraction. A zero translation is
// an overlap test of the exact geometry: the shapes it overlaps (a gap under BMF_PHYS_LINEAR_SLOP / 4 may count).
i32 bmf_phys_cast_shape(const bmf_phys_world* world, const bmf_phys_geometry* geometry, bmf_phys_transform transform, bmf_v2 translation,
                        bmf_phys_filter filter, bmf_phys_query_hit* hits, i32 capacity);
// Shapes containing the point (on the surface counts; sensors included).
i32 bmf_phys_overlap_point(const bmf_phys_world* world, bmf_v2 point, bmf_phys_filter filter, bmf_handle* shapes, i32 capacity);
// Shapes whose bounding boxes overlap `box` (boxes only, not exact geometry; sensors included).
i32 bmf_phys_overlap_aabb(const bmf_phys_world* world, bmf_aabb box, bmf_phys_filter filter, bmf_handle* shapes, i32 capacity);
// Joints whose link (the segment between their world anchors) passes within `radius` (>= 0) of
// `point`, nearest first (then by joint slot), e.g. "tap a rope to cut it". No filter (joints have
// none). Scans every live joint: O(joints + matches x capacity).
i32 bmf_phys_overlap_joints(const bmf_phys_world* world, bmf_v2 point, f32 radius, bmf_handle* joints, i32 capacity);

// ---------------------------------------------------------------- debug draw
// What bmf_phys_debug_draw shows (bits; BMF_PHYS_DRAW_ALL is every one).
enum {
    BMF_PHYS_DRAW_SHAPES = 1u << 0,     // outlines by body state: static grey, kinematic blue, dynamic green
                                        // (asleep darker, bullets orange), sensors yellow
    BMF_PHYS_DRAW_AABBS = 1u << 1,      // shape boxes, magenta
    BMF_PHYS_DRAW_CONTACTS = 1u << 2,   // touching contact points, red
    BMF_PHYS_DRAW_NORMALS = 1u << 3,    // contact normals, white
    BMF_PHYS_DRAW_JOINTS = 1u << 4,     // joint anchors and links, cyan
    BMF_PHYS_DRAW_ALL = 0x1Fu,
};
// Draws the world on `layer` through the draw calls of this header, in meters (the layer's
// current camera), lines `line_width` meters wide (e.g. 1.5 / camera pixels_per_unit). From the
// draw callback. O(shapes + contacts + joints) shapes submitted.
void bmf_phys_debug_draw(const bmf_phys_world* world, i32 layer, u32 flags, f32 line_width);

// ================================================================================================
// The game model (SPEC §8, D-20, D-21, D-22)
// ================================================================================================
// A game is a C module that includes only this header and defines bmf_game(), which returns a
// bmf_game_desc: its state size, tick rate, reflected fields, input actions and three callbacks
// (init, tick, draw). The engine owns everything else: memory, the fixed-step loop, input
// sampling, rendering and, in native debug builds, hot reload of the game DLL (SPEC §8.5).
// All simulation state lives in one block of state_size bytes without pointers (D-21).
// Callbacks run on the main thread.

// Limits of a game description (checked at startup, see bmf_game_desc).
enum {
    BMF_CORE_DEFAULT_TICK_RATE = 60,
    BMF_CORE_MIN_TICK_RATE = 30,
    BMF_CORE_MAX_TICK_RATE = 240,
    BMF_CORE_MAX_STATE_SIZE = 1 << 30,       // 1 GiB
    BMF_CORE_MAX_SFX_PER_TICK = 256,
    BMF_CORE_NAME_MAX = 63,                  // bytes of bmf_game_desc.name
};

// ---------------------------------------------------------------- reflection fields (SPEC §8.4)
// Types of reflected state fields. The control protocol reads and writes the state through the
// field table (get/set/dump, task 1A-30); the engine validates the table at startup.
typedef enum bmf_field_type {
    BMF_FIELD_I32 = 0,
    BMF_FIELD_U32 = 1,
    BMF_FIELD_I64 = 2,
    BMF_FIELD_U64 = 3,
    BMF_FIELD_F32 = 4,
    BMF_FIELD_V2 = 5,
    BMF_FIELD_V3 = 6,
    BMF_FIELD_V4 = 7,
    BMF_FIELD_B32 = 8,
    BMF_FIELD_U8 = 9,
    BMF_FIELD_HANDLE = 10,   // bmf_handle (u32)
    BMF_FIELD_RNG = 11,      // bmf_rng (two u64: state, inc), e.g. the game's random number generator
    BMF_FIELD_PHYS = 12,     // a physics world (the `world` of a BMF_PHYS_DECL field), count 1: read-only paths
                         // name.body_count, name.body[i] (i-th live body), name.body[i].position (also
                         // angle, velocity, angular_velocity, mass, type, handle, user_data), the same
                         // for name.shape[i] (body, type, aabb, friction, restitution, sensor, ...)
    BMF_FIELD_TYPE_COUNT = 13,
    // Arrays of structs (task 2-05): type + BMF_FIELD_STRIDE * sizeof(element) reflects one member
    // of `count` structs that many bytes apart; offset = that member of element 0, e.g.
    //   { "enemy.hp", BMF_FIELD_I32 + BMF_FIELD_STRIDE * sizeof(enemy), offsetof(state, enemy[0].hp), 16, 0 }
    // The stride is >= the member's size and a multiple of its alignment (not for BMF_FIELD_PHYS).
    BMF_FIELD_STRIDE = 256,
} bmf_field_type;

// One reflected field of the state block. `count` > 1 makes it an array; `count_field` then may
// name an I32 scalar field that holds the live element count (0 = all `count` elements live).
typedef struct bmf_field {
    const char* name;          // path segment(s): 1..63 bytes of a-z A-Z 0-9 _ . ; unique
    bmf_field_type type;
    i32 offset;                // bytes from the start of the state block, aligned to the type
    i32 count;                 // elements, >= 1
    const char* count_field;   // name of the live-count field, or 0
} bmf_field;

enum {
    BMF_FIELD_NAME_MAX = 63,
    BMF_FIELD_MAX_COUNT = 4096,   // fields per game
};

// Size in bytes of one element of a field type (I32 4, I64 8, V2 8, V3 12, V4 16, U8 1, RNG 16,
// ...; a BMF_FIELD_STRIDE part is ignored); 0 for an invalid type. O(1). Allowed in tick.
i32 bmf_field_type_size(bmf_field_type type);

// ---------------------------------------------------------------- context
// Passed to every game callback. The engine owns it; games read its fields and never write them.
// The same pointer is passed to every call for the whole run.
typedef struct bmf_ctx {
    i64 tick;             // init: 0. tick: index of the tick running (0 for the first). draw: ticks completed
    i32 tick_rate;        // ticks per second (30..240, D-32)
    f32 dt;               // seconds per tick, exactly 1.0f / tick_rate (real division, R2)
    u64 seed;             // the run's seed (--seed, default 0), also given to init
    bmf_v2 view_size;     // draw only: the render target in logical pixels. Never read it in tick
                          // (presentation state, D-37 rule 8); tick reads in->view_width/height
    bmf_arena* level;     // reset by the game on demand (D-16); not part of the state block
    bmf_arena* frame;     // reset by the engine after every rendered frame
    const void* present;  // draw: the presentation block (bmf_game_desc.present_size bytes), else 0
} bmf_ctx;

// ---------------------------------------------------------------- persistent save and the date (task 1B-51)
// One save per game: up to BMF_SAVE_MAX_SIZE bytes the game lays out itself (put a version
// number first). Natively a file <game name>.sav (replaced atomically): in <exe folder>/save on
// Windows and Linux, and where the exe folder is read-only in the app data folder (Android
// internalDataPath, macOS ~/Library/Application Support/<game>, iOS the app's Documents folder);
// on the web the page's localStorage. Saves are only kept in normal runs: with --headless, and in
// replays, nothing is read or written unless --save FILE names a file, so tests and replays never
// depend on what an earlier run left behind. The save is read in init only, so the state after
// init (which replays record) carries it; writing changes nothing in the state.
enum { BMF_SAVE_MAX_SIZE = 64 * 1024 };

// In init only: copies the save into out[0..capacity) and returns its size; 0 when there is none
// (or saves are off in this run); -1 when it is larger than `capacity` (nothing copied). O(size).
i32 bmf_save_read(bmf_ctx* cx, void* out, i32 capacity);

// Replaces the save with data[0..size), 1..BMF_SAVE_MAX_SIZE bytes; from tick or draw (e.g. when a
// run ends). Nothing comes back into the game (no result: a replay never writes, so a result in the
// state would diverge): writes are skipped when saves are off in this run or a replay plays, and a
// failed write (disk, browser quota) is logged; the protocol's `mem` counts all three. O(size); a
// file write natively, so call it on events, not every tick.
void bmf_save_write(bmf_ctx* cx, const void* data, i32 size);

// In init only: today's date in UTC as YYYYMMDD (e.g. 20261201) for daily content; --utc-day
// YYYYMMDD sets it; headless runs without --utc-day get 0, so tests stay the same on every day.
// The value enters the state through init, so replays keep it. O(1).
i32 bmf_utc_day(bmf_ctx* cx);

// ---------------------------------------------------------------- the game
typedef struct bmf_game_desc {
    u32 api_version;            // BMF_API_VERSION
    const char* name;           // 1..63 bytes; the window title
    i32 state_size;             // bytes of the state block, 1..BMF_CORE_MAX_STATE_SIZE
    u64 state_layout_hash;      // hash of the field table: a debug build refuses a wrong value and prints
                                // the right one; a change resets the state on hot reload
    i32 tick_rate;              // Hz, 30..240; 0 = 60 (D-32)
    bmf_memory_desc memory;     // arena sizes in bytes, each 0 (default) or 64 KiB..4 GiB (D-39)
    const bmf_field* fields;  i32 field_count;     // reflection (SPEC §8.4); may be 0, 0
    const bmf_action* actions; i32 action_count;   // input actions (SPEC §10); may be 0, 0
    const char* const* zone_names; i32 zone_name_count;   // names of zones BMF_ZONE_GAME_FIRST + i (0..32); may be 0, 0
    // Called once with the zeroed state block (and again after a hot reload that resets it, or the
    // protocol's `restart`).
    // Deterministic: everything it does must depend only on `seed`.
    void (*init)(bmf_ctx* cx, void* state, u64 seed);
    // One fixed step of dt seconds. Deterministic (D-18, D-37): reads only the state and `in`.
    void (*tick)(bmf_ctx* cx, void* state, const bmf_input* in);
    // Renders the state with the bmf_draw_* functions; must not change it. `alpha` in [0, 1) is how far real time
    // is between the last tick and the next (interpolate prev/current positions with it).
    void (*draw)(bmf_ctx* cx, const void* state, f32 alpha);
    // Optional presentation block (task 2-01): state that only drawing needs (camera, particles,
    // trails, menu animation), kept out of the state block so it is not hashed or recorded.
    // `present` runs after every tick with the new state and that tick's input and updates it
    // deterministically (so replays and shots reproduce it); draw reads it as cx->present. The
    // simulation never reads it: tick has no pointer to it, and native debug builds make it
    // inaccessible during tick (a read crashes there). Zeroed at start and on a reset. Reflected
    // and snapshotted like the state (`get`, `set`, `dump`, `snap`). No pointers inside, like the state.
    i32 present_size;           // bytes, 0..BMF_CORE_MAX_STATE_SIZE; 0 = none (then present must be 0)
    const bmf_field* present_fields; i32 present_field_count;   // its reflection; may be 0, 0
    void (*present)(bmf_ctx* cx, const void* state, void* present, const bmf_input* in);
} bmf_game_desc;

// The one symbol a game exports (D-20). Defined in the game's game.c.
BMF_EXPORT const bmf_game_desc* bmf_game(void);

// ---------------------------------------------------------------- simulation-to-presentation events
// Sounds have a queue (below). Other events for effects (a hit, a kill: particles, a shake) are a
// small list in the state: tick zeroes its count at the start of every tick and appends (kind,
// position; fixed capacity, overflow dropped), and `present` reads it. present runs after every
// tick, so it sees each list once (the last one again after a load, which rebuilds the block).
// Randomness for effects comes from a bmf_rng in the presentation block (seeded when its `inc` is
// 0: the block starts zeroed), never from the state's; draw, which cannot change the block, varies
// elements by bmf_hash of their index.

// Queues a sound to play after the current tick (SPEC §8.3). Presentation only: not part of the
// state, not hashed, never read back by the simulation. `sound` is a sound id (an asset sound or
// one bound with bmf_sfx_bind), `volume` 0..1, `pan` -1 (left) .. 1 (right).
// Only in init and tick. At most BMF_CORE_MAX_SFX_PER_TICK per tick; more are dropped and
// counted. O(1). Allowed in tick (it is meant for tick).
void bmf_sfx_play(bmf_ctx* cx, u32 sound, f32 volume, f32 pan);

// The two buses a game plays on; each has a volume (bmf_sfx_set_bus_volume) under the master.
typedef enum bmf_sfx_bus {
    BMF_SFX_BUS_SFX = 0,     // bmf_sfx_play's bus
    BMF_SFX_BUS_MUSIC = 1,
} bmf_sfx_bus;

// bmf_sfx_play with a playback rate and a bus: `pitch` 0.25..4 (2 = an octave up and half as
// long; by resampling, so one baked note serves a whole scale), `bus` as above. Same rules as
// bmf_sfx_play (init and tick only, presentation only, counted in the per-tick limit). Random
// pitch variation: take it from an RNG of its own in the state, not the gameplay one. O(1).
void bmf_sfx_play_ex(bmf_ctx* cx, u32 sound, f32 volume, f32 pan, f32 pitch, bmf_sfx_bus bus);

// bmf_sfx_play_ex starting `delay` seconds (0..2) after the play would (an arpeggio's later notes,
// an echo), exact to the audio frame and independent of the tick rate; no queue in the state.
// Same rules; counted when called. O(1).
void bmf_sfx_play_delayed(bmf_ctx* cx, u32 sound, f32 volume, f32 pan, f32 pitch, bmf_sfx_bus bus, f32 delay);

// Volume 0..1 of a bus (e.g. from the game's settings), ramped over a few milliseconds and applied
// to sounds already playing too. Presentation only: call it from init, tick or draw; it is kept
// for the whole run (and for a stream opened later), but snapshots, replays and loads do not bring
// it back: set it from the state (e.g. every tick from the saved settings). Default 1. O(1).
void bmf_sfx_set_bus_volume(bmf_sfx_bus bus, f32 volume);

// Procedural sounds (bmf_sfx_desc, presets, bmf_sfx_bind: sounds made in code) are in the
// section "Procedural sounds" (API-audio.md).

// ---------------------------------------------------------------- sprites (SPEC §14.3)
// A sprite is an image drawn by id: a texture asset of the game's pak (assets.h,
// BMF_ASSET_TEX_<NAME>), or a texture the game generates in init (section "Generated textures", ids from
// BMF_TEX_GEN_ID_BASE). Both live in atlas pages with a 1-pixel extruded edge, so bilinear
// filtering never pulls in a neighbour. A render target set this frame is one too (below).

// Draws `sprite` as a textured quad from the draw callback: `center`, full `size` and `rotation`
// (radians, CCW) in the layer's camera space, as bmf_draw_rect; the image's top row is at the
// top of the quad (y up or down). `tint` multiplies the texels (0xFFFFFFFF = unchanged; alpha
// fades). Sprites and shapes in one layer are batched by texture, so their overlap order there
// is not call order: use layers. An id that is no sprite asserts. O(1).
void bmf_draw_sprite(i32 layer, u32 sprite, bmf_v2 center, bmf_v2 size, f32 rotation, bmf_color tint);

// The sprite's size in pixels (its image), e.g. for its aspect ratio; a render target set this
// frame: its `size`; (0, 0) when `sprite` is no sprite. O(1).
bmf_v2 bmf_sprite_size(u32 sprite);

// Render targets: bmf_draw_target sends a range of layers into an image of its own instead of
// the view, drawn before the view; bmf_draw_sprite with the target's id then draws that picture
// on another layer (premultiplied: tint alpha fades it as one picture, e.g. a crossfade of a
// whole scene). Redrawn in every frame that sets it; nothing is kept between frames.
enum {
    BMF_DRAW_TARGET_ID_BASE = 0x00030000,   // target sprite ids: BASE .. BASE + BMF_DRAW_MAX_TARGETS - 1
    BMF_DRAW_MAX_TARGETS = 4,
    BMF_DRAW_TARGET_MAX_SIZE = 4096,        // pixels per side
};

// From draw, before anything is drawn or a camera pushed on those layers, once per target per
// frame: layers first..last draw into `target`, cleared to `clear` (0 = transparent), not into the
// view. `size` (logical pixels, as cx->view_size; the image is size x the DPI scale pixels, at most
// BMF_DRAW_TARGET_MAX_SIZE) is those layers' view: cameras and clips are relative to the target.
// Ranges of targets must not overlap; their layers cannot draw a target, and a target is a sprite
// only in a frame that set it (both assert). Costs a render pass. O(shapes drawn so far).
void bmf_draw_target(u32 target, i32 first_layer, i32 last_layer, bmf_v2 size, bmf_color clear);

// ================================================================================================
// Procedural sounds (SPEC §14.2)
// ================================================================================================
// A sound can be data instead of a .wav: a bmf_sfx_desc in physical units (seconds, Hz, octaves,
// semitones). bmf_sfx_bind bakes it once, in init, into 16-bit mono 48 kHz samples and binds them
// to a sound id, which bmf_sfx_play then plays like an asset sound. Start from a preset and change
// fields:
//   bmf_sfx_desc coin = bmf_sfx_preset(BMF_SFX_PRESET_COIN);
//   coin.frequency *= 1.5f;
//   bmf_sfx_bind(cx, GAME_SOUND_COIN, &coin);       // in init; GAME_SOUND_COIN >= BMF_ASSET_COUNT
//   bmf_sfx_play(cx, GAME_SOUND_COIN, 1.0f, 0.0f);   // in tick
// Each output frame: pitch (frequency, slide, jump, vibrato; restarted every `repeat`) ->
// oscillator (4x oversampled) -> resonant low-pass -> high-pass -> band-pass -> envelope * gain -> clamp.
// Baking is deterministic (the same desc gives the same samples on every target), but sound is
// presentation: none of it is in the state.

typedef enum bmf_sfx_wave {
    BMF_SFX_WAVE_SQUARE = 0,     // +1 for `duty` of each cycle, -1 for the rest
    BMF_SFX_WAVE_SAW = 1,        // rising ramp -1..1
    BMF_SFX_WAVE_SINE = 2,
    BMF_SFX_WAVE_TRIANGLE = 3,
    BMF_SFX_WAVE_NOISE = 4,      // a new random value every half cycle: `frequency` sets the color
    BMF_SFX_WAVE_COUNT = 5,
} bmf_sfx_wave;

// Every field is checked by bmf_sfx_bind (BMF_ASSERT with the field name). 0 turns optional
// effects off, so a zero-filled desc plus wave, gain, frequency and an envelope is a plain tone.
typedef struct bmf_sfx_desc {
    bmf_sfx_wave wave;
    f32 gain;                // peak level 0..1
    // Envelope, seconds (each 0..5): level 0 -> 1 (attack) -> sustain_level (decay), held
    // (sustain), -> 0 (release, reaching 0 on the last frame). The sound lasts their sum (> 0).
    f32 attack;
    f32 decay;
    f32 sustain_level;       // 0..1
    f32 sustain;
    f32 release;
    // Pitch. The frequency at time t (seconds since the start or the last repeat) is
    // frequency * 2^(slide t + delta_slide t^2 / 2 + jump / 12 once t >= jump_time
    //               + vibrato_depth / 12 * sin(2 pi vibrato_rate t_total)), clamped to 20..20000 Hz.
    f32 frequency;           // Hz, 20..20000
    f32 slide;               // octaves per second (negative falls), -50..50
    f32 delta_slide;         // octaves per second^2, -500..500
    f32 jump;                // semitones, -48..48 (0 = off): one step, like a two-note arpeggio
    f32 jump_time;           // seconds, 0..5
    f32 vibrato_depth;       // semitones peak, 0..12
    f32 vibrato_rate;        // Hz, 0..100
    // Square duty (fraction of the cycle at +1), clamped to 0.01..0.99 as it sweeps.
    f32 duty;                // 0..1 (0 means 0.5)
    f32 duty_sweep;          // per second, -10..10
    // Filters. Cutoffs sweep as cutoff * 2^(sweep t_total), clamped to 20..20000 Hz.
    f32 lowpass;             // Hz (0 = off), 0..20000
    f32 lowpass_sweep;       // octaves per second, -50..50
    f32 lowpass_resonance;   // 0..0.95 (peak at the cutoff)
    f32 highpass;            // Hz (0 = off), 0..20000
    f32 highpass_sweep;      // octaves per second, -50..50
    // Repeat: every `repeat` seconds the pitch (slide, jump) and the duty restart; the envelope,
    // vibrato, filters and the oscillator phase do not (no click at the restart). 0 = off; else 0.01..5.
    f32 repeat;
    u32 seed;                // noise sequence (any value)
    // Envelope curves (task B-05): 0 = a straight stage (as before). Else the stage bends
    // exponentially by `curve` halvings: at fraction u of its length it has made
    // (1 - 2^(-curve u)) / (1 - 2^(-curve)) of its change, so curve > 0 changes fast first (a
    // struck or plucked decay: release_curve 13.3 is an exponential ramp down to 0.0001, -80 dB)
    // and curve < 0 changes late (a swell). It still ends exactly at its target. -20..20 each.
    f32 attack_curve;
    f32 decay_curve;
    f32 release_curve;
    // Band-pass (task B-05), after the high-pass: a resonant band around `bandpass` Hz (0 = off),
    // swept like the other cutoffs, unity gain at its center (as WebAudio's "bandpass").
    f32 bandpass;            // Hz (0 = off), 0..20000
    f32 bandpass_sweep;      // octaves per second, -50..50
    f32 bandpass_q;          // 0 means 1; else 1..20: center / band width (higher is narrower)
} bmf_sfx_desc;

typedef enum bmf_sfx_preset_id {
    BMF_SFX_PRESET_JUMP = 0,
    BMF_SFX_PRESET_COIN = 1,
    BMF_SFX_PRESET_HIT = 2,
    BMF_SFX_PRESET_EXPLOSION = 3,
    BMF_SFX_PRESET_POWER_UP = 4,
    BMF_SFX_PRESET_BLIP = 5,
    BMF_SFX_PRESET_LASER = 6,
    BMF_SFX_PRESET_BOUNCE = 7,
    BMF_SFX_PRESET_COUNT = 8,
} bmf_sfx_preset_id;

// A starting point for a common game sound (the protocol's `audio preset NAME` prints its fields).
// Asserts a valid id. O(1).
bmf_sfx_desc bmf_sfx_preset(bmf_sfx_preset_id id);
// Lowercase name of the preset ("jump", "power_up", ...). Asserts a valid id. O(1).
const char* bmf_sfx_preset_name(bmf_sfx_preset_id id);

enum { BMF_SFX_MAX_SOUNDS = 1024 };   // sound ids are 0..1023 (asset sounds and bound ones)

// Bakes `desc` into mono 16-bit 48 kHz samples on cx->level and binds them to sound id `sound`, so
// bmf_sfx_play(cx, sound, ...) plays them. `sound` is 1..BMF_SFX_MAX_SOUNDS-1 and must not be an
// asset sound id: use ids from BMF_ASSET_COUNT up (assets.h; any id >= 1 without assets). Binding an
// id that already holds a bound sound replaces it. Every desc field is checked (BMF_ASSERT naming
// it, ranges above); an asset id asserts, and a game.pak whose sound ids include a bound id fails
// to load (pak_invalid). Only in init (load time): the samples live on cx->level, so a game that
// resets that arena must bind again (a reset reload runs init, which does). Returns the frame
// count (the envelope's length * 48000). O(frames): about 3.3 ms per second of sound (release).
i32 bmf_sfx_bind(bmf_ctx* cx, u32 sound, const bmf_sfx_desc* desc);

// ================================================================================================
// Generated textures (SPEC §14.3)
// ================================================================================================
// Textures can be made in code, in init (load time): paint an image on an arena with noise,
// gradients and shapes, each composited over what is there (an opaque operation replaces), clip it
// to a shape (bmf_tex_gen_clip), then add it under an id; draw it with bmf_draw_sprite from the first frame on. The engine packs the
// images into atlas pages after init. Deterministic (same calls, same pixels on every target),
// but presentation only: never part of the state. Every function here is for init only, except
// bmf_tex_gen_noise_sample (any phase, allowed in tick).
//   bmf_tex_image star = bmf_tex_gen_image(cx->frame, 64, 64, 0);
//   bmf_tex_shape_desc shape = { .kind = BMF_TEX_SHAPE_STAR, .center = { 32, 32 }, .radius = 30,
//                                .inner_radius = 12, .points = 5, .fill = 0xFFD040FFu };
//   bmf_tex_gen_shape(&star, &shape);
//   bmf_tex_gen_atlas_add(GAME_TEX_STAR, &star);       // in init; GAME_TEX_STAR = BMF_TEX_GEN_ID_BASE + 0
//   bmf_draw_sprite(1, GAME_TEX_STAR, pos, bmf_v2_make(1, 1), 0, 0xFFFFFFFFu);   // in draw

// Generated sprite ids and the image limits.
enum {
    BMF_TEX_GEN_ID_BASE = 0x00020000,   // generated sprite ids: BASE .. BASE + MAX_TEXTURES - 1 (never asset ids)
    BMF_TEX_GEN_MAX_TEXTURES = 1024,
    BMF_TEX_GEN_MAX_SIZE = 4096,        // image width or height
};

// An RGBA8 image, straight (not premultiplied) alpha, 4 bytes per pixel, rows top to bottom.
typedef struct bmf_tex_image {
    u8* pixels;
    i32 width, height;
} bmf_tex_image;

// A width x height image (each 1..BMF_TEX_GEN_MAX_SIZE) on `arena`, every pixel `fill`
// (0 = transparent). O(width * height).
bmf_tex_image bmf_tex_gen_image(bmf_arena* arena, i32 width, i32 height, bmf_color fill);

// ---------------------------------------------------------------- noise
typedef enum bmf_tex_noise_kind {
    BMF_TEX_NOISE_VALUE = 0,      // random values at lattice points, smoothly interpolated (blocky)
    BMF_TEX_NOISE_GRADIENT = 1,   // random gradients at lattice points (Perlin-style, smoother)
    BMF_TEX_NOISE_KIND_COUNT = 2,
} bmf_tex_noise_kind;

// One octave of noise at (x, y) in lattice cells, 0..1 (value noise covers it; gradient noise
// stays near 0.5 and rarely leaves 0.15..0.85). `period_x`, `period_y` > 0 repeat the lattice
// every that many cells (tileable); 0 does not repeat. Deterministic, allowed in tick. O(1).
f32 bmf_tex_gen_noise_sample(bmf_tex_noise_kind kind, u64 seed, f32 x, f32 y, i32 period_x, i32 period_y);

typedef struct bmf_tex_noise_desc {
    bmf_tex_noise_kind kind;
    u64 seed;
    f32 frequency;     // lattice cells across the image width (and height, scaled by its aspect), 0.5..1024
    i32 octaves;       // 1..12: fBm sum of octaves, each at `lacunarity` x the frequency and `gain` x the amplitude
    f32 lacunarity;    // 1..4 (0 means 2)
    f32 gain;          // 0..1 (0 means 0.5)
    b32 tile;          // repeat seamlessly across the image edges: frequency (per axis) and lacunarity must be whole numbers
    bmf_color low;     // color at noise 0
    bmf_color high;    // color at noise 1 (the fBm sum is normalized to 0..1 by its total amplitude)
} bmf_tex_noise_desc;

// Paints fBm noise over the whole image, mapped from `low` to `high` (per channel, alpha too),
// composited over the pixels. O(width * height * octaves).
void bmf_tex_gen_noise(bmf_tex_image* image, const bmf_tex_noise_desc* desc);

// ---------------------------------------------------------------- gradients
typedef enum bmf_tex_gradient_kind {
    BMF_TEX_GRADIENT_LINEAR = 0,   // color by the position along from -> to (clamped beyond the ends)
    BMF_TEX_GRADIENT_RADIAL = 1,   // color by the distance from `from`, reaching `to_color` at |to - from|
    BMF_TEX_GRADIENT_KIND_COUNT = 2,
} bmf_tex_gradient_kind;

// A color at `position` (0 at `from`, 1 at the gradient's end) of a multi-stop gradient.
typedef struct bmf_tex_gradient_stop {
    f32 position;          // 0..1, not below the previous stop's (equal positions: a hard edge)
    bmf_color color;
} bmf_tex_gradient_stop;

typedef struct bmf_tex_gradient_desc {
    bmf_tex_gradient_kind kind;
    bmf_v2 from, to;       // pixels (0,0 = the image's top-left corner); from != to
    bmf_color from_color, to_color;
    f32 falloff;           // 0..16, 0 means 1 (linear). The color at position t (0 at `from`, 1 at the
                           // end) is lerp(from_color, to_color, 1 - (1 - t)^falloff): above 1 it
                           // leaves from_color sooner (a radial glow with a small bright core and a
                           // long soft tail, e.g. 1.5), below 1 later (a wide core with a sharp edge)
    // Multi-stop (task B-04): with stop_count >= 2 the color at t (after falloff) is the lerp of
    // the two stops around it (the first stop's color before it, the last's after it) and
    // from_color/to_color are not used; 0 = the two colors above. The stops are read during the call.
    const bmf_tex_gradient_stop* stops;
    i32 stop_count;        // 0, or 2..BMF_TEX_GRADIENT_MAX_STOPS
} bmf_tex_gradient_desc;
enum { BMF_TEX_GRADIENT_MAX_STOPS = 32 };

// Paints the gradient over the whole image (sampled at pixel centers), composited over the
// pixels. O(width * height).
void bmf_tex_gen_gradient(bmf_tex_image* image, const bmf_tex_gradient_desc* desc);

// ---------------------------------------------------------------- shapes
typedef enum bmf_tex_shape_kind {
    BMF_TEX_SHAPE_CIRCLE = 0,    // `radius`
    BMF_TEX_SHAPE_RECT = 1,      // `size` (full width, height), `corner` radius, `rotation`
    BMF_TEX_SHAPE_STAR = 2,      // `points` tips at `radius`, notches at `inner_radius`, `rotation`
    BMF_TEX_SHAPE_POLYGON = 3,   // regular, `points` sides, corners at `radius`, `rotation`
    BMF_TEX_SHAPE_KIND_COUNT = 4,
} bmf_tex_shape_kind;

// Every length is in pixels. A star's first tip and a polygon's first corner point up (-y) when
// `rotation` is 0; positive rotation turns clockwise on screen (y down).
typedef struct bmf_tex_shape_desc {
    bmf_tex_shape_kind kind;
    bmf_v2 center;          // pixels (0,0 = the image's top-left corner)
    f32 radius;             // CIRCLE, STAR, POLYGON: > 0
    f32 inner_radius;       // STAR: 0 < inner_radius < radius
    i32 points;             // STAR: 2..32 tips; POLYGON: 3..64 sides
    bmf_v2 size;            // RECT: full size, each > 0
    f32 corner;             // RECT: 0..half the shorter side (larger is clamped)
    f32 rotation;           // radians, RECT, STAR, POLYGON
    bmf_color fill;         // inside the outline (0 = none)
    bmf_color outline;      // a band `outline_width` wide just inside the edge
    f32 outline_width;      // 0 = no outline, else > 0
    f32 softness;           // extra edge blur in pixels, 0..64 (0 = a 1-pixel anti-aliased edge, as draw2d)
} bmf_tex_shape_desc;

// Rasterizes the shape from its signed distance at each pixel center (coverage
// clamp(0.5 - d / (1 + softness), 0, 1), as draw2d's shapes), composited over the pixels. Only
// pixels near the shape are touched. O(covered pixels * points).
void bmf_tex_gen_shape(bmf_tex_image* image, const bmf_tex_shape_desc* desc);

// Clips the image to the shape (a mask): every pixel's alpha becomes min(alpha, the shape's
// coverage as bmf_tex_gen_shape would paint it), colors kept; `fill`, `outline` and
// `outline_width` are not used, `softness` softens the cut. E.g. a gradient-filled disc: paint the
// gradient over the image, then clip it to a circle; a band clipped to a ball: paint both, clip to
// the ball's circle. O(width * height * points).
void bmf_tex_gen_clip(bmf_tex_image* image, const bmf_tex_shape_desc* desc);

// Only in init. Copies `image` into the atlas as sprite `id` (BMF_TEX_GEN_ID_BASE .. + MAX_TEXTURES - 1, not used
// yet in this batch). Bottom-left skyline placement in the first page with room, in call order,
// so the same calls give the same atlas. Returns 0 when it cannot be placed (larger than a page
// with its border, or every atlas page full); the atlas is unchanged then.
// O(pages * segments^2 + width * height).
b32 bmf_tex_gen_atlas_add(u32 id, const bmf_tex_image* image);


#endif // BMF_H
