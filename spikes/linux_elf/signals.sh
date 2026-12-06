#!/bin/bash
# Spike 3-20: signal tests (run in WSL)
cd "$(dirname "$0")/out"
for t in ud2 trap segv overflow; do for e in spike spike_debug; do echo "== $e $t"; ./$e $t | grep -v '^vdso'; echo "exit=${PIPESTATUS[0]}"; done; done
