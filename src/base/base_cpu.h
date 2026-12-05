// base_cpu.h: CPU feature detection for the runtime dispatch of hot kernels (task 2-50, SPEC
// D-09: the x64 baseline is x86-64-v2; AVX2 only through runtime dispatch for kernels a profile
// shows hot). Engine side only: games never see it (bmf.h has no SIMD-width API).
//
// The rule for a dispatched kernel (D-37 rule 7): its AVX2 path gives exactly the bits of its
// baseline path, for every input. The baseline path stays, and is the only path on wasm and
// whenever bmf_cpu.avx2 is 0. A kernel is written as
//     if (bmf_cpu.avx2) count = kernel_avx2(...); else { the baseline code }
// with the AVX2 twin in a `BMF_TARGET_AVX2` function under `#if BMF_ARCH_X64`, intrinsics from the
// compiler's own <immintrin.h> (R1), no FMA (D-37 rule 9; -ffp-contract=off covers the
// target("avx2") functions too). Tests call both paths on the same inputs.
//
// Dispatched kernels (each with its measured gain in PLAN.md, task 2-50): the physics broadphase
// pair pass (phys_broad.c: phys_broad_cell_pairs, the pairs of each grid cell's run) and the
// draw2d flush's gather (draw2d.c: draw2d_gather, instances copied in sorted order). Measured and
// dropped: the radix sort (no AVX2 gain: its scatter does not vectorize), instance building (one
// instance per bmf_draw_* call: nothing 8 wide).
#ifndef BMF_BASE_CPU_H
#define BMF_BASE_CPU_H

#include "../bmf.h"

#if BMF_ARCH_X64
#include <immintrin.h>
#define BMF_TARGET_AVX2 __attribute__((target("avx2")))
#endif

typedef struct bmf_cpu_features {
    b32 avx2;                // AVX2 kernels run: the CPU has AVX2, the OS saves YMM state, not forced off
    b32 avx2_supported;      // what the CPU and OS offer, whatever was forced (reports)
    b32 forced_baseline;     // bmf_cpu_init(1): --simd baseline
} bmf_cpu_features;

// The process-wide choice. Zero (every kernel on its baseline path) until bmf_cpu_init; read-only
// afterwards, so any thread may read it.
extern bmf_cpu_features bmf_cpu;

// The decision from the raw CPUID / XGETBV values (pure, so tests can feed it any CPU):
// max_leaf = CPUID.0:EAX, leaf1_ecx = CPUID.1:ECX, leaf7_ebx = CPUID.(7,0):EBX (0 when max_leaf < 7),
// xcr0 = XGETBV(0) (only meaningful when leaf1_ecx has OSXSAVE). AVX2 is usable when
// CPUID.1:ECX has OSXSAVE (bit 27) and AVX (bit 28), XCR0 has the XMM and YMM state bits (1, 2: the
// OS saves the upper halves on a context switch), max_leaf >= 7 and CPUID.(7,0):EBX has AVX2
// (bit 5). O(1).
b32 bmf_cpu_avx2_usable(u32 max_leaf, u32 leaf1_ecx, u32 leaf7_ebx, u64 xcr0);

// Reads CPUID (and XGETBV only when the OS enabled it: XGETBV faults otherwise) and sets bmf_cpu.
// force_baseline 1 keeps every kernel on its baseline path (--simd baseline). Call once at
// startup, before any worker thread starts (bmf_core_run, the test runner). On non-x64 targets
// bmf_cpu stays all zero apart from forced_baseline. O(1).
void bmf_cpu_init(b32 force_baseline);

// "avx2" or "baseline": the path the dispatched kernels take now (the start line's "simd").
const char* bmf_cpu_path_name(void);

#endif // BMF_BASE_CPU_H
