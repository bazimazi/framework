// Tests for src/platform/apple/apple_objc.h (task 3-41; the CoreAudio rules of apple_audio.c, task
// 3-44, are at the end): the call-shape table and the type
// encodings of every method we add, against hand-checked values, for both architectures (x86_64
// and arm64), on any OS: the tables and the encoder are pure; no Objective-C runtime is called.

// ---------------------------------------------------------------- apple.objc_shapes
// Each wrapper's row: its entry per architecture equals the ABI rule (x86_64: objc_msgSend_stret
// for a struct over 16 bytes; arm64: objc_msgSend always) and the hand-checked value below.
static void test_apple_objc_shapes(bmf_test* t) {
    // Hand-checked (2026-12-06) from the x86_64 System V ABI (Â§3.2.3: an aggregate over 16 bytes is
    // class MEMORY, returned through a hidden pointer in rdi, which is why objc_msgSend_stret
    // exists) and the arm64 Apple ABI (x8 is the indirect result register; libobjc has no
    // objc_msgSend_stret on arm64; CGRect is a homogeneous floating-point aggregate in d0..d3):
    // only the two CGRect returns are stret, and only on x86_64. CGPoint and CGSize (16 bytes,
    // class SSE, xmm0:xmm1) and every scalar go through objc_msgSend on both.
    static const struct { apple_shape shape; const char* name; apple_send x86_64, arm64; i32 arg_count; } expected[] = {
        { APPLE_SHAPE_ID, "id", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 0 },
        { APPLE_SHAPE_ID_ID, "id_id", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 1 },
        { APPLE_SHAPE_ID_CSTR, "id_cstr", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 1 },
        { APPLE_SHAPE_ID_U64, "id_u64", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 1 },
        { APPLE_SHAPE_ID_RECT, "id_rect", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 1 },
        { APPLE_SHAPE_ID_RECT_U64_U64_BOOL, "id_rect_u64_u64_bool", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 4 },
        { APPLE_SHAPE_ID_U64_ID_ID_BOOL, "id_u64_id_id_bool", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 4 },
        { APPLE_SHAPE_VOID, "void", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 0 },
        { APPLE_SHAPE_VOID_ID, "void_id", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 1 },
        { APPLE_SHAPE_VOID_BOOL, "void_bool", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 1 },
        { APPLE_SHAPE_VOID_U64, "void_u64", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 1 },
        { APPLE_SHAPE_VOID_F64, "void_f64", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 1 },
        { APPLE_SHAPE_VOID_SIZE, "void_size", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 1 },
        { APPLE_SHAPE_VOID_RECT, "void_rect", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 1 },
        { APPLE_SHAPE_BOOL, "bool", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 0 },
        { APPLE_SHAPE_BOOL_I64, "bool_i64", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 1 },
        { APPLE_SHAPE_U16, "u16", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 0 },
        { APPLE_SHAPE_U64, "u64", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 0 },
        { APPLE_SHAPE_F64, "f64", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 0 },
        { APPLE_SHAPE_POINT, "point", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 0 },
        { APPLE_SHAPE_SIZE, "size", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 0 },
        { APPLE_SHAPE_RECT, "rect", APPLE_SEND_STRET, APPLE_SEND_PLAIN, 0 },
        { APPLE_SHAPE_RECT_RECT, "rect_rect", APPLE_SEND_STRET, APPLE_SEND_PLAIN, 1 },
        { APPLE_SHAPE_F32, "f32", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 0 },          // 3-42: float in xmm0 / s0 (x86_64's objc_msgSend_fpret is for long double only)
        { APPLE_SHAPE_BOOL_ID, "bool_id", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 1 },  // 3-42
        // 3-43 (Metal): no struct return, so plain objc_msgSend on both; the by-value struct
        // arguments (MTLScissorRect 32, MTLClearColor 32, MTLRegion 48, MTLOrigin and MTLSize 24
        // bytes) need only the exact type: x86_64 passes them on the stack, arm64 MTLClearColor in
        // d0..d3 (a homogeneous double aggregate) and the others through a pointer.
        { APPLE_SHAPE_ID_U64_U64, "id_u64_u64", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 2 },
        { APPLE_SHAPE_ID_ID_ID_PTR, "id_id_id_ptr", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 3 },
        { APPLE_SHAPE_ID_ID_PTR, "id_id_ptr", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 2 },
        { APPLE_SHAPE_ID_U64_U64_U64_BOOL, "id_u64_u64_u64_bool", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 4 },
        { APPLE_SHAPE_VOID_ID_U64, "void_id_u64", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 2 },
        { APPLE_SHAPE_VOID_ID_U64_U64, "void_id_u64_u64", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 3 },
        { APPLE_SHAPE_VOID_U64X5, "void_u64x5", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 5 },
        { APPLE_SHAPE_VOID_SCISSOR, "void_scissor", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 1 },
        { APPLE_SHAPE_VOID_CLEAR_COLOR, "void_clear_color", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 1 },
        { APPLE_SHAPE_VOID_REGION_U64_PTR_U64, "void_region_u64_ptr_u64", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 4 },
        { APPLE_SHAPE_VOID_TEXTURE_TO_BUFFER, "void_texture_to_buffer", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 9 },
        { APPLE_SHAPE_VOID_ID_U64_ID_U64_U64, "void_id_u64_id_u64_u64", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 5 },
        { APPLE_SHAPE_BOOL_SEL, "bool_sel", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 1 },
        // 3-44 (AVAudioSession): a BOOL return (al / w0), an object or BOOL then an NSError** argument.
        { APPLE_SHAPE_BOOL_ID_PTR, "bool_id_ptr", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 2 },
        { APPLE_SHAPE_BOOL_BOOL_PTR, "bool_bool_ptr", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 2 },
        // 3-45 (UIKit): UIEdgeInsets is 32 bytes (four doubles), so like CGRect it returns through
        // objc_msgSend_stret on x86_64 (class MEMORY) and in d0..d3 on arm64 (the only iOS device
        // architecture); CGPoint (16 bytes) through objc_msgSend on both; the rest return nothing.
        { APPLE_SHAPE_INSETS, "insets", APPLE_SEND_STRET, APPLE_SEND_PLAIN, 0 },
        { APPLE_SHAPE_POINT_ID, "point_id", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 1 },
        { APPLE_SHAPE_VOID_SEL_ID_F64, "void_sel_id_f64", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 3 },
        { APPLE_SHAPE_VOID_ID_SEL_ID_ID, "void_id_sel_id_id", APPLE_SEND_PLAIN, APPLE_SEND_PLAIN, 4 },
    };
    bmf_check_eq_i64(t, (i64)(sizeof expected / sizeof expected[0]), APPLE_SHAPE_COUNT, __FILE__, __LINE__, "one hand-checked row per shape");
    for (i32 i = 0; i < (i32)(sizeof expected / sizeof expected[0]); i++) {
        const apple_objc_shape* row = &APPLE_OBJC_SHAPES[expected[i].shape];
        char message[256];
        bmf_fmt_buf(message, (i32)sizeof message, "shape %s: name, argument count and entries (x86_64 %i, arm64 %i) as hand-checked", expected[i].name, (i32)row->x86_64, (i32)row->arm64);
        bmf_check(t, bmf_cstr_eq(row->name, expected[i].name) && row->arg_count == expected[i].arg_count && row->x86_64 == expected[i].x86_64 && row->arm64 == expected[i].arm64,
                  __FILE__, __LINE__, message);
        bmf_fmt_buf(message, (i32)sizeof message, "shape %s: its entries follow the ABI rule (apple_objc_send_for)", expected[i].name);
        bmf_check(t, row->x86_64 == apple_objc_send_for(row->ret, 1) && row->arm64 == apple_objc_send_for(row->ret, 0), __FILE__, __LINE__, message);
    }
    // The ABI rule itself, on the sizes that decide it.
    bmf_check(t, apple_type_size(APPLE_T_CGRECT) == 32 && apple_type_size(APPLE_T_CGSIZE) == 16 && apple_type_size(APPLE_T_CGPOINT) == 16 &&
                 (i32)sizeof(apple_cg_rect) == 32 && (i32)sizeof(apple_cg_size) == 16 && (i32)sizeof(apple_cg_point) == 16,
              __FILE__, __LINE__, "CGRect 32 bytes, CGPoint and CGSize 16 (CGFloat is double on 64-bit)");
    bmf_check(t, apple_objc_send_for(APPLE_T_CGRECT, 1) == APPLE_SEND_STRET && apple_objc_send_for(APPLE_T_CGRECT, 0) == APPLE_SEND_PLAIN &&
                 apple_objc_send_for(APPLE_T_CGSIZE, 1) == APPLE_SEND_PLAIN && apple_objc_send_for(APPLE_T_F64, 1) == APPLE_SEND_PLAIN,
              __FILE__, __LINE__, "stret: CGRect on x86_64 only");
}

// ---------------------------------------------------------------- apple.objc_encodings
// The type encoding of every method we add (class_addMethod's `types`), for x86_64 (BOOL is
// signed char: 'c') and arm64 (BOOL is bool: 'B'), against hand-written strings; and each
// selector's colon count equals its argument count.
static void test_apple_objc_encodings(bmf_test* t) {
    // Hand-checked (2026-12-06) against the Objective-C runtime's type encodings (v void, @ id,
    // # Class, : SEL, c/B BOOL, Q NSUInteger, {CGSize=dd} ...) and each method's declaration in
    // the AppKit and UIKit documentation (NSApplicationDelegate, NSWindowDelegate, NSView,
    // NSResponder, UIApplicationDelegate, UIView, UIResponder).
    static const struct { const char* selector; const char* x86_64; const char* arm64; } expected[] = {
        { "applicationDidFinishLaunching:", "v@:@", "v@:@" },
        { "applicationShouldTerminate:", "Q@:@", "Q@:@" },
        { "applicationShouldTerminateAfterLastWindowClosed:", "c@:@", "B@:@" },
        { "applicationDidBecomeActive:", "v@:@", "v@:@" },
        { "applicationDidResignActive:", "v@:@", "v@:@" },
        { "windowShouldClose:", "c@:@", "B@:@" },
        { "windowDidResize:", "v@:@", "v@:@" },
        { "windowDidChangeBackingProperties:", "v@:@", "v@:@" },
        { "windowDidBecomeKey:", "v@:@", "v@:@" },
        { "windowDidResignKey:", "v@:@", "v@:@" },
        { "windowDidEnterFullScreen:", "v@:@", "v@:@" },
        { "windowDidExitFullScreen:", "v@:@", "v@:@" },
        { "windowDidMiniaturize:", "v@:@", "v@:@" },
        { "windowDidDeminiaturize:", "v@:@", "v@:@" },
        { "acceptsFirstResponder", "c@:", "B@:" },
        { "wantsUpdateLayer", "c@:", "B@:" },
        { "makeBackingLayer", "@@:", "@@:" },
        { "viewDidChangeBackingProperties", "v@:", "v@:" },
        { "keyDown:", "v@:@", "v@:@" },
        { "keyUp:", "v@:@", "v@:@" },
        { "flagsChanged:", "v@:@", "v@:@" },
        { "mouseDown:", "v@:@", "v@:@" },
        { "mouseUp:", "v@:@", "v@:@" },
        { "mouseMoved:", "v@:@", "v@:@" },
        { "mouseDragged:", "v@:@", "v@:@" },
        { "rightMouseDown:", "v@:@", "v@:@" },
        { "rightMouseDragged:", "v@:@", "v@:@" },
        { "rightMouseUp:", "v@:@", "v@:@" },
        { "otherMouseDown:", "v@:@", "v@:@" },
        { "otherMouseUp:", "v@:@", "v@:@" },
        { "otherMouseDragged:", "v@:@", "v@:@" },
        { "scrollWheel:", "v@:@", "v@:@" },
        { "application:didFinishLaunchingWithOptions:", "c@:@@", "B@:@@" },   // iOS: arm64 only in practice
        { "applicationWillResignActive:", "v@:@", "v@:@" },
        { "applicationDidBecomeActive:", "v@:@", "v@:@" },
        { "applicationDidEnterBackground:", "v@:@", "v@:@" },
        { "applicationWillEnterForeground:", "v@:@", "v@:@" },
        { "layerClass", "#@:", "#@:" },
        { "layoutSubviews", "v@:", "v@:" },
        { "touchesBegan:withEvent:", "v@:@@", "v@:@@" },
        { "touchesMoved:withEvent:", "v@:@@", "v@:@@" },
        { "touchesEnded:withEvent:", "v@:@@", "v@:@@" },
        { "touchesCancelled:withEvent:", "v@:@@", "v@:@@" },
        // 3-45: UIApplicationDelegate's applicationWillTerminate: and applicationDidReceiveMemoryWarning:,
        // our bmfRun: (performSelector:withObject:afterDelay:'s one object argument) and the two
        // NSNotificationCenter observers (a method taking the NSNotification), UIView's
        // safeAreaInsetsDidChange, UIViewController's prefersStatusBarHidden,
        // prefersHomeIndicatorAutoHidden (BOOL) and preferredScreenEdgesDeferringSystemGestures (UIRectEdge, NSUInteger).
        { "applicationWillTerminate:", "v@:@", "v@:@" },
        { "applicationDidReceiveMemoryWarning:", "v@:@", "v@:@" },
        { "bmfRun:", "v@:@", "v@:@" },
        { "bmfAudioInterruption:", "v@:@", "v@:@" },
        { "bmfAudioRouteChange:", "v@:@", "v@:@" },
        { "safeAreaInsetsDidChange", "v@:", "v@:" },
        { "prefersStatusBarHidden", "c@:", "B@:" },
        { "prefersHomeIndicatorAutoHidden", "c@:", "B@:" },
        { "preferredScreenEdgesDeferringSystemGestures", "Q@:", "Q@:" },
        // 3-45a: UIResponder's canBecomeFirstResponder (BOOL) and pressesBegan:/Ended:/Cancelled:withEvent: (an NSSet of UIPress, a UIPressesEvent).
        { "canBecomeFirstResponder", "c@:", "B@:" },
        { "pressesBegan:withEvent:", "v@:@@", "v@:@@" },
        { "pressesEnded:withEvent:", "v@:@@", "v@:@@" },
        { "pressesCancelled:withEvent:", "v@:@@", "v@:@@" },
    };
    bmf_check_eq_i64(t, (i64)(sizeof expected / sizeof expected[0]), APPLE_OBJC_METHOD_COUNT, __FILE__, __LINE__, "one hand-checked row per method, in table order");
    i32 count = APPLE_OBJC_METHOD_COUNT < (i32)(sizeof expected / sizeof expected[0]) ? APPLE_OBJC_METHOD_COUNT : (i32)(sizeof expected / sizeof expected[0]);
    for (i32 m = 0; m < count; m++) {
        const apple_objc_method* method = &APPLE_OBJC_METHODS[m];
        char x86_64[96], arm64[96], message[300];
        apple_objc_encode(method->ret, method->args, method->arg_count, 1, x86_64, (i32)sizeof x86_64);
        apple_objc_encode(method->ret, method->args, method->arg_count, 0, arm64, (i32)sizeof arm64);
        bmf_fmt_buf(message, (i32)sizeof message, "%s: encodings %s / %s, expected %s / %s", method->selector, x86_64, arm64, expected[m].x86_64, expected[m].arm64);
        bmf_check(t, bmf_cstr_eq(method->selector, expected[m].selector) && bmf_cstr_eq(x86_64, expected[m].x86_64) && bmf_cstr_eq(arm64, expected[m].arm64), __FILE__, __LINE__, message);
        i32 colons = 0;
        for (const char* c = method->selector; *c; c++) colons += *c == ':';
        bmf_fmt_buf(message, (i32)sizeof message, "%s: %i colons for %i arguments", method->selector, colons, method->arg_count);
        bmf_check(t, colons == method->arg_count, __FILE__, __LINE__, message);
    }
    // The encoder on every kind, and its bounds.
    char out[96];
    apple_type all[5] = { APPLE_T_SEL, APPLE_T_U16, APPLE_T_I32, APPLE_T_U32, APPLE_T_I64 };
    apple_objc_encode(APPLE_T_CGRECT, all, 5, 0, out, (i32)sizeof out);
    bmf_check(t, bmf_cstr_eq(out, "{CGRect={CGPoint=dd}{CGSize=dd}}@::SiIq"), __FILE__, __LINE__, out);
    apple_type more[4] = { APPLE_T_F64, APPLE_T_CSTR, APPLE_T_PTR, APPLE_T_CGPOINT };
    apple_objc_encode(APPLE_T_CLASS, more, 4, 1, out, (i32)sizeof out);
    bmf_check(t, bmf_cstr_eq(out, "#@:d*^v{CGPoint=dd}"), __FILE__, __LINE__, out);
    apple_type floats[1] = { APPLE_T_F32 };
    apple_objc_encode(APPLE_T_F32, floats, 1, 0, out, (i32)sizeof out);
    bmf_check(t, bmf_cstr_eq(out, "f@:f") && apple_type_size(APPLE_T_F32) == 4, __FILE__, __LINE__, out);
    bmf_check(t, apple_objc_encode(APPLE_T_VOID, more, 4, 1, out, 8) == -1, __FILE__, __LINE__, "too small: -1");
    // Metal's structs (3-43): sizes and encodings, and their C types.
    bmf_check(t, apple_type_size(APPLE_T_MTL_ORIGIN) == 24 && apple_type_size(APPLE_T_MTL_SIZE) == 24 && apple_type_size(APPLE_T_MTL_REGION) == 48 &&
                 apple_type_size(APPLE_T_MTL_SCISSOR) == 32 && apple_type_size(APPLE_T_MTL_CLEAR_COLOR) == 32 &&
                 (i32)sizeof(apple_mtl_origin) == 24 && (i32)sizeof(apple_mtl_size) == 24 && (i32)sizeof(apple_mtl_region) == 48 &&
                 (i32)sizeof(apple_mtl_scissor) == 32 && (i32)sizeof(apple_mtl_clear_color) == 32, __FILE__, __LINE__, "Metal struct sizes");
    apple_type metal_args[2] = { APPLE_T_MTL_REGION, APPLE_T_MTL_CLEAR_COLOR };
    apple_objc_encode(APPLE_T_VOID, metal_args, 2, 0, out, (i32)sizeof out);
    bmf_check(t, bmf_cstr_eq(out, "v@:{MTLRegion={MTLOrigin=QQQ}{MTLSize=QQQ}}{MTLClearColor=dddd}"), __FILE__, __LINE__, out);
    // UIEdgeInsets (3-45): size, encoding and its C type.
    apple_objc_encode(APPLE_T_UIEDGEINSETS, 0, 0, 0, out, (i32)sizeof out);
    bmf_check(t, bmf_cstr_eq(out, "{UIEdgeInsets=dddd}@:") && apple_type_size(APPLE_T_UIEDGEINSETS) == 32 && (i32)sizeof(apple_ui_edge_insets) == 32, __FILE__, __LINE__, out);
    // Every shape's argument count matches its kinds, and the selector table's colons are sane.
    for (i32 s = 0; s < APPLE_SHAPE_COUNT; s++) {
        const apple_objc_shape* row = &APPLE_OBJC_SHAPES[s];
        b32 ok = row->arg_count >= 0 && row->arg_count <= 10;
        for (i32 a = 0; a < row->arg_count && ok; a++) ok = row->args[a] != APPLE_T_VOID;
        bmf_check(t, ok, __FILE__, __LINE__, row->name);
    }
    for (i32 i = 0; i < APPLE_SEL_COUNT; i++) {
        const char* name = APPLE_OBJC_SELECTOR_NAMES[i];
        bmf_check(t, name && name[0] && name[0] != ':', __FILE__, __LINE__, "selector names are set and well formed");
    }
    for (i32 i = 0; i < APPLE_CLASS_COUNT; i++) bmf_check(t, APPLE_OBJC_CLASS_NAMES[i] && APPLE_OBJC_CLASS_NAMES[i][0], __FILE__, __LINE__, "class names are set");
}

// ---------------------------------------------------------------- apple.macos_keys (task 3-42)
// The virtual key code table (src/platform/apple/macos_input.c) against hand-checked kVK_* values
// (HIToolbox's Events.h names, as documented: kVK_ANSI_A 0x00 ... kVK_UpArrow 0x7E): positions,
// not characters; every bmf key appears at most once.
static void test_apple_macos_keys(bmf_test* t) {
    static const struct { u16 code; bmf_key key; } expected[] = {
        { 0x00, BMF_KEY_A }, { 0x01, BMF_KEY_S }, { 0x02, BMF_KEY_D }, { 0x06, BMF_KEY_Z }, { 0x0C, BMF_KEY_Q }, { 0x0D, BMF_KEY_W },
        { 0x10, BMF_KEY_Y }, { 0x11, BMF_KEY_T }, { 0x12, BMF_KEY_1 }, { 0x16, BMF_KEY_6 }, { 0x17, BMF_KEY_5 }, { 0x1D, BMF_KEY_0 },
        { 0x18, BMF_KEY_EQUAL }, { 0x1B, BMF_KEY_MINUS }, { 0x21, BMF_KEY_LEFT_BRACKET }, { 0x1E, BMF_KEY_RIGHT_BRACKET },
        { 0x24, BMF_KEY_ENTER }, { 0x27, BMF_KEY_APOSTROPHE }, { 0x29, BMF_KEY_SEMICOLON }, { 0x2A, BMF_KEY_BACKSLASH },
        { 0x2B, BMF_KEY_COMMA }, { 0x2C, BMF_KEY_SLASH }, { 0x2F, BMF_KEY_PERIOD }, { 0x30, BMF_KEY_TAB }, { 0x31, BMF_KEY_SPACE },
        { 0x32, BMF_KEY_GRAVE }, { 0x0A, BMF_KEY_INTL_BACKSLASH }, { 0x33, BMF_KEY_BACKSPACE }, { 0x35, BMF_KEY_ESCAPE },
        { 0x37, BMF_KEY_LEFT_SUPER }, { 0x36, BMF_KEY_RIGHT_SUPER }, { 0x38, BMF_KEY_LEFT_SHIFT }, { 0x3C, BMF_KEY_RIGHT_SHIFT },
        { 0x3A, BMF_KEY_LEFT_ALT }, { 0x3D, BMF_KEY_RIGHT_ALT }, { 0x3B, BMF_KEY_LEFT_CTRL }, { 0x3E, BMF_KEY_RIGHT_CTRL },
        { 0x39, BMF_KEY_CAPS_LOCK }, { 0x3F, BMF_KEY_NONE }, { 0x7A, BMF_KEY_F1 }, { 0x78, BMF_KEY_F2 }, { 0x63, BMF_KEY_F3 },
        { 0x76, BMF_KEY_F4 }, { 0x60, BMF_KEY_F5 }, { 0x6F, BMF_KEY_F12 }, { 0x5A, BMF_KEY_F20 }, { 0x72, BMF_KEY_INSERT },
        { 0x75, BMF_KEY_DELETE }, { 0x73, BMF_KEY_HOME }, { 0x77, BMF_KEY_END }, { 0x74, BMF_KEY_PAGE_UP }, { 0x79, BMF_KEY_PAGE_DOWN },
        { 0x7B, BMF_KEY_LEFT }, { 0x7C, BMF_KEY_RIGHT }, { 0x7D, BMF_KEY_DOWN }, { 0x7E, BMF_KEY_UP }, { 0x52, BMF_KEY_KP_0 },
        { 0x5C, BMF_KEY_KP_9 }, { 0x41, BMF_KEY_KP_DECIMAL }, { 0x4C, BMF_KEY_KP_ENTER }, { 0x45, BMF_KEY_KP_ADD },
        { 0x4E, BMF_KEY_KP_SUBTRACT }, { 0x43, BMF_KEY_KP_MULTIPLY }, { 0x4B, BMF_KEY_KP_DIVIDE }, { 0x80, BMF_KEY_NONE }, { 0xFFFF, BMF_KEY_NONE },
    };
    for (i32 i = 0; i < (i32)(sizeof expected / sizeof expected[0]); i++) {
        char message[128];
        bmf_fmt_buf(message, (i32)sizeof message, "kVK 0x%x is bmf key %i, got %i", (u32)expected[i].code, (i32)expected[i].key, (i32)bmf_macos_key_from_keycode(expected[i].code));
        bmf_check(t, bmf_macos_key_from_keycode(expected[i].code) == expected[i].key, __FILE__, __LINE__, message);
    }
    i32 seen[BMF_KEY_COUNT];
    bmf_memset(seen, 0, sizeof seen);
    i32 mapped = 0;
    for (u32 code = 0; code < 128; code++) {
        bmf_key key = bmf_macos_key_from_keycode((u16)code);
        if (key == BMF_KEY_NONE) continue;
        mapped++;
        seen[key]++;
        bmf_check(t, seen[key] == 1, __FILE__, __LINE__, bmf_key_name(key));
    }
    bmf_check(t, mapped >= 100, __FILE__, __LINE__, "the whole ANSI keyboard is mapped");
}

// ---------------------------------------------------------------- apple.macos_input (task 3-42)
// Recorded AppKit values through the pure rules: keys and repeats, modifiers from flagsChanged,
// Caps Lock's toggle, text filtering, mouse coordinates, buttons, scrolling (lines, precise,
// natural), the release before focus loss, and the gamepad shaping.
static void test_apple_macos_input(bmf_test* t) {
    static bmf_macos_input s;
    bmf_macos_input_init(&s);
    bmf_macos_key(&s, 0x00, 1, 0);   // A down, then a repeat, then up
    bmf_macos_key(&s, 0x00, 1, 1);
    bmf_macos_key(&s, 0x00, 0, 0);
    bmf_macos_key(&s, 0x01, 0, 0);   // S up without its down: nothing
    bmf_check(t, s.event_count == 3 && s.events[0].type == BMF_EVENT_KEY_DOWN && s.events[0].key.key == BMF_KEY_A && !s.events[0].key.repeat &&
                 s.events[1].key.repeat == 1 && s.events[2].type == BMF_EVENT_KEY_UP && s.events[2].key.key == BMF_KEY_A, __FILE__, __LINE__, "key down, repeat, up");
    s.event_count = 0;
    // Left Shift down (device bit 0x02 with the Shift flag), right Shift down, left up, right up.
    bmf_macos_flags_changed(&s, 0x38, 0x20102);
    bmf_macos_flags_changed(&s, 0x3C, 0x20106);
    bmf_macos_flags_changed(&s, 0x38, 0x20104);
    bmf_macos_flags_changed(&s, 0x3C, 0x00100);
    bmf_check(t, s.event_count == 4 && s.events[0].type == BMF_EVENT_KEY_DOWN && s.events[0].key.key == BMF_KEY_LEFT_SHIFT &&
                 s.events[1].type == BMF_EVENT_KEY_DOWN && s.events[1].key.key == BMF_KEY_RIGHT_SHIFT &&
                 s.events[2].type == BMF_EVENT_KEY_UP && s.events[2].key.key == BMF_KEY_LEFT_SHIFT &&
                 s.events[3].type == BMF_EVENT_KEY_UP && s.events[3].key.key == BMF_KEY_RIGHT_SHIFT, __FILE__, __LINE__, "modifiers left and right apart");
    s.event_count = 0;
    bmf_macos_flags_changed(&s, 0x39, 0x10000);   // Caps Lock on: one press
    bmf_macos_flags_changed(&s, 0x3F, 0x800000);  // Fn: nothing
    bmf_check(t, s.event_count == 2 && s.events[0].type == BMF_EVENT_KEY_DOWN && s.events[1].type == BMF_EVENT_KEY_UP && s.events[1].key.key == BMF_KEY_CAPS_LOCK,
              __FILE__, __LINE__, "caps lock toggles as one press; Fn has no key");
    s.event_count = 0;
    bmf_macos_text(&s, "a\xC3\xA9\x08\xEF\x9C\x80\xF0\x9F\x98\x80", 0);   // a, U+00E9, backspace, U+F700 (up arrow), U+1F600
    bmf_macos_text(&s, "c", 1u << 20);                                   // Command held: a shortcut
    bmf_check(t, s.event_count == 3 && s.events[0].text.codepoint == 'a' && s.events[1].text.codepoint == 0xE9 && s.events[2].text.codepoint == 0x1F600,
              __FILE__, __LINE__, "text without control characters, AppKit's function-key code points or shortcuts");
    s.event_count = 0;
    bmf_macos_mouse_move(&s, 10.0, 590.0, 800.0, 600.0, 2.0);   // 10 points from the left, 10 from the top, Retina
    bmf_macos_mouse_button(&s, 0, 1);
    bmf_macos_mouse_button(&s, 0, 1);   // a second down of a held button: nothing
    bmf_macos_mouse_button(&s, 2, 1);
    bmf_macos_mouse_button(&s, 7, 1);   // unknown button: nothing
    bmf_check(t, s.event_count == 3 && s.events[0].type == BMF_EVENT_MOUSE_MOVE && s.events[0].position.x == 20.0f && s.events[0].position.y == 20.0f &&
                 s.events[1].mouse.button == BMF_MOUSE_BUTTON_LEFT && s.events[2].mouse.button == BMF_MOUSE_BUTTON_MIDDLE, __FILE__, __LINE__, "mouse pixels and buttons");
    s.event_count = 0;
    bmf_macos_mouse_delta(&s, 1.5, -2.0);
    bmf_macos_mouse_delta(&s, 0.5, -1.0);
    bmf_macos_mouse_delta_flush(&s);
    bmf_macos_mouse_delta_flush(&s);   // nothing new: no event
    bmf_check(t, s.event_count == 1 && s.events[0].type == BMF_EVENT_MOUSE_DELTA && s.events[0].delta.x == 2.0f && s.events[0].delta.y == -3.0f, __FILE__, __LINE__, "raw motion summed per poll");
    // Leaving (task B-07): outside the view with a button held is a drag (a move); with none, one
    // MOUSE_LEAVE until a position inside comes back.
    s.event_count = 0;
    bmf_macos_mouse_move(&s, 900.0, 300.0, 800.0, 600.0, 2.0);   // left and middle still held
    bmf_check(t, s.event_count == 1 && s.events[0].type == BMF_EVENT_MOUSE_MOVE && s.events[0].position.x == 1800.0f, __FILE__, __LINE__, "a drag outside moves");
    bmf_macos_mouse_button(&s, 0, 0);
    bmf_macos_mouse_button(&s, 2, 0);
    s.event_count = 0;
    bmf_macos_mouse_move(&s, 900.0, 300.0, 800.0, 600.0, 2.0);
    bmf_macos_mouse_move(&s, -5.0, 300.0, 800.0, 600.0, 2.0);
    bmf_macos_mouse_move(&s, 5.0, 300.0, 800.0, 600.0, 2.0);
    bmf_check(t, s.event_count == 2 && s.events[0].type == BMF_EVENT_MOUSE_LEAVE && s.events[1].type == BMF_EVENT_MOUSE_MOVE && s.events[1].position.x == 10.0f,
              __FILE__, __LINE__, "outside with no button: one MOUSE_LEAVE, then a move when back inside");
    bmf_macos_mouse_button(&s, 0, 1);   // held again for the focus-loss release below
    bmf_macos_mouse_button(&s, 2, 1);
    s.event_count = 0;
    bmf_macos_scroll(&s, 0.0, 1.0, 0, 0);    // one wheel notch away from the user
    bmf_macos_scroll(&s, 0.0, -20.0, 1, 1);  // trackpad, natural scrolling: content up 20 points = two notches away
    bmf_macos_scroll(&s, 5.0, 0.0, 1, 0);    // content right 5 points: half a notch left
    bmf_macos_scroll(&s, 0.0, 0.0, 1, 0);    // nothing
    bmf_check(t, s.event_count == 3 && s.events[0].delta.y == 1.0f && s.events[1].delta.y == 2.0f && s.events[2].delta.x == -0.5f && s.events[2].delta.y == 0.0f,
              __FILE__, __LINE__, "scrolling in notches, +y away from the user, natural scrolling undone");
    s.event_count = 0;
    bmf_macos_key(&s, 0x31, 1, 0);
    s.event_count = 0;
    bmf_macos_release_all(&s);
    bmf_check(t, s.event_count == 3 && s.events[0].type == BMF_EVENT_KEY_UP && s.events[0].key.key == BMF_KEY_SPACE &&
                 s.events[1].type == BMF_EVENT_MOUSE_BUTTON_UP && s.events[2].type == BMF_EVENT_MOUSE_BUTTON_UP && s.mouse_buttons == 0, __FILE__, __LINE__, "release before focus loss");
    bmf_macos_pad_values v;
    bmf_memset(&v, 0, sizeof v);
    v.a = v.menu = v.dpad_left = 1;
    v.left_x = 0.2f;    // inside the dead zone (7849 / 32767 = 0.2395)
    v.right_y = 1.0f;
    v.left_trigger = 0.1f;   // below the threshold (30 / 255)
    v.right_trigger = 1.0f;
    bmf_gamepad pad = bmf_macos_pad(&v);
    bmf_check(t, pad.connected && pad.buttons == (BMF_GAMEPAD_A | BMF_GAMEPAD_START | BMF_GAMEPAD_DPAD_LEFT) && pad.left_x == 0.0f && pad.right_y == 1.0f &&
                 pad.left_trigger == 0.0f && pad.right_trigger == 1.0f, __FILE__, __LINE__, "gamepad: XInput's dead zones and trigger threshold");
}

// ---------------------------------------------------------------- apple.audio (task 3-44)
// src/platform/apple/apple_audio.c against a fake AudioUnit: the render callback (FPU control kept,
// chunking, the hand-over, underruns from the timestamps, silence), our thread's rounds
// (apple_audio_step with a fake clock: open, hand-over, the device listener's reopen on our thread,
// stalls, retries, the iOS pause and interruption), and the values handed to CoreAudio. The state
// is the platform's own (on a Mac the real stream's): saved and put back.
typedef struct apple_test_unit {
    i32 initialized, uninitialized, starts, stops, disposes;
    apple_audio_stream_format input_format;
    apple_audio_render_callback callback;
    u32 max_frames;
    b32 format_set, callback_set;
} apple_test_unit;

static struct {
    apple_test_unit units[16];
    i32 unit_count;
    i32 new_result, start_result, initialize_result, format_result;   // what the next calls return
    b32 no_component;
    apple_audio_component_desc looked_for;
    f64 device_rate;
    u32 device_channels, device_max_frames;
    i32 sessions;
} apple_test_au;

static apple_test_unit* apple_test_unit_of(apple_audio_unit u) { return (apple_test_unit*)(void*)u; }
static apple_audio_component apple_test_find_next(apple_audio_component after, const apple_audio_component_desc* desc) {
    apple_test_au.looked_for = *desc;
    return after || apple_test_au.no_component ? 0 : (apple_audio_component)(void*)&apple_test_au;
}
static i32 apple_test_instance_new(apple_audio_component c, apple_audio_unit* out) {
    (void)c;
    if (apple_test_au.new_result != 0 || apple_test_au.unit_count == 16) { *out = 0; return apple_test_au.new_result; }
    apple_test_unit* u = &apple_test_au.units[apple_test_au.unit_count++];
    bmf_memset(u, 0, sizeof *u);
    *out = (apple_audio_unit)(void*)u;
    return 0;
}
static i32 apple_test_dispose(apple_audio_unit u) { apple_test_unit_of(u)->disposes++; return 0; }
static i32 apple_test_initialize(apple_audio_unit u) { apple_test_unit_of(u)->initialized++; return apple_test_au.initialize_result; }
static i32 apple_test_uninitialize(apple_audio_unit u) { apple_test_unit_of(u)->uninitialized++; return 0; }
static i32 apple_test_set_property(apple_audio_unit unit, u32 id, u32 scope, u32 element, const void* data, u32 size) {
    apple_test_unit* u = apple_test_unit_of(unit);
    if (id == APPLE_AU_PROPERTY_STREAM_FORMAT && scope == APPLE_AU_SCOPE_INPUT && element == 0 && size == sizeof(apple_audio_stream_format)) {
        if (apple_test_au.format_result != 0) return apple_test_au.format_result;
        bmf_memcpy(&u->input_format, data, size);
        u->format_set = 1;
    } else if (id == APPLE_AU_PROPERTY_SET_RENDER_CALLBACK && scope == APPLE_AU_SCOPE_INPUT && element == 0 && size == sizeof(apple_audio_render_callback)) {
        bmf_memcpy(&u->callback, data, size);
        u->callback_set = 1;
    } else if (id == APPLE_AU_PROPERTY_MAX_FRAMES_PER_SLICE && scope == APPLE_AU_SCOPE_GLOBAL && size == 4) {
        bmf_memcpy(&u->max_frames, data, 4);
    } else {
        return -10879;   // kAudioUnitErr_InvalidProperty
    }
    return 0;
}
static i32 apple_test_get_property(apple_audio_unit unit, u32 id, u32 scope, u32 element, void* data, u32* size) {
    (void)unit;
    (void)element;
    if (id == APPLE_AU_PROPERTY_STREAM_FORMAT && scope == APPLE_AU_SCOPE_OUTPUT && *size == sizeof(apple_audio_stream_format)) {
        apple_audio_stream_format f = apple_audio_client_format();
        f.sample_rate = apple_test_au.device_rate;
        f.channels_per_frame = apple_test_au.device_channels;
        bmf_memcpy(data, &f, sizeof f);
        return 0;
    }
    if (id == APPLE_AU_PROPERTY_MAX_FRAMES_PER_SLICE && *size == 4) { bmf_memcpy(data, &apple_test_au.device_max_frames, 4); return 0; }
    return -10879;
}
static i32 apple_test_start(apple_audio_unit u) { apple_test_unit_of(u)->starts++; return apple_test_au.start_result; }
static i32 apple_test_stop(apple_audio_unit u) { apple_test_unit_of(u)->stops++; return 0; }
static b32 apple_test_session(char* failure, i32 capacity) { (void)failure; (void)capacity; apple_test_au.sessions++; return 1; }

// Renders frame numbers (as floats) so a test sees which frames went where, and whether the FPU
// control was bmf's while rendering.
static struct { i64 frames; i32 calls, max_frames, bad_frames; b32 fpu_ok; i64 callback_ns_seen; } apple_test_render_log;
static void apple_test_render(void* user, f32* out, i32 frame_count) {
    (void)user;
    if (frame_count < 1 || frame_count > BMF_AUDIO_MAX_CALLBACK_FRAMES) apple_test_render_log.bad_frames++;
    if (frame_count > apple_test_render_log.max_frames) apple_test_render_log.max_frames = frame_count;
    apple_test_render_log.callback_ns_seen = bmf_atomic_load_i64(&apple_audio.last_callback_ns);
    if (!bmf_fpu_check()) apple_test_render_log.fpu_ok = 0;
    for (i32 i = 0; i < frame_count; i++) {
        out[2 * i] = (f32)(apple_test_render_log.frames + i);
        out[2 * i + 1] = 0.5f;
    }
    apple_test_render_log.frames += frame_count;
    apple_test_render_log.calls++;
}

static __typeof__(apple_audio) apple_test_saved_audio;

// Puts the fake AudioUnit in place of the platform's (the state is saved for apple_test_audio_end).
static void apple_test_audio_begin(b32 ios) {
    BMF_ASSERT(!apple_audio.thread.handle && "the Apple audio tests need the platform stream closed");
    bmf_memcpy(&apple_test_saved_audio, &apple_audio, sizeof apple_audio);
    bmf_memset(&apple_test_au, 0, sizeof apple_test_au);
    bmf_memset(&apple_test_render_log, 0, sizeof apple_test_render_log);
    apple_test_render_log.fpu_ok = 1;
    apple_test_au.device_rate = 44100.0;
    apple_test_au.device_channels = 2;
    apple_test_au.device_max_frames = 4096;
    apple_audio_api* api = &apple_audio.api;
    bmf_memset(api, 0, sizeof *api);
    api->find_next = apple_test_find_next;
    api->instance_new = apple_test_instance_new;
    api->instance_dispose = apple_test_dispose;
    api->initialize = apple_test_initialize;
    api->uninitialize = apple_test_uninitialize;
    api->set_property = apple_test_set_property;
    api->get_property = apple_test_get_property;
    api->start = apple_test_start;
    api->stop = apple_test_stop;
    if (ios) api->session_setup = apple_test_session;
    apple_audio.ios = ios;
    apple_audio.loaded = 1;
    bmf_atomic_store_i32(&apple_audio.paused_requested, 0);
    bmf_atomic_store_i32(&apple_audio.interrupted, 0);
}

static void apple_test_audio_end(void) {
    bmf_memcpy(&apple_audio, &apple_test_saved_audio, sizeof apple_audio);
    bmf_fpu_setup();
}

// A foreign FPU control word (as the unit's I/O thread might run with): flush-to-zero, default NaN
// and round toward zero on arm64; FTZ and DAZ on x86_64.
static u64 apple_test_foreign_fpu(void) { return BMF_ARCH_ARM64 ? ((1ull << 24) | (1ull << 25) | (3ull << 22)) : 0x9FC0; }

// One render callback with an interleaved stereo buffer of `frames` at `sample_time` (valid).
static i32 apple_test_callback(f32* buffer, u32 frames, f64 sample_time, u32* flags) {
    apple_audio_timestamp time;
    bmf_memset(&time, 0, sizeof time);
    time.sample_time = sample_time;
    time.flags = APPLE_AUDIO_TIMESTAMP_SAMPLE_TIME_VALID;
    apple_audio_buffer_list list;
    bmf_memset(&list, 0, sizeof list);
    list.count = 1;
    list.buffers[0].channels = 2;
    list.buffers[0].byte_size = frames * 8;
    list.buffers[0].data = buffer;
    return apple_audio_on_render(0, flags, &time, 0, frames, &list);
}

static void test_apple_audio_callback(bmf_test* t) {
    apple_test_audio_begin(0);
    bmf_audio_desc desc = { apple_test_render, 0, 0 };
    apple_audio_reset(&desc, 0);
    static f32 buffer[2 * 4096 + 8];
    u32 flags = 0;
    // The unit's thread runs with its own FPU control: the callback renders with bmf's and puts the caller's back.
    bmf_fpu_restore(apple_test_foreign_fpu());
    i32 status = apple_test_callback(buffer, 512, 0.0, &flags);
    u64 after = bmf_fpu_save();
    bmf_fpu_setup();
    u64 mask = BMF_ARCH_ARM64 ? (u64)BMF_FPCR_CONTROL_MASK : (0xFFFFu & ~(u64)BMF_MXCSR_STATUS_FLAGS);
    bmf_check(t, (after & mask) == (apple_test_foreign_fpu() & mask) && apple_test_render_log.fpu_ok, __FILE__, __LINE__,
              "the FPU control is bmf's while rendering and the caller's again after the callback");
    bmf_check(t, status == 0 && flags == 0 && apple_test_render_log.frames == 512 && apple_audio.started && !apple_audio.render_lock &&
                 buffer[2 * 511] == 511.0f && buffer[2 * 511 + 1] == 0.5f, __FILE__, __LINE__, "512 frames straight into the unit's buffer, started, the lock free, noErr");
    bmf_check(t, apple_audio_stats().wakes == 0 && apple_audio_stats().frames_rendered == 512 && apple_audio_stats().period_frames == 512,
              __FILE__, __LINE__, "the first callback is no wake; period = its frames");
    bmf_check(t, apple_test_render_log.callback_ns_seen != 0 && apple_test_render_log.callback_ns_seen == bmf_atomic_load_i64(&apple_audio.last_callback_ns),
              __FILE__, __LINE__, "the callback's time is stored before it renders (a long first render is no stall)");
    // 4096 frames at once (a locked iPhone): chunks of at most 1024, in order, contiguous.
    apple_test_callback(buffer, 4096, 512.0, &flags);
    bmf_check(t, apple_test_render_log.frames == 512 + 4096 && apple_test_render_log.max_frames == 1024 && apple_test_render_log.bad_frames == 0 &&
                 buffer[2 * 4095] == (f32)(512 + 4095) && buffer[2 * 1024] == (f32)(512 + 1024), __FILE__, __LINE__, "4096 frames: four chunks of 1024, contiguous");
    bmf_check(t, apple_audio_stats().wakes == 1 && apple_audio_stats().underruns == 0, __FILE__, __LINE__, "the second callback is a wake, no gap");
    // A gap in the sample times (the device played 256 frames without us): one underrun.
    apple_test_callback(buffer, 512, 512.0 + 4096.0 + 256.0, &flags);
    bmf_check_eq_i64(t, apple_audio_stats().underruns, 1, __FILE__, __LINE__, "a sample-time jump past the previous callback's frames is an underrun");
    // The hand-over: while our thread holds the render lock, the callback plays silence and does not take over.
    apple_audio.started = 0;
    apple_audio.render_lock = 1;
    buffer[0] = 7.0f;
    i64 frames_before = apple_test_render_log.frames;
    flags = 0;
    apple_test_callback(buffer, 256, 0.0, &flags);
    bmf_check(t, buffer[0] == 0.0f && buffer[2 * 255 + 1] == 0.0f && apple_test_render_log.frames == frames_before && !apple_audio.started &&
                 (flags & APPLE_AU_RENDER_OUTPUT_IS_SILENCE), __FILE__, __LINE__, "lock held by the null pace: silence (flagged), no take-over");
    apple_audio.render_lock = 0;
    // Two mono buffers (a non-interleaved stream): left and right apart.
    static f32 left[600], right[600];
    apple_audio_buffer_list planar;
    bmf_memset(&planar, 0, sizeof planar);
    planar.count = 2;
    planar.buffers[0].channels = planar.buffers[1].channels = 1;
    planar.buffers[0].byte_size = planar.buffers[1].byte_size = 600 * 4;
    planar.buffers[0].data = left;
    planar.buffers[1].data = right;
    apple_test_render_log.frames = 100;
    flags = 0;
    apple_audio_on_render(0, &flags, 0, 0, 600, &planar);
    bmf_check(t, left[0] == 100.0f && right[0] == 0.5f && left[599] == 699.0f && right[599] == 0.5f && flags == 0, __FILE__, __LINE__, "non-interleaved: L and R into their buffers");
    // A buffer too small for the frames asked: silence, never a write past it.
    static f32 small[2 * 64 + 4];
    small[2 * 64] = 9.0f;
    small[0] = 3.0f;
    apple_audio_buffer_list tiny;
    bmf_memset(&tiny, 0, sizeof tiny);
    tiny.count = 1;
    tiny.buffers[0].channels = 2;
    tiny.buffers[0].byte_size = 64 * 8;
    tiny.buffers[0].data = small;
    flags = 0;
    apple_audio_on_render(0, &flags, 0, 0, 128, &tiny);
    bmf_check(t, small[2 * 64] == 9.0f && small[0] == 0.0f && (flags & APPLE_AU_RENDER_OUTPUT_IS_SILENCE), __FILE__, __LINE__, "a short buffer: silence inside it only");
    apple_test_audio_end();
}

// The underrun rule and the values handed to CoreAudio, hand-checked (2026-12-06) against the
// documented constants: four-character codes as big-endian u32s, the client format (48 kHz,
// kAudioFormatLinearPCM, float | packed, interleaved stereo, 8 bytes per frame) and the units.
static void test_apple_audio_rules(bmf_test* t) {
    bmf_check(t, !apple_audio_is_underrun(1, 512.0, -1.0, 0) && !apple_audio_is_underrun(1, 1024.0, 512.0, 512) && !apple_audio_is_underrun(1, 1024.4, 512.0, 512) &&
                 apple_audio_is_underrun(1, 1025.0, 512.0, 512) && !apple_audio_is_underrun(0, 9999.0, 512.0, 512) && !apple_audio_is_underrun(1, 900.0, 512.0, 512),
              __FILE__, __LINE__, "underrun: a valid sample time beyond previous + frames + 0.5; not the first, not invalid, not earlier");
    apple_audio_stream_format f = apple_audio_client_format();
    bmf_check(t, f.sample_rate == 48000.0 && f.format_id == 0x6C70636Du && f.format_flags == 9u && f.bytes_per_packet == 8u && f.frames_per_packet == 1u &&
                 f.bytes_per_frame == 8u && f.channels_per_frame == 2u && f.bits_per_channel == 32u && f.reserved == 0u, __FILE__, __LINE__, "the client format");
    apple_audio_component_desc mac = apple_audio_component_for(0), ios = apple_audio_component_for(1);
    bmf_check(t, mac.type == 0x61756F75u && mac.subtype == 0x64656620u && mac.manufacturer == 0x6170706Cu && mac.flags == 0 && mac.flags_mask == 0 &&
                 ios.type == 0x61756F75u && ios.subtype == 0x72696F63u && ios.manufacturer == 0x6170706Cu, __FILE__, __LINE__, "'auou' 'def ' 'appl' on macOS, 'rioc' on iOS");
    bmf_check(t, APPLE_AU_PROPERTY_STREAM_FORMAT == 8 && APPLE_AU_PROPERTY_MAX_FRAMES_PER_SLICE == 14 && APPLE_AU_PROPERTY_SET_RENDER_CALLBACK == 23 &&
                 APPLE_AU_SCOPE_INPUT == 1 && APPLE_AU_SCOPE_OUTPUT == 2 && APPLE_AUDIO_DEFAULT_OUTPUT_DEVICE == 0x644F7574 && APPLE_AUDIO_SCOPE_GLOBAL == 0x676C6F62 &&
                 APPLE_AUDIO_SYSTEM_OBJECT == 1 && APPLE_AU_RENDER_OUTPUT_IS_SILENCE == 16, __FILE__, __LINE__, "property ids, scopes, 'dOut' 'glob'");
    char text[48];
    apple_audio_status_text(0x21646576, text, (i32)sizeof text);   // '!dev'
    bmf_check(t, bmf_cstr_eq(text, "'!dev' (560227702)"), __FILE__, __LINE__, text);
    apple_audio_status_text(-10879, text, (i32)sizeof text);
    bmf_check(t, bmf_cstr_eq(text, "-10879"), __FILE__, __LINE__, text);
}

static void test_apple_audio_reopen(bmf_test* t) {
    apple_test_audio_begin(0);
    bmf_audio_desc desc = { apple_test_render, 0, 0 };
    const i64 ms = 1000000;
    i64 now = 1000 * ms;
    apple_audio_reset(&desc, now);
    bmf_check(t, apple_audio_stats().mode == BMF_AUDIO_MODE_NULL, __FILE__, __LINE__, "starts as the null pace");
    // The first round makes, configures, initializes and starts the default output unit.
    apple_audio_step(now);
    apple_test_unit* u0 = &apple_test_au.units[0];
    bmf_check(t, apple_test_au.unit_count == 1 && u0->format_set && u0->callback_set && u0->initialized == 1 && u0->starts == 1 &&
                 apple_audio.device == APPLE_AUDIO_PENDING && apple_test_au.looked_for.subtype == APPLE_AU_SUBTYPE_DEFAULT_OUTPUT, __FILE__, __LINE__,
              "the first round opens the default output unit (pending)");
    bmf_check(t, u0->input_format.sample_rate == 48000.0 && u0->input_format.channels_per_frame == 2 && u0->callback.proc == apple_audio_on_render &&
                 u0->max_frames == APPLE_AUDIO_MAX_FRAMES_PER_SLICE && apple_test_au.sessions == 0, __FILE__, __LINE__, "the client format, our callback, 4096 frames per slice; no session on macOS");
    // Pending: the null pace goes on until the first render callback.
    now += 10 * ms;
    apple_audio_step(now);
    bmf_check(t, apple_test_render_log.frames == 480 && apple_audio_stats().mode == BMF_AUDIO_MODE_NULL && apple_audio_stats().opens == 0,
              __FILE__, __LINE__, "pending: 10 ms of null pace (480 frames), not open yet");
    static f32 buffer[2 * 1024];
    u32 flags = 0;
    apple_test_callback(buffer, 512, 0.0, &flags);
    now += 4 * ms;
    bmf_atomic_store_i64(&apple_audio.last_callback_ns, now);
    apple_audio_step(now);
    bmf_audio_stats stats = apple_audio_stats();
    bmf_check(t, apple_audio.device == APPLE_AUDIO_OPEN && stats.mode == BMF_AUDIO_MODE_COREAUDIO && stats.opens == 1 && stats.device_rate == 44100 &&
                 stats.device_channels == 2 && stats.period_frames == 512 && stats.buffer_frames == 4096 && stats.last_open_ns == now,
              __FILE__, __LINE__, "the first render callback: open, mode coreaudio, the device's 44.1 kHz, period 512, at most 4096");
    bmf_check(t, apple_test_render_log.frames == 480 + 512, __FILE__, __LINE__, "after the hand-over only the callback renders");
    // The default output device changes: the listener (a CoreAudio thread) only records it; our next round closes and reopens.
    apple_audio_on_device_change(APPLE_AUDIO_SYSTEM_OBJECT, 1, 0, 0);
    bmf_check(t, u0->stops == 0 && u0->disposes == 0, __FILE__, __LINE__, "the listener does not touch the unit itself");
    now += 1 * ms;
    apple_audio_step(now);
    apple_test_unit* u1 = &apple_test_au.units[1];
    bmf_check(t, u0->stops == 1 && u0->uninitialized == 1 && u0->disposes == 1 && apple_test_au.unit_count == 2 && u1->starts == 1 &&
                 apple_audio.device == APPLE_AUDIO_PENDING && apple_audio_stats().mode == BMF_AUDIO_MODE_NULL, __FILE__, __LINE__,
              "device change: stopped, uninitialized, disposed, a new unit started at once (null meanwhile)");
    apple_test_callback(buffer, 512, 0.0, &flags);
    bmf_atomic_store_i64(&apple_audio.last_callback_ns, now);
    apple_audio_step(now);
    bmf_check(t, apple_audio_stats().opens == 2, __FILE__, __LINE__, "the reopened unit counts as an open");
    // A stall: no render callback for longer than BMF_AUDIO_STALL_MS: reopened at once.
    now = bmf_atomic_load_i64(&apple_audio.last_callback_ns) + (BMF_AUDIO_STALL_MS + 1) * ms;
    i64 wait = apple_audio_step(now);
    bmf_check(t, u1->disposes == 1 && wait == 0 && apple_audio.device == APPLE_AUDIO_NONE, __FILE__, __LINE__, "a stall closes the unit; the next round comes at once");
    apple_audio_step(now);
    apple_test_unit* u2 = &apple_test_au.units[2];
    bmf_check(t, apple_test_au.unit_count == 3 && u2->starts == 1, __FILE__, __LINE__, "... and opens a new one");
    // A started unit that never calls back: after APPLE_AUDIO_START_MS a failure, retried after BMF_AUDIO_RETRY_MS.
    now += (APPLE_AUDIO_START_MS + 1) * ms;
    apple_audio_step(now);
    bmf_check(t, u2->disposes == 1 && apple_audio_stats().open_failures == 1 && apple_audio.device == APPLE_AUDIO_NONE, __FILE__, __LINE__,
              "no render callback within 500 ms: closed, one open failure");
    now += (BMF_AUDIO_RETRY_MS - 1) * ms;
    apple_audio_step(now);
    bmf_check(t, apple_test_au.unit_count == 3, __FILE__, __LINE__, "no attempt before the retry interval");
    now += 2 * ms;
    apple_test_au.start_result = 0x21646576;   // '!dev': no device
    apple_audio_step(now);
    apple_test_unit* u3 = &apple_test_au.units[3];
    bmf_check(t, apple_test_au.unit_count == 4 && u3->disposes == 1 && u3->uninitialized == 1 && apple_audio_stats().open_failures == 2 &&
                 apple_audio_stats().mode == BMF_AUDIO_MODE_NULL && bmf_str_find(bmf_str_from_cstr(apple_audio.failure), bmf_str_from_cstr("'!dev'"), 0) >= 0,
              __FILE__, __LINE__, "AudioOutputUnitStart refused: disposed, another failure naming '!dev', still the null pace");
    apple_test_au.start_result = 0;
    apple_test_au.format_result = -10868;   // kAudioUnitErr_FormatNotSupported
    now += (BMF_AUDIO_RETRY_MS + 1) * ms;
    apple_audio_step(now);
    bmf_check(t, apple_test_au.units[4].disposes == 1 && apple_test_au.units[4].starts == 0 && apple_audio_stats().open_failures == 3, __FILE__, __LINE__,
              "the format refused: disposed before any start");
    apple_test_au.format_result = 0;
    i64 frames = apple_test_render_log.frames;
    now += 50 * ms;
    apple_audio_step(now);
    bmf_check(t, apple_test_render_log.frames > frames, __FILE__, __LINE__, "the null pace renders meanwhile");
    // An explicit reopen (bmf_platform_audio_reopen) from the null pace: an attempt at once.
    bmf_atomic_store_i32(&apple_audio.reopen_requested, 1);
    now += 1 * ms;
    apple_audio_step(now);
    bmf_check(t, apple_test_au.unit_count == 6 && apple_test_au.units[5].starts == 1, __FILE__, __LINE__, "a reopen request tries at once");
    // No component at all (a system without the unit): a failure, never a crash.
    apple_audio_device_close();
    apple_test_au.no_component = 1;
    apple_audio.next_attempt_ns = 0;
    apple_audio_step(now);
    bmf_check(t, apple_test_au.unit_count == 6 && apple_audio.device == APPLE_AUDIO_NONE, __FILE__, __LINE__, "no component: the null pace");
    apple_test_au.no_component = 0;
    // A null-device stream never opens one.
    bmf_audio_desc null_desc = { apple_test_render, 0, 1 };
    apple_audio_reset(&null_desc, now);
    i32 count = apple_test_au.unit_count;
    for (i32 i = 0; i < 5; i++) { now += 300 * ms; apple_audio_step(now); }
    bmf_check(t, apple_test_au.unit_count == count && apple_audio_stats().mode == BMF_AUDIO_MODE_NULL, __FILE__, __LINE__, "null_device: never an attempt");
    apple_test_audio_end();
}

// iOS: RemoteIO with the session set up before each open; the app's lifecycle and interruptions
// close the unit and stop rendering; both over: a unit at once.
static void test_apple_audio_ios(bmf_test* t) {
    apple_test_audio_begin(1);
    bmf_audio_desc desc = { apple_test_render, 0, 0 };
    const i64 ms = 1000000;
    i64 now = 1000 * ms;
    apple_audio_reset(&desc, now);
    apple_audio_step(now);
    bmf_check(t, apple_test_au.unit_count == 1 && apple_test_au.looked_for.subtype == APPLE_AU_SUBTYPE_REMOTE_IO && apple_test_au.sessions == 1,
              __FILE__, __LINE__, "iOS: the session first, then RemoteIO");
    static f32 buffer[2 * 1024];
    u32 flags = 0;
    apple_test_callback(buffer, 1024, 0.0, &flags);
    bmf_atomic_store_i64(&apple_audio.last_callback_ns, now);
    apple_audio_step(now);
    bmf_check(t, apple_audio.device == APPLE_AUDIO_OPEN, __FILE__, __LINE__, "open");
    // The app resigns active (ios_main.c): the unit closes and nothing renders, no attempts.
    apple_audio_set_paused(1);
    apple_audio_step(now);
    i64 frames = apple_test_render_log.frames;
    now += 300 * ms;
    i64 paused_wait = apple_audio_step(now);
    apple_test_unit* u0 = &apple_test_au.units[0];
    bmf_check(t, u0->stops == 1 && u0->disposes == 1 && apple_audio.device == APPLE_AUDIO_PAUSED && apple_test_render_log.frames == frames &&
                 apple_test_au.unit_count == 1 && paused_wait == (i64)APPLE_AUDIO_PAUSED_WAIT_MS * ms, __FILE__, __LINE__, "inactive: closed, nothing renders, no attempts");
    // An interruption begins while inactive, the app becomes active: still paused until the interruption ends.
    apple_audio_set_interrupted(1);
    apple_audio_set_paused(0);
    apple_audio_step(now);
    bmf_check(t, apple_audio.device == APPLE_AUDIO_PAUSED && apple_test_au.unit_count == 1, __FILE__, __LINE__, "active but interrupted: still paused");
    apple_audio_set_interrupted(0);
    apple_audio_step(now);
    bmf_check(t, apple_test_au.unit_count == 2 && apple_test_au.units[1].starts == 1 && apple_test_au.sessions == 2, __FILE__, __LINE__,
              "the interruption over: the session again and a new unit at once");
    // A route change (headphones out): bmf_platform_audio_reopen's request closes and reopens.
    apple_test_callback(buffer, 1024, 0.0, &flags);
    bmf_atomic_store_i64(&apple_audio.last_callback_ns, now);
    apple_audio_step(now);
    bmf_atomic_store_i32(&apple_audio.reopen_requested, 1);
    apple_audio_step(now);
    bmf_check(t, apple_test_au.units[1].disposes == 1 && apple_test_au.unit_count == 3, __FILE__, __LINE__, "a route change reopens");
    apple_test_audio_end();
}

// The render callback's own cost (an empty render, so the mixer is not measured): the FPU save,
// set and restore, the clock, the timestamp rule, the stats and the lock, per call. Printed, never
// a budget.
static void apple_test_render_nothing(void* user, f32* out, i32 frame_count) { (void)user; (void)out; (void)frame_count; }
static void test_apple_audio_callback_cost(bmf_test* t) {
    apple_test_audio_begin(0);
    bmf_audio_desc desc = { apple_test_render_nothing, 0, 0 };
    apple_audio_reset(&desc, 0);
    static f32 buffer[2 * 512];
    enum { CALLS = 20000 };
    u32 flags = 0;
    i64 start = bmf_platform_time_ns();
    for (i32 i = 0; i < CALLS; i++) apple_test_callback(buffer, 512, (f64)i * 512.0, &flags);
    i64 took = bmf_platform_time_ns() - start;
    bmf_check(t, apple_audio_stats().frames_rendered == (i64)CALLS * 512 && apple_audio_stats().underruns == 0, __FILE__, __LINE__, "every call rendered, no gap");
    char line[160];
    i32 length = bmf_fmt_buf(line, (i32)sizeof line, "{\"bench\":\"apple_audio_callback\",\"ns_per_call\":%li,\"calls\":%i}\n", took / CALLS, (i32)CALLS);
    bmf_platform_write(BMF_STREAM_STDOUT, line, length);
    apple_test_audio_end();
}

// ---------------------------------------------------------------- apple.ios_* (task 3-45)
// src/platform/apple/ios_input.c from recorded UIKit sequences: the lifecycle (ticks only while
// active with a laid-out view; SUSPENDED at resign active, before the background), touches by
// UITouch identity in 10 slots, pixels and the safe area, the vibration style, the route-change
// rule and the argument paths.
static const char* apple_test_ios_command_name(bmf_ios_command_type type) {
    static const char* const names[BMF_IOS_CMD_COUNT] = { "none", "become_active", "resign_active", "enter_background", "enter_foreground", "terminate", "layout", "memory_warning" };
    return (u32)type < (u32)BMF_IOS_CMD_COUNT ? names[type] : "?";
}

static void test_apple_ios_lifecycle(bmf_test* t) {
    static bmf_ios_state s;
    bmf_ios_state_init(&s);
    bmf_check(t, s.event_count == 1 && s.events[0].type == BMF_EVENT_SUSPENDED && !bmf_ios_running(&s), __FILE__, __LINE__, "the run starts suspended");
    s.event_count = 0;
    // A launch, a notification banner pulled down (inactive), the home button (background), back,
    // a rotation, the app switcher, a memory warning, termination.
    struct { bmf_ios_command_type type; f64 width, height, scale; i32 ticks; } steps[] = {
        { BMF_IOS_CMD_LAYOUT, 390, 844, 3, 0 },          { BMF_IOS_CMD_BECOME_ACTIVE, 0, 0, 0, 10 },
        { BMF_IOS_CMD_RESIGN_ACTIVE, 0, 0, 0, 0 },       { BMF_IOS_CMD_BECOME_ACTIVE, 0, 0, 0, 10 },
        { BMF_IOS_CMD_RESIGN_ACTIVE, 0, 0, 0, 0 },       { BMF_IOS_CMD_ENTER_BACKGROUND, 0, 0, 0, 0 },
        { BMF_IOS_CMD_ENTER_FOREGROUND, 0, 0, 0, 0 },    { BMF_IOS_CMD_BECOME_ACTIVE, 0, 0, 0, 10 },
        { BMF_IOS_CMD_LAYOUT, 844, 390, 3, 10 },         { BMF_IOS_CMD_RESIGN_ACTIVE, 0, 0, 0, 0 },
        { BMF_IOS_CMD_MEMORY_WARNING, 0, 0, 0, 0 },      { BMF_IOS_CMD_BECOME_ACTIVE, 0, 0, 0, 10 },
        { BMF_IOS_CMD_TERMINATE, 0, 0, 0, 0 },
    };
    b32 suspended = 1, quit = 0;
    i32 resized = 0, focus_lost = 0, focus_gained = 0;
    for (i32 i = 0; i < (i32)(sizeof steps / sizeof steps[0]); i++) {
        bmf_ios_command c;
        bmf_memset(&c, 0, sizeof c);
        c.type = steps[i].type;
        c.width = steps[i].width;
        c.height = steps[i].height;
        c.scale = steps[i].scale;
        bmf_ios_lifecycle(&s, &c);
        for (i32 e = 0; e < s.event_count; e++) {
            if (s.events[e].type == BMF_EVENT_SUSPENDED) suspended = 1;
            if (s.events[e].type == BMF_EVENT_RESUMED) suspended = 0;
            if (s.events[e].type == BMF_EVENT_CLOSE_REQUESTED) quit = 1;
            if (s.events[e].type == BMF_EVENT_RESIZED) resized++;
            if (s.events[e].type == BMF_EVENT_FOCUS_LOST) focus_lost++;
            if (s.events[e].type == BMF_EVENT_FOCUS_GAINED) focus_gained++;
        }
        s.event_count = 0;
        i32 ticks = 0;
        for (i32 frame = 0; frame < 10; frame++) if (!suspended && !quit) ticks++;
        char message[160];
        bmf_fmt_buf(message, (i32)sizeof message, "step %i (%s): ticks in 10 frames", i, apple_test_ios_command_name(steps[i].type));
        bmf_check_eq_i64(t, ticks, steps[i].ticks, __FILE__, __LINE__, message);
    }
    bmf_check(t, quit && resized == 2 && focus_lost == 3 && focus_gained == 4 && s.memory_warnings == 1, __FILE__, __LINE__,
              "terminate quits; two sizes; focus follows activity (three resigns, four activations); one memory warning");
    bmf_check(t, s.width == 2532 && s.height == 1170 && s.dpi_scale == 3.0f, __FILE__, __LINE__, "844 x 390 points at scale 3: 2532 x 1170 pixels");
    // Resign active comes before the background: the engine is suspended before iOS forbids GPU work.
    bmf_ios_state_init(&s);
    bmf_ios_command c;
    bmf_memset(&c, 0, sizeof c);
    c.type = BMF_IOS_CMD_LAYOUT; c.width = 100; c.height = 200; c.scale = 2;
    bmf_ios_lifecycle(&s, &c);
    c.type = BMF_IOS_CMD_BECOME_ACTIVE;
    bmf_ios_lifecycle(&s, &c);
    s.event_count = 0;
    c.type = BMF_IOS_CMD_RESIGN_ACTIVE;
    bmf_ios_lifecycle(&s, &c);
    b32 suspended_at_resign = 0;
    for (i32 e = 0; e < s.event_count; e++) suspended_at_resign |= s.events[e].type == BMF_EVENT_SUSPENDED;
    bmf_check(t, suspended_at_resign && !bmf_ios_running(&s), __FILE__, __LINE__, "SUSPENDED at resign active");
    // The safe area in pixels; a change is flagged once.
    bmf_memset(&c, 0, sizeof c);
    c.type = BMF_IOS_CMD_LAYOUT; c.width = 390; c.height = 844; c.scale = 3; c.safe_top = 47; c.safe_bottom = 34;
    s.safe_area_changed = 0;
    bmf_ios_lifecycle(&s, &c);
    bmf_check(t, s.safe_area_changed && s.safe_area.top == 141 && s.safe_area.bottom == 102 && s.safe_area.left == 0 && s.safe_area.right == 0,
              __FILE__, __LINE__, "safe area 47 / 34 points at scale 3: 141 / 102 pixels");
    s.safe_area_changed = 0;
    bmf_ios_lifecycle(&s, &c);
    bmf_check(t, !s.safe_area_changed, __FILE__, __LINE__, "the same safe area again: no change");
}

// The state's queued pointer events as "down 0 (10,20)" items separated by "; ", then emptied.
static void apple_test_ios_take_pointers(bmf_ios_state* s, char* out, i32 capacity) {
    i32 n = 0;
    out[0] = 0;
    for (i32 i = 0; i < s->event_count; i++) {
        const bmf_event* e = &s->events[i];
        const char* what = e->type == BMF_EVENT_POINTER_DOWN ? "down" : e->type == BMF_EVENT_POINTER_MOVE ? "move" : e->type == BMF_EVENT_POINTER_UP ? "up" : 0;
        if (!what) continue;
        n += bmf_fmt_buf(out + n, capacity - n, "%s%s %i (%i,%i)%s", n ? "; " : "", what, e->pointer.slot, (i32)e->pointer.x, (i32)e->pointer.y, e->pointer.kind == BMF_POINTER_PEN ? " pen" : "");
    }
    s->event_count = 0;
}

static bmf_ios_touch apple_test_ios_touch(u64 id, f64 x, f64 y) {
    bmf_ios_touch touch = { id, x, y, 0.0, 0.0, 0 };
    return touch;
}

static void test_apple_ios_touches(bmf_test* t) {
    static bmf_ios_state s;
    bmf_ios_state_init(&s);
    bmf_ios_command c;
    bmf_memset(&c, 0, sizeof c);
    c.type = BMF_IOS_CMD_LAYOUT; c.width = 400; c.height = 300; c.scale = 2;
    bmf_ios_lifecycle(&s, &c);
    c.type = BMF_IOS_CMD_BECOME_ACTIVE;
    bmf_ios_lifecycle(&s, &c);
    s.event_count = 0;
    char got[512];
    // Two fingers down in one call (UITouch objects 0x1000 and 0x2000), points to pixels (scale 2).
    bmf_ios_touch two[2] = { apple_test_ios_touch(0x1000, 10, 20), apple_test_ios_touch(0x2000, 30, 40) };
    bmf_ios_touches(&s, BMF_IOS_TOUCH_BEGAN, two, 2);
    apple_test_ios_take_pointers(&s, got, (i32)sizeof got);
    bmf_check(t, bmf_cstr_eq(got, "down 0 (20,40); down 1 (60,80)"), __FILE__, __LINE__, got);
    // The first finger lifts; then a move lists the second finger first (a set has no order): it keeps slot 1.
    bmf_ios_touch first_up[1] = { apple_test_ios_touch(0x1000, 10, 20) };
    bmf_ios_touches(&s, BMF_IOS_TOUCH_ENDED, first_up, 1);
    bmf_ios_touch moved[1] = { apple_test_ios_touch(0x2000, 35, 45) };
    bmf_ios_touches(&s, BMF_IOS_TOUCH_MOVED, moved, 1);
    apple_test_ios_take_pointers(&s, got, (i32)sizeof got);
    bmf_check(t, bmf_cstr_eq(got, "up 0 (20,40); move 1 (70,90)"), __FILE__, __LINE__, got);
    // A new finger takes the free slot 0; the second finger is still slot 1 (identity, not index).
    bmf_ios_touch both[2] = { apple_test_ios_touch(0x3000, 1, 1), apple_test_ios_touch(0x2000, 36, 45) };
    bmf_ios_touches(&s, BMF_IOS_TOUCH_BEGAN, both, 1);
    bmf_ios_touch reordered[2] = { apple_test_ios_touch(0x2000, 37, 45), apple_test_ios_touch(0x3000, 2, 2) };
    bmf_ios_touches(&s, BMF_IOS_TOUCH_MOVED, reordered, 2);
    apple_test_ios_take_pointers(&s, got, (i32)sizeof got);
    bmf_check(t, bmf_cstr_eq(got, "down 0 (2,2); move 1 (74,90); move 0 (4,4)"), __FILE__, __LINE__, got);
    // A move that only changed force: nothing. A cancel ends the touches where they last were.
    bmf_ios_touch same[1] = { apple_test_ios_touch(0x3000, 2, 2) };
    same[0].force = 1.0;
    same[0].max_force = 6.0;
    bmf_ios_touches(&s, BMF_IOS_TOUCH_MOVED, same, 1);
    bmf_ios_touch cancelled[2] = { apple_test_ios_touch(0x3000, 99, 99), apple_test_ios_touch(0x2000, 99, 99) };
    bmf_ios_touches(&s, BMF_IOS_TOUCH_CANCELLED, cancelled, 2);
    apple_test_ios_take_pointers(&s, got, (i32)sizeof got);
    bmf_check(t, bmf_cstr_eq(got, "up 0 (4,4); up 1 (74,90)"), __FILE__, __LINE__, got);
    // Eleven fingers: ten slots, the eleventh ignored (and its end too); an unknown touch's move: nothing.
    bmf_ios_touch many[11];
    for (i32 i = 0; i < 11; i++) many[i] = apple_test_ios_touch(0x10000 + (u64)i * 16, (f64)i, 0);
    bmf_ios_touches(&s, BMF_IOS_TOUCH_BEGAN, many, 11);
    i32 downs = s.event_count;
    s.event_count = 0;
    bmf_ios_touches(&s, BMF_IOS_TOUCH_ENDED, &many[10], 1);
    bmf_ios_touch stranger[1] = { apple_test_ios_touch(0x99990, 5, 5) };
    bmf_ios_touches(&s, BMF_IOS_TOUCH_MOVED, stranger, 1);
    bmf_check(t, downs == 10 && s.event_count == 0, __FILE__, __LINE__, "10 slots; the 11th touch and a stranger are ignored");
    // Resign active releases every touch (FOCUS_LOST after the ups); touches while inactive are not taken.
    c.type = BMF_IOS_CMD_RESIGN_ACTIVE;
    bmf_ios_lifecycle(&s, &c);
    i32 ups = 0;
    b32 focus_last = 0;
    for (i32 e = 0; e < s.event_count; e++) { ups += s.events[e].type == BMF_EVENT_POINTER_UP; focus_last = s.events[e].type == BMF_EVENT_FOCUS_LOST || (focus_last && s.events[e].type == BMF_EVENT_SUSPENDED); }
    bmf_check(t, ups == 10 && focus_last, __FILE__, __LINE__, "resign active: ten ups, then FOCUS_LOST (and SUSPENDED)");
    s.event_count = 0;
    bmf_ios_touches(&s, BMF_IOS_TOUCH_BEGAN, two, 1);
    bmf_check(t, s.event_count == 0, __FILE__, __LINE__, "no touch is taken while inactive");
    // The Pencil is a pen; pressure is force / maximumPossibleForce, else 1.
    c.type = BMF_IOS_CMD_BECOME_ACTIVE;
    bmf_ios_lifecycle(&s, &c);
    s.event_count = 0;
    bmf_ios_touch pencil[2] = { apple_test_ios_touch(0x5000, 50, 50), apple_test_ios_touch(0x6000, 60, 60) };
    pencil[0].type = 2;
    pencil[0].force = 1.5;
    pencil[0].max_force = 4.0;
    bmf_ios_touches(&s, BMF_IOS_TOUCH_BEGAN, pencil, 2);
    bmf_check(t, s.event_count == 2 && s.events[0].pointer.kind == BMF_POINTER_PEN && s.events[0].pointer.pressure == 0.375f &&
                 s.events[1].pointer.kind == BMF_POINTER_TOUCH && s.events[1].pointer.pressure == 1.0f, __FILE__, __LINE__, "pencil: pen, force / max; finger without force: 1");
}

static void test_apple_ios_rules(bmf_test* t) {
    bmf_check(t, bmf_ios_vibrate_style(1) == 0 && bmf_ios_vibrate_style(15) == 0 && bmf_ios_vibrate_style(16) == 1 && bmf_ios_vibrate_style(40) == 1 &&
                 bmf_ios_vibrate_style(41) == 2 && bmf_ios_vibrate_style(1000) == 2, __FILE__, __LINE__, "vibrate: light to 15 ms, medium to 40, heavy above");
    bmf_check(t, bmf_ios_route_change_reopens(1) && bmf_ios_route_change_reopens(2) && !bmf_ios_route_change_reopens(3) && !bmf_ios_route_change_reopens(0) &&
                 !bmf_ios_route_change_reopens(8), __FILE__, __LINE__, "route change: a new device or the old one gone reopens; category changes do not");
    const char* in[7] = { "/var/app/hello.app/game", "--replay", "replays/play.60hz.bmfr", "--verify", "--save", "slot.sav", "--headless" };
    const char* out[8];
    char text[256];
    i32 n = bmf_ios_resolve_args(7, in, "/var/app/hello.app/", "/var/data/Documents/", out, 8, text, (i32)sizeof text);
    bmf_check(t, n == 7 && out[0] == in[0] && bmf_cstr_eq(out[2], "/var/app/hello.app/replays/play.60hz.bmfr") && bmf_cstr_eq(out[5], "/var/data/Documents/slot.sav") &&
                 out[3] == in[3] && out[6] == in[6], __FILE__, __LINE__, "relative --replay into the bundle, --save into Documents; the rest as given");
    const char* absolute[3] = { "game", "--replay", "/tmp/x.bmfr" };
    n = bmf_ios_resolve_args(3, absolute, "/b/", "/d/", out, 8, text, (i32)sizeof text);
    bmf_check(t, n == 3 && out[2] == absolute[2], __FILE__, __LINE__, "an absolute path stays");
    char tiny[8];
    n = bmf_ios_resolve_args(3, in, "/var/app/hello.app/", "/d/", out, 8, tiny, (i32)sizeof tiny);
    bmf_check(t, n == 3 && out[2] == in[2], __FILE__, __LINE__, "a joined path that does not fit is passed as it was");
    bmf_check(t, bmf_ios_resolve_args(7, in, "/b/", "/d/", out, 2, text, (i32)sizeof text) == 2, __FILE__, __LINE__, "at most `capacity`");
}

// ---------------------------------------------------------------- apple.ios_keys, apple.ios_bridge (task 3-45a)
// Hardware keyboards on iOS (ios_input.c): the HID usage table against hand-checked rows of the
// USB HID keyboard page, presses to keys and text, nothing while inactive, the release before
// FOCUS_LOST; the shared gamepad connection rule (macos_input.c); the bridge's pure parts
// (tools/test/ios_bridge.c): usbmuxd's messages, the device choice and Result from replies in
// usbmuxd's XML format, the shot rewriting.
static void test_apple_ios_keys(bmf_test* t) {
    // Hand-checked (2026-12-06) against the USB HID Usage Tables, keyboard page 0x07 (UIKeyboardHIDUsage).
    static const struct { i64 usage; bmf_key key; } rows[] = {
        { 0x04, BMF_KEY_A }, { 0x1D, BMF_KEY_Z }, { 0x1E, BMF_KEY_1 }, { 0x27, BMF_KEY_0 }, { 0x28, BMF_KEY_ENTER }, { 0x29, BMF_KEY_ESCAPE },
        { 0x2A, BMF_KEY_BACKSPACE }, { 0x2B, BMF_KEY_TAB }, { 0x2C, BMF_KEY_SPACE }, { 0x35, BMF_KEY_GRAVE }, { 0x39, BMF_KEY_CAPS_LOCK },
        { 0x3A, BMF_KEY_F1 }, { 0x45, BMF_KEY_F12 }, { 0x4F, BMF_KEY_RIGHT }, { 0x50, BMF_KEY_LEFT }, { 0x51, BMF_KEY_DOWN }, { 0x52, BMF_KEY_UP },
        { 0x58, BMF_KEY_KP_ENTER }, { 0x62, BMF_KEY_KP_0 }, { 0x64, BMF_KEY_INTL_BACKSLASH }, { 0x68, BMF_KEY_F13 }, { 0x73, BMF_KEY_F24 },
        { 0xE0, BMF_KEY_LEFT_CTRL }, { 0xE1, BMF_KEY_LEFT_SHIFT }, { 0xE2, BMF_KEY_LEFT_ALT }, { 0xE3, BMF_KEY_LEFT_SUPER },
        { 0xE4, BMF_KEY_RIGHT_CTRL }, { 0xE5, BMF_KEY_RIGHT_SHIFT }, { 0xE6, BMF_KEY_RIGHT_ALT }, { 0xE7, BMF_KEY_RIGHT_SUPER },
        { 0x00, BMF_KEY_NONE }, { 0x03, BMF_KEY_NONE }, { 0xE8, BMF_KEY_NONE }, { -1, BMF_KEY_NONE }, { 1000, BMF_KEY_NONE },
    };
    for (i32 i = 0; i < (i32)(sizeof rows / sizeof rows[0]); i++) {
        char message[96];
        bmf_fmt_buf(message, (i32)sizeof message, "HID usage 0x%x -> %s", (u32)rows[i].usage, bmf_key_name(rows[i].key));
        bmf_check(t, bmf_ios_key_from_hid(rows[i].usage) == rows[i].key, __FILE__, __LINE__, message);
    }
    i32 mapped = 0;
    for (i64 u = 0; u < 232; u++) mapped += bmf_ios_key_from_hid(u) != BMF_KEY_NONE;
    bmf_check_eq_i64(t, mapped, 118, __FILE__, __LINE__, "118 usages have a key (letters, digits, punctuation and editing keys, F1..F24, navigation, keypad, modifiers)");

    static bmf_ios_state s;
    bmf_ios_state_init(&s);
    bmf_ios_press a = { 0x04, 0, "a" };
    bmf_ios_presses(&s, BMF_IOS_PRESS_BEGAN, &a, 1);   // not active yet: nothing
    bmf_check(t, s.event_count == 1 && s.events[0].type == BMF_EVENT_SUSPENDED, __FILE__, __LINE__, "no keys before the app is active");
    bmf_ios_command c;
    bmf_memset(&c, 0, sizeof c);
    c.type = BMF_IOS_CMD_LAYOUT; c.width = 390; c.height = 844; c.scale = 3;
    bmf_ios_lifecycle(&s, &c);
    c.type = BMF_IOS_CMD_BECOME_ACTIVE;
    bmf_ios_lifecycle(&s, &c);
    s.event_count = 0;
    // Shift (left) down, A with "A", A again (held: nothing), Shift up, A up.
    bmf_ios_press shift = { 0xE1, 1u << 17, 0 };
    bmf_ios_press big_a = { 0x04, 1u << 17, "A" };
    bmf_ios_presses(&s, BMF_IOS_PRESS_BEGAN, &shift, 1);
    bmf_ios_presses(&s, BMF_IOS_PRESS_BEGAN, &big_a, 1);
    bmf_ios_presses(&s, BMF_IOS_PRESS_BEGAN, &big_a, 1);
    bmf_ios_presses(&s, BMF_IOS_PRESS_ENDED, &shift, 1);
    bmf_ios_presses(&s, BMF_IOS_PRESS_ENDED, &big_a, 1);
    bmf_check(t, s.event_count == 5 && s.events[0].type == BMF_EVENT_KEY_DOWN && s.events[0].key.key == BMF_KEY_LEFT_SHIFT &&
                 s.events[1].type == BMF_EVENT_KEY_DOWN && s.events[1].key.key == BMF_KEY_A && s.events[2].type == BMF_EVENT_TEXT && s.events[2].text.codepoint == 'A' &&
                 s.events[3].type == BMF_EVENT_KEY_UP && s.events[3].key.key == BMF_KEY_LEFT_SHIFT && s.events[4].type == BMF_EVENT_KEY_UP && s.events[4].key.key == BMF_KEY_A,
              __FILE__, __LINE__, "positional keys with text; a second begin of a held key does nothing");
    s.event_count = 0;
    // Several presses in one call; no text for Command+C, for the arrow (UIKit's "UIKeyInputLeftArrow"), for Enter; text for a non-ASCII letter.
    bmf_ios_press batch[4] = { { 0x06, 1u << 20, "c" }, { 0x50, 0, "UIKeyInputLeftArrow" }, { 0x28, 0, "\r" }, { 0x33, 0, "\xC3\xB6" } };
    bmf_ios_presses(&s, BMF_IOS_PRESS_BEGAN, batch, 4);
    bmf_check(t, s.event_count == 5 && s.events[0].key.key == BMF_KEY_C && s.events[1].key.key == BMF_KEY_LEFT && s.events[2].key.key == BMF_KEY_ENTER &&
                 s.events[3].key.key == BMF_KEY_SEMICOLON && s.events[4].type == BMF_EVENT_TEXT && s.events[4].text.codepoint == 0xF6,
              __FILE__, __LINE__, "text only for typing keys without Command or Control (an o-umlaut on a German layout's semicolon place)");
    s.event_count = 0;
    bmf_ios_press none = { -1, 0, 0 };   // a press without a key (a remote's button)
    bmf_ios_presses(&s, BMF_IOS_PRESS_BEGAN, &none, 1);
    bmf_ios_presses(&s, BMF_IOS_PRESS_CANCELLED, &batch[1], 1);   // a cancelled press is a release
    bmf_check(t, s.event_count == 1 && s.events[0].type == BMF_EVENT_KEY_UP && s.events[0].key.key == BMF_KEY_LEFT, __FILE__, __LINE__, "keyless presses ignored; cancel releases");
    s.event_count = 0;
    c.type = BMF_IOS_CMD_RESIGN_ACTIVE;   // C, Enter and the semicolon are still held
    bmf_ios_lifecycle(&s, &c);
    i32 ups = 0, lost_at = -1;
    for (i32 e = 0; e < s.event_count; e++) {
        if (s.events[e].type == BMF_EVENT_KEY_UP && lost_at < 0) ups++;
        if (s.events[e].type == BMF_EVENT_FOCUS_LOST) lost_at = e;
    }
    bmf_check(t, ups == 3 && lost_at == 3 && s.keys_down[0] == 0 && s.keys_down[1] == 0, __FILE__, __LINE__, "every held key released before FOCUS_LOST");
    s.event_count = 0;
    bmf_ios_presses(&s, BMF_IOS_PRESS_ENDED, &batch[0], 1);   // its up after the release: nothing
    bmf_ios_presses(&s, BMF_IOS_PRESS_BEGAN, &a, 1);         // inactive: nothing
    bmf_check(t, s.event_count == 0, __FILE__, __LINE__, "nothing while inactive");

    // Gamepads (apple_gamepad.c's connection rule): one event per slot that changed.
    bmf_gamepad before[BMF_GAMEPAD_MAX], after[BMF_GAMEPAD_MAX];
    bmf_event events[BMF_GAMEPAD_MAX];
    bmf_memset(before, 0, sizeof before);
    bmf_memset(after, 0, sizeof after);
    before[0].connected = 1;
    before[2].connected = 1;
    after[0].connected = 1;
    after[1].connected = 1;
    after[0].buttons = BMF_GAMEPAD_A;   // a button changes no connection
    i32 changes = bmf_apple_pads_changes(before, after, events);
    bmf_check(t, changes == 2 && events[0].type == BMF_EVENT_GAMEPAD_CONNECTED && events[0].gamepad.index == 1 &&
                 events[1].type == BMF_EVENT_GAMEPAD_DISCONNECTED && events[1].gamepad.index == 2 && bmf_apple_pads_changes(after, after, events) == 0,
              __FILE__, __LINE__, "pads: CONNECTED and DISCONNECTED per changed slot, nothing when unchanged");
    bmf_check(t, bmf_apple_text_kept('a') && bmf_apple_text_kept(0xF6) && !bmf_apple_text_kept('\r') && !bmf_apple_text_kept(0xF702) && !bmf_apple_text_kept(0x7F),
              __FILE__, __LINE__, "the shared text filter");
}

static void test_apple_ios_bridge(bmf_test* t) {
    // usbmuxd's request: a 16-byte header (length, version 1, message 8 = plist, tag), then XML.
    char message[2048];
    i32 n = ios_bridge_usbmux_message(message, (i32)sizeof message, 2, "Connect", 7, 47123);
    u32 header[4];
    bmf_memcpy(header, message, sizeof header);
    bmf_str body = bmf_str_make(message + 16, n - 16);
    bmf_check(t, n > 16 && header[0] == (u32)n && header[1] == 1 && header[2] == 8 && header[3] == 2, __FILE__, __LINE__, "header: length, version 1, plist message 8, tag");
    // 47123 = 0xB813: in network byte order 0x13B8 = 5048.
    bmf_check(t, bmf_str_find(body, bmf_str_from_cstr("<key>MessageType</key>\n\t<string>Connect</string>"), 0) >= 0 &&
                 bmf_str_find(body, bmf_str_from_cstr("<key>DeviceID</key>\n\t<integer>7</integer>"), 0) >= 0 &&
                 bmf_str_find(body, bmf_str_from_cstr("<key>PortNumber</key>\n\t<integer>5048</integer>"), 0) >= 0 && body.ptr[body.len - 1] == '\n',
              __FILE__, __LINE__, "Connect carries DeviceID and the port in network byte order");
    n = ios_bridge_usbmux_message(message, (i32)sizeof message, 1, "ListDevices", 0, 0);
    body = bmf_str_make(message + 16, n - 16);
    bmf_check(t, bmf_str_find(body, bmf_str_from_cstr("<string>ListDevices</string>"), 0) >= 0 && bmf_str_find(body, bmf_str_from_cstr("PortNumber"), 0) < 0,
              __FILE__, __LINE__, "ListDevices has no device or port");
    bmf_check(t, ios_bridge_usbmux_message(message, 64, 1, "ListDevices", 0, 0) == -1, __FILE__, __LINE__, "too small: -1");
    // A ListDevices reply in usbmuxd's format: one phone over USB, another over the network.
    static const char reply[] =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\">\n<dict>\n\t<key>DeviceList</key>\n\t<array>\n"
        "\t\t<dict>\n\t\t\t<key>DeviceID</key>\n\t\t\t<integer>3</integer>\n\t\t\t<key>MessageType</key>\n\t\t\t<string>Attached</string>\n\t\t\t<key>Properties</key>\n\t\t\t<dict>\n"
        "\t\t\t\t<key>ConnectionSpeed</key>\n\t\t\t\t<integer>480000000</integer>\n\t\t\t\t<key>ConnectionType</key>\n\t\t\t\t<string>USB</string>\n"
        "\t\t\t\t<key>DeviceID</key>\n\t\t\t\t<integer>3</integer>\n\t\t\t\t<key>SerialNumber</key>\n\t\t\t\t<string>00008110-001A2B3C4D5E801E</string>\n\t\t\t</dict>\n\t\t</dict>\n"
        "\t\t<dict>\n\t\t\t<key>DeviceID</key>\n\t\t\t<integer>9</integer>\n\t\t\t<key>MessageType</key>\n\t\t\t<string>Attached</string>\n\t\t\t<key>Properties</key>\n\t\t\t<dict>\n"
        "\t\t\t\t<key>ConnectionType</key>\n\t\t\t\t<string>Network</string>\n\t\t\t\t<key>DeviceID</key>\n\t\t\t\t<integer>9</integer>\n"
        "\t\t\t\t<key>SerialNumber</key>\n\t\t\t\t<string>00008030-000A11B22C33D44E</string>\n\t\t\t</dict>\n\t\t</dict>\n\t</array>\n</dict>\n</plist>\n";
    char why[512], picked[128];
    i32 length = (i32)sizeof reply - 1;
    bmf_check(t, ios_bridge_pick_device(reply, length, 0, picked, (i32)sizeof picked, why, (i32)sizeof why) == 3 && bmf_cstr_eq(picked, "00008110-001A2B3C4D5E801E"),
              __FILE__, __LINE__, "no UDID: the only device on USB");
    bmf_check(t, ios_bridge_pick_device(reply, length, "00008030000a11b22c33d44e", picked, (i32)sizeof picked, why, (i32)sizeof why) == 9, __FILE__, __LINE__,
              "a UDID without the dash and in lower case: that device, also over the network");
    i32 missing = ios_bridge_pick_device(reply, length, "00008101-FFFF", picked, (i32)sizeof picked, why, (i32)sizeof why);
    bmf_check(t, missing == -1 && bmf_str_find(bmf_str_from_cstr(why), bmf_str_from_cstr("00008110-001A2B3C4D5E801E (USB), 00008030-000A11B22C33D44E (Network)"), 0) >= 0,
              __FILE__, __LINE__, why);
    static const char empty[] = "<plist version=\"1.0\">\n<dict>\n\t<key>DeviceList</key>\n\t<array/>\n</dict>\n</plist>\n";
    bmf_check(t, ios_bridge_pick_device(empty, (i32)sizeof empty - 1, 0, picked, (i32)sizeof picked, why, (i32)sizeof why) == -1 &&
                 bmf_str_find(bmf_str_from_cstr(why), bmf_str_from_cstr("no device on USB"), 0) >= 0, __FILE__, __LINE__, why);
    bmf_check(t, ios_bridge_pick_device("bplist00xyz", 11, 0, picked, (i32)sizeof picked, why, (i32)sizeof why) == -1 &&
                 bmf_str_find(bmf_str_from_cstr(why), bmf_str_from_cstr("binary property list"), 0) >= 0, __FILE__, __LINE__, "a binary reply is named, not misread");
    static const char ok[] = "<plist version=\"1.0\">\n<dict>\n\t<key>MessageType</key>\n\t<string>Result</string>\n\t<key>Number</key>\n\t<integer>0</integer>\n</dict>\n</plist>\n";
    static const char refused[] = "<plist version=\"1.0\">\n<dict>\n\t<key>MessageType</key>\n\t<string>Result</string>\n\t<key>Number</key>\n\t<integer>3</integer>\n</dict>\n</plist>\n";
    bmf_check(t, ios_bridge_result_number(ok, (i32)sizeof ok - 1) == 0 && ios_bridge_result_number(refused, (i32)sizeof refused - 1) == 3 &&
                 ios_bridge_result_number(reply, length) == -1, __FILE__, __LINE__, "Result's Number; anything else -1");
    // Shot lines: the request rewritten to the run's own file, the response's path put back.
    char out[256], local[64];
    n = ios_bridge_shot_request("shot out/a b.png", bmf_cstr_len("shot out/a b.png"), 5, out, (i32)sizeof out, local, (i32)sizeof local);
    bmf_check(t, n == 26 && bmf_memcmp(out, "shot bmf_shot_5.png b.png\n", 26) == 0 && bmf_cstr_eq(local, "out/a"), __FILE__, __LINE__,
              "the path is the first word (as the protocol reads it); the rest follows");
    static const char bom_line[] = "\xEF\xBB\xBF  shot\tout/x.png 64 36";
    n = ios_bridge_shot_request(bom_line, (i32)sizeof bom_line - 1, 12, out, (i32)sizeof out, local, (i32)sizeof local);
    bmf_check(t, n == 27 && bmf_memcmp(out, "shot bmf_shot_12.png 64 36\n", 27) == 0 && bmf_cstr_eq(local, "out/x.png"), __FILE__, __LINE__, "a BOM and blanks before it; W H kept");
    bmf_check(t, ios_bridge_shot_request("shots x", 7, 1, out, (i32)sizeof out, local, (i32)sizeof local) == -1 &&
                 ios_bridge_shot_request("shot ", 5, 1, out, (i32)sizeof out, local, (i32)sizeof local) == -1 &&
                 ios_bridge_shot_request("step 1", 6, 1, out, (i32)sizeof out, local, (i32)sizeof local) == -1, __FILE__, __LINE__, "other lines pass unchanged");
    i32 rest = 0;
    static const char response[] = "{\"ok\":1,\"path\":\"bmf_shot_12.png\",\"width\":64,\"height\":36}";
    i32 number = ios_bridge_shot_response(response, (i32)sizeof response - 1, &rest);
    bmf_check(t, number == 12 && bmf_cstr_eq(response + rest, ",\"width\":64,\"height\":36}"), __FILE__, __LINE__, "the response's number and what follows its path");
    bmf_check(t, ios_bridge_shot_response("{\"ok\":1,\"path\":\"out/a.png\"}", bmf_cstr_len("{\"ok\":1,\"path\":\"out/a.png\"}"), &rest) == 0 && ios_bridge_shot_response("{\"ok\":0}", 8, &rest) == 0,
              __FILE__, __LINE__, "other responses: 0");
    bmf_check(t, ios_bridge_same_udid("00008110-001A2B3C4D5E801E", "00008110001a2b3c4d5e801e") && !ios_bridge_same_udid("0000", "00001"), __FILE__, __LINE__, "UDIDs: dashes and case ignored");
}
