#!/bin/bash
# Spike 3-30 (throwaway). Run from Git Bash: ./build.sh  (outputs in out/)
# 1. link stubs for bionic from imports.txt; 2. the NativeActivity library (and two planted
# variants: outline atomics on, 4 KiB segments); 3. llvm-readobj facts; 4. the APK through
# tools/apk (apk_spike.c, a CRT-free Windows program) and its own checks.
set -e
cd "$(dirname "$0")"
export MSYS_NO_PATHCONV=1
BIN="/c/Program Files/LLVM/bin"
CLANG="$BIN/clang"
READOBJ="$BIN/llvm-readobj"
NM="$BIN/llvm-nm"
mkdir -p out/stubs
T=--target=aarch64-linux-android26
CF=($T -std=c11 -ffreestanding -nostdlib -fno-builtin -fPIC -fvisibility=hidden -fno-stack-protector
    -fstack-clash-protection -ffp-contract=off -fno-fast-math -fno-asynchronous-unwind-tables -fno-unwind-tables
    -Wall -Wextra -Werror -O2)
LF=($T -fuse-ld=lld -nostdlib -shared -Wl,-soname,libbmf.so -Wl,-z,defs -Wl,-z,now -Wl,-z,relro
    -Wl,-z,noexecstack -Wl,--gc-sections -Wl,--hash-style=gnu -Wl,--build-id=sha1)

# 1. Stubs: per soname a C file with `void <symbol>(void) {}` per symbol, linked -shared -soname.
STUBS=()
while read -r so symbols; do
  case "$so" in ''|'#'*) continue;; esac
  c=out/stubs/$so.c
  echo "// generated from imports.txt: a link stub, no code runs" > $c
  for sym in $symbols; do echo "void $sym(void); void $sym(void) {}" >> $c; done
  "$CLANG" $T -fuse-ld=lld -nostdlib -ffreestanding -fPIC -O1 -shared -Wl,-soname,$so -Wl,--hash-style=gnu -Wl,--build-id=none $c -o out/stubs/$so
  STUBS+=(out/stubs/$so)
done < imports.txt

# 2. The library: -mno-outline-atomics (no compiler-rt for this target) and 16 KiB segments.
"$CLANG" "${CF[@]}" -mno-outline-atomics -c main.c -o out/main.o
"$CLANG" "${LF[@]}" -Wl,-z,max-page-size=16384 out/main.o "${STUBS[@]}" -o out/libbmf.so
# Planted variants: outline atomics on (clang's default for aarch64 Android), and 4 KiB pages.
"$CLANG" "${CF[@]}" -c main.c -o out/main_outline.o
"$CLANG" "${LF[@]}" -Wl,-z,max-page-size=16384 out/main_outline.o "${STUBS[@]}" -o out/libbmf_outline.so > out/outline_link.txt 2>&1 || echo "outline atomics: link failed (expected)"
"$CLANG" "${LF[@]}" -Wl,-z,max-page-size=4096 out/main.o "${STUBS[@]}" -o out/libbmf_4k.so

# 3. Facts.
{
  echo "== program headers (libbmf.so)"; "$READOBJ" --program-headers out/libbmf.so | grep -E "Type|Offset|VirtualAddress|Alignment|Flags" | tr -s ' '
  echo "== dynamic table"; "$READOBJ" --dynamic-table out/libbmf.so
  echo "== undefined"; "$NM" -D --undefined-only out/libbmf.so
  echo "== exported"; "$NM" -D --defined-only out/libbmf.so
  echo "== 4 KiB variant alignments"; "$READOBJ" --program-headers out/libbmf_4k.so | grep -E "Alignment" | tr -s ' '
  echo "== outline atomics link"; cat out/outline_link.txt
} > out/facts.txt
echo "facts: out/facts.txt"

# 4. The APK.
WIN=(--target=x86_64-pc-windows-msvc -std=c11 -march=x86-64-v2 -ffreestanding -nostdlib -fno-builtin-printf -ffp-contract=off
     -fno-fast-math -fno-math-errno -fno-asynchronous-unwind-tables -fuse-ld=lld -Wall -Wextra -Werror -Wconversion -Wshadow
     -Wno-unused-parameter -O1)
SDKLIB="C:/Program Files (x86)/Windows Kits/10/Lib/10.0.26100.0/um/x64"
"$CLANG" "${WIN[@]}" apk_spike.c -o out/apk_spike.exe -Wl,/entry:spike_entry -Wl,/subsystem:console "-L$SDKLIB" -lkernel32
./out/apk_spike.exe

# 5. The executable (the 3-31 headless runner's shape): PIE, PT_INTERP /system/bin/linker64.
"$CLANG" "${CF[@]}" -mno-outline-atomics -fPIE -c exe.c -o out/exe.o
"$CLANG" $T -fuse-ld=lld -nostdlib -pie -Wl,-e,_start -Wl,-z,now -Wl,-z,relro -Wl,-z,noexecstack -Wl,--gc-sections \
    -Wl,--hash-style=gnu -Wl,--build-id=sha1 -Wl,-z,max-page-size=16384 out/exe.o out/stubs/libc.so out/stubs/libdl.so -o out/game -v 2> out/exe_link.txt
{
  echo "== exe: link line (clang -v)"; grep -E "ld.lld" out/exe_link.txt
  echo "== exe: interpreter"; "$READOBJ" --string-dump=.interp out/game | grep "\["
  echo "== exe: program headers"; "$READOBJ" --program-headers out/game | grep -E "Type|Alignment" | tr -s ' '
  echo "== exe: dynamic table"; "$READOBJ" --dynamic-table out/game | grep -E "NEEDED|FLAGS|TEXTREL"
  echo "== exe: undefined"; "$NM" -D --undefined-only out/game
  echo "== exe: exported"; "$NM" -D --defined-only out/game
} >> out/facts.txt
echo "exe: out/game"
