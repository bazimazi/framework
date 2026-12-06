#!/bin/bash
# Spike 3-20: everything except signals.sh (run in WSL: wsl.exe -d Ubuntu -- bash <path>/run.sh)
cd "$(dirname "$0")/out"
echo "== ELF facts (WSL binutils)"
readelf -lW spike | grep -E "INTERP|interpreter|LOAD|DYNAMIC|GNU_STACK|GNU_RELRO|Entry|Elf file type" 
readelf -dW spike
readelf -VW spike | sed -n '/Version needs/,$p'
echo "-- dynamic symbols, release:"; readelf --dyn-syms -W spike | tail -n +4
echo "-- dynamic symbols, debug (defined only):"; readelf --dyn-syms -W spike_debug | awk '$7 != "UND"' | tail -n +4
echo "-- relocations, release:"; readelf -rW spike | grep -cE "R_X86_64_RELATIVE"; readelf -rW spike | grep -vE "RELATIVE|^$|Relocation section|Offset"
echo "-- game.so undefined:"; readelf --dyn-syms -W game.so | awk '$7 == "UND" && $8 != ""'
echo "== ldd spike"; ldd ./spike
echo "== fallback"; ./spike_fallback info x | grep -v '^argv\|^auxv'; echo "exit=$?"
./spike_fallback thread-vk | grep -E "rc|vkCreateDevice|device 0|MXCSR"; echo "exit=${PIPESTATUS[0]}"
echo "== all, exit_group only"
t0=$(date +%s%N); ./spike all a > all.txt; rc=$?; t1=$(date +%s%N); echo "exit=$rc wall_ms=$(( (t1-t0)/1000000 ))"
echo "== all --fini (destroy calls + ld.so _dl_fini before exit_group)"
t0=$(date +%s%N); ./spike all --fini > all_fini.txt; rc=$?; t1=$(date +%s%N); echo "exit=$rc wall_ms=$(( (t1-t0)/1000000 ))"
grep -E "done|rtld_fini" all_fini.txt
echo "== vk timing, 5 runs each: exit_group only vs --fini"
for i in 1 2 3 4 5; do t0=$(date +%s%N); ./spike vk > /dev/null; a=$?; t1=$(date +%s%N); ./spike vk --fini > vkf.txt; b=$?; t2=$(date +%s%N); echo "run $i: exit_group ${a} $(( (t1-t0)/1000 )) us | fini ${b} $(( (t2-t1)/1000 )) us $(grep rtld vkf.txt)"; done
./spike vk | grep -E "us"
echo "== x11, 3 runs: window gone after exit_group?"
for i in 1 2 3; do ./spike x11 | grep -E "window|Expose"; done
echo "== startup: 1000 runs each"
for e in ./min_static ./min_dynamic "./spike min" "./spike_fallback min" /bin/true; do
  t0=$(date +%s%N); for i in $(seq 1000); do $e > /dev/null; done; t1=$(date +%s%N); echo "$e: $(( (t1-t0)/1000000 )) us/run"; done
echo "== LD_DEBUG=statistics"
LD_DEBUG=statistics ./spike min 2>&1 | grep -E "total startup|relocations|load"
LD_DEBUG=statistics ./min_dynamic 2>&1 | grep -E "total startup"
LD_DEBUG=statistics /bin/true 2>&1 | grep -E "total startup"
