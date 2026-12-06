// linux_crash.c: the fatal-error hook (bmf.h) and crash reports on Linux (task 3-22b), the twin of
// win32_crash.c. Contracts in platform.h ("Crash reports"). Everything here runs at crash time,
// possibly on the alternate signal stack after a stack overflow or with corrupt memory around it:
// static buffers only, no arena, no buffered stdio (stderr is written with the write system call;
// every call made is async-signal-safe: raw system calls and our own code).
//
// The faults are signals: SIGSEGV, SIGBUS, SIGILL (UBSan traps, __builtin_trap and the trap after
// an assert or panic), SIGFPE (integer division by zero) and SIGTRAP, caught by one handler
// installed with the raw rt_sigaction: SA_SIGINFO for the fault address and the register context,
// SA_ONSTACK so it runs on the thread's alternate stack (a stack overflow leaves no room on the
// thread's own stack; every platform thread gets one in linux_core.c's trampoline, the main thread
// the static one below), SA_NODEFER so a fault inside the report enters the handler again (which
// then ends the process) instead of being blocked, and SA_RESTORER with our own restorer: x86_64
// requires one, and glibc's is not ours to call (A-16). A handler that returns (only the test of
// the restorer does) resumes through it. Unlike win32 every fault of the process is reported,
// also one in a system library: signal handlers are process-wide.
//
// Exit: exit_group with 128 + the signal number (SIGSEGV 139, SIGILL 132: asserts and panics,
// SIGFPE 136, SIGBUS 135, SIGTRAP 133), the code a shell shows for a process killed by that signal,
// without a core dump.
//
// Android (task 3-32a). The adb shell runner installs the same handlers, keeping the ones bionic
// installed before (debuggerd's): after our line the handler puts the previous action back and
// returns, so the faulting instruction (or the trap after an assert) runs again into debuggerd,
// which writes its tombstone and the logcat backtrace ("chains to debuggerd").
// The APK (task 3-32c; D-03 as amended 2026-12-06) installs its handlers once per process (the
// first engine start) through libc's `sigaction`, never the raw rt_sigaction: in an app process
// ART's libsigchain interposes sigaction, keeps its own SIGSEGV/SIGBUS handler in the kernel and
// runs ART's handlers first (implicit null checks, stack overflow, suspension points in managed
// code); only a fault ART does not claim reaches ours. One more signal there: SIGABRT (abort() in
// a system library or the runtime; the code 134). No main-thread stack here: the engine thread is a
// platform thread with its own alternate stack. The line goes to logcat at ERROR priority with the
// crash dump under internalDataPath (A-20); then the handler calls the previous action itself
// (bionic's debuggerd handler, which writes the tombstone, resets the signal to its default and
// re-raises it where needed), because a returning handler is not enough for abort(): bionic's
// abort() resets SIGABRT to the default before raising it again, so debuggerd would never run.
// The kind of the previous action decides: SA_SIGINFO calls sa_sigaction(signal, info, context);
// SIG_DFL or SIG_IGN is put back (through sigaction) and the handler returns into the default.

static struct {
    i32 owner;                      // thread id writing the report, 0 = no crash yet
    i32 printed;                    // 1 once the report line is out
    bmf_platform_crash_hook hook;
    i32 installed;                  // signals with our handler (the test reads them back)
} linux_crash;

static char linux_crash_line[16 * 1024];

// The signals reported as crashes (the APK adds SIGABRT, see the top), and their names for the
// "code" key.
#if defined(BMF_ANDROID_ACTIVITY)
enum { LINUX_CRASH_SIGNAL_COUNT = 6 };
static const i32 LINUX_CRASH_SIGNALS[LINUX_CRASH_SIGNAL_COUNT] = { LINUX_SIGSEGV, LINUX_SIGBUS, LINUX_SIGILL, LINUX_SIGFPE, LINUX_SIGTRAP, LINUX_SIGABRT };
static android_sigaction linux_crash_previous[LINUX_CRASH_SIGNAL_COUNT];   // bionic's (debuggerd's) actions, called to chain
#else
enum { LINUX_CRASH_SIGNAL_COUNT = 5 };
static const i32 LINUX_CRASH_SIGNALS[LINUX_CRASH_SIGNAL_COUNT] = { LINUX_SIGSEGV, LINUX_SIGBUS, LINUX_SIGILL, LINUX_SIGFPE, LINUX_SIGTRAP };
static u8 linux_crash_main_stack[LINUX_ALT_STACK] __attribute__((aligned(16)));   // the main thread's alternate signal stack
#if BMF_OS_ANDROID
static linux_sigaction linux_crash_previous[LINUX_CRASH_SIGNAL_COUNT];   // the runner: the actions before ours (debuggerd's), restored to chain
#endif
#endif

static const char* linux_signal_name(i32 signal) {
    return signal == LINUX_SIGSEGV ? "SIGSEGV" : signal == LINUX_SIGBUS ? "SIGBUS" : signal == LINUX_SIGILL ? "SIGILL"
         : signal == LINUX_SIGFPE ? "SIGFPE" : signal == LINUX_SIGTRAP ? "SIGTRAP" : signal == LINUX_SIGABRT ? "SIGABRT" : "signal";
}

#if !defined(BMF_ANDROID_ACTIVITY)   // the raw system call: Linux and the adb shell runner (the APK: sigaction, below)

// The restorer: the kernel's signal frame returns here; rt_sigreturn restores the interrupted
// context. Never called directly.
#if BMF_ARCH_X64   // arm64 (Android, task 3-31): no SA_RESTORER; the kernel returns through the vDSO's sigreturn trampoline
void linux_restorer(void);
__asm__(
    ".text\n"
    ".globl linux_restorer\n"
    ".hidden linux_restorer\n"
    ".type linux_restorer,@function\n"
    "linux_restorer:\n"
    "    mov $15, %eax\n"   // LINUX_SYS_rt_sigreturn
    "    syscall\n"
    "    hlt\n"
    ".size linux_restorer, .-linux_restorer\n"
);
#endif

// Installs `handler` (void (i32 signal, void* info, void* context)) for `signal` with the flags
// above; handler 0 restores the default action. Returns the kernel's result (0 = done).
static i64 linux_signal_set(i32 signal, void (*handler)(i32, void*, void*)) {
    linux_sigaction action;
    bmf_memset(&action, 0, sizeof action);
    action.handler = (void*)handler;
    action.flags = handler ? LINUX_SA_SIGINFO | LINUX_SA_ONSTACK | LINUX_SA_NODEFER : 0;
#if BMF_ARCH_X64
    if (handler) action.flags |= LINUX_SA_RESTORER;
    action.restorer = handler ? (void*)linux_restorer : 0;
#endif
    return linux_syscall4(LINUX_SYS_rt_sigaction, signal, (i64)&action, 0, 8);
}
#endif // !BMF_ANDROID_ACTIVITY

// The alternate signal stack of the calling thread ([stack, stack + LINUX_ALT_STACK)).
static void linux_crash_thread_begin(void* stack) {
    linux_stack alt = { stack, 0, 0, LINUX_ALT_STACK };
    if (linux_syscall2(LINUX_SYS_sigaltstack, (i64)&alt, 0) != 0) bmf_panic("linux: sigaltstack failed");
}

// Before a platform thread returns: the stack is unregistered and unmapped.
static void linux_crash_thread_end(void* stack) {
    linux_stack off = { 0, LINUX_SS_DISABLE, 0, 0 };
    linux_syscall2(LINUX_SYS_sigaltstack, (i64)&off, 0);
    linux_syscall2(LINUX_SYS_munmap, (i64)stack, LINUX_ALT_STACK);
}

void bmf_platform_set_crash_hook(bmf_platform_crash_hook hook) { linux_crash.hook = hook; }

// Appends `text` (JSON-escaped when `escape`) to the line; keeps room for the closing "}\n".
static i32 linux_crash_put(i32 len, const char* text, b32 escape) {
    i32 limit = (i32)sizeof linux_crash_line - 4;
    for (const char* c = text; c && *c && len < limit - 1; c++) {
        char ch = *c;
        if (escape && (ch == '"' || ch == '\\')) { linux_crash_line[len++] = '\\'; linux_crash_line[len++] = ch; }
        else if (escape && (u8)ch < 0x20) linux_crash_line[len++] = ' ';
        else linux_crash_line[len++] = ch;
    }
    return len;
}

// 1 when this thread now owns the crash report; 0 when it owns it already (a crash inside the
// report, or the trap after an assert or panic: the caller ends the process). A second crashing
// thread never returns: it waits for the owner to end the process.
static b32 linux_crash_enter(void) {
    i32 me = (i32)linux_syscall1(LINUX_SYS_gettid, 0);
    if (bmf_atomic_cas_i32(&linux_crash.owner, 0, me)) return 1;
    if (bmf_atomic_load_i32(&linux_crash.owner) == me) {
        if (!bmf_atomic_load_i32(&linux_crash.printed)) {
            const char* fallback = "{\"event\":\"crash\",\"reason\":\"crash_in_crash_report\"}\n";
#if defined(BMF_ANDROID_ACTIVITY)
            __android_log_write(ANDROID_LOG_ERROR, "bmf", fallback);
#else
            linux_write_all(2, fallback, bmf_cstr_len(fallback));
#endif
            bmf_atomic_store_i32(&linux_crash.printed, 1);
        }
        return 0;
    }
    for (;;) linux_sleep_any(1000000000);
}

// The report line: own keys, then the hook's (files of the crash dump), then "}\n".
static void linux_crash_report(const char* file, i32 line, const char* kind, const char* what, const char* code, u64 address) {
    char number[128];
    i32 len = 0;
    len = linux_crash_put(len, "{\"event\":\"crash\",\"reason\":\"", 0);
    len = linux_crash_put(len, kind, 1);
    len = linux_crash_put(len, "\",\"detail\":\"", 0);
    len = linux_crash_put(len, what, 1);
    len = linux_crash_put(len, "\",\"file\":\"", 0);
    len = linux_crash_put(len, file, 1);
    bmf_fmt_buf(number, (i32)sizeof number, "\",\"line\":%i", line < 0 ? 0 : line);
    len = linux_crash_put(len, number, 0);
    if (code) {
        bmf_fmt_buf(number, (i32)sizeof number, ",\"code\":\"%s\",\"address\":\"0x%016lx\"", code, address);
        len = linux_crash_put(len, number, 0);
    }
    if (linux_crash.hook) {
        i32 room = (i32)sizeof linux_crash_line - 4 - len;
        i32 added = room > 0 ? linux_crash.hook(linux_crash_line + len, room) : 0;
        if (added > 0 && added <= room) len += added;
    }
    linux_crash_line[len++] = '}';
#if defined(BMF_ANDROID_ACTIVITY)
    linux_crash_line[len] = 0;
    __android_log_write(ANDROID_LOG_ERROR, "bmf", linux_crash_line);   // logcat: an app's stderr goes nowhere
#else
    linux_crash_line[len++] = '\n';
    linux_write_all(2, linux_crash_line, len);
#endif
    bmf_atomic_store_i32(&linux_crash.printed, 1);
}

void bmf_platform_fatal(const char* file, i32 line, const char* kind, const char* what) {
    if (!linux_crash_enter()) return;   // inside the report already: the caller's trap ends the process
    linux_crash_report(file, line, kind, what, 0, 0);
    // The caller traps next (SIGILL); the handler sees this thread as the owner and ends the process.
}

// siginfo_t: si_signo, si_errno, si_code (i32 each), then the union; si_addr at offset 16.
// ucontext_t on x86_64: uc_flags (8), uc_link (8), uc_stack (24), then mcontext's gregs[23] at 40
// in the kernel's sigcontext order: rsp 15, rip 16, err 19 (the page-fault error code: bit 1
// write, bit 4 instruction fetch).
// ucontext on arm64 (task 3-31): uc_flags, uc_link, uc_stack (24), uc_sigmask with its padding
// (128), then the 16-byte aligned sigcontext at 176: fault_address, regs[31], sp at 432, pc at 440.
// Its access kind is in an ESR record further on (not read: "accessing"). UBSan traps,
// __builtin_trap and the trap after an assert are brk instructions there: SIGTRAP.

// The end of a handled crash. Linux: exit_group(128 + signal). The Android runner: the previous
// action (debuggerd's) goes back and the handler returns into the faulting instruction. The APK
// (3-32c): the previous action is called (see the top). `info` and `context` are the handler's.
static void linux_crash_finish(i32 signal, void* info, void* context) {
#if defined(BMF_ANDROID_ACTIVITY)
    for (i32 i = 0; i < LINUX_CRASH_SIGNAL_COUNT; i++) {
        if (LINUX_CRASH_SIGNALS[i] != signal) continue;
        android_sigaction* previous = &linux_crash_previous[i];
        if (previous->flags & LINUX_SA_SIGINFO) {
            ((void (*)(i32, void*, void*))previous->handler)(signal, info, context);
        } else if ((u64)previous->handler > 1) {   // a plain handler (not SIG_DFL 0 or SIG_IGN 1)
            ((void (*)(i32))previous->handler)(signal);
        } else {
            sigaction(signal, previous, 0);   // the default again: the returning handler re-runs the fault into it
        }
    }
#elif BMF_OS_ANDROID
    (void)info; (void)context;
    for (i32 i = 0; i < LINUX_CRASH_SIGNAL_COUNT; i++)
        if (LINUX_CRASH_SIGNALS[i] == signal) linux_syscall4(LINUX_SYS_rt_sigaction, signal, (i64)&linux_crash_previous[i], 0, 8);
#else
    (void)info; (void)context;
    linux_syscall1(LINUX_SYS_exit_group, 128 + signal);
#endif
}

static void linux_crash_handler(i32 signal, void* info, void* context) {
    if (!linux_crash_enter()) { linux_crash_finish(signal, info, context); return; }   // the trap after an assert/panic, or a crash in the report
    i32 si_code = 0;
    u64 address = 0, rip = 0, rsp = 0, err = 0;
    bmf_memcpy(&si_code, (const u8*)info + 8, 4);
    bmf_memcpy(&address, (const u8*)info + 16, 8);
#if BMF_ARCH_X64
    const u8* gregs = (const u8*)context + 40;
    bmf_memcpy(&rsp, gregs + 15 * 8, 8);
    bmf_memcpy(&rip, gregs + 16 * 8, 8);
    bmf_memcpy(&err, gregs + 19 * 8, 8);
    const char* access = (err & 16) ? "executing" : (err & 2) ? "writing" : "reading";
#else
    bmf_memcpy(&rsp, (const u8*)context + 432, 8);
    bmf_memcpy(&rip, (const u8*)context + 440, 8);
    const char* access = "accessing";
    (void)err;
#endif
    static char detail[128];
    if (signal == LINUX_SIGSEGV && address + 65536 >= rsp && address <= rsp + 65536) {
        bmf_fmt_buf(detail, (i32)sizeof detail, "stack_overflow");   // the fault is at the stack pointer: the guard page below the stack
    } else if (signal == LINUX_SIGSEGV) {
        bmf_fmt_buf(detail, (i32)sizeof detail, "access_violation %s 0x%016lx", access, address);
    } else if (signal == LINUX_SIGBUS) {
        bmf_fmt_buf(detail, (i32)sizeof detail, "bus_error 0x%016lx (a mapped file shrank?)", address);
    } else if (signal == LINUX_SIGFPE) {
        bmf_fmt_buf(detail, (i32)sizeof detail, "%s", si_code == LINUX_FPE_INTDIV ? "int_divide_by_zero" : si_code == LINUX_FPE_INTOVF ? "int_overflow" : "float_exception");
    } else if (signal == LINUX_SIGABRT) {
        bmf_fmt_buf(detail, (i32)sizeof detail, "abort (abort() in a system library or the runtime)");   // the APK only
    } else {
        bmf_fmt_buf(detail, (i32)sizeof detail, "%s", signal == LINUX_SIGILL ? "illegal_instruction (UBSan trap or __builtin_trap)" : BMF_ARCH_X64 ? "breakpoint" : "breakpoint (UBSan trap, __builtin_trap or brk)");
    }
    linux_crash_report("?", 0, "exception", detail, linux_signal_name(signal), rip);
    linux_crash_finish(signal, info, context);
}

#if defined(BMF_ANDROID_ACTIVITY)
// The APK (3-32c): once per process, through libc's sigaction (ART's libsigchain in an app
// process), with the same flags as the raw path; the previous actions are kept for the chain.
static void linux_crash_install(void) {
    if (linux_crash.installed) return;   // a later engine start in the same process
    for (i32 i = 0; i < LINUX_CRASH_SIGNAL_COUNT; i++) {
        android_sigaction action;
        bmf_memset(&action, 0, sizeof action);
        action.handler = (void*)linux_crash_handler;
        action.flags = LINUX_SA_SIGINFO | LINUX_SA_ONSTACK | LINUX_SA_NODEFER;
        if (sigaction(LINUX_CRASH_SIGNALS[i], &action, &linux_crash_previous[i]) != 0) bmf_panic("android: sigaction failed");
        linux_crash.installed++;
    }
}
#else
static void linux_crash_install(void) {
    linux_crash_thread_begin(linux_crash_main_stack);
    for (i32 i = 0; i < LINUX_CRASH_SIGNAL_COUNT; i++) {
#if BMF_OS_ANDROID
        linux_syscall4(LINUX_SYS_rt_sigaction, LINUX_CRASH_SIGNALS[i], 0, (i64)&linux_crash_previous[i], 8);   // kept for the chain
#endif
        if (linux_signal_set(LINUX_CRASH_SIGNALS[i], linux_crash_handler) != 0) bmf_panic("linux: rt_sigaction failed");
        linux_crash.installed++;
    }
}
#endif
