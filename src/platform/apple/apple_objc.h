// apple_objc.h: the Objective-C runtime from C (task 3-41). AppKit, UIKit, QuartzCore, Metal and
// GameController are Objective-C APIs; bmf calls them through libobjc's C functions with our own
// declarations (no SDK headers, R1; the symbols are in apple_imports.txt). The rules:
//   - objc_msgSend is never called variadically and never through its declared type: every call
//     goes through a static inline wrapper below that casts it to the exact function type of the
//     call shape (return type, then self, _cmd, then the arguments). arm64's variadic convention
//     passes variadic arguments on the stack, so a variadic call would hand the method garbage,
//     and floats and structs only travel right with the exact type (CGRect is a homogeneous float
//     aggregate in d0..d3 on arm64 and goes in memory on x86_64).
//   - Struct returns: on x86_64 a struct over 16 bytes comes back in memory through a hidden
//     pointer, so the call goes through objc_msgSend_stret (the pointer first, then self, _cmd);
//     16 bytes and less (CGPoint, CGSize) come back in registers through objc_msgSend. arm64 has
//     no objc_msgSend_stret at all: x8 carries the result pointer and objc_msgSend leaves it
//     alone. Which entry a shape uses on each architecture is data (APPLE_OBJC_SHAPES, one row per
//     wrapper), checked against the ABI rule (apple_objc_send_for) and against hand-checked values
//     by the unit test apple.objc_shapes; a wrapper reaches objc_msgSend_stret only through its
//     row, so a wrong row is a failing test, not a wrong frame on an Intel Mac.
//   - BOOL is `signed char` on x86_64 macOS (encoding 'c') and `bool` on arm64 and iOS ('B'):
//     apple_bool and the encodings follow the architecture.
//   - Selectors are registered once (apple_objc_init) into a table indexed by APPLE_SEL_*; classes
//     come from objc_getClass into a table indexed by APPLE_CLASS_* (0 when the class does not
//     exist on this platform, e.g. NSWindow on iOS).
//   - Our own classes (the application delegate, the window delegate, the view) are made at run
//     time (apple_objc_class_make: objc_allocateClassPair, class_addMethod with the type encoding
//     of each method, objc_registerClassPair) from the method table APPLE_OBJC_METHODS, whose
//     encodings the unit test apple.objc_encodings compares with hand-checked strings for both
//     architectures. The implementations (IMPs) are the platform layer's (3-42, 3-45).
//   - Autorelease pools: apple_objc_pool_push / apple_objc_pool_pop (libobjc's
//     objc_autoreleasePoolPush/Pop, what @autoreleasepool compiles to) around each frame and
//     around startup, so autoreleased objects never pile up.
// The tables and the encoder are pure and compiled into every test runner (any OS); the wrappers
// are static inline and reach libobjc only when an Apple build calls them. Main thread only for
// AppKit and UIKit objects (their rule); the tables are written once by apple_objc_init.

// ---------------------------------------------------------------- types
typedef struct apple_objc_object* apple_id;      // id
typedef struct apple_objc_selector* apple_sel;   // SEL
typedef struct apple_objc_class* apple_class;    // Class
typedef void (*apple_imp)(void);                 // IMP: cast to the method's exact type when added
#if BMF_ARCH_X64
typedef signed char apple_bool;                  // BOOL on x86_64 macOS
#else
typedef _Bool apple_bool;                        // BOOL on arm64 (macOS and iOS)
#endif
typedef struct apple_cg_point { f64 x, y; } apple_cg_point;            // CGPoint (CGFloat = double on 64-bit)
typedef struct apple_cg_size { f64 width, height; } apple_cg_size;     // CGSize
typedef struct apple_cg_rect { apple_cg_point origin; apple_cg_size size; } apple_cg_rect;   // CGRect, 32 bytes
// Metal's by-value structs (task 3-43; NSUInteger = u64, double = f64): MTLOrigin, MTLSize,
// MTLRegion, MTLScissorRect, MTLClearColor.
typedef struct apple_mtl_origin { u64 x, y, z; } apple_mtl_origin;
typedef struct apple_mtl_size { u64 width, height, depth; } apple_mtl_size;
typedef struct apple_mtl_region { apple_mtl_origin origin; apple_mtl_size size; } apple_mtl_region;
typedef struct apple_mtl_scissor { u64 x, y, width, height; } apple_mtl_scissor;
typedef struct apple_mtl_clear_color { f64 red, green, blue, alpha; } apple_mtl_clear_color;
// UIKit's UIEdgeInsets (task 3-45: safeAreaInsets), 32 bytes: a struct return over 16 bytes, so
// objc_msgSend_stret on x86_64 by the ABI rule (iOS devices are arm64 only: d0..d3 there).
typedef struct apple_ui_edge_insets { f64 top, left, bottom, right; } apple_ui_edge_insets;

// ---------------------------------------------------------------- libobjc (apple_imports.txt)
extern apple_class objc_getClass(const char* name);
extern apple_sel sel_registerName(const char* name);
extern void objc_msgSend(void);          // never called as declared: cast per call shape
#if BMF_ARCH_X64
extern void objc_msgSend_stret(void);    // x86_64 only (arm64's libobjc has none)
#endif
extern apple_class objc_allocateClassPair(apple_class superclass, const char* name, u64 extra_bytes);
extern void objc_registerClassPair(apple_class cls);
extern apple_bool class_addMethod(apple_class cls, apple_sel name, apple_imp imp, const char* types);
extern apple_class object_getClass(apple_id object);   // a class's metaclass, for class methods
extern void* objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void* pool);

// ---------------------------------------------------------------- type kinds and encodings
// The kinds that occur in our call shapes and methods, with their Objective-C type encoding
// (the runtime's @encode strings) and size.
typedef enum apple_type {
    APPLE_T_VOID,      // v
    APPLE_T_ID,        // @
    APPLE_T_CLASS,     // #
    APPLE_T_SEL,       // :
    APPLE_T_BOOL,      // c on x86_64, B on arm64
    APPLE_T_U16,       // S (unichar, unsigned short: NSEvent keyCode)
    APPLE_T_I32,       // i
    APPLE_T_U32,       // I
    APPLE_T_I64,       // q (NSInteger)
    APPLE_T_U64,       // Q (NSUInteger, enums such as NSEventModifierFlags, MTLPixelFormat)
    APPLE_T_F64,       // d (CGFloat, NSTimeInterval)
    APPLE_T_CSTR,      // * (const char*)
    APPLE_T_PTR,       // ^v (void*)
    APPLE_T_CGPOINT,   // {CGPoint=dd}
    APPLE_T_CGSIZE,    // {CGSize=dd}
    APPLE_T_CGRECT,    // {CGRect={CGPoint=dd}{CGSize=dd}}
    APPLE_T_F32,       // f (float: GameController values, task 3-42)
    APPLE_T_MTL_ORIGIN,      // {MTLOrigin=QQQ}, 24 bytes (task 3-43: Metal's by-value structs)
    APPLE_T_MTL_SIZE,        // {MTLSize=QQQ}, 24 bytes
    APPLE_T_MTL_REGION,      // {MTLRegion={MTLOrigin=QQQ}{MTLSize=QQQ}}, 48 bytes
    APPLE_T_MTL_SCISSOR,     // {MTLScissorRect=QQQQ}, 32 bytes
    APPLE_T_MTL_CLEAR_COLOR, // {MTLClearColor=dddd}, 32 bytes (a homogeneous double aggregate: d0..d3 on arm64)
    APPLE_T_UIEDGEINSETS,    // {UIEdgeInsets=dddd}, 32 bytes (task 3-45)
    APPLE_T_COUNT
} apple_type;

static inline i32 apple_type_size(apple_type t) {
    switch (t) {
        case APPLE_T_VOID: return 0;
        case APPLE_T_BOOL: return 1;
        case APPLE_T_U16: return 2;
        case APPLE_T_I32: case APPLE_T_U32: case APPLE_T_F32: return 4;
        case APPLE_T_CGPOINT: case APPLE_T_CGSIZE: return 16;
        case APPLE_T_MTL_ORIGIN: case APPLE_T_MTL_SIZE: return 24;
        case APPLE_T_MTL_SCISSOR: case APPLE_T_MTL_CLEAR_COLOR: case APPLE_T_UIEDGEINSETS: return 32;
        case APPLE_T_MTL_REGION: return 48;
        case APPLE_T_CGRECT: return 32;
        default: return 8;   // pointers, 64-bit integers, double
    }
}

static inline const char* apple_type_encoding(apple_type t, b32 x86_64) {
    switch (t) {
        case APPLE_T_VOID: return "v";
        case APPLE_T_ID: return "@";
        case APPLE_T_CLASS: return "#";
        case APPLE_T_SEL: return ":";
        case APPLE_T_BOOL: return x86_64 ? "c" : "B";
        case APPLE_T_U16: return "S";
        case APPLE_T_I32: return "i";
        case APPLE_T_U32: return "I";
        case APPLE_T_I64: return "q";
        case APPLE_T_U64: return "Q";
        case APPLE_T_F64: return "d";
        case APPLE_T_CSTR: return "*";
        case APPLE_T_PTR: return "^v";
        case APPLE_T_CGPOINT: return "{CGPoint=dd}";
        case APPLE_T_CGSIZE: return "{CGSize=dd}";
        case APPLE_T_CGRECT: return "{CGRect={CGPoint=dd}{CGSize=dd}}";
        case APPLE_T_F32: return "f";
        case APPLE_T_MTL_ORIGIN: return "{MTLOrigin=QQQ}";
        case APPLE_T_MTL_SIZE: return "{MTLSize=QQQ}";
        case APPLE_T_MTL_REGION: return "{MTLRegion={MTLOrigin=QQQ}{MTLSize=QQQ}}";
        case APPLE_T_MTL_SCISSOR: return "{MTLScissorRect=QQQQ}";
        case APPLE_T_MTL_CLEAR_COLOR: return "{MTLClearColor=dddd}";
        case APPLE_T_UIEDGEINSETS: return "{UIEdgeInsets=dddd}";
        default: return "?";
    }
}

// A method's type encoding: the return type, '@' (self), ':' (_cmd), then the arguments, as
// class_addMethod takes it (no frame offsets: the runtime does not need them). Returns the
// length written (out is NUL-terminated), or -1 when it does not fit. O(length).
static inline i32 apple_objc_encode(apple_type ret, const apple_type* args, i32 arg_count, b32 x86_64, char* out, i32 capacity) {
    i32 length = 0;
    for (i32 i = -3; i < arg_count; i++) {
        const char* part = i == -3 ? apple_type_encoding(ret, x86_64) : i == -2 ? "@" : i == -1 ? ":" : apple_type_encoding(args[i], x86_64);
        for (const char* c = part; *c; c++) {
            if (length + 1 >= capacity) return -1;
            out[length++] = *c;
        }
    }
    if (length >= capacity) return -1;
    out[length] = 0;
    return length;
}

// ---------------------------------------------------------------- call shapes
// Which objc_msgSend entry a return type needs (the ABI rule above): x86_64 sends a struct over
// 16 bytes through objc_msgSend_stret; arm64 always uses objc_msgSend.
typedef enum apple_send { APPLE_SEND_PLAIN = 0, APPLE_SEND_STRET = 1 } apple_send;

static inline apple_send apple_objc_send_for(apple_type ret, b32 x86_64) {
    return x86_64 && apple_type_size(ret) > 16 ? APPLE_SEND_STRET : APPLE_SEND_PLAIN;
}

// One row per wrapper: its return and argument kinds (after self and _cmd) and the entry it
// uses on each architecture. The wrappers below read their row's entry.
typedef enum apple_shape {
    APPLE_SHAPE_ID,                     // id f(id, SEL)
    APPLE_SHAPE_ID_ID,                  // id f(id, SEL, id)
    APPLE_SHAPE_ID_CSTR,                // id f(id, SEL, const char*)
    APPLE_SHAPE_ID_U64,                 // id f(id, SEL, NSUInteger)
    APPLE_SHAPE_ID_RECT,                // id f(id, SEL, CGRect): initWithFrame:
    APPLE_SHAPE_ID_RECT_U64_U64_BOOL,   // id f(id, SEL, CGRect, NSUInteger, NSUInteger, BOOL): initWithContentRect:styleMask:backing:defer:
    APPLE_SHAPE_ID_U64_ID_ID_BOOL,      // id f(id, SEL, NSUInteger, id, id, BOOL): nextEventMatchingMask:untilDate:inMode:dequeue:
    APPLE_SHAPE_VOID,                   // void f(id, SEL)
    APPLE_SHAPE_VOID_ID,                // void f(id, SEL, id)
    APPLE_SHAPE_VOID_BOOL,              // void f(id, SEL, BOOL)
    APPLE_SHAPE_VOID_U64,               // void f(id, SEL, NSUInteger)
    APPLE_SHAPE_VOID_F64,               // void f(id, SEL, CGFloat)
    APPLE_SHAPE_VOID_SIZE,              // void f(id, SEL, CGSize): setDrawableSize:
    APPLE_SHAPE_VOID_RECT,              // void f(id, SEL, CGRect): setFrame:
    APPLE_SHAPE_BOOL,                   // BOOL f(id, SEL)
    APPLE_SHAPE_BOOL_I64,               // BOOL f(id, SEL, NSInteger): setActivationPolicy:
    APPLE_SHAPE_U16,                    // unsigned short f(id, SEL): keyCode
    APPLE_SHAPE_U64,                    // NSUInteger f(id, SEL): modifierFlags, type, processorCount
    APPLE_SHAPE_F64,                    // CGFloat f(id, SEL): backingScaleFactor, scrollingDeltaY
    APPLE_SHAPE_POINT,                  // CGPoint f(id, SEL): locationInWindow
    APPLE_SHAPE_SIZE,                   // CGSize f(id, SEL): drawableSize
    APPLE_SHAPE_RECT,                   // CGRect f(id, SEL): frame, bounds
    APPLE_SHAPE_RECT_RECT,              // CGRect f(id, SEL, CGRect): convertRectToBacking:
    APPLE_SHAPE_F32,                    // float f(id, SEL): GCControllerAxisInput value (task 3-42)
    APPLE_SHAPE_BOOL_ID,                // BOOL f(id, SEL, id): makeFirstResponder: (task 3-42)
    APPLE_SHAPE_ID_U64_U64,             // id f(id, SEL, NSUInteger, NSUInteger): newBufferWithLength:options: (task 3-43)
    APPLE_SHAPE_ID_ID_ID_PTR,           // id f(id, SEL, id, id, NSError**): newLibraryWithSource:options:error:
    APPLE_SHAPE_ID_ID_PTR,              // id f(id, SEL, id, NSError**): newRenderPipelineStateWithDescriptor:error:
    APPLE_SHAPE_ID_U64_U64_U64_BOOL,    // id f(id, SEL, NSUInteger x3, BOOL): texture2DDescriptorWithPixelFormat:width:height:mipmapped:
    APPLE_SHAPE_VOID_ID_U64,            // void f(id, SEL, id, NSUInteger): setVertexTexture:atIndex:
    APPLE_SHAPE_VOID_ID_U64_U64,        // void f(id, SEL, id, NSUInteger, NSUInteger): setVertexBuffer:offset:atIndex:
    APPLE_SHAPE_VOID_U64X5,             // void f(id, SEL, NSUInteger x5): drawPrimitives:vertexStart:vertexCount:instanceCount:baseInstance:
    APPLE_SHAPE_VOID_SCISSOR,           // void f(id, SEL, MTLScissorRect): setScissorRect:
    APPLE_SHAPE_VOID_CLEAR_COLOR,       // void f(id, SEL, MTLClearColor): setClearColor:
    APPLE_SHAPE_VOID_REGION_U64_PTR_U64,// void f(id, SEL, MTLRegion, NSUInteger, const void*, NSUInteger): replaceRegion:mipmapLevel:withBytes:bytesPerRow:
    APPLE_SHAPE_VOID_TEXTURE_TO_BUFFER, // void f(id, SEL, id, NSUInteger, NSUInteger, MTLOrigin, MTLSize, id, NSUInteger x3): copyFromTexture:...toBuffer:...
    APPLE_SHAPE_VOID_ID_U64_ID_U64_U64, // void f(id, SEL, id, NSUInteger, id, NSUInteger, NSUInteger): copyFromBuffer:sourceOffset:toBuffer:destinationOffset:size:
    APPLE_SHAPE_BOOL_SEL,               // BOOL f(id, SEL, SEL): respondsToSelector:
    APPLE_SHAPE_BOOL_ID_PTR,            // BOOL f(id, SEL, id, NSError**): setCategory:error: (task 3-44)
    APPLE_SHAPE_BOOL_BOOL_PTR,          // BOOL f(id, SEL, BOOL, NSError**): setActive:error: (task 3-44)
    APPLE_SHAPE_INSETS,                 // UIEdgeInsets f(id, SEL): safeAreaInsets (task 3-45)
    APPLE_SHAPE_POINT_ID,               // CGPoint f(id, SEL, id): locationInView: (task 3-45)
    APPLE_SHAPE_VOID_SEL_ID_F64,        // void f(id, SEL, SEL, id, NSTimeInterval): performSelector:withObject:afterDelay: (task 3-45)
    APPLE_SHAPE_VOID_ID_SEL_ID_ID,      // void f(id, SEL, id, SEL, id, id): addObserver:selector:name:object: (task 3-45)
    APPLE_SHAPE_COUNT
} apple_shape;

typedef struct apple_objc_shape {
    const char* name;
    apple_type ret;
    apple_type args[10];
    i32 arg_count;
    apple_send x86_64, arm64;   // the entry the wrapper uses
} apple_objc_shape;

static const apple_objc_shape APPLE_OBJC_SHAPES[APPLE_SHAPE_COUNT] = {
    { "id",                   APPLE_T_ID,      { APPLE_T_VOID },                                                  0, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "id_id",                APPLE_T_ID,      { APPLE_T_ID },                                                    1, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "id_cstr",              APPLE_T_ID,      { APPLE_T_CSTR },                                                  1, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "id_u64",               APPLE_T_ID,      { APPLE_T_U64 },                                                   1, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "id_rect",              APPLE_T_ID,      { APPLE_T_CGRECT },                                                1, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "id_rect_u64_u64_bool", APPLE_T_ID,      { APPLE_T_CGRECT, APPLE_T_U64, APPLE_T_U64, APPLE_T_BOOL },        4, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "id_u64_id_id_bool",    APPLE_T_ID,      { APPLE_T_U64, APPLE_T_ID, APPLE_T_ID, APPLE_T_BOOL },             4, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "void",                 APPLE_T_VOID,    { APPLE_T_VOID },                                                  0, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "void_id",              APPLE_T_VOID,    { APPLE_T_ID },                                                    1, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "void_bool",            APPLE_T_VOID,    { APPLE_T_BOOL },                                                  1, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "void_u64",             APPLE_T_VOID,    { APPLE_T_U64 },                                                   1, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "void_f64",             APPLE_T_VOID,    { APPLE_T_F64 },                                                   1, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "void_size",            APPLE_T_VOID,    { APPLE_T_CGSIZE },                                                1, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "void_rect",            APPLE_T_VOID,    { APPLE_T_CGRECT },                                                1, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "bool",                 APPLE_T_BOOL,    { APPLE_T_VOID },                                                  0, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "bool_i64",             APPLE_T_BOOL,    { APPLE_T_I64 },                                                   1, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "u16",                  APPLE_T_U16,     { APPLE_T_VOID },                                                  0, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "u64",                  APPLE_T_U64,     { APPLE_T_VOID },                                                  0, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "f64",                  APPLE_T_F64,     { APPLE_T_VOID },                                                  0, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "point",                APPLE_T_CGPOINT, { APPLE_T_VOID },                                                  0, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "size",                 APPLE_T_CGSIZE,  { APPLE_T_VOID },                                                  0, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "rect",                 APPLE_T_CGRECT,  { APPLE_T_VOID },                                                  0, APPLE_SEND_STRET, APPLE_SEND_PLAIN },
    { "rect_rect",            APPLE_T_CGRECT,  { APPLE_T_CGRECT },                                                1, APPLE_SEND_STRET, APPLE_SEND_PLAIN },
    { "f32",                  APPLE_T_F32,     { APPLE_T_VOID },                                                  0, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "bool_id",              APPLE_T_BOOL,    { APPLE_T_ID },                                                    1, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "id_u64_u64",           APPLE_T_ID,      { APPLE_T_U64, APPLE_T_U64 },                                      2, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "id_id_id_ptr",         APPLE_T_ID,      { APPLE_T_ID, APPLE_T_ID, APPLE_T_PTR },                           3, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "id_id_ptr",            APPLE_T_ID,      { APPLE_T_ID, APPLE_T_PTR },                                       2, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "id_u64_u64_u64_bool",  APPLE_T_ID,      { APPLE_T_U64, APPLE_T_U64, APPLE_T_U64, APPLE_T_BOOL },           4, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "void_id_u64",          APPLE_T_VOID,    { APPLE_T_ID, APPLE_T_U64 },                                       2, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "void_id_u64_u64",      APPLE_T_VOID,    { APPLE_T_ID, APPLE_T_U64, APPLE_T_U64 },                          3, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "void_u64x5",           APPLE_T_VOID,    { APPLE_T_U64, APPLE_T_U64, APPLE_T_U64, APPLE_T_U64, APPLE_T_U64 }, 5, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "void_scissor",         APPLE_T_VOID,    { APPLE_T_MTL_SCISSOR },                                           1, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "void_clear_color",     APPLE_T_VOID,    { APPLE_T_MTL_CLEAR_COLOR },                                       1, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "void_region_u64_ptr_u64", APPLE_T_VOID, { APPLE_T_MTL_REGION, APPLE_T_U64, APPLE_T_PTR, APPLE_T_U64 },      4, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "void_texture_to_buffer", APPLE_T_VOID,  { APPLE_T_ID, APPLE_T_U64, APPLE_T_U64, APPLE_T_MTL_ORIGIN, APPLE_T_MTL_SIZE, APPLE_T_ID, APPLE_T_U64, APPLE_T_U64, APPLE_T_U64 }, 9, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "void_id_u64_id_u64_u64", APPLE_T_VOID,  { APPLE_T_ID, APPLE_T_U64, APPLE_T_ID, APPLE_T_U64, APPLE_T_U64 }, 5, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "bool_sel",             APPLE_T_BOOL,    { APPLE_T_SEL },                                                   1, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "bool_id_ptr",          APPLE_T_BOOL,    { APPLE_T_ID, APPLE_T_PTR },                                       2, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "bool_bool_ptr",        APPLE_T_BOOL,    { APPLE_T_BOOL, APPLE_T_PTR },                                     2, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "insets",               APPLE_T_UIEDGEINSETS, { APPLE_T_VOID },                                             0, APPLE_SEND_STRET, APPLE_SEND_PLAIN },
    { "point_id",             APPLE_T_CGPOINT, { APPLE_T_ID },                                                    1, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "void_sel_id_f64",      APPLE_T_VOID,    { APPLE_T_SEL, APPLE_T_ID, APPLE_T_F64 },                          3, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
    { "void_id_sel_id_id",    APPLE_T_VOID,    { APPLE_T_ID, APPLE_T_SEL, APPLE_T_ID, APPLE_T_ID },               4, APPLE_SEND_PLAIN, APPLE_SEND_PLAIN },
};

// The entry the wrapper of `shape` uses on this build's architecture.
static inline apple_send apple_objc_send(apple_shape shape) {
    return BMF_ARCH_X64 ? APPLE_OBJC_SHAPES[shape].x86_64 : APPLE_OBJC_SHAPES[shape].arm64;
}

// ---------------------------------------------------------------- wrappers (one per shape)
static inline apple_id apple_msg_id(apple_id self, apple_sel sel) { return ((apple_id (*)(apple_id, apple_sel))objc_msgSend)(self, sel); }
static inline apple_id apple_msg_id_id(apple_id self, apple_sel sel, apple_id a) { return ((apple_id (*)(apple_id, apple_sel, apple_id))objc_msgSend)(self, sel, a); }
static inline apple_id apple_msg_id_cstr(apple_id self, apple_sel sel, const char* a) { return ((apple_id (*)(apple_id, apple_sel, const char*))objc_msgSend)(self, sel, a); }
static inline apple_id apple_msg_id_u64(apple_id self, apple_sel sel, u64 a) { return ((apple_id (*)(apple_id, apple_sel, u64))objc_msgSend)(self, sel, a); }
static inline apple_id apple_msg_id_rect(apple_id self, apple_sel sel, apple_cg_rect a) { return ((apple_id (*)(apple_id, apple_sel, apple_cg_rect))objc_msgSend)(self, sel, a); }
static inline apple_id apple_msg_id_rect_u64_u64_bool(apple_id self, apple_sel sel, apple_cg_rect a, u64 b, u64 c, apple_bool d) {
    return ((apple_id (*)(apple_id, apple_sel, apple_cg_rect, u64, u64, apple_bool))objc_msgSend)(self, sel, a, b, c, d);
}
static inline apple_id apple_msg_id_u64_id_id_bool(apple_id self, apple_sel sel, u64 a, apple_id b, apple_id c, apple_bool d) {
    return ((apple_id (*)(apple_id, apple_sel, u64, apple_id, apple_id, apple_bool))objc_msgSend)(self, sel, a, b, c, d);
}
static inline void apple_msg_void(apple_id self, apple_sel sel) { ((void (*)(apple_id, apple_sel))objc_msgSend)(self, sel); }
static inline void apple_msg_void_id(apple_id self, apple_sel sel, apple_id a) { ((void (*)(apple_id, apple_sel, apple_id))objc_msgSend)(self, sel, a); }
static inline void apple_msg_void_bool(apple_id self, apple_sel sel, apple_bool a) { ((void (*)(apple_id, apple_sel, apple_bool))objc_msgSend)(self, sel, a); }
static inline void apple_msg_void_u64(apple_id self, apple_sel sel, u64 a) { ((void (*)(apple_id, apple_sel, u64))objc_msgSend)(self, sel, a); }
static inline void apple_msg_void_f64(apple_id self, apple_sel sel, f64 a) { ((void (*)(apple_id, apple_sel, f64))objc_msgSend)(self, sel, a); }
static inline void apple_msg_void_size(apple_id self, apple_sel sel, apple_cg_size a) { ((void (*)(apple_id, apple_sel, apple_cg_size))objc_msgSend)(self, sel, a); }
static inline void apple_msg_void_rect(apple_id self, apple_sel sel, apple_cg_rect a) { ((void (*)(apple_id, apple_sel, apple_cg_rect))objc_msgSend)(self, sel, a); }
static inline apple_bool apple_msg_bool(apple_id self, apple_sel sel) { return ((apple_bool (*)(apple_id, apple_sel))objc_msgSend)(self, sel); }
static inline apple_bool apple_msg_bool_i64(apple_id self, apple_sel sel, i64 a) { return ((apple_bool (*)(apple_id, apple_sel, i64))objc_msgSend)(self, sel, a); }
static inline u16 apple_msg_u16(apple_id self, apple_sel sel) { return ((u16 (*)(apple_id, apple_sel))objc_msgSend)(self, sel); }
static inline u64 apple_msg_u64(apple_id self, apple_sel sel) { return ((u64 (*)(apple_id, apple_sel))objc_msgSend)(self, sel); }
static inline f64 apple_msg_f64(apple_id self, apple_sel sel) { return ((f64 (*)(apple_id, apple_sel))objc_msgSend)(self, sel); }
static inline apple_cg_point apple_msg_point(apple_id self, apple_sel sel) { return ((apple_cg_point (*)(apple_id, apple_sel))objc_msgSend)(self, sel); }
static inline apple_cg_size apple_msg_size(apple_id self, apple_sel sel) { return ((apple_cg_size (*)(apple_id, apple_sel))objc_msgSend)(self, sel); }
static inline f32 apple_msg_f32(apple_id self, apple_sel sel) { return ((f32 (*)(apple_id, apple_sel))objc_msgSend)(self, sel); }
static inline apple_bool apple_msg_bool_id(apple_id self, apple_sel sel, apple_id a) { return ((apple_bool (*)(apple_id, apple_sel, apple_id))objc_msgSend)(self, sel, a); }
// Metal (task 3-43): struct arguments travel by value with the exact type (arm64: MTLClearColor in
// d0..d3, the larger structs through a pointer the compiler makes; x86_64: on the stack).
static inline apple_id apple_msg_id_u64_u64(apple_id self, apple_sel sel, u64 a, u64 b) { return ((apple_id (*)(apple_id, apple_sel, u64, u64))objc_msgSend)(self, sel, a, b); }
static inline apple_id apple_msg_id_id_id_ptr(apple_id self, apple_sel sel, apple_id a, apple_id b, void* c) { return ((apple_id (*)(apple_id, apple_sel, apple_id, apple_id, void*))objc_msgSend)(self, sel, a, b, c); }
static inline apple_id apple_msg_id_id_ptr(apple_id self, apple_sel sel, apple_id a, void* b) { return ((apple_id (*)(apple_id, apple_sel, apple_id, void*))objc_msgSend)(self, sel, a, b); }
static inline apple_id apple_msg_id_u64_u64_u64_bool(apple_id self, apple_sel sel, u64 a, u64 b, u64 c, apple_bool d) {
    return ((apple_id (*)(apple_id, apple_sel, u64, u64, u64, apple_bool))objc_msgSend)(self, sel, a, b, c, d);
}
static inline void apple_msg_void_id_u64(apple_id self, apple_sel sel, apple_id a, u64 b) { ((void (*)(apple_id, apple_sel, apple_id, u64))objc_msgSend)(self, sel, a, b); }
static inline void apple_msg_void_id_u64_u64(apple_id self, apple_sel sel, apple_id a, u64 b, u64 c) { ((void (*)(apple_id, apple_sel, apple_id, u64, u64))objc_msgSend)(self, sel, a, b, c); }
static inline void apple_msg_void_u64x5(apple_id self, apple_sel sel, u64 a, u64 b, u64 c, u64 d, u64 e) {
    ((void (*)(apple_id, apple_sel, u64, u64, u64, u64, u64))objc_msgSend)(self, sel, a, b, c, d, e);
}
static inline void apple_msg_void_scissor(apple_id self, apple_sel sel, apple_mtl_scissor a) { ((void (*)(apple_id, apple_sel, apple_mtl_scissor))objc_msgSend)(self, sel, a); }
static inline void apple_msg_void_clear_color(apple_id self, apple_sel sel, apple_mtl_clear_color a) { ((void (*)(apple_id, apple_sel, apple_mtl_clear_color))objc_msgSend)(self, sel, a); }
static inline void apple_msg_void_region_u64_ptr_u64(apple_id self, apple_sel sel, apple_mtl_region a, u64 b, const void* c, u64 d) {
    ((void (*)(apple_id, apple_sel, apple_mtl_region, u64, const void*, u64))objc_msgSend)(self, sel, a, b, c, d);
}
static inline void apple_msg_void_texture_to_buffer(apple_id self, apple_sel sel, apple_id a, u64 b, u64 c, apple_mtl_origin d, apple_mtl_size e, apple_id f, u64 g, u64 h, u64 i) {
    ((void (*)(apple_id, apple_sel, apple_id, u64, u64, apple_mtl_origin, apple_mtl_size, apple_id, u64, u64, u64))objc_msgSend)(self, sel, a, b, c, d, e, f, g, h, i);
}
static inline void apple_msg_void_id_u64_id_u64_u64(apple_id self, apple_sel sel, apple_id a, u64 b, apple_id c, u64 d, u64 e) {
    ((void (*)(apple_id, apple_sel, apple_id, u64, apple_id, u64, u64))objc_msgSend)(self, sel, a, b, c, d, e);
}
static inline apple_bool apple_msg_bool_sel(apple_id self, apple_sel sel, apple_sel a) { return ((apple_bool (*)(apple_id, apple_sel, apple_sel))objc_msgSend)(self, sel, a); }
// AVAudioSession (task 3-44).
static inline apple_bool apple_msg_bool_id_ptr(apple_id self, apple_sel sel, apple_id a, void* b) { return ((apple_bool (*)(apple_id, apple_sel, apple_id, void*))objc_msgSend)(self, sel, a, b); }
static inline apple_bool apple_msg_bool_bool_ptr(apple_id self, apple_sel sel, apple_bool a, void* b) { return ((apple_bool (*)(apple_id, apple_sel, apple_bool, void*))objc_msgSend)(self, sel, a, b); }
// UIKit (task 3-45).
static inline apple_cg_point apple_msg_point_id(apple_id self, apple_sel sel, apple_id a) { return ((apple_cg_point (*)(apple_id, apple_sel, apple_id))objc_msgSend)(self, sel, a); }
static inline void apple_msg_void_sel_id_f64(apple_id self, apple_sel sel, apple_sel a, apple_id b, f64 c) { ((void (*)(apple_id, apple_sel, apple_sel, apple_id, f64))objc_msgSend)(self, sel, a, b, c); }
static inline void apple_msg_void_id_sel_id_id(apple_id self, apple_sel sel, apple_id a, apple_sel b, apple_id c, apple_id d) {
    ((void (*)(apple_id, apple_sel, apple_id, apple_sel, apple_id, apple_id))objc_msgSend)(self, sel, a, b, c, d);
}

static inline apple_cg_rect apple_msg_rect(apple_id self, apple_sel sel) {
#if BMF_ARCH_X64
    if (apple_objc_send(APPLE_SHAPE_RECT) == APPLE_SEND_STRET) {
        apple_cg_rect result;
        ((void (*)(apple_cg_rect*, apple_id, apple_sel))objc_msgSend_stret)(&result, self, sel);
        return result;
    }
#endif
    return ((apple_cg_rect (*)(apple_id, apple_sel))objc_msgSend)(self, sel);
}

static inline apple_ui_edge_insets apple_msg_insets(apple_id self, apple_sel sel) {
#if BMF_ARCH_X64
    if (apple_objc_send(APPLE_SHAPE_INSETS) == APPLE_SEND_STRET) {
        apple_ui_edge_insets result;
        ((void (*)(apple_ui_edge_insets*, apple_id, apple_sel))objc_msgSend_stret)(&result, self, sel);
        return result;
    }
#endif
    return ((apple_ui_edge_insets (*)(apple_id, apple_sel))objc_msgSend)(self, sel);
}

static inline apple_cg_rect apple_msg_rect_rect(apple_id self, apple_sel sel, apple_cg_rect a) {
#if BMF_ARCH_X64
    if (apple_objc_send(APPLE_SHAPE_RECT_RECT) == APPLE_SEND_STRET) {
        apple_cg_rect result;
        ((void (*)(apple_cg_rect*, apple_id, apple_sel, apple_cg_rect))objc_msgSend_stret)(&result, self, sel, a);
        return result;
    }
#endif
    return ((apple_cg_rect (*)(apple_id, apple_sel, apple_cg_rect))objc_msgSend)(self, sel, a);
}

// ---------------------------------------------------------------- selectors and classes
// Registered once by apple_objc_init. The names are the selectors' own spellings.
typedef enum apple_selector {
    APPLE_SEL_alloc, APPLE_SEL_init, APPLE_SEL_new, APPLE_SEL_release, APPLE_SEL_autorelease,
    APPLE_SEL_sharedApplication, APPLE_SEL_setActivationPolicy_, APPLE_SEL_setDelegate_, APPLE_SEL_finishLaunching, APPLE_SEL_run,
    APPLE_SEL_activateIgnoringOtherApps_, APPLE_SEL_nextEventMatchingMask_untilDate_inMode_dequeue_, APPLE_SEL_sendEvent_, APPLE_SEL_updateWindows,
    APPLE_SEL_initWithContentRect_styleMask_backing_defer_, APPLE_SEL_setTitle_, APPLE_SEL_makeKeyAndOrderFront_, APPLE_SEL_setContentView_,
    APPLE_SEL_contentView, APPLE_SEL_setAcceptsMouseMovedEvents_, APPLE_SEL_toggleFullScreen_, APPLE_SEL_styleMask, APPLE_SEL_backingScaleFactor,
    APPLE_SEL_frame, APPLE_SEL_bounds, APPLE_SEL_setFrame_, APPLE_SEL_convertRectToBacking_, APPLE_SEL_initWithFrame_, APPLE_SEL_setWantsLayer_, APPLE_SEL_setLayer_, APPLE_SEL_layer,
    APPLE_SEL_mainScreen, APPLE_SEL_stringWithUTF8String_, APPLE_SEL_distantPast, APPLE_SEL_type, APPLE_SEL_keyCode, APPLE_SEL_modifierFlags, APPLE_SEL_characters,
    APPLE_SEL_UTF8String, APPLE_SEL_locationInWindow, APPLE_SEL_scrollingDeltaX, APPLE_SEL_scrollingDeltaY, APPLE_SEL_hasPreciseScrollingDeltas, APPLE_SEL_buttonNumber,
    APPLE_SEL_setDevice_, APPLE_SEL_setPixelFormat_, APPLE_SEL_setDrawableSize_, APPLE_SEL_drawableSize, APPLE_SEL_setContentsScale_, APPLE_SEL_nextDrawable,
    APPLE_SEL_processInfo, APPLE_SEL_processorCount,
    // task 3-42: the core (CPU count), the macOS window, NSEvent, GameController
    APPLE_SEL_activeProcessorCount, APPLE_SEL_makeFirstResponder_, APPLE_SEL_center, APPLE_SEL_setReleasedWhenClosed_, APPLE_SEL_close,
    APPLE_SEL_orderOut_, APPLE_SEL_isARepeat, APPLE_SEL_isDirectionInvertedFromDevice, APPLE_SEL_deltaX, APPLE_SEL_deltaY,
    APPLE_SEL_controllers, APPLE_SEL_count, APPLE_SEL_objectAtIndex_, APPLE_SEL_extendedGamepad, APPLE_SEL_buttonA, APPLE_SEL_buttonB,
    APPLE_SEL_buttonX, APPLE_SEL_buttonY, APPLE_SEL_leftShoulder, APPLE_SEL_rightShoulder, APPLE_SEL_leftTrigger, APPLE_SEL_rightTrigger,
    APPLE_SEL_leftThumbstick, APPLE_SEL_rightThumbstick, APPLE_SEL_leftThumbstickButton, APPLE_SEL_rightThumbstickButton,
    APPLE_SEL_buttonMenu, APPLE_SEL_buttonOptions, APPLE_SEL_dpad, APPLE_SEL_up, APPLE_SEL_down, APPLE_SEL_left, APPLE_SEL_right,
    APPLE_SEL_xAxis, APPLE_SEL_yAxis, APPLE_SEL_value, APPLE_SEL_isPressed, APPLE_SEL_retain,
    // task 3-43: Metal
    APPLE_SEL_newCommandQueue, APPLE_SEL_name, APPLE_SEL_newBufferWithLength_options_, APPLE_SEL_newTextureWithDescriptor_,
    APPLE_SEL_newSamplerStateWithDescriptor_, APPLE_SEL_newLibraryWithSource_options_error_, APPLE_SEL_newFunctionWithName_,
    APPLE_SEL_newRenderPipelineStateWithDescriptor_error_, APPLE_SEL_newDepthStencilStateWithDescriptor_, APPLE_SEL_contents,
    APPLE_SEL_commandBuffer, APPLE_SEL_commit, APPLE_SEL_waitUntilCompleted, APPLE_SEL_status, APPLE_SEL_GPUStartTime, APPLE_SEL_GPUEndTime,
    APPLE_SEL_presentDrawable_, APPLE_SEL_renderCommandEncoderWithDescriptor_, APPLE_SEL_blitCommandEncoder, APPLE_SEL_endEncoding,
    APPLE_SEL_setRenderPipelineState_, APPLE_SEL_setDepthStencilState_, APPLE_SEL_setCullMode_, APPLE_SEL_setFrontFacingWinding_,
    APPLE_SEL_setVertexBuffer_offset_atIndex_, APPLE_SEL_setFragmentBuffer_offset_atIndex_, APPLE_SEL_setVertexTexture_atIndex_,
    APPLE_SEL_setFragmentTexture_atIndex_, APPLE_SEL_setVertexSamplerState_atIndex_, APPLE_SEL_setFragmentSamplerState_atIndex_,
    APPLE_SEL_setScissorRect_, APPLE_SEL_drawPrimitives_vertexStart_vertexCount_instanceCount_baseInstance_,
    APPLE_SEL_copyFromBuffer_sourceOffset_toBuffer_destinationOffset_size_,
    APPLE_SEL_copyFromTexture_sourceSlice_sourceLevel_sourceOrigin_sourceSize_toBuffer_destinationOffset_destinationBytesPerRow_destinationBytesPerImage_,
    APPLE_SEL_texture2DDescriptorWithPixelFormat_width_height_mipmapped_, APPLE_SEL_setUsage_, APPLE_SEL_setStorageMode_,
    APPLE_SEL_replaceRegion_mipmapLevel_withBytes_bytesPerRow_, APPLE_SEL_setMinFilter_, APPLE_SEL_setMagFilter_, APPLE_SEL_setSAddressMode_,
    APPLE_SEL_setTAddressMode_, APPLE_SEL_setVertexFunction_, APPLE_SEL_setFragmentFunction_, APPLE_SEL_setVertexDescriptor_,
    APPLE_SEL_vertexDescriptor, APPLE_SEL_attributes, APPLE_SEL_layouts, APPLE_SEL_objectAtIndexedSubscript_, APPLE_SEL_setFormat_,
    APPLE_SEL_setOffset_, APPLE_SEL_setBufferIndex_, APPLE_SEL_setStride_, APPLE_SEL_setStepFunction_, APPLE_SEL_colorAttachments,
    APPLE_SEL_setBlendingEnabled_, APPLE_SEL_setSourceRGBBlendFactor_, APPLE_SEL_setDestinationRGBBlendFactor_, APPLE_SEL_setRgbBlendOperation_,
    APPLE_SEL_setSourceAlphaBlendFactor_, APPLE_SEL_setDestinationAlphaBlendFactor_, APPLE_SEL_setAlphaBlendOperation_,
    APPLE_SEL_setDepthAttachmentPixelFormat_, APPLE_SEL_setStencilAttachmentPixelFormat_, APPLE_SEL_setDepthCompareFunction_,
    APPLE_SEL_setDepthWriteEnabled_, APPLE_SEL_renderPassDescriptor, APPLE_SEL_setTexture_, APPLE_SEL_setLoadAction_, APPLE_SEL_setStoreAction_,
    APPLE_SEL_setClearColor_, APPLE_SEL_depthAttachment, APPLE_SEL_stencilAttachment, APPLE_SEL_setClearDepth_, APPLE_SEL_setFastMathEnabled_,
    APPLE_SEL_setMathMode_, APPLE_SEL_setLanguageVersion_, APPLE_SEL_respondsToSelector_, APPLE_SEL_localizedDescription, APPLE_SEL_texture,
    APPLE_SEL_setDisplaySyncEnabled_, APPLE_SEL_setInputPrimitiveTopology_,
    // task 3-44: AVAudioSession (iOS)
    APPLE_SEL_sharedInstance, APPLE_SEL_setCategory_error_, APPLE_SEL_setActive_error_,
    // task 3-45: UIKit, notifications, our own iOS methods (bmfRun: and the audio session observers)
    APPLE_SEL_scale, APPLE_SEL_setRootViewController_, APPLE_SEL_makeKeyAndVisible, APPLE_SEL_setView_, APPLE_SEL_setMultipleTouchEnabled_,
    APPLE_SEL_setContentScaleFactor_, APPLE_SEL_contentScaleFactor, APPLE_SEL_safeAreaInsets, APPLE_SEL_allObjects, APPLE_SEL_locationInView_,
    APPLE_SEL_force, APPLE_SEL_maximumPossibleForce, APPLE_SEL_initWithStyle_, APPLE_SEL_impactOccurred,
    APPLE_SEL_performSelector_withObject_afterDelay_, APPLE_SEL_defaultCenter, APPLE_SEL_addObserver_selector_name_object_, APPLE_SEL_userInfo,
    APPLE_SEL_objectForKey_, APPLE_SEL_unsignedIntegerValue, APPLE_SEL_bmfRun_, APPLE_SEL_bmfAudioInterruption_, APPLE_SEL_bmfAudioRouteChange_,
    APPLE_SEL_key, APPLE_SEL_becomeFirstResponder,   // task 3-45a: UIPress.key (UIKey: keyCode, modifierFlags, characters), the controller as first responder
    APPLE_SEL_hide, APPLE_SEL_unhide,                // task B-21a: [NSCursor hide] / [NSCursor unhide] (macOS)
    APPLE_SEL_COUNT
} apple_selector;

static const char* const APPLE_OBJC_SELECTOR_NAMES[APPLE_SEL_COUNT] = {
    "alloc", "init", "new", "release", "autorelease",
    "sharedApplication", "setActivationPolicy:", "setDelegate:", "finishLaunching", "run",
    "activateIgnoringOtherApps:", "nextEventMatchingMask:untilDate:inMode:dequeue:", "sendEvent:", "updateWindows",
    "initWithContentRect:styleMask:backing:defer:", "setTitle:", "makeKeyAndOrderFront:", "setContentView:",
    "contentView", "setAcceptsMouseMovedEvents:", "toggleFullScreen:", "styleMask", "backingScaleFactor",
    "frame", "bounds", "setFrame:", "convertRectToBacking:", "initWithFrame:", "setWantsLayer:", "setLayer:", "layer",
    "mainScreen", "stringWithUTF8String:", "distantPast", "type", "keyCode", "modifierFlags", "characters",
    "UTF8String", "locationInWindow", "scrollingDeltaX", "scrollingDeltaY", "hasPreciseScrollingDeltas", "buttonNumber",
    "setDevice:", "setPixelFormat:", "setDrawableSize:", "drawableSize", "setContentsScale:", "nextDrawable",
    "processInfo", "processorCount",
    "activeProcessorCount", "makeFirstResponder:", "center", "setReleasedWhenClosed:", "close",
    "orderOut:", "isARepeat", "isDirectionInvertedFromDevice", "deltaX", "deltaY",
    "controllers", "count", "objectAtIndex:", "extendedGamepad", "buttonA", "buttonB",
    "buttonX", "buttonY", "leftShoulder", "rightShoulder", "leftTrigger", "rightTrigger",
    "leftThumbstick", "rightThumbstick", "leftThumbstickButton", "rightThumbstickButton",
    "buttonMenu", "buttonOptions", "dpad", "up", "down", "left", "right",
    "xAxis", "yAxis", "value", "isPressed", "retain",
    "newCommandQueue", "name", "newBufferWithLength:options:", "newTextureWithDescriptor:",
    "newSamplerStateWithDescriptor:", "newLibraryWithSource:options:error:", "newFunctionWithName:",
    "newRenderPipelineStateWithDescriptor:error:", "newDepthStencilStateWithDescriptor:", "contents",
    "commandBuffer", "commit", "waitUntilCompleted", "status", "GPUStartTime", "GPUEndTime",
    "presentDrawable:", "renderCommandEncoderWithDescriptor:", "blitCommandEncoder", "endEncoding",
    "setRenderPipelineState:", "setDepthStencilState:", "setCullMode:", "setFrontFacingWinding:",
    "setVertexBuffer:offset:atIndex:", "setFragmentBuffer:offset:atIndex:", "setVertexTexture:atIndex:",
    "setFragmentTexture:atIndex:", "setVertexSamplerState:atIndex:", "setFragmentSamplerState:atIndex:",
    "setScissorRect:", "drawPrimitives:vertexStart:vertexCount:instanceCount:baseInstance:",
    "copyFromBuffer:sourceOffset:toBuffer:destinationOffset:size:",
    "copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toBuffer:destinationOffset:destinationBytesPerRow:destinationBytesPerImage:",
    "texture2DDescriptorWithPixelFormat:width:height:mipmapped:", "setUsage:", "setStorageMode:",
    "replaceRegion:mipmapLevel:withBytes:bytesPerRow:", "setMinFilter:", "setMagFilter:", "setSAddressMode:",
    "setTAddressMode:", "setVertexFunction:", "setFragmentFunction:", "setVertexDescriptor:",
    "vertexDescriptor", "attributes", "layouts", "objectAtIndexedSubscript:", "setFormat:",
    "setOffset:", "setBufferIndex:", "setStride:", "setStepFunction:", "colorAttachments",
    "setBlendingEnabled:", "setSourceRGBBlendFactor:", "setDestinationRGBBlendFactor:", "setRgbBlendOperation:",
    "setSourceAlphaBlendFactor:", "setDestinationAlphaBlendFactor:", "setAlphaBlendOperation:",
    "setDepthAttachmentPixelFormat:", "setStencilAttachmentPixelFormat:", "setDepthCompareFunction:",
    "setDepthWriteEnabled:", "renderPassDescriptor", "setTexture:", "setLoadAction:", "setStoreAction:",
    "setClearColor:", "depthAttachment", "stencilAttachment", "setClearDepth:", "setFastMathEnabled:",
    "setMathMode:", "setLanguageVersion:", "respondsToSelector:", "localizedDescription", "texture",
    "setDisplaySyncEnabled:", "setInputPrimitiveTopology:",
    "sharedInstance", "setCategory:error:", "setActive:error:",
    "scale", "setRootViewController:", "makeKeyAndVisible", "setView:", "setMultipleTouchEnabled:",
    "setContentScaleFactor:", "contentScaleFactor", "safeAreaInsets", "allObjects", "locationInView:",
    "force", "maximumPossibleForce", "initWithStyle:", "impactOccurred",
    "performSelector:withObject:afterDelay:", "defaultCenter", "addObserver:selector:name:object:", "userInfo",
    "objectForKey:", "unsignedIntegerValue", "bmfRun:", "bmfAudioInterruption:", "bmfAudioRouteChange:",
    "key", "becomeFirstResponder",
    "hide", "unhide",
};

typedef enum apple_class_name {
    APPLE_CLASS_NSObject, APPLE_CLASS_NSApplication, APPLE_CLASS_NSWindow, APPLE_CLASS_NSView, APPLE_CLASS_NSScreen,
    APPLE_CLASS_NSEvent, APPLE_CLASS_NSDate, APPLE_CLASS_NSString, APPLE_CLASS_NSProcessInfo, APPLE_CLASS_CAMetalLayer,
    APPLE_CLASS_UIResponder, APPLE_CLASS_UIApplication, APPLE_CLASS_UIScreen, APPLE_CLASS_UIWindow, APPLE_CLASS_UIView,
    APPLE_CLASS_UIImpactFeedbackGenerator, APPLE_CLASS_GCController,
    APPLE_CLASS_MTLRenderPipelineDescriptor, APPLE_CLASS_MTLVertexDescriptor, APPLE_CLASS_MTLRenderPassDescriptor, APPLE_CLASS_MTLTextureDescriptor,
    APPLE_CLASS_MTLSamplerDescriptor, APPLE_CLASS_MTLDepthStencilDescriptor, APPLE_CLASS_MTLCompileOptions,   // task 3-43
    APPLE_CLASS_AVAudioSession,   // task 3-44 (iOS)
    APPLE_CLASS_NSNotificationCenter,   // task 3-45 (iOS)
    APPLE_CLASS_NSCursor,               // task B-21a (macOS)
    APPLE_CLASS_COUNT
} apple_class_name;

static const char* const APPLE_OBJC_CLASS_NAMES[APPLE_CLASS_COUNT] = {
    "NSObject", "NSApplication", "NSWindow", "NSView", "NSScreen",
    "NSEvent", "NSDate", "NSString", "NSProcessInfo", "CAMetalLayer",
    "UIResponder", "UIApplication", "UIScreen", "UIWindow", "UIView",
    "UIImpactFeedbackGenerator", "GCController",
    "MTLRenderPipelineDescriptor", "MTLVertexDescriptor", "MTLRenderPassDescriptor", "MTLTextureDescriptor",
    "MTLSamplerDescriptor", "MTLDepthStencilDescriptor", "MTLCompileOptions",
    "AVAudioSession",
    "NSNotificationCenter",
    "NSCursor",
};

// ---------------------------------------------------------------- our own classes
// The classes the platform layer makes at run time, and every method it adds (with its
// encoding's kinds). The platform supplies one IMP per method of a class, in table order.
typedef enum apple_own_class {
    APPLE_OWN_MAC_APP_DELEGATE,      // BmfAppDelegate : NSObject (macOS, 3-42)
    APPLE_OWN_MAC_WINDOW_DELEGATE,   // BmfWindowDelegate : NSObject (macOS, 3-42)
    APPLE_OWN_MAC_VIEW,              // BmfView : NSView, layer-backed by a CAMetalLayer (macOS, 3-42)
    APPLE_OWN_IOS_APP_DELEGATE,      // BmfAppDelegate : UIResponder (iOS, 3-45)
    APPLE_OWN_IOS_VIEW,              // BmfView : UIView whose layerClass is CAMetalLayer (iOS, 3-45)
    APPLE_OWN_IOS_VIEW_CONTROLLER,   // BmfViewController : UIViewController, the window's root (iOS, 3-45)
    APPLE_OWN_COUNT
} apple_own_class;

typedef struct apple_objc_class_spec { const char* name; const char* superclass; b32 ios; } apple_objc_class_spec;
static const apple_objc_class_spec APPLE_OBJC_OWN_CLASSES[APPLE_OWN_COUNT] = {
    { "BmfAppDelegate", "NSObject", 0 },
    { "BmfWindowDelegate", "NSObject", 0 },
    { "BmfView", "NSView", 0 },
    { "BmfAppDelegate", "UIResponder", 1 },
    { "BmfView", "UIView", 1 },
    { "BmfViewController", "UIViewController", 1 },
};

typedef struct apple_objc_method {
    apple_own_class owner;
    const char* selector;
    b32 class_method;   // added to the metaclass (+layerClass)
    apple_type ret;
    apple_type args[2];
    i32 arg_count;
} apple_objc_method;

static const apple_objc_method APPLE_OBJC_METHODS[] = {
    { APPLE_OWN_MAC_APP_DELEGATE, "applicationDidFinishLaunching:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_APP_DELEGATE, "applicationShouldTerminate:", 0, APPLE_T_U64, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_APP_DELEGATE, "applicationShouldTerminateAfterLastWindowClosed:", 0, APPLE_T_BOOL, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_APP_DELEGATE, "applicationDidBecomeActive:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_APP_DELEGATE, "applicationDidResignActive:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_WINDOW_DELEGATE, "windowShouldClose:", 0, APPLE_T_BOOL, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_WINDOW_DELEGATE, "windowDidResize:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_WINDOW_DELEGATE, "windowDidChangeBackingProperties:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_WINDOW_DELEGATE, "windowDidBecomeKey:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_WINDOW_DELEGATE, "windowDidResignKey:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_WINDOW_DELEGATE, "windowDidEnterFullScreen:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_WINDOW_DELEGATE, "windowDidExitFullScreen:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_WINDOW_DELEGATE, "windowDidMiniaturize:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_WINDOW_DELEGATE, "windowDidDeminiaturize:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_VIEW, "acceptsFirstResponder", 0, APPLE_T_BOOL, { APPLE_T_VOID }, 0 },
    { APPLE_OWN_MAC_VIEW, "wantsUpdateLayer", 0, APPLE_T_BOOL, { APPLE_T_VOID }, 0 },
    { APPLE_OWN_MAC_VIEW, "makeBackingLayer", 0, APPLE_T_ID, { APPLE_T_VOID }, 0 },
    { APPLE_OWN_MAC_VIEW, "viewDidChangeBackingProperties", 0, APPLE_T_VOID, { APPLE_T_VOID }, 0 },
    { APPLE_OWN_MAC_VIEW, "keyDown:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_VIEW, "keyUp:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_VIEW, "flagsChanged:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_VIEW, "mouseDown:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_VIEW, "mouseUp:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_VIEW, "mouseMoved:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_VIEW, "mouseDragged:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_VIEW, "rightMouseDown:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_VIEW, "rightMouseDragged:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_VIEW, "rightMouseUp:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_VIEW, "otherMouseDown:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_VIEW, "otherMouseUp:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_VIEW, "otherMouseDragged:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_MAC_VIEW, "scrollWheel:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_IOS_APP_DELEGATE, "application:didFinishLaunchingWithOptions:", 0, APPLE_T_BOOL, { APPLE_T_ID, APPLE_T_ID }, 2 },
    { APPLE_OWN_IOS_APP_DELEGATE, "applicationWillResignActive:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_IOS_APP_DELEGATE, "applicationDidBecomeActive:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_IOS_APP_DELEGATE, "applicationDidEnterBackground:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_IOS_APP_DELEGATE, "applicationWillEnterForeground:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_IOS_VIEW, "layerClass", 1, APPLE_T_CLASS, { APPLE_T_VOID }, 0 },
    { APPLE_OWN_IOS_VIEW, "layoutSubviews", 0, APPLE_T_VOID, { APPLE_T_VOID }, 0 },
    { APPLE_OWN_IOS_VIEW, "touchesBegan:withEvent:", 0, APPLE_T_VOID, { APPLE_T_ID, APPLE_T_ID }, 2 },
    { APPLE_OWN_IOS_VIEW, "touchesMoved:withEvent:", 0, APPLE_T_VOID, { APPLE_T_ID, APPLE_T_ID }, 2 },
    { APPLE_OWN_IOS_VIEW, "touchesEnded:withEvent:", 0, APPLE_T_VOID, { APPLE_T_ID, APPLE_T_ID }, 2 },
    { APPLE_OWN_IOS_VIEW, "touchesCancelled:withEvent:", 0, APPLE_T_VOID, { APPLE_T_ID, APPLE_T_ID }, 2 },
    // task 3-45: the rest of the iOS application delegate (termination, memory, our run and the
    // audio session's observers), the safe area, and the view controller.
    { APPLE_OWN_IOS_APP_DELEGATE, "applicationWillTerminate:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_IOS_APP_DELEGATE, "applicationDidReceiveMemoryWarning:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_IOS_APP_DELEGATE, "bmfRun:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_IOS_APP_DELEGATE, "bmfAudioInterruption:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_IOS_APP_DELEGATE, "bmfAudioRouteChange:", 0, APPLE_T_VOID, { APPLE_T_ID }, 1 },
    { APPLE_OWN_IOS_VIEW, "safeAreaInsetsDidChange", 0, APPLE_T_VOID, { APPLE_T_VOID }, 0 },
    { APPLE_OWN_IOS_VIEW_CONTROLLER, "prefersStatusBarHidden", 0, APPLE_T_BOOL, { APPLE_T_VOID }, 0 },
    { APPLE_OWN_IOS_VIEW_CONTROLLER, "prefersHomeIndicatorAutoHidden", 0, APPLE_T_BOOL, { APPLE_T_VOID }, 0 },
    { APPLE_OWN_IOS_VIEW_CONTROLLER, "preferredScreenEdgesDeferringSystemGestures", 0, APPLE_T_U64, { APPLE_T_VOID }, 0 },
    // task 3-45a: hardware keyboards (UIResponder's presses on the controller, the first responder).
    { APPLE_OWN_IOS_VIEW_CONTROLLER, "canBecomeFirstResponder", 0, APPLE_T_BOOL, { APPLE_T_VOID }, 0 },
    { APPLE_OWN_IOS_VIEW_CONTROLLER, "pressesBegan:withEvent:", 0, APPLE_T_VOID, { APPLE_T_ID, APPLE_T_ID }, 2 },
    { APPLE_OWN_IOS_VIEW_CONTROLLER, "pressesEnded:withEvent:", 0, APPLE_T_VOID, { APPLE_T_ID, APPLE_T_ID }, 2 },
    { APPLE_OWN_IOS_VIEW_CONTROLLER, "pressesCancelled:withEvent:", 0, APPLE_T_VOID, { APPLE_T_ID, APPLE_T_ID }, 2 },
};
enum { APPLE_OBJC_METHOD_COUNT = (i32)(sizeof APPLE_OBJC_METHODS / sizeof APPLE_OBJC_METHODS[0]) };

// ---------------------------------------------------------------- runtime state
static struct {
    b32 initialized;
    apple_sel selectors[APPLE_SEL_COUNT];
    apple_class classes[APPLE_CLASS_COUNT];
} apple_objc;

// Registers every selector and looks up every class (once; main thread). A class that does not
// exist on this platform stays 0.
static inline void apple_objc_init(void) {
    if (apple_objc.initialized) return;
    for (i32 i = 0; i < APPLE_SEL_COUNT; i++) apple_objc.selectors[i] = sel_registerName(APPLE_OBJC_SELECTOR_NAMES[i]);
    for (i32 i = 0; i < APPLE_CLASS_COUNT; i++) apple_objc.classes[i] = objc_getClass(APPLE_OBJC_CLASS_NAMES[i]);
    apple_objc.initialized = 1;
}

static inline apple_sel apple_objc_sel(apple_selector s) { return apple_objc.selectors[s]; }
static inline apple_id apple_objc_class(apple_class_name c) { return (apple_id)apple_objc.classes[c]; }

// Makes and registers one of our classes: every method of APPLE_OBJC_METHODS whose owner is
// `own`, in table order, with imps[k] for the k-th of them and the encoding for this build's
// architecture. Returns the class, or 0 when the superclass is missing or the name is taken
// (made twice). Once per class per process (the runtime cannot unregister). Main thread.
static inline apple_class apple_objc_class_make(apple_own_class own, const apple_imp* imps, i32 imp_count) {
    const apple_objc_class_spec* spec = &APPLE_OBJC_OWN_CLASSES[own];
    apple_class superclass = objc_getClass(spec->superclass);
    if (!superclass) return 0;
    apple_class cls = objc_allocateClassPair(superclass, spec->name, 0);
    if (!cls) return 0;
    i32 k = 0;
    for (i32 m = 0; m < APPLE_OBJC_METHOD_COUNT; m++) {
        const apple_objc_method* method = &APPLE_OBJC_METHODS[m];
        if (method->owner != own) continue;
        BMF_ASSERT(k < imp_count && imps[k] && "apple_objc_class_make: one IMP per method of the class, in table order");
        char types[96];
        i32 length = apple_objc_encode(method->ret, method->args, method->arg_count, BMF_ARCH_X64, types, (i32)sizeof types);
        BMF_ASSERT(length > 0);
        (void)length;
        apple_class target = method->class_method ? object_getClass((apple_id)cls) : cls;
        class_addMethod(target, sel_registerName(method->selector), imps[k], types);
        k++;
    }
    BMF_ASSERT(k == imp_count && "apple_objc_class_make: one IMP per method of the class, in table order");
    objc_registerClassPair(cls);
    return cls;
}

static inline void* apple_objc_pool_push(void) { return objc_autoreleasePoolPush(); }
static inline void apple_objc_pool_pop(void* pool) { objc_autoreleasePoolPop(pool); }
