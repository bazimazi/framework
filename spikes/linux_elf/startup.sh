#!/bin/bash
# Spike 3-20: startup timing on the Linux file system (the 9P /mnt/c mount adds ~1 ms per exec)
rm -rf /tmp/bmf_spike && cp -r "$(dirname "$0")/out" /tmp/bmf_spike && cd /tmp/bmf_spike
for round in 1 2 3; do
  for e in ./min_static ./min_dynamic "./spike min" "./spike_fallback min" /bin/true; do ./min_static >/dev/null; ./spike exec $e | grep '^exec'; done
done
echo "== from /mnt/c"
cd "$(dirname "$0")/out" 2>/dev/null || cd /mnt/c/dev/github/bazimazi/framework/spikes/linux_elf/out
./spike exec ./min_static | grep '^exec'; ./spike exec ./spike min | grep '^exec'
echo "== ld.so statistics"
for i in 1 2 3; do LD_DEBUG=statistics /tmp/bmf_spike/spike min 2>&1 | grep "total startup"; done
