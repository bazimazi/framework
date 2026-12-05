// base_cpu.c: CPU feature detection for kernel dispatch (task 2-50). Contract in base_cpu.h.
// CPUID and XGETBV are instructions, not OS calls: this stays in the base layer.

bmf_cpu_features bmf_cpu;

b32 bmf_cpu_avx2_usable(u32 max_leaf, u32 leaf1_ecx, u32 leaf7_ebx, u64 xcr0) {
    b32 osxsave = (leaf1_ecx >> 27) & 1u;   // the OS enabled XSAVE: XGETBV may run
    b32 avx = (leaf1_ecx >> 28) & 1u;
    if (!osxsave || !avx) return 0;
    if ((xcr0 & 6u) != 6u) return 0;        // XMM (bit 1) and YMM (bit 2) state saved by the OS
    if (max_leaf < 7) return 0;
    return (leaf7_ebx >> 5) & 1u;           // AVX2
}

void bmf_cpu_init(b32 force_baseline) {
    bmf_memset(&bmf_cpu, 0, sizeof bmf_cpu);
    bmf_cpu.forced_baseline = force_baseline ? 1 : 0;
#if BMF_ARCH_X64
    u32 max_leaf, b, c, d;
    __asm__ volatile("cpuid" : "=a"(max_leaf), "=b"(b), "=c"(c), "=d"(d) : "a"(0u), "c"(0u));
    u32 leaf1_ecx = 0, leaf7_ebx = 0;
    u64 xcr0 = 0;
    if (max_leaf >= 1) {
        u32 a;
        __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(leaf1_ecx), "=d"(d) : "a"(1u), "c"(0u));
    }
    if (max_leaf >= 7) {
        u32 a;
        __asm__ volatile("cpuid" : "=a"(a), "=b"(leaf7_ebx), "=c"(c), "=d"(d) : "a"(7u), "c"(0u));
    }
    if ((leaf1_ecx >> 27) & 1u) {   // OSXSAVE: XGETBV exists and is enabled (it faults otherwise)
        u32 low, high;
        __asm__ volatile("xgetbv" : "=a"(low), "=d"(high) : "c"(0u));
        xcr0 = (u64)high << 32 | low;
    }
    bmf_cpu.avx2_supported = bmf_cpu_avx2_usable(max_leaf, leaf1_ecx, leaf7_ebx, xcr0);
    bmf_cpu.avx2 = bmf_cpu.avx2_supported && !force_baseline;
#endif
}

const char* bmf_cpu_path_name(void) { return bmf_cpu.avx2 ? "avx2" : "baseline"; }
