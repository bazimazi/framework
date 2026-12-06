// Spike 3-20 (throwaway): stands in for the debug game.so; bmf_* resolve to the exe's exports at dlopen.
extern int bmf_spike_export(int v);
__attribute__((visibility("default"))) int game_entry(int v) { return bmf_spike_export(v) + 1; }
