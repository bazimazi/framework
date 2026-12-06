#!/bin/bash
# Spike 3-20: host-side checks (Git Bash, after build.sh): what 3-21's linux_elf host check can use.
cd "$(dirname "$0")"
export MSYS_NO_PATHCONV=1
B="/c/Program Files/LLVM/bin"
echo "== PT_INTERP, DT_NEEDED (in order), FLAGS"; "$B/llvm-objdump" -s -j .interp out/spike | tail -2
"$B/llvm-readobj" --dynamic-table out/spike | grep -E "NEEDED|FLAGS|TEXTREL"
echo "== dynamic undefined (release) / defined (debug)"; "$B/llvm-nm" -D --undefined-only out/spike; "$B/llvm-nm" -D --defined-only out/spike_debug
echo "== undefined in game.so"; "$B/llvm-nm" -D --undefined-only out/game.so
echo "== planted: a stray libc call (strlen) must fail the link"
echo 'extern unsigned long strlen(const char*); __attribute__((visibility("hidden"))) unsigned long stray(const char* s) { return strlen(s); }' > out/stray.c
"$B/clang" --target=x86_64-linux-gnu -O2 -ffreestanding -nostdlib -fPIE -fvisibility=hidden -c out/stray.c -o out/stray.o
"$B/ld.lld" -pie --dynamic-linker=/lib64/ld-linux-x86-64.so.2 -e _start -z now out/main.o out/trap.o out/stray.o out/stubs/libpthread.so.0 out/stubs/libdl.so.2 out/stubs/libc.so.6 -o out/stray_exe; echo "link rc=$?"
echo "== -fstack-clash-protection: inline probes, no call"
"$B/clang" --target=x86_64-linux-gnu -std=c11 -march=x86-64-v2 -O2 -ffreestanding -nostdlib -fPIE -fno-stack-protector -fstack-clash-protection -fno-asynchronous-unwind-tables -c probe.c -o out/probe.o && "$B/llvm-objdump" -d --no-show-raw-insn out/probe.o | sed -n '/<big_frame>/,/retq/p'
echo "== UBSan trap encoding"; "$B/llvm-objdump" -d out/trap.o | sed -n '/<spike_ubsan_add>/,/ud1/p'
echo "== -mno-outline-atomics is aarch64-only (x86_64: warning, an error under -Werror)"
echo 'int f(int* p) { return __atomic_fetch_add(p, 1, 5); }' > out/at.c; "$B/clang" --target=x86_64-linux-gnu -O2 -Werror -mno-outline-atomics -c out/at.c -o out/at.o; echo "rc=$?"
echo "== the clang driver's link line for the same inputs"
"$B/clang" -### --target=x86_64-linux-gnu -fuse-ld=lld -nostdlib -pie -Wl,-e,_start out/main.o out/stubs/libc.so.6 -o out/x 2>&1 | tail -1
echo "== sizes"; "$B/llvm-size" out/spike out/spike_debug out/spike_fallback out/min_dynamic out/min_static out/game.so out/stubs/*.so.*[0-9]; ls -l out/spike out/spike_debug out/spike_fallback out/min_dynamic out/min_static | awk '{print $5, $9}'
