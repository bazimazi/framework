# Spike 3-20: CRT-free dynamic ELF

Date: 2026-12-05. Toolchain: clang 23.1.6 and ld.lld on Windows (no compiler-rt for Linux). Target machine: WSL2 Ubuntu 24.04.3 (kernel 6.6.87.2-microsoft-standard-WSL2, glibc 2.39), WSLg (X11 `:0`, Wayland `wayland-0`), Vulkan loader 1.3.275 with lavapipe (Mesa, LLVM 19.1.1), i9-14900K. Spike code: `spikes/linux_elf/` (throwaway): `build.sh` (Git Bash: stubs, all links), `checks.sh` (host-side checks), `run.sh`, `signals.sh`, `startup.sh`, `vkexit.sh` (run in WSL with `wsl.exe -d Ubuntu -- bash /mnt/c/.../<script>`).

## Result: A-16 works as approved; the fallback is not needed

An exe cross-built on Windows with `-nostdlib`, started by glibc's `ld-linux-x86-64.so.2` at our own `_start` (no `__libc_start_main`, no libc code linked in), loads lavapipe and creates a Vulkan device, creates pthreads that call into glibc and Mesa, maps an X11 window and does a Wayland registry roundtrip, catches UBSan traps with its own signal handler and restorer, and exits with `exit_group`. Every library call works because in a dynamic process ld.so itself initializes glibc before it jumps to the entry point: it sets up the main thread's TCB and TLS (`fs:0`), runs libc's early initialization and the initializers of every DT_NEEDED library (afterwards glibc's `environ` equals our envp, measured below). What `__libc_start_main` adds for a dynamic exe is only: registering `rtld_fini` with `atexit`, running the exe's own `.init_array` (we have none), `LD_AUDIT` preinit hooks, and the setjmp buffer that lets `pthread_exit` be called on the main thread. None of them is used.

One wording point (proposal, R8): A-16 lists "`pthread_create` with its attribute calls". The runtime also needs `pthread_join` (`bmf_platform_thread_join` joins the job workers at shutdown; only glibc can free a thread's stack and TCB). Proposed D-03 wording: "`dlopen`, `dlsym`, `dlerror`, `pthread_create` and `pthread_join`, with the `pthread_attr_*` calls".

## Exact recipe

Symbol list (`imports.txt`, `<soname> <version> <symbol>`; link order of the stubs = DT_NEEDED order):
```
libpthread.so.0 GLIBC_2.2.5 pthread_create pthread_join pthread_attr_init pthread_attr_setstacksize pthread_attr_destroy
libdl.so.2      GLIBC_2.2.5 dlopen dlsym dlerror
libc.so.6       GLIBC_2.2.5 (none on the main path; __libc_start_main only for the fallback)
```
Stub generation, per soname (0.1 s each; regenerate only when the list changes): a C file with `void <symbol>(void) {}` per symbol and a version script `GLIBC_2.2.5 { global: <symbols>; local: *; };`, then
```
clang --target=x86_64-linux-gnu -fPIC -O1 -nostdlib -c libdl.so.2.c -o libdl.so.2.o
ld.lld -shared -soname libdl.so.2 --version-script libdl.so.2.map --hash-style=gnu --build-id=none libdl.so.2.o -o stubs/libdl.so.2
```
`GLIBC_2.2.5` is the x86_64 baseline version: before glibc 2.34 these symbols live exactly there (dlopen in libdl.so.2, pthread_* in libpthread.so.0); from 2.34 they live in libc.so.6 as compat versions (`dlopen@GLIBC_2.2.5` next to `dlopen@@GLIBC_2.34`, checked with readelf on 2.39) and libdl.so.2/libpthread.so.0 are empty libraries that still define the version, so the same binary resolves on both layouts. Old glibc was not available to run here (open risk 1).

Compile (all runtime files; debug adds `-O0 -g -fsanitize=undefined -fsanitize-trap=undefined`, release `-O2`):
```
--target=x86_64-linux-gnu -std=c11 -march=x86-64-v2 -ffreestanding -nostdlib -fno-builtin
-fPIE -fvisibility=hidden -fno-stack-protector -fstack-clash-protection -ffp-contract=off -fno-fast-math
-fno-asynchronous-unwind-tables -fno-unwind-tables
```
Link (what build.sh runs; `clang --target=x86_64-linux-gnu -fuse-ld=lld -nostdlib -pie -Wl,...` produces the same file: the driver adds `--hash-style=gnu --eh-frame-hdr -m elf_x86_64 -pie -dynamic-linker /lib64/ld-linux-x86-64.so.2` and no `-L` paths):
```
ld.lld -pie --dynamic-linker=/lib64/ld-linux-x86-64.so.2 -e _start -z now -z relro -z noexecstack
       --hash-style=gnu --gc-sections --build-id=none main.o ... stubs/libpthread.so.0 stubs/libdl.so.2 stubs/libc.so.6 -o game
debug exe: add --export-dynamic-symbol='bmf_*'
game.so:   ld.lld -shared -soname game.so -z now -z relro --hash-style=gnu game.o -o game.so   (compiled with -fPIC instead of -fPIE)
```
Notes for 3-21:
- `-mno-outline-atomics` is aarch64-only: on x86_64 clang prints `'x86_64' does not support '-mno-outline-atomics'`, an error under `-Werror`. Put it in the android-arm64/linux-arm64 tables only.
- `-fstack-clash-protection` emits inline probes (`subq $0x1000,%rsp; movq $0,(%rsp)` loop for a 64 KiB frame), no call: Linux needs no `__chkstk`.
- With `-fvisibility=hidden` nothing is exported even with a whole `--export-dynamic` (checked: only the `visibility("default")` `bmf_spike_export` appears). The mem functions are hidden; the planted `memcpy` export for 3-21 therefore needs both a default-visibility `memcpy` and an export flag.
- `game.so` must carry its own hidden mem functions: its undefined dynamic symbols must be `bmf_*` only, or they bind to glibc's at dlopen time.
- `llvm-readobj --needed-libs` prints the libraries sorted; check the order with `--dynamic-table`.

## 1. Our `_start` under the system loader

Yes. `_start` is 6 instructions (`xor %ebp,%ebp; mov %rsp,%rdi; mov %rdx,%rsi; and $-16,%rsp; call spike_entry; hlt`); argc, argv, envp and auxv are read from the stack, `rdx` is ld.so's `_dl_fini`. ELF facts (WSL readelf, release spike):
- `Elf file type is DYN (Position-Independent Executable file)`, `[Requesting program interpreter: /lib64/ld-linux-x86-64.so.2]`.
- DT_NEEDED in order `libpthread.so.0`, `libdl.so.2`, `libc.so.6`; `FLAGS BIND_NOW`, `FLAGS_1 NOW PIE`; no TEXTREL; GNU_RELRO; GNU_STACK `RW` (not executable).
- Dynamic symbols: only the 8 undefined `dlsym@GLIBC_2.2.5 ... pthread_join@GLIBC_2.2.5`; relocations: 7 `R_X86_64_RELATIVE` + 8 `R_X86_64_JUMP_SLOT`. VERNEED names libpthread.so.0 and libdl.so.2 with `GLIBC_2.2.5`.
- `ldd ./spike` resolves all three to `/lib/x86_64-linux-gnu/`.
- `spike info a "b c"`: `argc 4`, argv exact, `envp count 22`, `auxv count 22`, AT_PAGESZ 4096, AT_SECURE 0, AT_SYSINFO_EHDR found, AT_MINSIGSTKSZ 1776. glibc's own state: `dlsym(RTLD_DEFAULT,"environ")` equals our envp; `__errno_location()` and `fs:0` (TCB self pointer) valid on the main thread; MXCSR at `_start` 0x1F80.
- A stray libc call fails the link naming the symbol: `ld.lld: error: undefined symbol: strlen >>> referenced by stray.c`.

## 2. Vulkan through dlopen

Yes, on the main thread and on a pthread. `dlopen("libvulkan.so.1")` 0.1 ms warm (1.9 ms cold), `vkCreateInstance` 11 to 15 ms warm (191 ms on the very first cold run: lavapipe and LLVM loaded from disk), `vkEnumeratePhysicalDevices` 1 device `llvmpipe (LLVM 19.1.1, 256 bits) api 1.4.305 type 4` (CPU; the Intel, radeon, nouveau, virtio and gfxstream ICDs on the system find no device and are skipped silently), 1 queue family flags 0xF, `vkCreateDevice` 0 in 8 to 16 ms, `vkGetDeviceQueue` and `vkQueueWaitIdle` 0. Vulkan structs, the loader entry and every function pointer are our own declarations.

## 3. A pthread calling into the loaded library

Yes. `pthread_create` with `pthread_attr_init` + `pthread_attr_setstacksize(1 MiB)` returns 0; `pthread_join` returns the thread's value (0x5eed). On the worker: its own `fs:0` TCB and `__errno_location` (different from main's), its own `dlerror` text (`libdoes-not-exist.so.9: cannot open shared object file...`) while main's `dlerror()` stays null, and the full Vulkan sequence of question 2 (`thread-vk`). MXCSR: main set 0x9FC0 (FTZ+DAZ) before `pthread_create`; the worker inherited 0x9FC0, so every thread start must set 0x1F80 itself (it read back 0x1F80 after `ldmxcsr`).

## 4. X11 window and Wayland under WSLg

Yes. X11 through `dlopen("libX11.so.6")`: `XOpenDisplay(NULL)` connects to `:0` (DISPLAY read by libX11 through glibc's `environ`), `XCreateSimpleWindow` 320x180, `XSelectInput(Exposure|StructureNotify)`, `XMapWindow`, `XNextEvent` until MapNotify and Expose: 1 to 5 ms from dlopen to Expose. Wayland through `dlopen("libwayland-client.so.0")`: `wl_display_connect(NULL)`, `wl_display_get_registry` done as the header's inline does it (variadic `wl_proxy_marshal_flags` with `dlsym`'d `wl_registry_interface`), `wl_proxy_add_listener`, `wl_display_roundtrip` = 23: 21 globals including `wl_compositor v4`, `wl_shm v1`, `xdg_wm_base v1`, `wl_seat v7` (connect to roundtrip 37 to 68 ms on WSLg).

## 5. Raw syscalls and the vDSO

`write` (all output), `mmap` (1 GiB `PROT_NONE|MAP_NORESERVE` reserve), `mprotect` (64 KiB commit, written), `madvise(MADV_DONTNEED)` (page reads back 0), `munmap`, `futex` (`FUTEX_WAIT_PRIVATE`/`FUTEX_WAKE_PRIVATE`: the worker wakes main; ping-pong round trip 0.2 to 19 µs, noisy under WSL2), `gettid`, `readlink("/proc/self/exe")`, `rt_sigaction`, `sigaltstack`, `exit_group` all work as raw `syscall` instructions. `clock_gettime`: `__vdso_clock_gettime@LINUX_2.6` found from AT_SYSINFO_EHDR by our own lookup (PT_LOAD bias, PT_DYNAMIC, DT_HASH symbol count with a DT_GNU_HASH fallback, DT_VERSYM/DT_VERDEF version match; ~60 lines). CLOCK_MONOTONIC: **vDSO 12.6 to 12.7 ns per call** (10 M calls), **syscall 82 to 99 ns per call** (1 M calls); CLOCK_REALTIME seconds agree.

## 6. Exit through `exit_group`

Works with every library still live: `spike all` (Vulkan device, X11 window, Wayland connection, a joined thread) exits 0 with no output, hang or crash, across all runs. Skipping destructors is harmless here: the kernel closes the X11 and Wayland sockets and the servers drop the client's resources (X protocol default close-down mode DestroyAll; the next run gets the same window id 0x600001, so the previous client was gone); lavapipe's worker threads die with the process. Measured costs if we did clean up: `vkDestroyDevice` + `vkDestroyInstance` 1.8 to 2.3 ms; ld.so's destructors (calling the `rdx` value from `_start`, `_dl_fini`) 0.22 to 0.29 ms after Vulkan, 4.7 to 7.3 ms after Vulkan + X11 + Wayland; the destroy-then-`_dl_fini` path also exits 0. Recommendation: crashes and `quit` end with `exit_group` only; never call `_dl_fini`. Keep the GPU backend's normal shutdown (`vkDeviceWaitIdle`, destroy device and instance) on a clean quit so a driver can finish background work such as shader-cache writes (not observable here: no pipelines were compiled; open risk 3). Library output through glibc stdio is not flushed by `exit_group`; stderr is unbuffered, and nothing may write to stdout anyway (protocol channel).

## 7. UBSan trap caught by our own handler

Yes. `rt_sigaction` (raw, kernel struct `{handler, flags, restorer, mask}`, sigsetsize 8) with `SA_SIGINFO|SA_ONSTACK|SA_RESTORER` and our restorer (`mov $15,%eax; syscall`: rt_sigreturn), plus `sigaltstack` (64 KiB, static). Results (release and debug, `signals.sh`):
- UBSan signed add overflow (`-fsanitize=undefined -fsanitize-trap=undefined`): clang emits `jo` to `67 0f b9 00` (`ud1l (%eax),%eax`; the check kind is in the ModRM/displacement, 0 = add overflow), delivered as SIGILL code 2 (ILL_ILLOPN) with `rip` = the ud1 address; the handler prints the crash line and exits 70.
- `ud2` resumed: the handler advances `rip` by 2 and returns; execution continues after the trap ("resumed after ud2 through spike_restorer"), so our restorer is correct (x86_64 requires one: without SA_RESTORER the kernel cannot build the frame).
- Null write: SIGSEGV code 1, `addr 0x10`. Stack overflow by recursion: SIGSEGV at the guard page, handled on the alternate stack (`handler_rsp` inside the static altstack).
- Handlers installed before loading Vulkan, X11 and Wayland are still ours afterwards (5/5 read back with `rt_sigaction`).

## 8. Startup time and binary size

Startup, measured by the spike itself (`spike exec PATH`: raw fork + execve + wait4, 1000 runs, files on the Linux file system; three rounds):

| Program | min µs | mean µs |
|---|---|---|
| `min_static` (no PT_INTERP, write + exit_group) | 96 to 102 | 120 to 139 |
| `min_dynamic` (same code, PT_INTERP + the 3 DT_NEEDED) | 257 to 260 | 317 to 353 |
| `spike min` (own `_start`) | 267 to 279 | 320 to 415 |
| `spike_fallback min` (`__libc_start_main`) | 266 to 274 | 318 to 392 |
| `/bin/true` (Ubuntu's, gcc + glibc) | 239 to 247 | 284 to 353 |

The dynamic loader costs about 160 µs per start (mapping and relocating libc), the same as any glibc program; `LD_DEBUG=statistics` reports 45 000 to 62 000 cycles inside ld.so (106 relocations, 7 relative). Our `_start` and `__libc_start_main` start equally fast. Running from `/mnt/c` (9P) adds about 1 ms per exec (`spike min` 0.96 ms min there): the 3-23 gate starts one process per replay, so that is about 1 ms per replay (copying the exe to the Linux file system first would remove it, if it ever matters).

Sizes (bytes): `min_dynamic` 2 168 vs `min_static` 1 144 (the dynamic headers cost about 1 KiB); spike release 44 136 (-O2, `.text` 35 379), debug 75 776 (-O0 -g, UBSan), fallback 43 720; stubs 2 240 to 2 704 each; `game.so` 2 304. The 300 KB release budget is unaffected.

## 9. Fallback: `_start` calling `__libc_start_main`

Not needed: questions 2 to 4 pass with our own `_start`. Built and checked anyway so it is ready: `_start` as glibc's `start.S` (`pop %rsi; mov %rsp,%rdx; and $-16,%rsp; push %rax; push %rsp; xor %r8d,%r8d; xor %ecx,%ecx; lea main,%rdi; call *__libc_start_main@GOTPCREL(%rip)`) with `__libc_start_main@GLIBC_2.2.5` from the libc.so.6 stub. `info` and `thread-vk` give the same results (environ, TCB, MXCSR inheritance, Vulkan on a worker); startup is the same (266 to 274 µs min).

## Debug hot reload path (input for 3-22b)

The debug exe linked with `--export-dynamic-symbol='bmf_*'` exports exactly `bmf_spike_export`; `game.so` (undefined: `bmf_spike_export` only) loads with `dlopen(<exe dir from /proc/self/exe>/game.so, RTLD_NOW)` and `game_entry(7)` returns 22 through the exe's export. The release exe exports nothing, and the same dlopen fails with `undefined symbol: bmf_spike_export`, which is the intended release behavior.

## Open risks

1. Older glibc (2.17 to 2.33, where dlopen is in libdl.so.2 and pthread_* in libpthread.so.0) was not run; the versioned references match that layout by construction. musl distributions (Alpine) are out of scope: their PT_INTERP differs.
2. Android (bionic `linker64`) was not tested; its executables normally enter through `__libc_init`, and the headless runner of 3-3x should be checked the same way on a device (or the fallback used there).
3. Shader-cache writes by a driver at `exit_group`: unobserved here; mitigated by keeping the clean Vulkan shutdown on `quit`.
4. Timings under WSL2 are noisy (another agent's test suite ran at the same time); the vDSO/syscall ratio and the startup ranking were stable across runs.
