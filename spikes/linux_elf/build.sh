#!/bin/bash
# Spike 3-20 (throwaway). Run from Git Bash: ./build.sh  (outputs in out/)
set -e
cd "$(dirname "$0")"
export MSYS_NO_PATHCONV=1
BIN="/c/Program Files/LLVM/bin"
CLANG="$BIN/clang"
LLD="$BIN/ld.lld"
mkdir -p out/stubs
CF=(--target=x86_64-linux-gnu -std=c11 -march=x86-64-v2 -ffreestanding -nostdlib -fno-builtin
    -fPIE -fvisibility=hidden -fno-stack-protector -fstack-clash-protection -ffp-contract=off -fno-fast-math
    -fno-asynchronous-unwind-tables -fno-unwind-tables -Wall -Wextra -Werror)
LF=(-pie --dynamic-linker=/lib64/ld-linux-x86-64.so.2 -e _start -z now -z relro -z noexecstack
    --hash-style=gnu --gc-sections --build-id=none)

# 1. Stubs from imports.txt: one C file and one version script per soname, linked with ld.lld -shared.
sonames=$(grep -v '^#' imports.txt | awk 'NF==3 {print $1}' | awk '!seen[$0]++')
STUBS=()
for so in $sonames; do
  c=out/stubs/$so.c; map=out/stubs/$so.map
  echo "// generated from imports.txt" > $c
  for ver in $(grep -v '^#' imports.txt | awk -v s=$so '$1==s {print $2}' | sort -u); do
    echo "$ver { global:" > $map
    for sym in $(grep -v '^#' imports.txt | awk -v s=$so -v v=$ver '$1==s && $2==v {print $3}'); do
      echo "void $sym(void) {}" >> $c
      echo "  $sym;" >> $map
    done
    echo "local: *; };" >> $map
  done
  "$CLANG" --target=x86_64-linux-gnu -fPIC -O1 -nostdlib -c $c -o out/stubs/$so.o
  "$LLD" -shared -soname $so --version-script $map --hash-style=gnu --build-id=none out/stubs/$so.o -o out/stubs/$so
  STUBS+=(out/stubs/$so)
done

# 2. The spike exe: release (-O2) and debug (-O0 -g, UBSan trap everywhere, bmf_* exported for game.so).
"$CLANG" "${CF[@]}" -O2 -c main.c -o out/main.o
"$CLANG" "${CF[@]}" -O2 -fsanitize=undefined -fsanitize-trap=undefined -c trap.c -o out/trap.o
"$LLD" "${LF[@]}" out/main.o out/trap.o "${STUBS[@]}" -o out/spike
"$CLANG" "${CF[@]}" -O0 -g -fsanitize=undefined -fsanitize-trap=undefined -c main.c -o out/main_debug.o
"$CLANG" "${CF[@]}" -O0 -g -fsanitize=undefined -fsanitize-trap=undefined -c trap.c -o out/trap_debug.o
"$LLD" "${LF[@]}" --export-dynamic-symbol='bmf_*' out/main_debug.o out/trap_debug.o "${STUBS[@]}" -o out/spike_debug

# 3. game.so for the reload path: undefined bmf_* stay for dlopen time (lld allows them in -shared).
"$CLANG" "${CF[@]/-fPIE/-fPIC}" -O2 -c game.c -o out/game.o
"$LLD" -shared -soname game.so -z now -z relro --hash-style=gnu --build-id=none out/game.o -o out/game.so

# 4. Fallback (question 9): _start -> __libc_start_main.
"$CLANG" "${CF[@]}" -O2 -DUSE_LIBC_START_MAIN -c main.c -o out/main_fallback.o
"$LLD" "${LF[@]}" out/main_fallback.o out/trap.o "${STUBS[@]}" -o out/spike_fallback

# 5. Baselines: smallest dynamic exe (same three DT_NEEDED) and a static one (no PT_INTERP).
"$CLANG" "${CF[@]}" -c min.c -o out/min.o
"$LLD" "${LF[@]}" out/min.o "${STUBS[@]}" -o out/min_dynamic
"$LLD" -static -e _start -z noexecstack --build-id=none out/min.o -o out/min_static
echo built
