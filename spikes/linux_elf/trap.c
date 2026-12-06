// Spike 3-20 (throwaway): built with -fsanitize=undefined -fsanitize-trap=undefined (as win64 debug).
__attribute__((visibility("hidden"), noinline)) int spike_ubsan_add(int a, int b) { return a + b; }
