// tests/apple/objc_probe.c: the Objective-C bridge's probe (task 3-41). build.c's host check
// apple_build compiles it for macOS arm64 and x86_64 (one universal file) and iOS arm64, links it
// against the .tbd stubs and checks the imports (x86_64 imports objc_msgSend_stret, arm64 does
// not). On a Mac (O-9) it runs: it registers the selector and class tables, calls Foundation
// through the call-shape wrappers (scalar, double and object returns), makes a class of its own at
// run time with a method that takes and returns a CGRect, and calls it through apple_msg_rect_rect:
// on x86_64 that goes through objc_msgSend_stret and the IMP gets the hidden result pointer, so a
// wrong call shape returns garbage or crashes. It prints one line and exits 0 when every check
// holds:  objc_probe ok arch=<arm64|x86_64> cpus=<n> rect=2,4,6,8 point=1.5,-2 size=3,4 bool=1
// Run on the Mac: `out/test/apple/objc_probe`, `arch -x86_64 out/test/apple/objc_probe`.
#include "src/bmf.h"
#include "src/base/base_builtins.c"   // memcpy and friends: the probe links no C library
#include "src/platform/apple/apple_objc.h"

extern __attribute__((noreturn)) void _exit(i32 code);
extern i64 write(i32 fd, const void* data, u64 size);

static char probe_line[256];
static i32 probe_length;

static void probe_put(const char* s) { while (*s && probe_length < (i32)sizeof probe_line - 1) probe_line[probe_length++] = *s++; }
static void probe_put_i64(i64 v) {
    char digits[24];
    i32 n = 0;
    b32 negative = v < 0;
    u64 u = negative ? (u64)(-(v + 1)) + 1 : (u64)v;
    do { digits[n++] = (char)('0' + u % 10); u /= 10; } while (u);
    if (negative) probe_put("-");
    while (n > 0) { char c[2] = { digits[--n], 0 }; probe_put(c); }
}
// Halves only (the probe's values are exact in binary): integer part and ".5".
static void probe_put_half(f64 v) {
    b32 negative = v < 0;
    f64 a = negative ? -v : v;
    i64 whole = (i64)a;   // probe output only, never simulation (R2 does not apply here)
    if (negative) probe_put("-");
    probe_put_i64(whole);
    if (a - (f64)whole == 0.5) probe_put(".5");
}

// The method of our own class: scaledRect: returns its CGRect argument doubled. Type encoding
// {CGRect=...}@:{CGRect=...}; on x86_64 the runtime calls it with the hidden result pointer
// first, which the C compiler's own struct-return convention for this function type matches.
static apple_cg_rect probe_scaled_rect(apple_id self, apple_sel cmd, apple_cg_rect r) {
    (void)self;
    (void)cmd;
    apple_cg_rect out = { { r.origin.x * 2.0, r.origin.y * 2.0 }, { r.size.width * 2.0, r.size.height * 2.0 } };
    return out;
}
static apple_cg_point probe_point(apple_id self, apple_sel cmd) { (void)self; (void)cmd; apple_cg_point p = { 1.5, -2.0 }; return p; }
static apple_cg_size probe_size(apple_id self, apple_sel cmd) { (void)self; (void)cmd; apple_cg_size s = { 3.0, 4.0 }; return s; }
static apple_bool probe_yes(apple_id self, apple_sel cmd, i64 value) { (void)self; (void)cmd; return value == 42; }

// One function per call shape, named probe_shape_<row name> (APPLE_OBJC_SHAPES), kept by `used`
// and never inlined: apple_build disassembles each one in every slice and requires a call (or tail
// jump) to objc_msgSend_stret where the ABI rule says so (x86_64, struct over 16 bytes) and to
// objc_msgSend everywhere else, so the compiled wrappers are checked, not only their table rows.
#define PROBE_SHAPE __attribute__((used, noinline))
PROBE_SHAPE apple_id probe_shape_id(apple_id s, apple_sel c) { return apple_msg_id(s, c); }
PROBE_SHAPE apple_id probe_shape_id_id(apple_id s, apple_sel c, apple_id a) { return apple_msg_id_id(s, c, a); }
PROBE_SHAPE apple_id probe_shape_id_cstr(apple_id s, apple_sel c, const char* a) { return apple_msg_id_cstr(s, c, a); }
PROBE_SHAPE apple_id probe_shape_id_u64(apple_id s, apple_sel c, u64 a) { return apple_msg_id_u64(s, c, a); }
PROBE_SHAPE apple_id probe_shape_id_rect(apple_id s, apple_sel c, apple_cg_rect a) { return apple_msg_id_rect(s, c, a); }
PROBE_SHAPE apple_id probe_shape_id_rect_u64_u64_bool(apple_id s, apple_sel c, apple_cg_rect a, u64 b, u64 d, apple_bool e) { return apple_msg_id_rect_u64_u64_bool(s, c, a, b, d, e); }
PROBE_SHAPE apple_id probe_shape_id_u64_id_id_bool(apple_id s, apple_sel c, u64 a, apple_id b, apple_id d, apple_bool e) { return apple_msg_id_u64_id_id_bool(s, c, a, b, d, e); }
PROBE_SHAPE void probe_shape_void(apple_id s, apple_sel c) { apple_msg_void(s, c); }
PROBE_SHAPE void probe_shape_void_id(apple_id s, apple_sel c, apple_id a) { apple_msg_void_id(s, c, a); }
PROBE_SHAPE void probe_shape_void_bool(apple_id s, apple_sel c, apple_bool a) { apple_msg_void_bool(s, c, a); }
PROBE_SHAPE void probe_shape_void_u64(apple_id s, apple_sel c, u64 a) { apple_msg_void_u64(s, c, a); }
PROBE_SHAPE void probe_shape_void_f64(apple_id s, apple_sel c, f64 a) { apple_msg_void_f64(s, c, a); }
PROBE_SHAPE void probe_shape_void_size(apple_id s, apple_sel c, apple_cg_size a) { apple_msg_void_size(s, c, a); }
PROBE_SHAPE void probe_shape_void_rect(apple_id s, apple_sel c, apple_cg_rect a) { apple_msg_void_rect(s, c, a); }
PROBE_SHAPE apple_bool probe_shape_bool(apple_id s, apple_sel c) { return apple_msg_bool(s, c); }
PROBE_SHAPE apple_bool probe_shape_bool_i64(apple_id s, apple_sel c, i64 a) { return apple_msg_bool_i64(s, c, a); }
PROBE_SHAPE u16 probe_shape_u16(apple_id s, apple_sel c) { return apple_msg_u16(s, c); }
PROBE_SHAPE u64 probe_shape_u64(apple_id s, apple_sel c) { return apple_msg_u64(s, c); }
PROBE_SHAPE f64 probe_shape_f64(apple_id s, apple_sel c) { return apple_msg_f64(s, c); }
PROBE_SHAPE apple_cg_point probe_shape_point(apple_id s, apple_sel c) { return apple_msg_point(s, c); }
PROBE_SHAPE apple_cg_size probe_shape_size(apple_id s, apple_sel c) { return apple_msg_size(s, c); }
PROBE_SHAPE apple_cg_rect probe_shape_rect(apple_id s, apple_sel c) { return apple_msg_rect(s, c); }
PROBE_SHAPE apple_cg_rect probe_shape_rect_rect(apple_id s, apple_sel c, apple_cg_rect a) { return apple_msg_rect_rect(s, c, a); }
PROBE_SHAPE f32 probe_shape_f32(apple_id s, apple_sel c) { return apple_msg_f32(s, c); }
PROBE_SHAPE apple_bool probe_shape_bool_id(apple_id s, apple_sel c, apple_id a) { return apple_msg_bool_id(s, c, a); }
PROBE_SHAPE apple_id probe_shape_id_u64_u64(apple_id s, apple_sel c, u64 a, u64 b) { return apple_msg_id_u64_u64(s, c, a, b); }
PROBE_SHAPE apple_id probe_shape_id_id_id_ptr(apple_id s, apple_sel c, apple_id a, apple_id b, void* d) { return apple_msg_id_id_id_ptr(s, c, a, b, d); }
PROBE_SHAPE apple_id probe_shape_id_id_ptr(apple_id s, apple_sel c, apple_id a, void* b) { return apple_msg_id_id_ptr(s, c, a, b); }
PROBE_SHAPE apple_id probe_shape_id_u64_u64_u64_bool(apple_id s, apple_sel c, u64 a, u64 b, u64 d, apple_bool e) { return apple_msg_id_u64_u64_u64_bool(s, c, a, b, d, e); }
PROBE_SHAPE void probe_shape_void_id_u64(apple_id s, apple_sel c, apple_id a, u64 b) { apple_msg_void_id_u64(s, c, a, b); }
PROBE_SHAPE void probe_shape_void_id_u64_u64(apple_id s, apple_sel c, apple_id a, u64 b, u64 d) { apple_msg_void_id_u64_u64(s, c, a, b, d); }
PROBE_SHAPE void probe_shape_void_u64x5(apple_id s, apple_sel c, u64 a, u64 b, u64 d, u64 e, u64 f) { apple_msg_void_u64x5(s, c, a, b, d, e, f); }
PROBE_SHAPE void probe_shape_void_scissor(apple_id s, apple_sel c, apple_mtl_scissor a) { apple_msg_void_scissor(s, c, a); }
PROBE_SHAPE void probe_shape_void_clear_color(apple_id s, apple_sel c, apple_mtl_clear_color a) { apple_msg_void_clear_color(s, c, a); }
PROBE_SHAPE void probe_shape_void_region_u64_ptr_u64(apple_id s, apple_sel c, apple_mtl_region a, u64 b, const void* d, u64 e) { apple_msg_void_region_u64_ptr_u64(s, c, a, b, d, e); }
PROBE_SHAPE void probe_shape_void_texture_to_buffer(apple_id s, apple_sel c, apple_id a, u64 b, u64 d, apple_mtl_origin e, apple_mtl_size f, apple_id g, u64 h, u64 i, u64 j) {
    apple_msg_void_texture_to_buffer(s, c, a, b, d, e, f, g, h, i, j);
}
PROBE_SHAPE void probe_shape_void_id_u64_id_u64_u64(apple_id s, apple_sel c, apple_id a, u64 b, apple_id d, u64 e, u64 f) { apple_msg_void_id_u64_id_u64_u64(s, c, a, b, d, e, f); }
PROBE_SHAPE apple_bool probe_shape_bool_sel(apple_id s, apple_sel c, apple_sel a) { return apple_msg_bool_sel(s, c, a); }
PROBE_SHAPE apple_bool probe_shape_bool_id_ptr(apple_id s, apple_sel c, apple_id a, void* b) { return apple_msg_bool_id_ptr(s, c, a, b); }
PROBE_SHAPE apple_bool probe_shape_bool_bool_ptr(apple_id s, apple_sel c, apple_bool a, void* b) { return apple_msg_bool_bool_ptr(s, c, a, b); }
PROBE_SHAPE apple_ui_edge_insets probe_shape_insets(apple_id s, apple_sel c) { return apple_msg_insets(s, c); }
PROBE_SHAPE apple_cg_point probe_shape_point_id(apple_id s, apple_sel c, apple_id a) { return apple_msg_point_id(s, c, a); }
PROBE_SHAPE void probe_shape_void_sel_id_f64(apple_id s, apple_sel c, apple_sel a, apple_id b, f64 d) { apple_msg_void_sel_id_f64(s, c, a, b, d); }
PROBE_SHAPE void probe_shape_void_id_sel_id_id(apple_id s, apple_sel c, apple_id a, apple_sel b, apple_id d, apple_id e) { apple_msg_void_id_sel_id_id(s, c, a, b, d, e); }

i32 bmf_apple_main(i32 argc, const char* const* argv);
i32 bmf_apple_main(i32 argc, const char* const* argv) {
    (void)argc;
    (void)argv;
    apple_objc_init();
    void* pool = apple_objc_pool_push();
    b32 ok = 1;
    apple_id info = apple_msg_id(apple_objc_class(APPLE_CLASS_NSProcessInfo), apple_objc_sel(APPLE_SEL_processInfo));
    u64 cpus = info ? apple_msg_u64(info, apple_objc_sel(APPLE_SEL_processorCount)) : 0;
    ok &= cpus >= 1 && cpus <= 1024;
    apple_id text = apple_msg_id_cstr(apple_objc_class(APPLE_CLASS_NSString), apple_objc_sel(APPLE_SEL_stringWithUTF8String_), "bmf");
    ok &= text != 0;
    // Our class: NSObject subclass with four methods of four call shapes.
    apple_class cls = objc_allocateClassPair(objc_getClass("NSObject"), "BmfObjcProbe", 0);
    ok &= cls != 0;
    apple_type rect_arg[1] = { APPLE_T_CGRECT };
    apple_type i64_arg[1] = { APPLE_T_I64 };
    char types[96];
    if (cls) {
        apple_objc_encode(APPLE_T_CGRECT, rect_arg, 1, BMF_ARCH_X64, types, (i32)sizeof types);
        ok &= class_addMethod(cls, sel_registerName("scaledRect:"), (apple_imp)probe_scaled_rect, types) != 0;
        apple_objc_encode(APPLE_T_CGPOINT, 0, 0, BMF_ARCH_X64, types, (i32)sizeof types);
        ok &= class_addMethod(cls, sel_registerName("probePoint"), (apple_imp)probe_point, types) != 0;
        apple_objc_encode(APPLE_T_CGSIZE, 0, 0, BMF_ARCH_X64, types, (i32)sizeof types);
        ok &= class_addMethod(cls, sel_registerName("probeSize"), (apple_imp)probe_size, types) != 0;
        apple_objc_encode(APPLE_T_BOOL, i64_arg, 1, BMF_ARCH_X64, types, (i32)sizeof types);
        ok &= class_addMethod(cls, sel_registerName("probeIs42:"), (apple_imp)probe_yes, types) != 0;
        objc_registerClassPair(cls);
    }
    apple_id object = cls ? apple_msg_id(apple_msg_id((apple_id)cls, apple_objc_sel(APPLE_SEL_alloc)), apple_objc_sel(APPLE_SEL_init)) : 0;
    apple_cg_rect in = { { 1.0, 2.0 }, { 3.0, 4.0 } };
    apple_cg_rect rect = { { 0, 0 }, { 0, 0 } };
    apple_cg_point point = { 0, 0 };
    apple_cg_size size = { 0, 0 };
    apple_bool yes = 0;
    if (object) {
        rect = apple_msg_rect_rect(object, sel_registerName("scaledRect:"), in);
        point = apple_msg_point(object, sel_registerName("probePoint"));
        size = apple_msg_size(object, sel_registerName("probeSize"));
        yes = apple_msg_bool_i64(object, sel_registerName("probeIs42:"), 42);
        apple_msg_void(object, apple_objc_sel(APPLE_SEL_release));
    }
    ok &= rect.origin.x == 2.0 && rect.origin.y == 4.0 && rect.size.width == 6.0 && rect.size.height == 8.0;
    ok &= point.x == 1.5 && point.y == -2.0 && size.width == 3.0 && size.height == 4.0 && yes;
    apple_objc_pool_pop(pool);
    probe_put(ok ? "objc_probe ok" : "objc_probe FAILED");
    probe_put(BMF_ARCH_X64 ? " arch=x86_64" : " arch=arm64");
    probe_put(" cpus="); probe_put_i64((i64)cpus);
    probe_put(" rect="); probe_put_half(rect.origin.x); probe_put(","); probe_put_half(rect.origin.y); probe_put(","); probe_put_half(rect.size.width); probe_put(","); probe_put_half(rect.size.height);
    probe_put(" point="); probe_put_half(point.x); probe_put(","); probe_put_half(point.y);
    probe_put(" size="); probe_put_half(size.width); probe_put(","); probe_put_half(size.height);
    probe_put(" bool="); probe_put_i64(yes ? 1 : 0);
    probe_put("\n");
    write(1, probe_line, (u64)probe_length);
    _exit(ok ? 0 : 1);
}
