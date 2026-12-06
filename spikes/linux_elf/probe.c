// Spike 3-20 (throwaway): a 64 KiB frame, to see what -fstack-clash-protection emits (no __chkstk on Linux).
void consume(volatile char* p);
__attribute__((visibility("hidden"))) int big_frame(int i) { volatile char buffer[65536]; buffer[i] = 1; consume(buffer); return buffer[0]; }
