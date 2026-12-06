// Spike 3-20 (throwaway): a CRT-free dynamic ELF started by the system loader at our own _start.
// No libc headers, no libc code: libc is used only through dlopen/dlsym/dlerror/pthread_* stubs.
// Usage: spike <test> [--fini] ; tests: min info sys thread vk x11 wl ud2 trap segv overflow reload all
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef signed int i32;
typedef signed long long i64;
typedef unsigned long size_t;

#define HIDDEN __attribute__((visibility("hidden")))

// ---- mem functions (clang emits calls to these); hidden so they never interpose glibc's ----
HIDDEN __attribute__((no_builtin)) void* memcpy(void* dst, const void* src, size_t n) {
    void* d = dst;
    __asm__ volatile("rep movsb" : "+D"(d), "+S"(src), "+c"(n) : : "memory");
    return dst;
}
HIDDEN __attribute__((no_builtin)) void* memset(void* dst, int c, size_t n) {
    void* d = dst;
    __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory");
    return dst;
}

// ---- raw syscalls ----
static inline i64 sys1(i64 n, i64 a) {
    i64 r;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a) : "rcx", "r11", "memory");
    return r;
}
static inline i64 sys2(i64 n, i64 a, i64 b) {
    i64 r;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b) : "rcx", "r11", "memory");
    return r;
}
static inline i64 sys3(i64 n, i64 a, i64 b, i64 c) {
    i64 r;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c) : "rcx", "r11", "memory");
    return r;
}
static inline i64 sys4(i64 n, i64 a, i64 b, i64 c, i64 d) {
    i64 r;
    register i64 r10 __asm__("r10") = d;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10) : "rcx", "r11", "memory");
    return r;
}
static inline i64 sys6(i64 n, i64 a, i64 b, i64 c, i64 d, i64 e, i64 f) {
    i64 r;
    register i64 r10 __asm__("r10") = d;
    register i64 r8 __asm__("r8") = e;
    register i64 r9 __asm__("r9") = f;
    __asm__ volatile("syscall" : "=a"(r) : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9) : "rcx", "r11", "memory");
    return r;
}
enum {
    SYS_write = 1, SYS_mmap = 9, SYS_mprotect = 10, SYS_munmap = 11, SYS_rt_sigaction = 13,
    SYS_madvise = 28, SYS_getpid = 39, SYS_sigaltstack = 131, SYS_gettid = 186, SYS_futex = 202,
    SYS_clock_gettime = 228, SYS_exit_group = 231, SYS_readlink = 89,
};
__attribute__((noreturn)) static void exit_group(i32 code) {
    sys1(SYS_exit_group, code);
    __builtin_unreachable();
}

// ---- output (one buffered line writer, flushed with write(2)) ----
static char out_buf[4096];
static i32 out_len;
static void out_flush(void) {
    i32 done = 0;
    while (done < out_len) {
        i64 r = sys3(SYS_write, 1, (i64)(out_buf + done), out_len - done);
        if (r <= 0) break;
        done += (i32)r;
    }
    out_len = 0;
}
static void out_char(char c) {
    if (out_len == (i32)sizeof out_buf) out_flush();
    out_buf[out_len++] = c;
}
static void out_str(const char* s) {
    if (!s) s = "(null)";
    while (*s) out_char(*s++);
}
static void out_u64(u64 v) {
    char t[24];
    i32 n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (n) out_char(t[--n]);
}
static void out_i64(i64 v) {
    if (v < 0) { out_char('-'); out_u64((u64)0 - (u64)v); } else out_u64((u64)v);
}
static void out_hex(u64 v) {
    out_str("0x");
    for (i32 shift = 60; shift >= 0; shift -= 4) {
        u32 d = (u32)(v >> shift) & 15u;
        if (d || shift == 0 || v >> shift) out_char("0123456789abcdef"[d]);
    }
}
// value / 100 with two decimals
static void out_centi(u64 v) {
    out_u64(v / 100);
    out_char('.');
    out_char((char)('0' + (v / 10) % 10));
    out_char((char)('0' + v % 10));
}
static void out_line(const char* s) { out_str(s); out_char('\n'); out_flush(); }
static i32 str_eq(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

// ---- process start data ----
static i32 g_argc;
static char** g_argv;
static char** g_envp;
static u64* g_auxv;
__attribute__((unused)) static void (*g_rtld_fini)(void);
static i32 g_use_fini;

static u64 aux_get(u64 type) {
    for (u64* a = g_auxv; a[0]; a += 2) if (a[0] == type) return a[1];
    return 0;
}

// ---- libc (stubs at link time; glibc at run time) ----
extern void* dlopen(const char* file, i32 mode);
extern void* dlsym(void* handle, const char* name);
extern char* dlerror(void);
typedef struct { _Alignas(8) u8 bytes[64]; } pthread_attr;   // glibc x86_64: 56 bytes
extern i32 pthread_create(u64* thread, const pthread_attr* attr, void* (*start)(void*), void* arg);
extern i32 pthread_join(u64 thread, void** result);
extern i32 pthread_attr_init(pthread_attr* attr);
extern i32 pthread_attr_setstacksize(pthread_attr* attr, size_t size);
extern i32 pthread_attr_destroy(pthread_attr* attr);
#define RTLD_NOW 2
#define RTLD_LOCAL 0
#define RTLD_DEFAULT ((void*)0)

// ---- time: vDSO (own ELF symbol lookup) and syscall ----
typedef struct { i64 sec, nsec; } timespec;
typedef i32 (*clock_gettime_fn)(i32 clock, timespec* ts);
static clock_gettime_fn g_vdso_clock_gettime;

typedef struct { u8 ident[16]; u16 type, machine; u32 version; u64 entry, phoff, shoff; u32 flags; u16 ehsize, phentsize, phnum, shentsize, shnum, shstrndx; } elf_ehdr;
typedef struct { u32 type, flags; u64 offset, vaddr, paddr, filesz, memsz, align; } elf_phdr;
typedef struct { i64 tag; u64 val; } elf_dyn;
typedef struct { u32 name; u8 info, other; u16 shndx; u64 value, size; } elf_sym;
typedef struct { u16 version, flags, ndx, cnt; u32 hash, aux, next; } elf_verdef;
typedef struct { u32 name, next; } elf_verdaux;

// Finds name@version in the vDSO image at base (AT_SYSINFO_EHDR). Linear scan: the vDSO has ~10 symbols.
static void* vdso_lookup(u64 base, const char* name, const char* version) {
    const elf_ehdr* eh = (const elf_ehdr*)base;
    const elf_phdr* ph = (const elf_phdr*)(base + eh->phoff);
    u64 load_bias = 0, dyn_vaddr = 0;
    i32 have_load = 0;
    for (i32 i = 0; i < eh->phnum; i++) {
        if (ph[i].type == 1 && !have_load) { load_bias = base + ph[i].offset - ph[i].vaddr; have_load = 1; }
        if (ph[i].type == 2) dyn_vaddr = ph[i].vaddr;
    }
    if (!have_load || !dyn_vaddr) return 0;
    const u32* hash = 0;
    const u32* gnu_hash = 0;
    const elf_sym* symtab = 0;
    const char* strtab = 0;
    const u16* versym = 0;
    const elf_verdef* verdef = 0;
    for (const elf_dyn* d = (const elf_dyn*)(load_bias + dyn_vaddr); d->tag; d++) {
        u64 p = load_bias + d->val;
        if (d->tag == 4) hash = (const u32*)p;
        else if (d->tag == 0x6ffffef5) gnu_hash = (const u32*)p;
        else if (d->tag == 5) strtab = (const char*)p;
        else if (d->tag == 6) symtab = (const elf_sym*)p;
        else if (d->tag == 0x6ffffff0) versym = (const u16*)p;
        else if (d->tag == 0x6ffffffc) verdef = (const elf_verdef*)p;
    }
    if (!symtab || !strtab) return 0;
    u32 count = 0;
    if (hash) count = hash[1];   // nchain = number of symbols
    else if (gnu_hash) {         // highest bucket entry, then walk its chain to the end bit
        u32 nbuckets = gnu_hash[0], symoffset = gnu_hash[1], bloom_size = gnu_hash[2];
        const u32* buckets = gnu_hash + 4 + bloom_size * 2;
        const u32* chain = buckets + nbuckets;
        for (u32 b = 0; b < nbuckets; b++) if (buckets[b] > count) count = buckets[b];
        if (count) { while (!(chain[count - symoffset] & 1)) count++; count++; }
    }
    for (u32 i = 1; i < count; i++) {
        const elf_sym* s = &symtab[i];
        u8 bind = s->info >> 4, type = s->info & 15;
        if (type != 2 || (bind != 1 && bind != 2) || s->shndx == 0) continue;   // FUNC, GLOBAL/WEAK, defined
        if (!str_eq(strtab + s->name, name)) continue;
        if (versym && verdef) {
            u16 ndx = versym[i] & 0x7fff;
            const elf_verdef* v = verdef;
            i32 ok = 0;
            for (;;) {
                if (v->ndx == ndx && !(v->flags & 1)) {
                    const elf_verdaux* aux = (const elf_verdaux*)((const u8*)v + v->aux);
                    ok = str_eq(strtab + aux->name, version);
                    break;
                }
                if (!v->next) break;
                v = (const elf_verdef*)((const u8*)v + v->next);
            }
            if (!ok) continue;
        }
        return (void*)(load_bias + s->value);
    }
    return 0;
}
static u64 now_ns(void) {
    timespec ts;
    if (g_vdso_clock_gettime) g_vdso_clock_gettime(1, &ts);
    else sys2(SYS_clock_gettime, 1, (i64)&ts);
    return (u64)ts.sec * 1000000000ull + (u64)ts.nsec;
}

static u32 mxcsr_get(void) { u32 v; __asm__ volatile("stmxcsr %0" : "=m"(v)); return v; }
static void mxcsr_set(u32 v) { __asm__ volatile("ldmxcsr %0" : : "m"(v)); }

// ---- test: info ----
static void test_info(void) {
    out_str("argc "); out_i64(g_argc); out_char('\n');
    for (i32 i = 0; i < g_argc; i++) { out_str("argv["); out_i64(i); out_str("] "); out_str(g_argv[i]); out_char('\n'); }
    i32 env_count = 0;
    for (char** e = g_envp; *e; e++) env_count++;
    out_str("envp count "); out_i64(env_count); out_char('\n');
    i32 aux_count = 0;
    for (u64* a = g_auxv; a[0]; a += 2) aux_count++;
    out_str("auxv count "); out_i64(aux_count);
    out_str(" AT_PHDR "); out_hex(aux_get(3)); out_str(" AT_PAGESZ "); out_u64(aux_get(6));
    out_str(" AT_ENTRY "); out_hex(aux_get(9)); out_str(" AT_SECURE "); out_u64(aux_get(23));
    out_str(" AT_RANDOM "); out_hex(aux_get(25)); out_str(" AT_SYSINFO_EHDR "); out_hex(aux_get(33));
    out_str(" AT_MINSIGSTKSZ "); out_u64(aux_get(51)); out_char('\n');
    // glibc's own view, set by ld.so/libc init although __libc_start_main never ran
    char*** libc_environ = (char***)dlsym(RTLD_DEFAULT, "environ");
    out_str("glibc environ == our envp: "); out_str(libc_environ && *libc_environ == g_envp ? "yes" : "NO"); out_char('\n');
    i32* (*errno_location)(void) = (i32 * (*)(void)) dlsym(RTLD_DEFAULT, "__errno_location");
    out_str("main thread __errno_location "); out_hex((u64)errno_location()); out_char('\n');
    u64 fs_base;
    __asm__ volatile("mov %%fs:0, %0" : "=r"(fs_base));   // glibc's TCB self pointer (set up by ld.so)
    out_str("main thread fs:0 (TCB self) "); out_hex(fs_base); out_char('\n');
    out_str("main thread MXCSR at _start "); out_hex(mxcsr_get()); out_char('\n');
    out_flush();
}

// ---- test: sys (write, mmap, futex below, clock) ----
static void test_sys(void) {
    // mmap reserve 1 GiB PROT_NONE, commit 64 KiB, touch, decommit
    i64 base = sys6(SYS_mmap, 0, 1ll << 30, 0 /*PROT_NONE*/, 0x22 /*PRIVATE|ANON*/ | 0x4000 /*NORESERVE*/, -1, 0);
    out_str("mmap reserve 1 GiB: "); out_hex((u64)base); out_char('\n');
    i64 r = sys3(SYS_mprotect, base, 65536, 3);
    u8* p = (u8*)base;
    for (i32 i = 0; i < 65536; i += 4096) p[i] = 0xAB;
    u8 before = p[4096];
    out_str("mprotect commit 64 KiB: "); out_i64(r); out_str(", wrote 16 pages, page 1 reads "); out_u64(before); out_char(10);
    r = sys3(SYS_madvise, base, 65536, 4 /*MADV_DONTNEED*/);
    out_str("madvise DONTNEED: "); out_i64(r); out_str(", page 1 reads back "); out_u64(p[4096]); out_str(" (zero-filled)\n");
    sys2(SYS_munmap, base, 1ll << 30);
    // clock: vDSO vs syscall
    timespec ts;
    u64 t0 = now_ns();
    const i32 vdso_calls = 10000000;
    for (i32 i = 0; i < vdso_calls; i++) g_vdso_clock_gettime(1, &ts);
    u64 t1 = now_ns();
    const i32 sys_calls = 1000000;
    for (i32 i = 0; i < sys_calls; i++) sys2(SYS_clock_gettime, 1, (i64)&ts);
    u64 t2 = now_ns();
    out_str("clock_gettime(MONOTONIC) vDSO ns/call "); out_centi((t1 - t0) * 100 / (u64)vdso_calls);
    out_str(" | syscall ns/call "); out_centi((t2 - t1) * 100 / (u64)sys_calls); out_char('\n');
    timespec a, b;
    g_vdso_clock_gettime(0, &a);
    sys2(SYS_clock_gettime, 0, (i64)&b);
    out_str("CLOCK_REALTIME vDSO sec "); out_i64(a.sec); out_str(" syscall sec "); out_i64(b.sec); out_char('\n');
    out_flush();
}

// ---- test: thread (pthread_create, glibc TLS, MXCSR, futex) ----
static i32 g_futex_word;
static i32 g_pingpong;
static void futex_wait(i32* addr, i32 value) { sys4(SYS_futex, (i64)addr, 0 | 128 /*WAIT_PRIVATE*/, value, 0); }
static void futex_wake(i32* addr) { sys4(SYS_futex, (i64)addr, 1 | 128 /*WAKE_PRIVATE*/, 0x7fffffff, 0); }
static void test_vk(const char* where);

typedef struct { u32 mxcsr_inherited, mxcsr_after; u64 errno_location; u64 fs_self; char* dlerror_text; i64 tid; } thread_report;
static thread_report g_report;
static i32 g_thread_runs_vk;

static void* thread_main(void* arg) {
    (void)arg;
    g_report.mxcsr_inherited = mxcsr_get();
    mxcsr_set(0x1F80);   // every thread start: round to nearest, no FTZ/DAZ, all exceptions masked
    g_report.mxcsr_after = mxcsr_get();
    g_report.tid = sys1(SYS_gettid, 0);
    i32* (*errno_location)(void) = (i32 * (*)(void)) dlsym(RTLD_DEFAULT, "__errno_location");
    g_report.errno_location = (u64)errno_location();
    __asm__ volatile("mov %%fs:0, %0" : "=r"(g_report.fs_self));
    dlopen("libdoes-not-exist.so.9", RTLD_NOW);
    g_report.dlerror_text = dlerror();   // per-thread dlerror buffer: glibc TLS
    if (g_thread_runs_vk) test_vk("worker thread");
    // futex: wake the main thread
    __atomic_store_n(&g_futex_word, 1, __ATOMIC_RELEASE);
    futex_wake(&g_futex_word);
    // ping-pong: odd values are ours to answer
    for (;;) {
        i32 v = __atomic_load_n(&g_pingpong, __ATOMIC_ACQUIRE);
        if (v < 0) break;
        if (v & 1) { __atomic_store_n(&g_pingpong, v + 1, __ATOMIC_RELEASE); futex_wake(&g_pingpong); continue; }
        futex_wait(&g_pingpong, v);
    }
    return (void*)(u64)0x5eed;
}

static void test_thread(i32 with_vk) {
    g_thread_runs_vk = with_vk;
    mxcsr_set(0x9FC0);   // main: FTZ+DAZ on, to show what a new thread inherits
    pthread_attr attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 1u << 20);
    u64 thread = 0;
    i32 rc = pthread_create(&thread, &attr, thread_main, 0);
    pthread_attr_destroy(&attr);
    mxcsr_set(0x1F80);
    out_str("pthread_create rc "); out_i64(rc); out_char('\n'); out_flush();
    while (__atomic_load_n(&g_futex_word, __ATOMIC_ACQUIRE) == 0) futex_wait(&g_futex_word, 0);
    out_str("futex wake received from tid "); out_i64(g_report.tid); out_str(" (main pid "); out_i64(sys1(SYS_getpid, 0)); out_str(")\n");
    out_str("worker MXCSR inherited "); out_hex(g_report.mxcsr_inherited); out_str(", after ldmxcsr "); out_hex(g_report.mxcsr_after); out_char('\n');
    i32* (*errno_location)(void) = (i32 * (*)(void)) dlsym(RTLD_DEFAULT, "__errno_location");
    u64 main_fs;
    __asm__ volatile("mov %%fs:0, %0" : "=r"(main_fs));
    out_str("__errno_location main "); out_hex((u64)errno_location()); out_str(" worker "); out_hex(g_report.errno_location); out_char('\n');
    out_str("fs:0 main "); out_hex(main_fs); out_str(" worker "); out_hex(g_report.fs_self); out_char('\n');
    out_str("worker dlerror: "); out_str(g_report.dlerror_text); out_char('\n');
    out_str("main dlerror (must be null, per-thread): "); out_str(dlerror()); out_char('\n');
    // futex ping-pong round trips
    const i32 rounds = 20000;
    u64 t0 = now_ns();
    for (i32 i = 0; i < rounds; i++) {
        i32 v = 2 * i;
        __atomic_store_n(&g_pingpong, v + 1, __ATOMIC_RELEASE);
        futex_wake(&g_pingpong);
        while (__atomic_load_n(&g_pingpong, __ATOMIC_ACQUIRE) == v + 1) futex_wait(&g_pingpong, v + 1);
    }
    u64 t1 = now_ns();
    __atomic_store_n(&g_pingpong, -1, __ATOMIC_RELEASE);
    futex_wake(&g_pingpong);
    void* result = 0;
    rc = pthread_join(thread, &result);
    out_str("futex ping-pong round trip ns "); out_u64((t1 - t0) / (u64)rounds);
    out_str(" | pthread_join rc "); out_i64(rc); out_str(" result "); out_hex((u64)result); out_char('\n');
    out_flush();
}

// ---- test: Vulkan through dlopen (own declarations) ----
typedef void (*vk_void_fn)(void);
typedef vk_void_fn (*PFN_vkGetInstanceProcAddr)(void* instance, const char* name);
typedef struct { u32 stype; const void* next; const char* app_name; u32 app_version; const char* engine_name; u32 engine_version; u32 api_version; } VkApplicationInfo;
typedef struct { u32 stype; const void* next; u32 flags; const VkApplicationInfo* app; u32 layer_count; const char* const* layers; u32 ext_count; const char* const* exts; } VkInstanceCreateInfo;
typedef struct { u32 stype; const void* next; u32 flags; u32 family; u32 count; const float* priorities; } VkDeviceQueueCreateInfo;
typedef struct { u32 stype; const void* next; u32 flags; u32 queue_info_count; const VkDeviceQueueCreateInfo* queue_infos; u32 layer_count; const char* const* layers; u32 ext_count; const char* const* exts; const void* features; } VkDeviceCreateInfo;
typedef struct { u32 flags, count, timestamp_bits, gw, gh, gd; } VkQueueFamilyProperties;

static void test_vk(const char* where) {
    u64 t0 = now_ns();
    void* lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    u64 t1 = now_ns();
    out_str("[vk on "); out_str(where); out_str("] dlopen libvulkan.so.1 "); out_hex((u64)lib); out_str(" in us "); out_u64((t1 - t0) / 1000); out_char('\n'); out_flush();
    if (!lib) { out_line(dlerror()); return; }
    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr");
    i32 (*create_instance)(const VkInstanceCreateInfo*, const void*, void**) = (i32(*)(const VkInstanceCreateInfo*, const void*, void**))gipa(0, "vkCreateInstance");
    VkApplicationInfo app = { 0, 0, "bmf-spike", 1, "bmf", 1, (1u << 22) | (1u << 12) };
    VkInstanceCreateInfo ici = { 1, 0, 0, &app, 0, 0, 0, 0 };
    void* instance = 0;
    i32 vr = create_instance(&ici, 0, &instance);
    u64 t2 = now_ns();
    out_str("vkCreateInstance "); out_i64(vr); out_str(" in us "); out_u64((t2 - t1) / 1000); out_char('\n'); out_flush();
    if (vr) return;
    i32 (*enum_devices)(void*, u32*, void**) = (i32(*)(void*, u32*, void**))gipa(instance, "vkEnumeratePhysicalDevices");
    void (*get_props)(void*, void*) = (void (*)(void*, void*))gipa(instance, "vkGetPhysicalDeviceProperties");
    void (*get_queues)(void*, u32*, VkQueueFamilyProperties*) = (void (*)(void*, u32*, VkQueueFamilyProperties*))gipa(instance, "vkGetPhysicalDeviceQueueFamilyProperties");
    i32 (*create_device)(void*, const VkDeviceCreateInfo*, const void*, void**) = (i32(*)(void*, const VkDeviceCreateInfo*, const void*, void**))gipa(instance, "vkCreateDevice");
    void (*destroy_instance)(void*, const void*) = (void (*)(void*, const void*))gipa(instance, "vkDestroyInstance");
    vk_void_fn (*gdpa)(void*, const char*) = (vk_void_fn(*)(void*, const char*))gipa(instance, "vkGetDeviceProcAddr");
    void* devices[8];
    u32 count = 8;
    vr = enum_devices(instance, &count, devices);
    u64 t3 = now_ns();
    out_str("vkEnumeratePhysicalDevices "); out_i64(vr); out_str(" count "); out_u64(count); out_str(" in us "); out_u64((t3 - t2) / 1000); out_char('\n');
    for (u32 i = 0; i < count; i++) {
        _Alignas(16) u8 props[4096];   // VkPhysicalDeviceProperties is 824 bytes
        get_props(devices[i], props);
        u32 api = *(u32*)(props + 0), type = *(u32*)(props + 16);
        out_str("  device "); out_u64(i); out_str(": "); out_str((const char*)(props + 20));
        out_str(" api "); out_u64(api >> 22); out_char('.'); out_u64((api >> 12) & 1023); out_char('.'); out_u64(api & 4095);
        out_str(" type "); out_u64(type); out_char('\n');
    }
    out_flush();
    if (!count) return;
    VkQueueFamilyProperties families[16];
    u32 family_count = 16;
    get_queues(devices[0], &family_count, families);
    float priority = 1.0f;
    VkDeviceQueueCreateInfo qci = { 2, 0, 0, 0, 1, &priority };
    VkDeviceCreateInfo dci = { 3, 0, 0, 1, &qci, 0, 0, 0, 0, 0 };
    void* device = 0;
    vr = create_device(devices[0], &dci, 0, &device);
    u64 t4 = now_ns();
    out_str("queue families "); out_u64(family_count); out_str(", family 0 flags "); out_hex(families[0].flags);
    out_str(" | vkCreateDevice "); out_i64(vr); out_str(" in us "); out_u64((t4 - t3) / 1000); out_char('\n');
    if (!vr && device) {
        void (*get_queue)(void*, u32, u32, void**) = (void (*)(void*, u32, u32, void**))gdpa(device, "vkGetDeviceQueue");
        i32 (*queue_wait_idle)(void*) = (i32(*)(void*))gdpa(device, "vkQueueWaitIdle");
        void (*destroy_device)(void*, const void*) = (void (*)(void*, const void*))gdpa(device, "vkDestroyDevice");
        void* queue = 0;
        get_queue(device, 0, 0, &queue);
        out_str("vkGetDeviceQueue "); out_hex((u64)queue); out_str(" vkQueueWaitIdle "); out_i64(queue_wait_idle(queue)); out_char('\n');
        if (!g_use_fini) { out_line("(skipping vkDestroyDevice/vkDestroyInstance: exit_group only)"); return; }
        t4 = now_ns();
        destroy_device(device, 0);
    }
    destroy_instance(instance, 0);
    out_str("vkDestroyDevice + vkDestroyInstance done in us "); out_u64((now_ns() - t4) / 1000); out_char(10); out_flush();
}

// ---- test: X11 window through dlopen ----
static void test_x11(void) {
    u64 t0 = now_ns();
    void* lib = dlopen("libX11.so.6", RTLD_NOW | RTLD_LOCAL);
    if (!lib) { out_line(dlerror()); return; }
    void* (*XOpenDisplay)(const char*) = (void* (*)(const char*))dlsym(lib, "XOpenDisplay");
    i32 (*XDefaultScreen)(void*) = (i32(*)(void*))dlsym(lib, "XDefaultScreen");
    u64 (*XRootWindow)(void*, i32) = (u64(*)(void*, i32))dlsym(lib, "XRootWindow");
    u64 (*XCreateSimpleWindow)(void*, u64, i32, i32, u32, u32, u32, u64, u64) = (u64(*)(void*, u64, i32, i32, u32, u32, u32, u64, u64))dlsym(lib, "XCreateSimpleWindow");
    i32 (*XSelectInput)(void*, u64, i64) = (i32(*)(void*, u64, i64))dlsym(lib, "XSelectInput");
    i32 (*XStoreName)(void*, u64, const char*) = (i32(*)(void*, u64, const char*))dlsym(lib, "XStoreName");
    i32 (*XMapWindow)(void*, u64) = (i32(*)(void*, u64))dlsym(lib, "XMapWindow");
    i32 (*XNextEvent)(void*, void*) = (i32(*)(void*, void*))dlsym(lib, "XNextEvent");
    i32 (*XDestroyWindow)(void*, u64) = (i32(*)(void*, u64))dlsym(lib, "XDestroyWindow");
    i32 (*XCloseDisplay)(void*) = (i32(*)(void*))dlsym(lib, "XCloseDisplay");
    char* (*XDisplayString)(void*) = (char* (*)(void*))dlsym(lib, "XDisplayString");
    void* display = XOpenDisplay(0);   // DISPLAY from glibc's environ
    out_str("XOpenDisplay "); out_hex((u64)display);
    if (!display) { out_char('\n'); out_flush(); return; }
    out_str(" ("); out_str(XDisplayString(display)); out_str(")\n");
    i32 screen = XDefaultScreen(display);
    u64 window = XCreateSimpleWindow(display, XRootWindow(display, screen), 0, 0, 320, 180, 0, 0, 0x203040);
    XStoreName(display, window, "bmf spike 3-20");
    XSelectInput(display, window, (1l << 15) /*Exposure*/ | (1l << 17) /*StructureNotify*/);
    XMapWindow(display, window);
    _Alignas(8) u8 event[192];   // XEvent: 24 longs
    i32 seen_map = 0, seen_expose = 0;
    while (!seen_expose) {
        XNextEvent(display, event);
        i32 type = *(i32*)event;
        if (type == 19) seen_map = 1;      // MapNotify
        if (type == 12) seen_expose = 1;   // Expose
    }
    u64 t1 = now_ns();
    out_str("window "); out_hex(window); out_str(" MapNotify "); out_i64(seen_map); out_str(" Expose 1, dlopen to Expose ms "); out_u64((t1 - t0) / 1000000); out_char('\n');
    if (!g_use_fini) { out_line("(skipping XDestroyWindow/XCloseDisplay: exit_group only)"); return; }
    XDestroyWindow(display, window);
    XCloseDisplay(display);
    out_line("XDestroyWindow + XCloseDisplay done");
}

// ---- test: Wayland registry roundtrip through dlopen ----
static i32 g_wl_globals;
static void wl_on_global(void* data, void* registry, u32 name, const char* interface, u32 version) {
    (void)data; (void)registry; (void)name;
    g_wl_globals++;
    if (str_eq(interface, "wl_compositor") || str_eq(interface, "xdg_wm_base") || str_eq(interface, "wl_seat") || str_eq(interface, "wl_shm")) {
        out_str("  global "); out_str(interface); out_str(" v"); out_u64(version); out_char('\n');
    }
}
static void wl_on_global_remove(void* data, void* registry, u32 name) { (void)data; (void)registry; (void)name; }
static void test_wl(void) {
    void* lib = dlopen("libwayland-client.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!lib) { out_line(dlerror()); return; }
    void* (*connect)(const char*) = (void* (*)(const char*))dlsym(lib, "wl_display_connect");
    void* (*marshal_flags)(void*, u32, const void*, u32, u32, ...) = (void* (*)(void*, u32, const void*, u32, u32, ...))dlsym(lib, "wl_proxy_marshal_flags");
    u32 (*get_version)(void*) = (u32(*)(void*))dlsym(lib, "wl_proxy_get_version");
    i32 (*add_listener)(void*, void (**)(void), void*) = (i32(*)(void*, void (**)(void), void*))dlsym(lib, "wl_proxy_add_listener");
    i32 (*roundtrip)(void*) = (i32(*)(void*))dlsym(lib, "wl_display_roundtrip");
    void (*disconnect)(void*) = (void (*)(void*))dlsym(lib, "wl_display_disconnect");
    const void* registry_interface = dlsym(lib, "wl_registry_interface");
    u64 t0 = now_ns();
    void* display = connect(0);   // WAYLAND_DISPLAY and XDG_RUNTIME_DIR from glibc's environ
    out_str("wl_display_connect "); out_hex((u64)display); out_char('\n');
    if (!display) { out_flush(); return; }
    void* registry = marshal_flags(display, 1 /*WL_DISPLAY_GET_REGISTRY*/, registry_interface, get_version(display), 0, (void*)0);
    static void (*listener[2])(void) = { (void (*)(void))wl_on_global, (void (*)(void))wl_on_global_remove };
    add_listener(registry, listener, 0);
    i32 r = roundtrip(display);
    u64 t1 = now_ns();
    out_str("wl_display_roundtrip "); out_i64(r); out_str(", globals "); out_i64(g_wl_globals); out_str(", connect to roundtrip us "); out_u64((t1 - t0) / 1000); out_char('\n');
    if (g_use_fini) { disconnect(display); out_line("wl_display_disconnect done"); }
    out_flush();
}

// ---- signals: own rt_sigaction, own restorer, alternate stack ----
typedef struct { void* handler; u64 flags; void* restorer; u64 mask; } kernel_sigaction;
extern void spike_restorer(void) HIDDEN;
__asm__(".text\n.globl spike_restorer\n.hidden spike_restorer\n.type spike_restorer,@function\n"
        "spike_restorer:\n  mov $15, %eax\n  syscall\n  hlt\n");   // rt_sigreturn
static i32 g_resume_ud2;

static void crash_handler(i32 sig, void* info, void* context) {
    u64 addr = *(u64*)((u8*)info + 16);
    i32 code = *(i32*)((u8*)info + 8);
    u64* rip = (u64*)((u8*)context + 40 + 16 * 8);   // uc_mcontext.gregs[REG_RIP]
    u64* rsp = (u64*)((u8*)context + 40 + 15 * 8);   // gregs[REG_RSP]
    const u8* at = (const u8*)*rip;
    u64 here;
    __asm__ volatile("mov %%rsp, %0" : "=r"(here));
    out_str("{\"crash\":1,\"signal\":"); out_i64(sig); out_str(",\"code\":"); out_i64(code);
    out_str(",\"addr\":\""); out_hex(addr); out_str("\",\"rip\":\""); out_hex(*rip); out_str("\",\"rsp\":\""); out_hex(*rsp);
    out_str("\",\"handler_rsp\":\""); out_hex(here); out_str("\"");
    if (sig == 4) {
        out_str(",\"bytes\":\"");
        for (i32 i = 0; i < 6; i++) { out_char("0123456789abcdef"[at[i] >> 4]); out_char("0123456789abcdef"[at[i] & 15]); }
        out_str("\"");
    }
    out_str("}\n");
    out_flush();
    if (sig == 4 && g_resume_ud2 && at[0] == 0x0f && at[1] == 0x0b) {   // ud2: skip it, return through our restorer
        *rip += 2;
        return;
    }
    exit_group(70);
}
static u8 g_altstack[65536] __attribute__((aligned(64)));
static void install_handlers(void) {
    struct { void* sp; i32 flags; i32 pad; u64 size; } ss = { g_altstack, 0, 0, sizeof g_altstack };
    i64 r = sys2(SYS_sigaltstack, (i64)&ss, 0);
    kernel_sigaction act = { (void*)crash_handler, 4 /*SA_SIGINFO*/ | 0x08000000 /*SA_ONSTACK*/ | 0x04000000 /*SA_RESTORER*/, (void*)spike_restorer, 0 };
    i32 signals[5] = { 4, 7, 8, 11, 5 };   // ILL BUS FPE SEGV TRAP
    for (i32 i = 0; i < 5; i++) r |= sys4(SYS_rt_sigaction, signals[i], (i64)&act, 0, 8);
    out_str("sigaltstack + rt_sigaction(ILL,BUS,FPE,SEGV,TRAP) "); out_i64(r); out_str(", altstack "); out_hex((u64)g_altstack); out_char('\n');
    out_flush();
}
extern i32 spike_ubsan_add(i32 a, i32 b);   // trap.c, built with -fsanitize=undefined -fsanitize-trap=undefined
static i32 recurse(i32 depth) {   // NOLINT: unbounded on purpose
    if (depth < 0) return 0;
    volatile u8 pad[4096];
    pad[0] = (u8)depth;
    return recurse(depth + 1) + pad[0];
}

// ---- hot reload path: exports and game.so ----
__attribute__((visibility("default"))) i32 bmf_spike_export(i32 v) { return v * 3; }
static void test_reload(void) {
    char path[512];
    i64 n = sys3(SYS_readlink, (i64)"/proc/self/exe", (i64)path, sizeof path - 16);
    if (n <= 0) return;
    while (n > 0 && path[n - 1] != '/') n--;
    const char* name = "game.so";
    for (i32 i = 0; name[i]; i++) path[n++] = name[i];
    path[n] = 0;
    void* lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    out_str("dlopen "); out_str(path); out_str(" "); out_hex((u64)lib); out_char('\n');
    if (!lib) { out_line(dlerror()); return; }
    i32 (*game_entry)(i32) = (i32(*)(i32))dlsym(lib, "game_entry");
    out_str("game_entry(7) via exe's bmf_spike_export = "); out_i64(game_entry(7)); out_str(" (expect 22)\n");
    out_flush();
}

// ---- entry ----
static i32 run(void) {
    g_vdso_clock_gettime = (clock_gettime_fn)vdso_lookup(aux_get(33), "__vdso_clock_gettime", "LINUX_2.6");
    const char* test = g_argc > 1 ? g_argv[1] : "info";
    for (i32 i = 2; i < g_argc; i++) if (str_eq(g_argv[i], "--fini")) g_use_fini = 1;
    if (str_eq(test, "min")) return 0;
    out_str("vdso __vdso_clock_gettime@LINUX_2.6 "); out_hex((u64)g_vdso_clock_gettime); out_char('\n');
    i32 all = str_eq(test, "all");
    if (all) install_handlers();   // before any library loads: do Vulkan, X11 or Wayland replace them?
    if (all || str_eq(test, "info")) test_info();
    if (all || str_eq(test, "sys")) test_sys();
    if (all || str_eq(test, "thread")) test_thread(0);
    if (str_eq(test, "thread-vk")) test_thread(1);
    if (all || str_eq(test, "vk")) test_vk("main thread");
    if (all || str_eq(test, "x11")) test_x11();
    if (all || str_eq(test, "wl")) test_wl();
    if (all || str_eq(test, "reload")) test_reload();
    if (all) {
        i32 signals[5] = { 4, 7, 8, 11, 5 };
        i32 intact = 0;
        for (i32 i = 0; i < 5; i++) {
            kernel_sigaction old = { 0, 0, 0, 0 };
            sys4(SYS_rt_sigaction, signals[i], 0, (i64)&old, 8);
            intact += old.handler == (void*)crash_handler && old.restorer == (void*)spike_restorer;
        }
        out_str("our handlers still installed after vk/x11/wl: "); out_i64(intact); out_str("/5"); out_char(10); out_flush();
    }
    if (all || str_eq(test, "ud2")) {
        install_handlers();
        g_resume_ud2 = 1;
        __asm__ volatile("ud2");
        out_line("resumed after ud2 through spike_restorer (rt_sigreturn)");
        g_resume_ud2 = 0;
    }
    if (str_eq(test, "trap")) { install_handlers(); out_line("calling spike_ubsan_add(INT_MAX, argc)"); return spike_ubsan_add(0x7fffffff, g_argc); }
    if (str_eq(test, "segv")) { install_handlers(); out_line("writing to address 0x10"); *(volatile i32*)(u64)0x10 = 1; }
    if (str_eq(test, "overflow")) { install_handlers(); out_line("recursing until the stack guard"); return recurse(0); }
    if (str_eq(test, "exec") && g_argc > 2) {   // spike exec PATH [ARG]: fork+execve+wait4 x1000, child stdout to /dev/null
        i64 devnull = sys3(2 /*open*/, (i64)"/dev/null", 1, 0);
        char* child_argv[3] = { g_argv[2], g_argc > 3 ? g_argv[3] : 0, 0 };
        const i32 runs = 1000;
        u64 best = ~0ull, total = 0;
        for (i32 i = 0; i < runs; i++) {
            u64 t0 = now_ns();
            i64 pid = sys1(57 /*fork*/, 0);
            if (pid == 0) {
                sys2(33 /*dup2*/, devnull, 1);
                sys3(59 /*execve*/, (i64)g_argv[2], (i64)child_argv, (i64)g_envp);
                exit_group(127);
            }
            i32 status = 0;
            sys4(61 /*wait4*/, pid, (i64)&status, 0, 0);
            u64 dt = now_ns() - t0;
            total += dt;
            if (dt < best) best = dt;
            if (status) { out_str("child status "); out_i64(status); out_char('\n'); break; }
        }
        out_str("exec "); out_str(g_argv[2]); out_str(g_argc > 3 ? " " : ""); out_str(g_argc > 3 ? g_argv[3] : "");
        out_str(": fork+exec+exit+wait us mean "); out_u64(total / (u64)runs / 1000); out_str(" min "); out_u64(best / 1000); out_char('\n');
    }
    return 0;
}

#ifndef USE_LIBC_START_MAIN
// _start: rsp -> argc, argv..., 0, envp..., 0, auxv pairs; rdx = ld.so's _dl_fini (rtld_fini).
__asm__(".text\n.globl _start\n.hidden _start\n.type _start,@function\n"
        "_start:\n"
        "  xor %ebp, %ebp\n"
        "  mov %rsp, %rdi\n"
        "  mov %rdx, %rsi\n"
        "  and $-16, %rsp\n"
        "  call spike_entry\n"
        "  hlt\n");
HIDDEN __attribute__((noreturn, used)) void spike_entry(u64* sp, void (*rtld_fini)(void)) {
    g_argc = (i32)sp[0];
    g_argv = (char**)(sp + 1);
    g_envp = g_argv + g_argc + 1;
    char** e = g_envp;
    while (*e) e++;
    g_auxv = (u64*)(e + 1);
    g_rtld_fini = rtld_fini;
    i32 code = run();
    out_flush();
    if (g_use_fini && g_rtld_fini) {
        u64 t0 = now_ns();
        g_rtld_fini();   // ld.so's _dl_fini: every loaded library's destructors
        u64 t1 = now_ns();
        out_str("rtld_fini (library destructors) us "); out_u64((t1 - t0) / 1000); out_char('\n');
        out_flush();
    }
    exit_group(code);
}
#else
// Fallback (question 9): _start hands control to glibc's __libc_start_main, which calls main.
extern i32 __libc_start_main(i32 (*main)(i32, char**, char**), i32 argc, char** argv, void (*init)(void), void (*fini)(void), void (*rtld_fini)(void), void* stack_end);
HIDDEN __attribute__((used)) i32 spike_main(i32 argc, char** argv, char** envp) {
    g_argc = argc;
    g_argv = argv;
    g_envp = envp;
    char** e = envp;
    while (*e) e++;
    g_auxv = (u64*)(e + 1);
    i32 code = run();
    out_flush();
    exit_group(code);
}
__asm__(".text\n.globl _start\n.hidden _start\n.type _start,@function\n"
        "_start:\n"
        "  xor %ebp, %ebp\n"
        "  mov %rdx, %r9\n"            // rtld_fini
        "  pop %rsi\n"                 // argc
        "  mov %rsp, %rdx\n"           // argv
        "  and $-16, %rsp\n"
        "  push %rax\n"
        "  push %rsp\n"                // stack_end
        "  xor %r8d, %r8d\n"           // fini
        "  xor %ecx, %ecx\n"           // init
        "  lea spike_main(%rip), %rdi\n"
        "  call *__libc_start_main@GOTPCREL(%rip)\n"
        "  hlt\n");
#endif
