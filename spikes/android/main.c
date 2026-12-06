// Spike 3-30 (throwaway): the smallest NativeActivity library. No NDK header: our own declarations.
// It logs one line through liblog when the activity is created, and touches an atomic and a struct
// copy so the link shows what clang emits calls for without compiler-rt (__aarch64_* outline
// atomics unless -mno-outline-atomics; memcpy for the copy).
typedef unsigned long spike_size_t;
typedef struct spike_activity spike_activity;   // ANativeActivity (opaque here: no callbacks set)

extern int __android_log_write(int priority, const char* tag, const char* text);
enum { SPIKE_LOG_INFO = 4 };   // ANDROID_LOG_INFO

__attribute__((visibility("hidden"))) void* memcpy(void* dst, const void* src, spike_size_t n);
void* memcpy(void* dst, const void* src, spike_size_t n) {
    unsigned char* d = (unsigned char*)dst;
    const unsigned char* s = (const unsigned char*)src;
    for (spike_size_t i = 0; i < n; i++) d[i] = s[i];
    return dst;
}

typedef struct spike_big { int values[64]; } spike_big;
static spike_big spike_source = { { 1, 2, 3 } };
static int spike_counter;

__attribute__((visibility("default"))) void ANativeActivity_onCreate(spike_activity* activity, void* saved_state, spike_size_t saved_state_size);
void ANativeActivity_onCreate(spike_activity* activity, void* saved_state, spike_size_t saved_state_size) {
    (void)activity; (void)saved_state; (void)saved_state_size;
    volatile spike_big copy = spike_source;                        // a struct copy: memcpy
    int previous = __atomic_fetch_add(&spike_counter, copy.values[2], __ATOMIC_SEQ_CST);   // LSE or outline atomics
    __android_log_write(SPIKE_LOG_INFO, "bmf", previous == 0 ? "spike 3-30: ANativeActivity_onCreate reached (NDK-free, own APK writer)" : "spike 3-30: onCreate again");
}
