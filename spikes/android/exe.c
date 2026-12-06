// Spike 3-30 (throwaway): a plain Android executable for `adb shell` (the headless runner of
// 3-31): PIE, PT_INTERP /system/bin/linker64, our own _start (no __libc_init), raw system calls.
// It prints its argument count and exits through exit_group. It references dlerror so libdl.so is
// a real DT_NEEDED (bionic's linker then initializes libc.so before jumping to _start).
extern char* dlerror(void);

__asm__(
    ".text\n"
    ".globl _start\n"
    ".hidden _start\n"
    ".type _start, %function\n"
    "_start:\n"
    "    mov x29, #0\n"
    "    mov x30, #0\n"
    "    mov x0, sp\n"          // argc, argv[], 0, envp[], 0, auxv
    "    bl spike_main\n"
    "    brk #0\n"
    ".size _start, .-_start\n");

static long spike_syscall3(long number, long a, long b, long c) {
    register long x8 __asm__("x8") = number;
    register long x0 __asm__("x0") = a;
    register long x1 __asm__("x1") = b;
    register long x2 __asm__("x2") = c;
    __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory");
    return x0;
}

__attribute__((noreturn, used, visibility("hidden"))) void spike_main(const unsigned long* stack);
void spike_main(const unsigned long* stack) {
    char line[] = "spike 3-30 exe: argc 0, dlerror ok\n";
    line[21] = (char)('0' + (stack[0] % 10));
    volatile char* error = dlerror();   // null when no error happened
    if (error) line[32] = '?';
    spike_syscall3(64, 1, (long)line, (long)(sizeof line - 1));   // write(1, ...)
    spike_syscall3(94, 0, 0, 0);                                    // exit_group(0)
    for (;;) {}
}
