// linux_x11.c: the window and input on X11 (task 3-24; SPEC §9). libX11 and libXi are loaded with
// dlopen at the first window open and never unloaded (D-03 as amended by A-16: no X headers or
// libraries at build time). The declarations below are written by hand from the Xlib and XInput2
// documentation for x86_64 (LP64: long, XID, Atom, Time and KeySym are 8 bytes); the struct
// layouts are pinned with static asserts.
//
//   keys      KeyPress/KeyRelease keycodes minus 8 are evdev codes: positional through the shared
//             table (linux_window.c). Auto-repeat through XkbSetDetectableAutoRepeat (a repeat is
//             a press of a held key, no fake release); without it, a release followed by a press
//             of the same key at the same time is taken as a repeat.
//   text      an input method (XOpenIM, local by default) and Xutf8LookupString; without one,
//             XLookupString's keysym (Latin-1 or a Unicode keysym).
//   mouse     ButtonPress/Release (1 left, 2 middle, 3 right, 8 and 9 the side buttons; 4 to 7 the
//             wheel: up, down, left, right), MotionNotify for the position (X grabs the pointer
//             while a button is held, so the release outside the window still arrives), and
//             XI2 raw motion summed into MOUSE_DELTA while the window has the keyboard focus
//             (win32's Raw Input arrives only then too). Raw motion of absolute devices (tablets,
//             the remote-desktop pointer) carries positions, not motion: it is skipped.
//   touch     XI2.2 TouchBegin/Update/End on the window, contacts in slots 0..9.
//   window    WM_DELETE_WINDOW (CLOSE_REQUESTED), _NET_WM_PING answered, ConfigureNotify sizes,
//             Unmap/Map (minimized: SUSPENDED/RESUMED), FocusIn/FocusOut (grab notifications
//             ignored), _NET_WM_STATE_FULLSCREEN, the DPI from the Xft.dpi resource (else 96).
//   errors    X protocol errors are counted (linux_x11.protocol_errors), never fatal; a lost
//             server connection prints {"event":"error","error":"display_lost",...} and exits 1.
//
// The cursor is Xlib's "left_ptr" font cursor; libX11 itself loads libXcursor for the themed
// one when it is installed, so the runtime does not load it. A hidden cursor (task B-21a) is a
// 1x1 pixmap cursor with an empty mask. The mouse capture is XGrabPointer on the window, confined
// to it, with the hidden cursor; XI2 raw motion goes on (MOUSE_DELTA), and focus loss ungrabs.

// ---------------------------------------------------------------- Xlib declarations
typedef struct x11_display x11_display;   // Display (opaque)
typedef u64 x11_xid;                      // Window, Atom, Cursor, Time, KeySym, Pixmap: unsigned long
typedef void* x11_xim;
typedef void* x11_xic;

typedef struct x11_any_event {            // XAnyEvent
    i32 type;
    u64 serial;
    i32 send_event;
    x11_display* display;
    x11_xid window;
} x11_any_event;

typedef struct x11_key_event {            // XKeyEvent (and XButtonEvent with `button` in keycode's place)
    i32 type;
    u64 serial;
    i32 send_event;
    x11_display* display;
    x11_xid window, root, subwindow;
    x11_xid time;
    i32 x, y, x_root, y_root;
    u32 state;
    u32 keycode;                          // XButtonEvent: button
    i32 same_screen;
} x11_key_event;

typedef struct x11_motion_event {         // XMotionEvent
    i32 type;
    u64 serial;
    i32 send_event;
    x11_display* display;
    x11_xid window, root, subwindow;
    x11_xid time;
    i32 x, y, x_root, y_root;
    u32 state;
    char is_hint;
    i32 same_screen;
} x11_motion_event;

typedef struct x11_crossing_event {       // XCrossingEvent (EnterNotify, LeaveNotify)
    i32 type;
    u64 serial;
    i32 send_event;
    x11_display* display;
    x11_xid window, root, subwindow;
    x11_xid time;
    i32 x, y, x_root, y_root;
    i32 mode, detail;
    i32 same_screen, focus;
    u32 state;
} x11_crossing_event;

typedef struct x11_focus_event {          // XFocusChangeEvent
    i32 type;
    u64 serial;
    i32 send_event;
    x11_display* display;
    x11_xid window;
    i32 mode, detail;
} x11_focus_event;

typedef struct x11_configure_event {      // XConfigureEvent
    i32 type;
    u64 serial;
    i32 send_event;
    x11_display* display;
    x11_xid event, window;
    i32 x, y, width, height, border_width;
    x11_xid above;
    i32 override_redirect;
} x11_configure_event;

typedef struct x11_client_message_event { // XClientMessageEvent
    i32 type;
    u64 serial;
    i32 send_event;
    x11_display* display;
    x11_xid window;
    x11_xid message_type;
    i32 format;
    i64 data_l[5];
} x11_client_message_event;

typedef struct x11_mapping_event {        // XMappingEvent
    i32 type;
    u64 serial;
    i32 send_event;
    x11_display* display;
    x11_xid window;
    i32 request, first_keycode, count;
} x11_mapping_event;

typedef struct x11_generic_event_cookie { // XGenericEventCookie
    i32 type;
    u64 serial;
    i32 send_event;
    x11_display* display;
    i32 extension, evtype;
    u32 cookie;
    void* data;
} x11_generic_event_cookie;

typedef union x11_event {                 // XEvent
    i32 type;
    x11_any_event any;
    x11_key_event key;
    x11_key_event button;
    x11_motion_event motion;
    x11_crossing_event crossing;
    x11_focus_event focus;
    x11_configure_event configure;
    x11_client_message_event client;
    x11_mapping_event mapping;
    x11_generic_event_cookie cookie;
    i64 pad[24];
} x11_event;

typedef struct x11_error_event {          // XErrorEvent
    i32 type;
    x11_display* display;
    x11_xid resource_id;
    u64 serial;
    u8 error_code, request_code, minor_code;
} x11_error_event;

typedef struct x11_class_hint { char* res_name; char* res_class; } x11_class_hint;   // XClassHint
typedef struct x11_color {                // XColor
    u64 pixel;
    u16 red, green, blue;
    i8 flags, pad;
} x11_color;
BMF_STATIC_ASSERT(sizeof(x11_color) == 16, "XColor is 16 bytes on x86_64");

// XInput2 (XI2.h, XInput2.h)
typedef struct x11_xi_event_mask { i32 deviceid; i32 mask_len; u8* mask; } x11_xi_event_mask;   // XIEventMask
typedef struct x11_xi_valuator_state { i32 mask_len; u8* mask; f64* values; } x11_xi_valuator_state;
typedef struct x11_xi_raw_event {         // XIRawEvent
    i32 type;
    u64 serial;
    i32 send_event;
    x11_display* display;
    i32 extension, evtype;
    x11_xid time;
    i32 deviceid, sourceid, detail, flags;
    x11_xi_valuator_state valuators;
    f64* raw_values;
} x11_xi_raw_event;
typedef struct x11_xi_device_event {      // XIDeviceEvent (touch events)
    i32 type;
    u64 serial;
    i32 send_event;
    x11_display* display;
    i32 extension, evtype;
    x11_xid time;
    i32 deviceid, sourceid, detail;
    x11_xid root, event, child;
    f64 root_x, root_y, event_x, event_y;
    i32 flags;
    struct { i32 mask_len; u8* mask; } buttons;
    x11_xi_valuator_state valuators;
    struct { i32 base, latched, locked, effective; } mods, group;
} x11_xi_device_event;
typedef struct x11_xi_any_class_info { i32 type, sourceid; } x11_xi_any_class_info;
typedef struct x11_xi_valuator_class_info {   // XIValuatorClassInfo
    i32 type, sourceid, number;
    x11_xid label;
    f64 min, max, value;
    i32 resolution, mode;
} x11_xi_valuator_class_info;
typedef struct x11_xi_device_info {       // XIDeviceInfo
    i32 deviceid;
    char* name;
    i32 use, attachment, enabled, num_classes;
    x11_xi_any_class_info** classes;
} x11_xi_device_info;

BMF_STATIC_ASSERT(sizeof(x11_event) == 192, "XEvent is 24 longs");
BMF_STATIC_ASSERT(sizeof(x11_key_event) == 96 && __builtin_offsetof(x11_key_event, keycode) == 84 && __builtin_offsetof(x11_key_event, state) == 80, "XKeyEvent");
BMF_STATIC_ASSERT(sizeof(x11_motion_event) == 96 && __builtin_offsetof(x11_motion_event, x) == 64, "XMotionEvent");
BMF_STATIC_ASSERT(sizeof(x11_crossing_event) == 104 && __builtin_offsetof(x11_crossing_event, x) == 64 && __builtin_offsetof(x11_crossing_event, mode) == 80, "XCrossingEvent");
BMF_STATIC_ASSERT(sizeof(x11_focus_event) == 48 && __builtin_offsetof(x11_focus_event, detail) == 44, "XFocusChangeEvent");
BMF_STATIC_ASSERT(sizeof(x11_configure_event) == 88 && __builtin_offsetof(x11_configure_event, width) == 56 && __builtin_offsetof(x11_configure_event, above) == 72, "XConfigureEvent");
BMF_STATIC_ASSERT(sizeof(x11_client_message_event) == 96 && __builtin_offsetof(x11_client_message_event, data_l) == 56, "XClientMessageEvent");
BMF_STATIC_ASSERT(sizeof(x11_mapping_event) == 56, "XMappingEvent");
BMF_STATIC_ASSERT(sizeof(x11_generic_event_cookie) == 56 && __builtin_offsetof(x11_generic_event_cookie, data) == 48, "XGenericEventCookie");
BMF_STATIC_ASSERT(sizeof(x11_error_event) == 40 && __builtin_offsetof(x11_error_event, error_code) == 32, "XErrorEvent");
BMF_STATIC_ASSERT(sizeof(x11_xi_event_mask) == 16, "XIEventMask");
BMF_STATIC_ASSERT(sizeof(x11_xi_raw_event) == 96 && __builtin_offsetof(x11_xi_raw_event, valuators) == 64 && __builtin_offsetof(x11_xi_raw_event, raw_values) == 88, "XIRawEvent");
BMF_STATIC_ASSERT(sizeof(x11_xi_device_event) == 200 && __builtin_offsetof(x11_xi_device_event, event_x) == 104 && __builtin_offsetof(x11_xi_device_event, flags) == 120, "XIDeviceEvent");
BMF_STATIC_ASSERT(sizeof(x11_xi_valuator_class_info) == 56 && __builtin_offsetof(x11_xi_valuator_class_info, mode) == 52, "XIValuatorClassInfo");
BMF_STATIC_ASSERT(sizeof(x11_xi_device_info) == 40 && __builtin_offsetof(x11_xi_device_info, classes) == 32, "XIDeviceInfo");

enum {
    // event types (X.h)
    X11_KEY_PRESS = 2, X11_KEY_RELEASE = 3, X11_BUTTON_PRESS = 4, X11_BUTTON_RELEASE = 5, X11_MOTION_NOTIFY = 6,
    X11_ENTER_NOTIFY = 7, X11_LEAVE_NOTIFY = 8,
    X11_FOCUS_IN = 9, X11_FOCUS_OUT = 10, X11_UNMAP_NOTIFY = 18, X11_MAP_NOTIFY = 19, X11_CONFIGURE_NOTIFY = 22,
    X11_CLIENT_MESSAGE = 33, X11_MAPPING_NOTIFY = 34, X11_GENERIC_EVENT = 35,
    // event masks
    X11_KEY_PRESS_MASK = 1 << 0, X11_KEY_RELEASE_MASK = 1 << 1, X11_BUTTON_PRESS_MASK = 1 << 2,
    X11_BUTTON_RELEASE_MASK = 1 << 3, X11_ENTER_WINDOW_MASK = 1 << 4, X11_LEAVE_WINDOW_MASK = 1 << 5, X11_POINTER_MOTION_MASK = 1 << 6, X11_STRUCTURE_NOTIFY_MASK = 1 << 17,
    X11_SUBSTRUCTURE_NOTIFY_MASK = 1 << 19, X11_SUBSTRUCTURE_REDIRECT_MASK = 1 << 20, X11_FOCUS_CHANGE_MASK = 1 << 21,
    // focus modes and details
    X11_NOTIFY_NORMAL = 0, X11_NOTIFY_GRAB = 1, X11_NOTIFY_UNGRAB = 2,
    X11_NOTIFY_INFERIOR = 2, X11_NOTIFY_POINTER = 5, X11_NOTIFY_POINTER_ROOT = 6, X11_NOTIFY_DETAIL_NONE = 7,
    // MappingNotify requests
    X11_MAPPING_MODIFIER = 0, X11_MAPPING_KEYBOARD = 1,
    // properties
    X11_XA_ATOM = 4, X11_PROP_MODE_REPLACE = 0,
    X11_QUEUED_AFTER_READING = 1,
    X11_CURSOR_LEFT_PTR = 68,             // cursorfont.h XC_left_ptr
    X11_GRAB_MODE_ASYNC = 1, X11_GRAB_SUCCESS = 0,
    // input methods
    X11_XIM_PREEDIT_NOTHING = 0x0008, X11_XIM_STATUS_NOTHING = 0x0400,
    X11_LOOKUP_CHARS = 2, X11_LOOKUP_BOTH = 4,
    // XInput2
    X11_XI_ALL_MASTER_DEVICES = 1,
    X11_XI_RAW_MOTION = 17, X11_XI_TOUCH_BEGIN = 18, X11_XI_TOUCH_UPDATE = 19, X11_XI_TOUCH_END = 20,
    X11_XI_VALUATOR_CLASS = 2, X11_XI_MODE_ABSOLUTE = 1,
    X11_NET_WM_STATE_REMOVE = 0, X11_NET_WM_STATE_ADD = 1,
};

typedef i32 (*x11_error_handler)(x11_display* display, x11_error_event* error);
typedef i32 (*x11_io_error_handler)(x11_display* display);

// The X atoms the window uses, interned in one round trip (XInternAtoms), in this order.
enum {
    X11_ATOM_WM_PROTOCOLS, X11_ATOM_WM_DELETE_WINDOW, X11_ATOM_NET_WM_PING, X11_ATOM_NET_WM_STATE,
    X11_ATOM_NET_WM_STATE_FULLSCREEN, X11_ATOM_NET_WM_NAME, X11_ATOM_UTF8_STRING, X11_ATOM_COUNT
};
static const char* const X11_ATOM_NAMES[X11_ATOM_COUNT] = {
    "WM_PROTOCOLS", "WM_DELETE_WINDOW", "_NET_WM_PING", "_NET_WM_STATE", "_NET_WM_STATE_FULLSCREEN", "_NET_WM_NAME", "UTF8_STRING",
};

enum { X11_DEVICE_CACHE = 32 };   // XI2 source devices whose valuator mode is known

static struct {
    bmf_library lib_x11, lib_xi;   // loaded once, never unloaded (A-16)
    b32 load_tried;
    struct {
        x11_display* (*XOpenDisplay)(const char* name);
        i32 (*XCloseDisplay)(x11_display* display);
        i32 (*XDefaultScreen)(x11_display* display);
        x11_xid (*XRootWindow)(x11_display* display, i32 screen);
        x11_xid (*XCreateSimpleWindow)(x11_display* display, x11_xid parent, i32 x, i32 y, u32 width, u32 height, u32 border_width, u64 border, u64 background);
        i32 (*XDestroyWindow)(x11_display* display, x11_xid window);
        i32 (*XMapWindow)(x11_display* display, x11_xid window);
        i32 (*XSelectInput)(x11_display* display, x11_xid window, i64 mask);
        i32 (*XStoreName)(x11_display* display, x11_xid window, const char* name);
        i32 (*XChangeProperty)(x11_display* display, x11_xid window, x11_xid property, x11_xid type, i32 format, i32 mode, const u8* data, i32 count);
        i32 (*XInternAtoms)(x11_display* display, char** names, i32 count, i32 only_if_exists, x11_xid* atoms);
        i32 (*XSetWMProtocols)(x11_display* display, x11_xid window, x11_xid* protocols, i32 count);
        i32 (*XSetClassHint)(x11_display* display, x11_xid window, x11_class_hint* hint);
        i32 (*XPending)(x11_display* display);
        i32 (*XNextEvent)(x11_display* display, x11_event* event);
        i32 (*XEventsQueued)(x11_display* display, i32 mode);
        i32 (*XPeekEvent)(x11_display* display, x11_event* event);
        i32 (*XFlush)(x11_display* display);
        i32 (*XSync)(x11_display* display, i32 discard);
        i32 (*XSendEvent)(x11_display* display, x11_xid window, i32 propagate, i64 mask, x11_event* event);
        char* (*XResourceManagerString)(x11_display* display);
        x11_error_handler (*XSetErrorHandler)(x11_error_handler handler);
        x11_io_error_handler (*XSetIOErrorHandler)(x11_io_error_handler handler);
        i32 (*XGetEventData)(x11_display* display, x11_generic_event_cookie* cookie);
        void (*XFreeEventData)(x11_display* display, x11_generic_event_cookie* cookie);
        i32 (*XQueryExtension)(x11_display* display, const char* name, i32* opcode, i32* first_event, i32* first_error);
        i32 (*XkbSetDetectableAutoRepeat)(x11_display* display, i32 detectable, i32* supported);
        i32 (*XRefreshKeyboardMapping)(x11_mapping_event* event);
        x11_xid (*XCreateFontCursor)(x11_display* display, u32 shape);
        i32 (*XDefineCursor)(x11_display* display, x11_xid window, x11_xid cursor);
        i32 (*XFreeCursor)(x11_display* display, x11_xid cursor);
        x11_xid (*XCreateBitmapFromData)(x11_display* display, x11_xid drawable, const char* data, u32 width, u32 height);
        x11_xid (*XCreatePixmapCursor)(x11_display* display, x11_xid source, x11_xid mask, x11_color* foreground, x11_color* background, u32 x, u32 y);
        i32 (*XFreePixmap)(x11_display* display, x11_xid pixmap);
        i32 (*XGrabPointer)(x11_display* display, x11_xid window, i32 owner_events, u32 event_mask, i32 pointer_mode, i32 keyboard_mode, x11_xid confine_to, x11_xid cursor, x11_xid time);
        i32 (*XUngrabPointer)(x11_display* display, x11_xid time);
        x11_xim (*XOpenIM)(x11_display* display, void* database, char* res_name, char* res_class);
        i32 (*XCloseIM)(x11_xim im);
        x11_xic (*XCreateIC)(x11_xim im, ...);
        char* (*XGetICValues)(x11_xic ic, ...);
        void (*XDestroyIC)(x11_xic ic);
        void (*XSetICFocus)(x11_xic ic);
        void (*XUnsetICFocus)(x11_xic ic);
        i32 (*Xutf8LookupString)(x11_xic ic, x11_key_event* event, char* buffer, i32 bytes, x11_xid* keysym, i32* status);
        i32 (*XLookupString)(x11_key_event* event, char* buffer, i32 bytes, x11_xid* keysym, void* compose);
        i32 (*XFilterEvent)(x11_event* event, x11_xid window);
        // libXi (optional: without it no raw motion and no touch)
        i32 (*XIQueryVersion)(x11_display* display, i32* major, i32* minor);
        i32 (*XISelectEvents)(x11_display* display, x11_xid window, x11_xi_event_mask* masks, i32 count);
        x11_xi_device_info* (*XIQueryDevice)(x11_display* display, i32 deviceid, i32* count);
        void (*XIFreeDeviceInfo)(x11_xi_device_info* info);
    } api;
    b32 api_complete;               // every libX11 symbol above was found
    b32 xi_complete;                // and every libXi one

    x11_display* display;
    i32 screen;
    x11_xid root, window, cursor;
    x11_xid hidden_cursor;          // an empty 1x1 cursor (task B-21a), 0 when it could not be made
    x11_xid atoms[X11_ATOM_COUNT];
    x11_xim im;
    x11_xic ic;
    b32 detectable_repeat;          // XkbSetDetectableAutoRepeat took effect
    i32 xi_opcode;                  // XInputExtension's major opcode; 0 without XI2
    i32 xi_minor;                   // XI2 minor version (touch needs 2)
    b32 mapped;
    f32 dpi_scale;
    struct { i32 id; b32 absolute; } devices[X11_DEVICE_CACHE];
    i32 device_count;
    i64 protocol_errors;            // X errors reported since the process started (never fatal)
    u8 last_error_code, last_error_request;
} linux_x11;

// ---------------------------------------------------------------- loading
static b32 linux_x11_load(void) {
    if (linux_x11.load_tried) return linux_x11.api_complete;
    linux_x11.load_tried = 1;
    linux_x11.lib_x11 = bmf_platform_library_load("libX11.so.6");
    if (!linux_x11.lib_x11) return 0;
    struct { void** slot; const char* name; } x11_symbols[] = {
        { (void**)&linux_x11.api.XOpenDisplay, "XOpenDisplay" }, { (void**)&linux_x11.api.XCloseDisplay, "XCloseDisplay" },
        { (void**)&linux_x11.api.XDefaultScreen, "XDefaultScreen" }, { (void**)&linux_x11.api.XRootWindow, "XRootWindow" },
        { (void**)&linux_x11.api.XCreateSimpleWindow, "XCreateSimpleWindow" }, { (void**)&linux_x11.api.XDestroyWindow, "XDestroyWindow" },
        { (void**)&linux_x11.api.XMapWindow, "XMapWindow" }, { (void**)&linux_x11.api.XSelectInput, "XSelectInput" },
        { (void**)&linux_x11.api.XStoreName, "XStoreName" }, { (void**)&linux_x11.api.XChangeProperty, "XChangeProperty" },
        { (void**)&linux_x11.api.XInternAtoms, "XInternAtoms" }, { (void**)&linux_x11.api.XSetWMProtocols, "XSetWMProtocols" },
        { (void**)&linux_x11.api.XSetClassHint, "XSetClassHint" }, { (void**)&linux_x11.api.XPending, "XPending" },
        { (void**)&linux_x11.api.XNextEvent, "XNextEvent" }, { (void**)&linux_x11.api.XEventsQueued, "XEventsQueued" },
        { (void**)&linux_x11.api.XPeekEvent, "XPeekEvent" }, { (void**)&linux_x11.api.XFlush, "XFlush" },
        { (void**)&linux_x11.api.XSync, "XSync" }, { (void**)&linux_x11.api.XSendEvent, "XSendEvent" },
        { (void**)&linux_x11.api.XResourceManagerString, "XResourceManagerString" },
        { (void**)&linux_x11.api.XSetErrorHandler, "XSetErrorHandler" }, { (void**)&linux_x11.api.XSetIOErrorHandler, "XSetIOErrorHandler" },
        { (void**)&linux_x11.api.XGetEventData, "XGetEventData" }, { (void**)&linux_x11.api.XFreeEventData, "XFreeEventData" },
        { (void**)&linux_x11.api.XQueryExtension, "XQueryExtension" },
        { (void**)&linux_x11.api.XkbSetDetectableAutoRepeat, "XkbSetDetectableAutoRepeat" },
        { (void**)&linux_x11.api.XRefreshKeyboardMapping, "XRefreshKeyboardMapping" },
        { (void**)&linux_x11.api.XCreateFontCursor, "XCreateFontCursor" }, { (void**)&linux_x11.api.XDefineCursor, "XDefineCursor" },
        { (void**)&linux_x11.api.XFreeCursor, "XFreeCursor" }, { (void**)&linux_x11.api.XOpenIM, "XOpenIM" },
        { (void**)&linux_x11.api.XCreateBitmapFromData, "XCreateBitmapFromData" },
        { (void**)&linux_x11.api.XCreatePixmapCursor, "XCreatePixmapCursor" }, { (void**)&linux_x11.api.XFreePixmap, "XFreePixmap" },
        { (void**)&linux_x11.api.XGrabPointer, "XGrabPointer" }, { (void**)&linux_x11.api.XUngrabPointer, "XUngrabPointer" },
        { (void**)&linux_x11.api.XCloseIM, "XCloseIM" }, { (void**)&linux_x11.api.XCreateIC, "XCreateIC" },
        { (void**)&linux_x11.api.XGetICValues, "XGetICValues" }, { (void**)&linux_x11.api.XDestroyIC, "XDestroyIC" },
        { (void**)&linux_x11.api.XSetICFocus, "XSetICFocus" }, { (void**)&linux_x11.api.XUnsetICFocus, "XUnsetICFocus" },
        { (void**)&linux_x11.api.Xutf8LookupString, "Xutf8LookupString" }, { (void**)&linux_x11.api.XLookupString, "XLookupString" },
        { (void**)&linux_x11.api.XFilterEvent, "XFilterEvent" },
    };
    b32 complete = 1;
    for (i32 i = 0; i < (i32)(sizeof x11_symbols / sizeof x11_symbols[0]); i++) {
        *x11_symbols[i].slot = bmf_platform_library_symbol(linux_x11.lib_x11, x11_symbols[i].name);
        if (!*x11_symbols[i].slot) complete = 0;
    }
    linux_x11.api_complete = complete;
    linux_x11.lib_xi = bmf_platform_library_load("libXi.so.6");
    if (linux_x11.lib_xi) {
        struct { void** slot; const char* name; } xi_symbols[] = {
            { (void**)&linux_x11.api.XIQueryVersion, "XIQueryVersion" }, { (void**)&linux_x11.api.XISelectEvents, "XISelectEvents" },
            { (void**)&linux_x11.api.XIQueryDevice, "XIQueryDevice" }, { (void**)&linux_x11.api.XIFreeDeviceInfo, "XIFreeDeviceInfo" },
        };
        b32 xi_complete = 1;
        for (i32 i = 0; i < (i32)(sizeof xi_symbols / sizeof xi_symbols[0]); i++) {
            *xi_symbols[i].slot = bmf_platform_library_symbol(linux_x11.lib_xi, xi_symbols[i].name);
            if (!*xi_symbols[i].slot) xi_complete = 0;
        }
        linux_x11.xi_complete = xi_complete;
    }
    return complete;
}

// ---------------------------------------------------------------- errors
static i32 linux_x11_on_error(x11_display* display, x11_error_event* error) {
    (void)display;
    linux_x11.protocol_errors++;
    linux_x11.last_error_code = error->error_code;
    linux_x11.last_error_request = error->request_code;
    return 0;
}

// Xlib ends the process itself if this returns: report and exit first.
static i32 linux_x11_on_io_error(x11_display* display) {
    (void)display;
    static const char line[] = "{\"event\":\"error\",\"error\":\"display_lost\",\"detail\":\"the connection to the X server was lost\"}\n";
    bmf_platform_write(BMF_STREAM_STDOUT, line, (i32)sizeof line - 1);
    bmf_platform_exit(1);
}

// ---------------------------------------------------------------- DPI
// The DPI in an X resource string (XResourceManagerString: "Xft.dpi:\t144\n..."), 96 when the
// resource is missing or not a number in 24..960. Exposed for tests. O(text).
f32 bmf_linux_x11_dpi(const char* resources) {
    if (!resources) return 96.0f;
    static const char key[] = "Xft.dpi:";
    for (const char* line = resources; *line;) {
        b32 match = 1;
        for (i32 k = 0; key[k]; k++) if (line[k] != key[k]) { match = 0; break; }
        if (match) {
            const char* c = line + sizeof key - 1;
            while (*c == ' ' || *c == '\t') c++;
            f32 value = 0.0f, scale = 0.0f;
            b32 digits = 0;
            for (; (*c >= '0' && *c <= '9') || (*c == '.' && scale == 0.0f); c++) {
                if (*c == '.') { scale = 0.1f; continue; }
                digits = 1;
                if (scale == 0.0f) value = value * 10.0f + (f32)(*c - '0');
                else { value += (f32)(*c - '0') * scale; scale *= 0.1f; }
            }
            if (digits && (*c == 0 || *c == '\n' || *c == ' ' || *c == '\t') && value >= 24.0f && value <= 960.0f) return value;
            return 96.0f;
        }
        while (*line && *line != '\n') line++;
        if (*line) line++;
    }
    return 96.0f;
}

// ---------------------------------------------------------------- events
// Whether an XI2 source device reports absolute positions (its first valuator's mode), asked
// once per device (XIQueryDevice) and cached.
static b32 linux_x11_device_absolute(i32 sourceid) {
    for (i32 i = 0; i < linux_x11.device_count; i++) if (linux_x11.devices[i].id == sourceid) return linux_x11.devices[i].absolute;
    b32 absolute = 0;
    i32 count = 0;
    x11_xi_device_info* info = linux_x11.api.XIQueryDevice(linux_x11.display, sourceid, &count);
    if (info) {
        for (i32 c = 0; c < info[0].num_classes; c++) {
            const x11_xi_any_class_info* any = info[0].classes[c];
            if (any->type != X11_XI_VALUATOR_CLASS) continue;
            const x11_xi_valuator_class_info* valuator = (const x11_xi_valuator_class_info*)any;
            if (valuator->number == 0) absolute = valuator->mode == X11_XI_MODE_ABSOLUTE;
        }
        linux_x11.api.XIFreeDeviceInfo(info);
    }
    if (linux_x11.device_count < X11_DEVICE_CACHE) {
        linux_x11.devices[linux_x11.device_count].id = sourceid;
        linux_x11.devices[linux_x11.device_count].absolute = absolute;
        linux_x11.device_count++;
    }
    return absolute;
}

// XI2 raw motion: valuators 0 (x) and 1 (y) of a relative device, unaccelerated, summed into the
// poll's MOUSE_DELTA while focused. The values array holds one entry per set mask bit.
static void linux_x11_raw_motion(const x11_xi_raw_event* raw) {
    if (!linux_window.focused || linux_x11_device_absolute(raw->sourceid)) return;
    const f64* value = raw->raw_values;
    for (i32 bit = 0; bit < raw->valuators.mask_len * 8 && bit < 2; bit++) {
        if (!(raw->valuators.mask[bit >> 3] & (1u << (bit & 7)))) continue;
        if (bit == 0) linux_window.raw_dx += *value;
        else linux_window.raw_dy += *value;
        value++;
    }
}

// XI2.2 touch events in window coordinates; the touch id is `detail`.
static void linux_x11_touch(i32 evtype, const x11_xi_device_event* touch) {
    bmf_event_type type = evtype == X11_XI_TOUCH_BEGIN ? BMF_EVENT_POINTER_DOWN : evtype == X11_XI_TOUCH_UPDATE ? BMF_EVENT_POINTER_MOVE : BMF_EVENT_POINTER_UP;
    linux_input_touch(type, (u32)touch->detail, (f32)touch->event_x, (f32)touch->event_y);
}

// Text of a key press: the input method's UTF-8, else XLookupString's keysym when it is a
// Latin-1 or a Unicode keysym.
static void linux_x11_key_text(x11_key_event* key) {
    char text[64];
    x11_xid keysym = 0;
    if (linux_x11.ic) {
        i32 status = 0;
        i32 length = linux_x11.api.Xutf8LookupString(linux_x11.ic, key, text, (i32)sizeof text, &keysym, &status);
        if ((status == X11_LOOKUP_CHARS || status == X11_LOOKUP_BOTH) && length > 0) linux_input_text_utf8(text, length);
        return;   // XBufferOverflow (more than 64 bytes from one key): dropped
    }
    linux_x11.api.XLookupString(key, text, (i32)sizeof text, &keysym, 0);
    u32 codepoint = 0;
    if ((keysym >= 0x20 && keysym <= 0x7E) || (keysym >= 0xA0 && keysym <= 0xFF)) codepoint = (u32)keysym;
    else if ((keysym & 0xFF000000u) == 0x01000000u) codepoint = (u32)(keysym & 0xFFFFFF);
    if (codepoint >= 0x20 && codepoint != 0x7F && codepoint <= 0x10FFFF) {
        bmf_event event;
        bmf_memset(&event, 0, sizeof event);
        event.type = BMF_EVENT_TEXT;
        event.text.codepoint = codepoint;
        platform_event_push(&event);
    }
}

static void linux_x11_event(x11_event* event) {
    switch (event->type) {
    case X11_KEY_PRESS:
        linux_input_key(bmf_linux_key_from_evdev(event->key.keycode - 8), 1);   // X keycodes are evdev codes + 8
        linux_x11_key_text(&event->key);
        break;
    case X11_KEY_RELEASE:
        if (!linux_x11.detectable_repeat && linux_x11.api.XEventsQueued(linux_x11.display, X11_QUEUED_AFTER_READING)) {
            x11_event next;
            linux_x11.api.XPeekEvent(linux_x11.display, &next);
            if (next.type == X11_KEY_PRESS && next.key.keycode == event->key.keycode && next.key.time == event->key.time) break;   // auto-repeat
        }
        linux_input_key(bmf_linux_key_from_evdev(event->key.keycode - 8), 0);
        break;
    case X11_BUTTON_PRESS: case X11_BUTTON_RELEASE: {
        b32 down = event->type == X11_BUTTON_PRESS;
        u32 button = event->button.keycode;
        if (button >= 4 && button <= 7) {   // the wheel: a press per notch, no meaningful release
            if (down) linux_input_wheel(button == 6 ? -1.0f : button == 7 ? 1.0f : 0.0f, button == 4 ? 1.0f : button == 5 ? -1.0f : 0.0f);
            break;
        }
        bmf_mouse_button mapped = BMF_MOUSE_BUTTON_COUNT;
        if (button == 1) mapped = BMF_MOUSE_BUTTON_LEFT;
        else if (button == 2) mapped = BMF_MOUSE_BUTTON_MIDDLE;
        else if (button == 3) mapped = BMF_MOUSE_BUTTON_RIGHT;
        else if (button == 8) mapped = BMF_MOUSE_BUTTON_X1;
        else if (button == 9) mapped = BMF_MOUSE_BUTTON_X2;
        if (mapped != BMF_MOUSE_BUTTON_COUNT) linux_input_mouse_button(mapped, down);
        break;
    }
    case X11_MOTION_NOTIFY:
        linux_input_mouse_move((f32)event->motion.x, (f32)event->motion.y);
        break;
    case X11_ENTER_NOTIFY: case X11_LEAVE_NOTIFY:
        // The mouse over the window or not (task B-07). Grab crossings (a button held, the window
        // menu) are not the pointer moving in or out.
        if (event->crossing.mode != X11_NOTIFY_NORMAL || event->crossing.detail == X11_NOTIFY_INFERIOR) break;
        if (event->type == X11_ENTER_NOTIFY) linux_input_mouse_move((f32)event->crossing.x, (f32)event->crossing.y);
        else linux_push_simple(BMF_EVENT_MOUSE_LEAVE);
        break;
    case X11_FOCUS_IN: case X11_FOCUS_OUT: {
        // Grab and ungrab notifications (window moves, the window menu) and focus changes inside
        // or below the window are not focus changes of the window.
        i32 mode = event->focus.mode, detail = event->focus.detail;
        if (mode == X11_NOTIFY_GRAB || mode == X11_NOTIFY_UNGRAB) break;
        if (detail == X11_NOTIFY_INFERIOR || detail == X11_NOTIFY_POINTER || detail == X11_NOTIFY_POINTER_ROOT || detail == X11_NOTIFY_DETAIL_NONE) break;
        b32 focused = event->type == X11_FOCUS_IN;
        if (linux_x11.ic) {
            if (focused) linux_x11.api.XSetICFocus(linux_x11.ic);
            else linux_x11.api.XUnsetICFocus(linux_x11.ic);
        }
        linux_input_focus(focused);
        break;
    }
    case X11_CONFIGURE_NOTIFY:
        if (event->configure.window == linux_x11.window && event->configure.width > 0 && event->configure.height > 0)
            linux_input_resize(event->configure.width, event->configure.height, linux_x11.dpi_scale);
        break;
    case X11_UNMAP_NOTIFY:
        if (event->any.window == linux_x11.window && linux_x11.mapped) { linux_x11.mapped = 0; linux_input_suspend(1); }
        break;
    case X11_MAP_NOTIFY:
        if (event->any.window == linux_x11.window) { linux_x11.mapped = 1; linux_input_suspend(0); }
        break;
    case X11_CLIENT_MESSAGE:
        if (event->client.message_type != linux_x11.atoms[X11_ATOM_WM_PROTOCOLS]) break;
        if ((x11_xid)event->client.data_l[0] == linux_x11.atoms[X11_ATOM_WM_DELETE_WINDOW]) {
            linux_push_simple(BMF_EVENT_CLOSE_REQUESTED);
        } else if ((x11_xid)event->client.data_l[0] == linux_x11.atoms[X11_ATOM_NET_WM_PING]) {
            x11_event reply = *event;   // the window manager checks that we are alive: send it back
            reply.client.window = linux_x11.root;
            linux_x11.api.XSendEvent(linux_x11.display, linux_x11.root, 0, X11_SUBSTRUCTURE_NOTIFY_MASK | X11_SUBSTRUCTURE_REDIRECT_MASK, &reply);
        }
        break;
    case X11_MAPPING_NOTIFY:
        if (event->mapping.request == X11_MAPPING_KEYBOARD || event->mapping.request == X11_MAPPING_MODIFIER)
            linux_x11.api.XRefreshKeyboardMapping(&event->mapping);
        break;
    case X11_GENERIC_EVENT:
        if (!linux_x11.xi_opcode || event->cookie.extension != linux_x11.xi_opcode) break;
        if (!linux_x11.api.XGetEventData(linux_x11.display, &event->cookie)) break;
        if (event->cookie.evtype == X11_XI_RAW_MOTION) linux_x11_raw_motion((const x11_xi_raw_event*)event->cookie.data);
        else if (event->cookie.evtype >= X11_XI_TOUCH_BEGIN && event->cookie.evtype <= X11_XI_TOUCH_END)
            linux_x11_touch(event->cookie.evtype, (const x11_xi_device_event*)event->cookie.data);
        linux_x11.api.XFreeEventData(linux_x11.display, &event->cookie);
        break;
    default: break;
    }
}

static void linux_x11_poll(void) {
    x11_display* display = linux_x11.display;
    while (linux_x11.api.XPending(display) > 0) {
        x11_event event;
        linux_x11.api.XNextEvent(display, &event);
        if (linux_x11.api.XFilterEvent(&event, 0)) continue;   // taken by the input method
        linux_x11_event(&event);
    }
}

// ---------------------------------------------------------------- mouse capture and cursor (task B-21a)
// The window's cursor: hidden during a capture and after bmf_platform_mouse_show_cursor(0).
static void linux_x11_show_cursor(void) {
    if (!linux_x11.window) return;
    x11_xid cursor = linux_window.captured || linux_window.cursor_hidden ? linux_x11.hidden_cursor : linux_x11.cursor;
    if (cursor) linux_x11.api.XDefineCursor(linux_x11.display, linux_x11.window, cursor);
    linux_x11.api.XFlush(linux_x11.display);
}

// capture = 1 (focused, not captured: linux_window.c checks): grab the pointer, confined to the
// window, with the hidden cursor; pushes MOUSE_CAPTURED, or MOUSE_RELEASED when X refuses
// (AlreadyGrabbed by another client, GrabNotViewable while unmapped, ...). capture = 0: ungrab,
// the cursor back; no event (the caller sends it when it is one).
static void linux_x11_capture(b32 capture) {
    x11_display* display = linux_x11.display;
    if (!capture) {
        linux_x11.api.XUngrabPointer(display, 0);
        linux_window.captured = 0;
        linux_x11_show_cursor();
        return;
    }
    u32 mask = X11_BUTTON_PRESS_MASK | X11_BUTTON_RELEASE_MASK | X11_POINTER_MOTION_MASK;
    i32 result = linux_x11.api.XGrabPointer(display, linux_x11.window, 1, mask, X11_GRAB_MODE_ASYNC, X11_GRAB_MODE_ASYNC,
                                            linux_x11.window, linux_x11.hidden_cursor, 0);
    if (result != X11_GRAB_SUCCESS) {
        linux_push_simple(BMF_EVENT_MOUSE_RELEASED);
        return;
    }
    linux_window.captured = 1;
    linux_x11_show_cursor();
    linux_push_simple(BMF_EVENT_MOUSE_CAPTURED);
}

// ---------------------------------------------------------------- window
static void linux_x11_set_fullscreen(b32 fullscreen) {
    x11_display* display = linux_x11.display;
    x11_xid state = linux_x11.atoms[X11_ATOM_NET_WM_STATE], full = linux_x11.atoms[X11_ATOM_NET_WM_STATE_FULLSCREEN];
    if (!linux_x11.mapped) {   // not managed yet (hidden): the window manager reads the property at map
        linux_x11.api.XChangeProperty(display, linux_x11.window, state, X11_XA_ATOM, 32, X11_PROP_MODE_REPLACE, (const u8*)&full, fullscreen ? 1 : 0);
    } else {                   // EWMH: a request to the window manager on the root window
        x11_event event;
        bmf_memset(&event, 0, sizeof event);
        event.client.type = X11_CLIENT_MESSAGE;
        event.client.window = linux_x11.window;
        event.client.message_type = state;
        event.client.format = 32;
        event.client.data_l[0] = fullscreen ? X11_NET_WM_STATE_ADD : X11_NET_WM_STATE_REMOVE;
        event.client.data_l[1] = (i64)full;
        event.client.data_l[3] = 1;   // source: an application
        linux_x11.api.XSendEvent(display, linux_x11.root, 0, X11_SUBSTRUCTURE_NOTIFY_MASK | X11_SUBSTRUCTURE_REDIRECT_MASK, &event);
    }
    linux_x11.api.XFlush(display);
}

static void linux_x11_close(void) {
    if (!linux_x11.display) return;
    if (linux_x11.ic) linux_x11.api.XDestroyIC(linux_x11.ic);
    if (linux_x11.im) linux_x11.api.XCloseIM(linux_x11.im);
    if (linux_x11.window) linux_x11.api.XDestroyWindow(linux_x11.display, linux_x11.window);
    if (linux_x11.cursor) linux_x11.api.XFreeCursor(linux_x11.display, linux_x11.cursor);
    if (linux_x11.hidden_cursor) linux_x11.api.XFreeCursor(linux_x11.display, linux_x11.hidden_cursor);
    linux_x11.api.XCloseDisplay(linux_x11.display);   // also ends a grab
    linux_x11.display = 0;
    linux_x11.window = linux_x11.cursor = linux_x11.hidden_cursor = 0;
    linux_x11.im = 0;
    linux_x11.ic = 0;
    linux_x11.mapped = 0;
    linux_x11.device_count = 0;
}

static b32 linux_x11_open(const bmf_window_desc* desc) {
    if (!linux_x11_load()) {
        linux_window_fail(linux_x11.lib_x11 ? "libX11.so.6 lacks a function the window needs" : "libX11.so.6 could not be loaded (no X11 client library)");
        return 0;
    }
    // Process-wide; set before the first request so no X error can end the process.
    linux_x11.api.XSetErrorHandler(linux_x11_on_error);
    linux_x11.api.XSetIOErrorHandler(linux_x11_on_io_error);
    x11_display* display = linux_x11.api.XOpenDisplay(0);
    if (!display) {
        linux_window_fail("no X display: XOpenDisplay failed (DISPLAY unset or the server refused)");
        return 0;
    }
    linux_x11.display = display;
    linux_x11.screen = linux_x11.api.XDefaultScreen(display);
    linux_x11.root = linux_x11.api.XRootWindow(display, linux_x11.screen);
    linux_x11.api.XInternAtoms(display, (char**)X11_ATOM_NAMES, X11_ATOM_COUNT, 0, linux_x11.atoms);

    f32 dpi = bmf_linux_x11_dpi(linux_x11.api.XResourceManagerString(display));
    linux_x11.dpi_scale = dpi / 96.0f;
    i32 width = (i32)((f32)desc->width * linux_x11.dpi_scale + 0.5f);
    i32 height = (i32)((f32)desc->height * linux_x11.dpi_scale + 0.5f);
    x11_xid window = linux_x11.api.XCreateSimpleWindow(display, linux_x11.root, 0, 0, (u32)width, (u32)height, 0, 0, 0);
    if (!window) {
        linux_window_fail("XCreateSimpleWindow failed");
        linux_x11_close();
        return 0;
    }
    linux_x11.window = window;
    linux_window.size.width = width;
    linux_window.size.height = height;
    linux_window.size.dpi_scale = linux_x11.dpi_scale;

    const char* title = desc->title ? desc->title : "bmf";
    i32 title_len = 0;
    while (title[title_len] && title_len < 255) title_len++;
    linux_x11.api.XStoreName(display, window, title);
    linux_x11.api.XChangeProperty(display, window, linux_x11.atoms[X11_ATOM_NET_WM_NAME], linux_x11.atoms[X11_ATOM_UTF8_STRING], 8,
                                  X11_PROP_MODE_REPLACE, (const u8*)title, title_len);
    x11_class_hint hint = { (char*)"bmf", (char*)"bmf" };
    linux_x11.api.XSetClassHint(display, window, &hint);
    x11_xid protocols[2] = { linux_x11.atoms[X11_ATOM_WM_DELETE_WINDOW], linux_x11.atoms[X11_ATOM_NET_WM_PING] };
    linux_x11.api.XSetWMProtocols(display, window, protocols, 2);
    linux_x11.cursor = linux_x11.api.XCreateFontCursor(display, X11_CURSOR_LEFT_PTR);
    if (linux_x11.cursor) linux_x11.api.XDefineCursor(display, window, linux_x11.cursor);
    // The hidden cursor: a 1x1 bitmap whose mask is empty (task B-21a).
    static const char empty[1] = { 0 };
    x11_xid blank = linux_x11.api.XCreateBitmapFromData(display, window, empty, 1, 1);
    if (blank) {
        x11_color black;
        bmf_memset(&black, 0, sizeof black);
        linux_x11.hidden_cursor = linux_x11.api.XCreatePixmapCursor(display, blank, blank, &black, &black, 0, 0);
        linux_x11.api.XFreePixmap(display, blank);
    }

    i32 supported = 0;
    linux_x11.detectable_repeat = linux_x11.api.XkbSetDetectableAutoRepeat(display, 1, &supported) && supported;

    // Text: the input method named by XMODIFIERS, else Xlib's local one (compose sequences).
    i64 im_events = 0;
    linux_x11.im = linux_x11.api.XOpenIM(display, 0, 0, 0);
    if (linux_x11.im) {
        linux_x11.ic = linux_x11.api.XCreateIC(linux_x11.im, "inputStyle", (u64)(X11_XIM_PREEDIT_NOTHING | X11_XIM_STATUS_NOTHING),
                                               "clientWindow", window, "focusWindow", window, (void*)0);
        if (linux_x11.ic) linux_x11.api.XGetICValues(linux_x11.ic, "filterEvents", &im_events, (void*)0);
    }
    i64 mask = X11_KEY_PRESS_MASK | X11_KEY_RELEASE_MASK | X11_BUTTON_PRESS_MASK | X11_BUTTON_RELEASE_MASK |
               X11_POINTER_MOTION_MASK | X11_ENTER_WINDOW_MASK | X11_LEAVE_WINDOW_MASK | X11_STRUCTURE_NOTIFY_MASK | X11_FOCUS_CHANGE_MASK;
    linux_x11.api.XSelectInput(display, window, mask | im_events);

    // XInput2: raw motion on the root window (master devices), touch on ours (2.2).
    linux_x11.xi_opcode = 0;
    i32 opcode = 0, first_event = 0, first_error = 0;
    if (linux_x11.xi_complete && linux_x11.api.XQueryExtension(display, "XInputExtension", &opcode, &first_event, &first_error)) {
        i32 major = 2, minor = 2;
        if (linux_x11.api.XIQueryVersion(display, &major, &minor) == 0 && major >= 2) {
            linux_x11.xi_opcode = opcode;
            linux_x11.xi_minor = minor;
            u8 bits[4] = { 0, 0, 0, 0 };
            bits[X11_XI_RAW_MOTION >> 3] |= (u8)(1u << (X11_XI_RAW_MOTION & 7));
            x11_xi_event_mask raw = { X11_XI_ALL_MASTER_DEVICES, 4, bits };
            linux_x11.api.XISelectEvents(display, linux_x11.root, &raw, 1);
            if (minor >= 2) {
                u8 touch_bits[4] = { 0, 0, 0, 0 };
                touch_bits[X11_XI_TOUCH_BEGIN >> 3] |= (u8)(1u << (X11_XI_TOUCH_BEGIN & 7));
                touch_bits[X11_XI_TOUCH_UPDATE >> 3] |= (u8)(1u << (X11_XI_TOUCH_UPDATE & 7));
                touch_bits[X11_XI_TOUCH_END >> 3] |= (u8)(1u << (X11_XI_TOUCH_END & 7));
                x11_xi_event_mask touch = { X11_XI_ALL_MASTER_DEVICES, 4, touch_bits };
                linux_x11.api.XISelectEvents(display, window, &touch, 1);
            }
        }
    }

    linux_window.native.kind = BMF_LINUX_WINDOW_KIND_X11;
    linux_window.native.display = display;
    linux_window.native.x11_window = window;
    if (!desc->hidden) {
        // Shown at once, as win32's ShowWindow: wait (up to 1 s) for the window manager to map it,
        // handling what arrives meanwhile (its first size, focus).
        linux_x11.api.XMapWindow(display, window);
        linux_x11.api.XFlush(display);
        i64 deadline = bmf_platform_time_ns() + 1000000000ll;
        while (!linux_x11.mapped && bmf_platform_time_ns() < deadline) {
            if (linux_x11.api.XPending(display) > 0) {
                x11_event event;
                linux_x11.api.XNextEvent(display, &event);
                if (!linux_x11.api.XFilterEvent(&event, 0)) linux_x11_event(&event);
            } else {
                bmf_platform_sleep_ns(1000000);
            }
        }
    }
    linux_x11.api.XFlush(display);
    return 1;
}
