// linux_syscall.h: raw Linux system calls (D-03 as amended by A-16: every OS service except the
// loader and thread interface is a raw system call; no libc headers). x86_64 (task 3-21) and
// aarch64 (task 3-22, so Android shares this file): the numbers differ per architecture, the
// constants and structs below do not (both use the asm-generic layouts where they differ from the
// old x86 ones: only the *at calls, renameat2 and newfstatat, which both architectures have).
// A call returns the kernel's value: >= 0 on success, -errno on failure (no errno variable).
#ifndef BMF_LINUX_SYSCALL_H
#define BMF_LINUX_SYSCALL_H

#include "../../bmf.h"

#if BMF_ARCH_X64
enum {
    LINUX_SYS_read = 0, LINUX_SYS_write = 1, LINUX_SYS_close = 3, LINUX_SYS_fstat = 5, LINUX_SYS_lseek = 8,
    LINUX_SYS_mmap = 9, LINUX_SYS_mprotect = 10, LINUX_SYS_munmap = 11, LINUX_SYS_rt_sigaction = 13,
    LINUX_SYS_rt_sigprocmask = 14, LINUX_SYS_rt_sigreturn = 15, LINUX_SYS_sched_yield = 24, LINUX_SYS_madvise = 28,
    LINUX_SYS_getpid = 39, LINUX_SYS_clone = 56, LINUX_SYS_execve = 59, LINUX_SYS_exit = 60, LINUX_SYS_wait4 = 61,
    LINUX_SYS_kill = 62, LINUX_SYS_sigaltstack = 131, LINUX_SYS_prctl = 157, LINUX_SYS_gettid = 186,
    LINUX_SYS_futex = 202, LINUX_SYS_sched_getaffinity = 204, LINUX_SYS_getdents64 = 217,
    LINUX_SYS_clock_gettime = 228, LINUX_SYS_clock_nanosleep = 230, LINUX_SYS_exit_group = 231, LINUX_SYS_tgkill = 234,
    LINUX_SYS_openat = 257, LINUX_SYS_mkdirat = 258, LINUX_SYS_newfstatat = 262, LINUX_SYS_unlinkat = 263,
    LINUX_SYS_readlinkat = 267, LINUX_SYS_dup3 = 292, LINUX_SYS_pipe2 = 293, LINUX_SYS_renameat2 = 316,
    LINUX_SYS_ftruncate = 77, LINUX_SYS_ppoll = 271, LINUX_SYS_memfd_create = 319,   // task 3-25 (Wayland)
    LINUX_SYS_ioctl = 16, LINUX_SYS_inotify_add_watch = 254, LINUX_SYS_inotify_init1 = 294,   // task 3-26 (evdev)
    LINUX_SYS_fcntl = 72,
    LINUX_SYS_socket = 41, LINUX_SYS_connect = 42, LINUX_SYS_sendto = 44, LINUX_SYS_shutdown = 48, LINUX_SYS_bind = 49,   // task 3-35 (control socket)
    LINUX_SYS_listen = 50, LINUX_SYS_accept4 = 288,
    LINUX_O_DIRECTORY = 0x10000,   // openat flag; the one that differs between the two (arm64: 0x4000; 0x10000 is O_DIRECT there)
};
#elif BMF_ARCH_ARM64
enum {   // asm-generic/unistd.h
    LINUX_SYS_dup3 = 24, LINUX_SYS_mkdirat = 34, LINUX_SYS_unlinkat = 35, LINUX_SYS_openat = 56, LINUX_SYS_close = 57,
    LINUX_SYS_pipe2 = 59, LINUX_SYS_getdents64 = 61, LINUX_SYS_lseek = 62, LINUX_SYS_read = 63, LINUX_SYS_write = 64,
    LINUX_SYS_readlinkat = 78, LINUX_SYS_newfstatat = 79, LINUX_SYS_fstat = 80, LINUX_SYS_exit = 93,
    LINUX_SYS_exit_group = 94, LINUX_SYS_futex = 98, LINUX_SYS_clock_gettime = 113, LINUX_SYS_clock_nanosleep = 115,
    LINUX_SYS_sched_getaffinity = 123, LINUX_SYS_sched_yield = 124, LINUX_SYS_kill = 129, LINUX_SYS_tgkill = 131,
    LINUX_SYS_sigaltstack = 132, LINUX_SYS_rt_sigaction = 134, LINUX_SYS_rt_sigprocmask = 135,
    LINUX_SYS_rt_sigreturn = 139, LINUX_SYS_prctl = 167, LINUX_SYS_getpid = 172, LINUX_SYS_gettid = 178,
    LINUX_SYS_munmap = 215, LINUX_SYS_clone = 220, LINUX_SYS_execve = 221, LINUX_SYS_mmap = 222,
    LINUX_SYS_mprotect = 226, LINUX_SYS_madvise = 233, LINUX_SYS_wait4 = 260, LINUX_SYS_renameat2 = 276,
    LINUX_SYS_ftruncate = 46, LINUX_SYS_ppoll = 73, LINUX_SYS_memfd_create = 279,     // task 3-25 (Wayland)
    LINUX_SYS_inotify_init1 = 26, LINUX_SYS_inotify_add_watch = 27, LINUX_SYS_ioctl = 29,     // task 3-26 (evdev)
    LINUX_SYS_fcntl = 25,
    LINUX_SYS_socket = 198, LINUX_SYS_bind = 200, LINUX_SYS_listen = 201, LINUX_SYS_connect = 203, LINUX_SYS_sendto = 206,   // task 3-35 (control socket)
    LINUX_SYS_shutdown = 210, LINUX_SYS_accept4 = 242,
    LINUX_O_DIRECTORY = 0x4000,
};
#else
#error "linux_syscall.h: x86_64 and aarch64 only"
#endif

enum {
    LINUX_PROT_NONE = 0, LINUX_PROT_READ = 1, LINUX_PROT_WRITE = 2,
    LINUX_MAP_SHARED = 0x01, LINUX_MAP_PRIVATE = 0x02, LINUX_MAP_ANONYMOUS = 0x20, LINUX_MAP_NORESERVE = 0x4000,
    LINUX_MADV_DONTNEED = 4,
    LINUX_CLOCK_REALTIME = 0, LINUX_CLOCK_MONOTONIC = 1,
    LINUX_FUTEX_WAIT_PRIVATE = 128, LINUX_FUTEX_WAKE_PRIVATE = 129,
    LINUX_EPERM = 1, LINUX_ENOENT = 2, LINUX_EINTR = 4, LINUX_EAGAIN = 11, LINUX_EACCES = 13, LINUX_EEXIST = 17,
    LINUX_ENODEV = 19, LINUX_ENOTDIR = 20, LINUX_ENAMETOOLONG = 36,
    LINUX_EIO = 5, LINUX_EINVAL = 22, LINUX_EPIPE = 32, LINUX_EBADFD = 77, LINUX_ESTRPIPE = 86,   // task 3-28 (ALSA results)
    // openat flags (identical on x86_64 and aarch64 for these)
    LINUX_O_RDONLY = 0, LINUX_O_WRONLY = 1, LINUX_O_CREAT = 0x40, LINUX_O_EXCL = 0x80, LINUX_O_TRUNC = 0x200,
    LINUX_O_NONBLOCK = 0x800, LINUX_O_CLOEXEC = 0x80000,
    LINUX_AT_FDCWD = -100, LINUX_AT_REMOVEDIR = 0x200,
    LINUX_S_IFMT = 0170000, LINUX_S_IFDIR = 0040000,
    LINUX_DT_DIR = 4, LINUX_DT_UNKNOWN = 0,
    // signals (the same numbers on both architectures)
    LINUX_SIGILL = 4, LINUX_SIGTRAP = 5, LINUX_SIGABRT = 6, LINUX_SIGBUS = 7, LINUX_SIGFPE = 8, LINUX_SIGKILL = 9, LINUX_SIGUSR1 = 10,
    LINUX_SIGSEGV = 11, LINUX_SIGCHLD = 17,
    LINUX_SA_SIGINFO = 4, LINUX_SA_ONSTACK = 0x08000000, LINUX_SA_RESTORER = 0x04000000, LINUX_SA_NODEFER = 0x40000000,
    LINUX_SS_DISABLE = 2,
    LINUX_FPE_INTDIV = 1, LINUX_FPE_INTOVF = 2,
    LINUX_PR_SET_NAME = 15,
    LINUX_WNOHANG = 1,
    LINUX_AT_SYSINFO_EHDR = 33,   // auxiliary vector: the vDSO's ELF header
    LINUX_MFD_CLOEXEC = 1,        // memfd_create
    LINUX_POLLIN = 1,             // ppoll
    LINUX_IN_ATTRIB = 0x4, LINUX_IN_MOVED_TO = 0x80, LINUX_IN_CREATE = 0x100,   // inotify_add_watch (task 3-26)
};

typedef struct linux_timespec { i64 seconds, nanoseconds; } linux_timespec;
typedef struct linux_pollfd { i32 fd; i16 events, revents; } linux_pollfd;   // struct pollfd (ppoll)

// struct stat as newfstatat/fstat fill it. The two architectures lay it out differently; only the
// fields used here are named, at their offsets (size, mode, mtime), and the buffer is big enough
// for both (x86_64 144 bytes, aarch64 128).
typedef struct linux_stat { u8 bytes[144]; } linux_stat;
#if BMF_ARCH_X64
enum { LINUX_STAT_MODE = 24, LINUX_STAT_SIZE = 48, LINUX_STAT_MTIME = 88 };   // u32 st_mode, i64 st_size, timespec st_mtim
#else
enum { LINUX_STAT_MODE = 16, LINUX_STAT_SIZE = 48, LINUX_STAT_MTIME = 88 };
#endif
static inline u32 linux_stat_mode(const linux_stat* s) { u32 v; bmf_memcpy(&v, s->bytes + LINUX_STAT_MODE, 4); return v; }
static inline i64 linux_stat_size(const linux_stat* s) { i64 v; bmf_memcpy(&v, s->bytes + LINUX_STAT_SIZE, 8); return v; }
static inline linux_timespec linux_stat_mtime(const linux_stat* s) { linux_timespec v; bmf_memcpy(&v, s->bytes + LINUX_STAT_MTIME, 16); return v; }

// The kernel's struct sigaction for rt_sigaction (not glibc's): handler, flags, restorer, mask
// (sigsetsize 8). aarch64 has no restorer field in use (the kernel returns through the vDSO's
// sigreturn trampoline), but the struct is the same.
typedef struct linux_sigaction {
    void* handler;
    u64 flags;
    void* restorer;
    u64 mask;
} linux_sigaction;

typedef struct linux_stack { void* base; i32 flags; i32 pad; u64 size; } linux_stack;   // stack_t (sigaltstack)

#if BMF_ARCH_X64
static inline i64 linux_syscall1(i64 number, i64 a) {
    i64 result;
    __asm__ volatile("syscall" : "=a"(result) : "a"(number), "D"(a) : "rcx", "r11", "memory");
    return result;
}

static inline i64 linux_syscall2(i64 number, i64 a, i64 b) {
    i64 result;
    __asm__ volatile("syscall" : "=a"(result) : "a"(number), "D"(a), "S"(b) : "rcx", "r11", "memory");
    return result;
}

static inline i64 linux_syscall3(i64 number, i64 a, i64 b, i64 c) {
    i64 result;
    __asm__ volatile("syscall" : "=a"(result) : "a"(number), "D"(a), "S"(b), "d"(c) : "rcx", "r11", "memory");
    return result;
}

static inline i64 linux_syscall4(i64 number, i64 a, i64 b, i64 c, i64 d) {
    i64 result;
    register i64 r10 __asm__("r10") = d;
    __asm__ volatile("syscall" : "=a"(result) : "a"(number), "D"(a), "S"(b), "d"(c), "r"(r10) : "rcx", "r11", "memory");
    return result;
}

static inline i64 linux_syscall5(i64 number, i64 a, i64 b, i64 c, i64 d, i64 e) {
    i64 result;
    register i64 r10 __asm__("r10") = d;
    register i64 r8 __asm__("r8") = e;
    __asm__ volatile("syscall" : "=a"(result) : "a"(number), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8) : "rcx", "r11", "memory");
    return result;
}

static inline i64 linux_syscall6(i64 number, i64 a, i64 b, i64 c, i64 d, i64 e, i64 f) {
    i64 result;
    register i64 r10 __asm__("r10") = d;
    register i64 r8 __asm__("r8") = e;
    register i64 r9 __asm__("r9") = f;
    __asm__ volatile("syscall" : "=a"(result) : "a"(number), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9) : "rcx", "r11", "memory");
    return result;
}
#else   // aarch64: svc #0, number in x8, arguments in x0..x5, result in x0
static inline i64 linux_syscall6(i64 number, i64 a, i64 b, i64 c, i64 d, i64 e, i64 f) {
    register i64 x8 __asm__("x8") = number;
    register i64 x0 __asm__("x0") = a;
    register i64 x1 __asm__("x1") = b;
    register i64 x2 __asm__("x2") = c;
    register i64 x3 __asm__("x3") = d;
    register i64 x4 __asm__("x4") = e;
    register i64 x5 __asm__("x5") = f;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5) : "memory");
    return x0;
}
static inline i64 linux_syscall1(i64 number, i64 a) { return linux_syscall6(number, a, 0, 0, 0, 0, 0); }
static inline i64 linux_syscall2(i64 number, i64 a, i64 b) { return linux_syscall6(number, a, b, 0, 0, 0, 0); }
static inline i64 linux_syscall3(i64 number, i64 a, i64 b, i64 c) { return linux_syscall6(number, a, b, c, 0, 0, 0); }
static inline i64 linux_syscall4(i64 number, i64 a, i64 b, i64 c, i64 d) { return linux_syscall6(number, a, b, c, d, 0, 0); }
static inline i64 linux_syscall5(i64 number, i64 a, i64 b, i64 c, i64 d, i64 e) { return linux_syscall6(number, a, b, c, d, e, 0); }
#endif

// 1 when a raw call's result is an error (-4095..-1); mmap returns addresses that look negative
// only in the top page, which the kernel never hands out.
static inline b32 linux_failed(i64 result) { return result < 0 && result > -4096; }

#endif
