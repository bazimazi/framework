// android_api.h: our own declarations of the Android system APIs the platform layer calls (task
// 3-32; D-02 and D-03 as amended by A-16 and A-17: no NDK headers, no native_app_glue, R1). Only
// what bmf uses is declared, written from the public NDK documentation of each type and function.
// The functions are linked through the stubs generated from android_imports.txt (liblog.so,
// libandroid.so: the APK's libbmf.so only); bionic's linker binds them to the phone's libraries.
//
// Layouts (arm64, LP64: pointers and size_t 8 bytes, int 4):
//   ANativeActivity: callbacks 0, vm 8, env 16, clazz 24, internalDataPath 32, externalDataPath 40,
//                    sdkVersion 48 (int, 4 bytes of padding after it), instance 56, assetManager 64,
//                    obbPath 72 (80 bytes).
//   ANativeActivityCallbacks: 16 function pointers in the order below (128 bytes).
// The JNI function table (JNIEnv is a pointer to it) is used by index (android_jni_*), so no
// struct of 233 function pointers is declared here; the indices are the JNI specification's
// (jni.h's JNINativeInterface order), the same on every JVM.
#ifndef BMF_ANDROID_API_H
#define BMF_ANDROID_API_H

#include "../../bmf.h"

// ---------------------------------------------------------------- opaque handles
typedef struct ANativeWindow ANativeWindow;
typedef struct AInputQueue AInputQueue;
typedef struct AInputEvent AInputEvent;
typedef struct ALooper ALooper;
typedef struct AAssetManager AAssetManager;
typedef struct AAsset AAsset;
typedef struct AConfiguration AConfiguration;
typedef void* android_jobject;   // jobject, jclass, jstring: local or global references
typedef void* android_jmethod;   // jmethodID
typedef void* android_jfield;    // jfieldID
typedef union android_jvalue { u8 z; i8 b; u16 c; i16 s; i32 i; i64 j; f32 f; f64 d; android_jobject l; } android_jvalue;
typedef const void* const* android_jni_env;   // JNIEnv: points at the function table
typedef struct android_rect { i32 left, top, right, bottom; } android_rect;   // ARect

struct ANativeActivity;
typedef struct ANativeActivityCallbacks {
    void (*onStart)(struct ANativeActivity* activity);
    void (*onResume)(struct ANativeActivity* activity);
    void* (*onSaveInstanceState)(struct ANativeActivity* activity, size_t* out_size);
    void (*onPause)(struct ANativeActivity* activity);
    void (*onStop)(struct ANativeActivity* activity);
    void (*onDestroy)(struct ANativeActivity* activity);
    void (*onWindowFocusChanged)(struct ANativeActivity* activity, i32 has_focus);
    void (*onNativeWindowCreated)(struct ANativeActivity* activity, ANativeWindow* window);
    void (*onNativeWindowResized)(struct ANativeActivity* activity, ANativeWindow* window);
    void (*onNativeWindowRedrawNeeded)(struct ANativeActivity* activity, ANativeWindow* window);
    void (*onNativeWindowDestroyed)(struct ANativeActivity* activity, ANativeWindow* window);
    void (*onInputQueueCreated)(struct ANativeActivity* activity, AInputQueue* queue);
    void (*onInputQueueDestroyed)(struct ANativeActivity* activity, AInputQueue* queue);
    void (*onContentRectChanged)(struct ANativeActivity* activity, const android_rect* rect);
    void (*onConfigurationChanged)(struct ANativeActivity* activity);
    void (*onLowMemory)(struct ANativeActivity* activity);
} ANativeActivityCallbacks;

typedef struct ANativeActivity {
    ANativeActivityCallbacks* callbacks;   // filled by ANativeActivity_onCreate
    void* vm;                              // JavaVM*
    android_jni_env* env;                  // JNIEnv* of the activity's (UI) thread only
    android_jobject clazz;                 // the NativeActivity Java object
    const char* internalDataPath;          // the app's private files folder (getFilesDir)
    const char* externalDataPath;
    i32 sdkVersion;
    void* instance;                        // ours
    AAssetManager* assetManager;
    const char* obbPath;
} ANativeActivity;

BMF_STATIC_ASSERT(sizeof(ANativeActivityCallbacks) == 16 * sizeof(void*), "ANativeActivityCallbacks: 16 function pointers");
BMF_STATIC_ASSERT(sizeof(void*) != 8 || sizeof(ANativeActivity) == 80, "ANativeActivity: 80 bytes on LP64");

// ---------------------------------------------------------------- liblog.so
enum { ANDROID_LOG_DEBUG = 3, ANDROID_LOG_INFO = 4, ANDROID_LOG_WARN = 5, ANDROID_LOG_ERROR = 6 };   // android_LogPriority
extern i32 __android_log_write(i32 priority, const char* tag, const char* text);

// ---------------------------------------------------------------- libandroid.so
enum {
    ANDROID_AASSET_MODE_BUFFER = 3,              // AASSET_MODE_BUFFER: a stored entry is mapped from the APK
    ANDROID_ALOOPER_PREPARE_ALLOW_NON_CALLBACKS = 1,
    ANDROID_ALOOPER_POLL_CALLBACK = -2,
    ANDROID_ALOOPER_EVENT_INPUT = 1,
    ANDROID_AWINDOW_FLAG_KEEP_SCREEN_ON = 0x80,
};
typedef i32 (*android_looper_callback)(i32 fd, i32 events, void* data);   // returns 1 to stay registered

extern void ANativeActivity_finish(ANativeActivity* activity);
extern void ANativeActivity_setWindowFlags(ANativeActivity* activity, u32 add_flags, u32 remove_flags);
extern i32 ANativeWindow_getWidth(ANativeWindow* window);
extern i32 ANativeWindow_getHeight(ANativeWindow* window);
extern void ANativeWindow_acquire(ANativeWindow* window);
extern void ANativeWindow_release(ANativeWindow* window);
// CPU drawing (3-32b: the placeholder frame while no GPU presents). ANativeWindow_Buffer: width,
// height, stride (pixels), format (WINDOW_FORMAT_RGBA_8888 1, RGBX_8888 2, RGB_565 4), bits, 6 reserved.
typedef struct android_window_buffer { i32 width, height, stride, format; void* bits; u32 reserved[6]; } android_window_buffer;
enum { ANDROID_WINDOW_FORMAT_RGBA_8888 = 1, ANDROID_WINDOW_FORMAT_RGBX_8888 = 2, ANDROID_WINDOW_FORMAT_RGB_565 = 4 };
extern i32 ANativeWindow_lock(ANativeWindow* window, android_window_buffer* out_buffer, android_rect* in_out_dirty);
extern i32 ANativeWindow_unlockAndPost(ANativeWindow* window);
extern AAsset* AAssetManager_open(AAssetManager* manager, const char* name, i32 mode);
extern const void* AAsset_getBuffer(AAsset* asset);
extern i64 AAsset_getLength64(AAsset* asset);
extern i32 AAsset_isAllocated(AAsset* asset);   // 1: the buffer is a copy (a compressed entry), 0: mapped
extern void AAsset_close(AAsset* asset);
extern ALooper* ALooper_prepare(i32 options);
extern ALooper* ALooper_forThread(void);
extern i32 ALooper_addFd(ALooper* looper, i32 fd, i32 ident, i32 events, android_looper_callback callback, void* data);
extern i32 ALooper_removeFd(ALooper* looper, i32 fd);
extern void AInputQueue_attachLooper(AInputQueue* queue, ALooper* looper, i32 ident, android_looper_callback callback, void* data);
extern void AInputQueue_detachLooper(AInputQueue* queue);
extern i32 AInputQueue_getEvent(AInputQueue* queue, AInputEvent** out_event);
extern i32 AInputQueue_preDispatchEvent(AInputQueue* queue, AInputEvent* event);
extern void AInputQueue_finishEvent(AInputQueue* queue, AInputEvent* event, i32 handled);
// Input events (3-32b): AINPUT_EVENT_TYPE_KEY 1, AINPUT_EVENT_TYPE_MOTION 2.
enum { ANDROID_AINPUT_EVENT_TYPE_KEY = 1, ANDROID_AINPUT_EVENT_TYPE_MOTION = 2 };
extern i32 AInputEvent_getType(const AInputEvent* event);
extern i32 AInputEvent_getSource(const AInputEvent* event);
extern i32 AInputEvent_getDeviceId(const AInputEvent* event);
extern i32 AKeyEvent_getAction(const AInputEvent* key_event);
extern i32 AKeyEvent_getKeyCode(const AInputEvent* key_event);
extern i32 AKeyEvent_getRepeatCount(const AInputEvent* key_event);
extern i32 AMotionEvent_getAction(const AInputEvent* motion_event);
extern size_t AMotionEvent_getPointerCount(const AInputEvent* motion_event);
extern i32 AMotionEvent_getPointerId(const AInputEvent* motion_event, size_t pointer_index);
extern i32 AMotionEvent_getToolType(const AInputEvent* motion_event, size_t pointer_index);
extern f32 AMotionEvent_getX(const AInputEvent* motion_event, size_t pointer_index);
extern f32 AMotionEvent_getY(const AInputEvent* motion_event, size_t pointer_index);
extern f32 AMotionEvent_getPressure(const AInputEvent* motion_event, size_t pointer_index);
extern f32 AMotionEvent_getAxisValue(const AInputEvent* motion_event, i32 axis, size_t pointer_index);
// The configuration's density (3-32b): dpi, 160 = scale 1; 0 default, 0xfffe any, 0xffff none.
extern AConfiguration* AConfiguration_new(void);
extern void AConfiguration_delete(AConfiguration* config);
extern void AConfiguration_fromAssetManager(AConfiguration* out, AAssetManager* manager);
extern i32 AConfiguration_getDensity(AConfiguration* config);

// ---------------------------------------------------------------- signals (task 3-32c: the APK only)
// D-03 as amended 2026-12-06: the APK installs its crash handlers through libc's sigaction (the
// stub in android_imports.txt marks it `apk:`), which ART's libsigchain interposes in an app
// process, so ART's own SIGSEGV/SIGBUS handlers (implicit null and stack-overflow checks) stay
// first; the adb shell runner and Linux use the raw rt_sigaction. bionic's struct sigaction on LP64
// (its own order, not the kernel's linux_sigaction): sa_flags (int, then 4 bytes of padding), the
// handler union at 8 (sa_sigaction with SA_SIGINFO, else sa_handler: SIG_DFL 0, SIG_IGN 1), sa_mask
// (sigset_t: one 64-bit word on arm64) at 16, sa_restorer at 24; 32 bytes. Checked against the
// arm64 libc.so's sigaction on the emulator (docs/decisions.md 2026-12-06, 3-32c).
typedef struct android_sigaction {
    i32 flags;
    i32 padding;
    void* handler;
    u64 mask;
    void* restorer;
} android_sigaction;
BMF_STATIC_ASSERT(sizeof(android_sigaction) == 32 && offsetof(android_sigaction, handler) == 8 && offsetof(android_sigaction, mask) == 16 &&
                      offsetof(android_sigaction, restorer) == 24,
                  "bionic's struct sigaction on LP64");
extern i32 sigaction(i32 signal, const android_sigaction* action, android_sigaction* old);   // 0, or -1 (errno)

// ---------------------------------------------------------------- JNI (the function table by index)
// jni.h's JNINativeInterface: four reserved slots, then the functions in the specification's order.
// Only the 'A' call variants are used (arguments in a jvalue array, no C varargs through a table).
enum {
    ANDROID_JNI_FIND_CLASS = 6,
    ANDROID_JNI_EXCEPTION_CLEAR = 17,
    ANDROID_JNI_DELETE_LOCAL_REF = 23,
    ANDROID_JNI_GET_OBJECT_CLASS = 31,
    ANDROID_JNI_GET_METHOD_ID = 33,
    ANDROID_JNI_CALL_OBJECT_METHOD_A = 36,
    ANDROID_JNI_CALL_VOID_METHOD_A = 63,
    ANDROID_JNI_NEW_STRING_UTF = 167,
    ANDROID_JNI_GET_STRING_UTF_CHARS = 169,        // task 3-35 (the intent extra)
    ANDROID_JNI_RELEASE_STRING_UTF_CHARS = 170,
    ANDROID_JNI_EXCEPTION_CHECK = 228,
};

#endif
