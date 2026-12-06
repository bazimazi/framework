#!/bin/bash
# Spike 3-20: Vulkan exit cost (run in WSL)
cd "$(dirname "$0")/out"
for i in 1 2 3 4 5 6; do ./spike vk --fini | grep -E "done|rtld" | tr '\n' ' '; echo; done
