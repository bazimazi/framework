// Spike 3-20 (throwaway): smallest program, for size and startup baselines. Writes "ok" and exits.
__asm__(".text\n.globl _start\n.hidden _start\n_start:\n"
        "  mov $1, %eax\n  mov $1, %edi\n  lea msg(%rip), %rsi\n  mov $3, %edx\n  syscall\n"
        "  mov $231, %eax\n  xor %edi, %edi\n  syscall\n"
        ".section .rodata\nmsg: .byte 111, 107, 10\n");
