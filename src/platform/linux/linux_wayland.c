// linux_wayland.c: the window and input on Wayland (task 3-25; SPEC §9). libwayland-client and
// libxkbcommon are loaded with dlopen at the first window open and never unloaded (D-03 as amended
// by A-16). No wayland-scanner output and no protocol headers (R1): the interface tables below are
// written by hand from the protocol specifications (wayland.xml 1.22, xdg-shell v6,
// xdg-decoration-unstable-v1, relative-pointer-unstable-v1, pointer-constraints-unstable-v1), every
// request is sent through wl_proxy_marshal_array_flags with an argument array, and every event
// arrives in a listener table of ours.
//
//   globals   wl_compositor (v6 at most: preferred_buffer_scale), wl_shm, wl_seat (v5: pointer
//             frames and discrete axis steps), wl_output (v4), xdg_wm_base (v6),
//             zxdg_decoration_manager_v1 when offered (server-side decorations; else none),
//             zwp_relative_pointer_manager_v1 and zwp_pointer_constraints_v1 when offered (task B-21a).
//   surface   wl_surface + xdg_surface + xdg_toplevel. Until a GPU presents into it (the Vulkan
//             swapchain, task 3-27: bmf_linux_window_gpu_presents) it shows a black wl_shm buffer of its size (a memfd the kernel
//             zero-fills: never written or mapped by us), so the compositor maps it; a hidden
//             window gets no buffer (Wayland has no other way to hide one).
//   keys      wl_keyboard keys are evdev codes: positional through the shared table
//             (linux_window.c). Text from the compositor's xkb keymap (libxkbcommon:
//             xkb_state_key_get_utf32 with the modifiers the compositor sends). Wayland has no
//             server-side repeat: the client repeats the last pressed repeating key from
//             repeat_info (rate, delay) in bmf_platform_poll_events.
//   pointer   motion and buttons (BTN_LEFT..BTN_EXTRA), the wheel by frame: discrete steps when
//             the compositor sends them, else the axis value / 10; surface coordinates times the
//             buffer scale (client pixels, as win32).
//   touch     down/motion/up by id in slots 0..9; cancel ends every contact.
//   mouse capture (task B-21a)  relative motion from zwp_relative_pointer_v1 (the unaccelerated
//             values) summed into MOUSE_DELTA while focused, as X11's raw motion; the capture is a
//             one-shot zwp_locked_pointer_v1 on the surface (MOUSE_CAPTURED at `locked`,
//             MOUSE_RELEASED at `unlocked`: the compositor ended it); a compositor without the
//             protocols refuses every capture. The cursor: a built-in arrow on a wl_shm surface,
//             set at every pointer enter, or none (wl_pointer.set_cursor with no surface) while
//             captured or hidden.
//   scale     the compositor's preferred buffer scale (wl_surface v6), else the largest scale of
//             the outputs the surface is on, else the largest output's: the buffer scale and
//             bmf_window_size.dpi_scale.
//   errors    a protocol error or a lost connection prints {"event":"error","error":
//             "display_lost","detail":...} and exits 1 (the connection is dead either way).

// ---------------------------------------------------------------- libwayland-client ABI
typedef struct wayland_proxy wayland_proxy;       // struct wl_proxy (opaque)
typedef struct wayland_display wayland_display;   // struct wl_display (opaque)
typedef struct wayland_interface wayland_interface;
typedef struct wayland_message {                  // struct wl_message
    const char* name;
    const char* signature;                        // argument types; a leading number = since version; '?' = nullable
    const wayland_interface* const* types;        // per argument: the interface of an 'o' or 'n', else 0
} wayland_message;
struct wayland_interface {                        // struct wl_interface
    const char* name;
    i32 version;
    i32 method_count;
    const wayland_message* methods;
    i32 event_count;
    const wayland_message* events;
};
typedef struct wayland_array { u64 size, alloc; void* data; } wayland_array;   // struct wl_array
typedef union wayland_argument {                  // union wl_argument
    i32 i; u32 u; i32 f; const char* s; wayland_proxy* o; u32 n; wayland_array* a; i32 h;
} wayland_argument;
typedef void (*wayland_listener_fn)(void);
BMF_STATIC_ASSERT(sizeof(wayland_message) == 24 && sizeof(wayland_interface) == 40 && __builtin_offsetof(wayland_interface, events) == 32, "wl_message, wl_interface");
BMF_STATIC_ASSERT(sizeof(wayland_argument) == 8 && sizeof(wayland_array) == 24, "wl_argument, wl_array");

enum {
    WAYLAND_MARSHAL_FLAG_DESTROY = 1,
    WAYLAND_DISPLAY_GET_REGISTRY = 1,              // wl_display request
    WAYLAND_SHM_FORMAT_XRGB8888 = 1,
    WAYLAND_SEAT_POINTER = 1, WAYLAND_SEAT_KEYBOARD = 2, WAYLAND_SEAT_TOUCH = 4,
    WAYLAND_BTN_LEFT = 0x110, WAYLAND_BTN_RIGHT = 0x111, WAYLAND_BTN_MIDDLE = 0x112, WAYLAND_BTN_SIDE = 0x113, WAYLAND_BTN_EXTRA = 0x114,
    WAYLAND_KEYMAP_FORMAT_XKB_V1 = 1,
    WAYLAND_XDG_STATE_MAXIMIZED = 1, WAYLAND_XDG_STATE_FULLSCREEN = 2, WAYLAND_XDG_STATE_TILED_LEFT = 5, WAYLAND_XDG_STATE_TILED_BOTTOM = 8,
    WAYLAND_XDG_STATE_SUSPENDED = 9,
    WAYLAND_DECORATION_SERVER_SIDE = 2,
    WAYLAND_OUTPUT_MAX = 8,
};

// Request opcodes (the index of the request in its interface, from the protocol XML).
enum {
    WL_REGISTRY_BIND = 0,
    WL_COMPOSITOR_CREATE_SURFACE = 0,
    WL_SURFACE_DESTROY = 0, WL_SURFACE_ATTACH = 1, WL_SURFACE_DAMAGE = 2, WL_SURFACE_COMMIT = 6, WL_SURFACE_SET_BUFFER_SCALE = 8,
    WL_SHM_CREATE_POOL = 0, WL_SHM_POOL_CREATE_BUFFER = 0, WL_SHM_POOL_DESTROY = 1, WL_BUFFER_DESTROY = 0,
    WL_SEAT_GET_POINTER = 0, WL_SEAT_GET_KEYBOARD = 1, WL_SEAT_GET_TOUCH = 2, WL_SEAT_RELEASE = 3,
    WL_POINTER_RELEASE = 1, WL_KEYBOARD_RELEASE = 0, WL_TOUCH_RELEASE = 0, WL_OUTPUT_RELEASE = 0,
    XDG_WM_BASE_DESTROY = 0, XDG_WM_BASE_GET_XDG_SURFACE = 2, XDG_WM_BASE_PONG = 3,
    XDG_SURFACE_DESTROY = 0, XDG_SURFACE_GET_TOPLEVEL = 1, XDG_SURFACE_ACK_CONFIGURE = 4,
    XDG_TOPLEVEL_DESTROY = 0, XDG_TOPLEVEL_SET_TITLE = 2, XDG_TOPLEVEL_SET_APP_ID = 3, XDG_TOPLEVEL_SET_MAXIMIZED = 9,
    XDG_TOPLEVEL_UNSET_MAXIMIZED = 10, XDG_TOPLEVEL_SET_FULLSCREEN = 11, XDG_TOPLEVEL_UNSET_FULLSCREEN = 12,
    ZXDG_DECORATION_MANAGER_V1_DESTROY = 0, ZXDG_DECORATION_MANAGER_V1_GET_TOPLEVEL_DECORATION = 1,
    ZXDG_TOPLEVEL_DECORATION_V1_DESTROY = 0, ZXDG_TOPLEVEL_DECORATION_V1_SET_MODE = 1,
    WL_POINTER_SET_CURSOR = 0,
    ZWP_RELATIVE_POINTER_MANAGER_V1_DESTROY = 0, ZWP_RELATIVE_POINTER_MANAGER_V1_GET_RELATIVE_POINTER = 1,
    ZWP_RELATIVE_POINTER_V1_DESTROY = 0,
    ZWP_POINTER_CONSTRAINTS_V1_DESTROY = 0, ZWP_POINTER_CONSTRAINTS_V1_LOCK_POINTER = 1,
    ZWP_LOCKED_POINTER_V1_DESTROY = 0,
    WAYLAND_POINTER_CONSTRAINT_LIFETIME_ONESHOT = 1,
};

// ---------------------------------------------------------------- interface tables
// Written from the protocol XML: every request and event in order, with its signature and the
// interfaces of its object and new_id arguments (libwayland checks event objects against them and
// creates new_id objects from them). Checked by `platform.wayland_tables` (types against signatures,
// opcodes by name), `platform.wayland_core_tables` (the core ones against libwayland-client's own)
// and `platform.wayland_xml` (against the protocol XML files when installed, O-7).
static const wayland_interface WL_REGISTRY, WL_CALLBACK, WL_COMPOSITOR, WL_REGION, WL_SURFACE, WL_SHM, WL_SHM_POOL, WL_BUFFER,
    WL_SEAT, WL_POINTER, WL_KEYBOARD, WL_TOUCH, WL_OUTPUT, XDG_WM_BASE, XDG_POSITIONER, XDG_SURFACE, XDG_TOPLEVEL, XDG_POPUP,
    ZXDG_DECORATION_MANAGER_V1, ZXDG_TOPLEVEL_DECORATION_V1, ZWP_RELATIVE_POINTER_MANAGER_V1, ZWP_RELATIVE_POINTER_V1,
    ZWP_POINTER_CONSTRAINTS_V1, ZWP_LOCKED_POINTER_V1, ZWP_CONFINED_POINTER_V1;
static const wayland_interface* const WAYLAND_NO_TYPES[8] = { 0 };

static const wayland_message WL_REGISTRY_REQUESTS[] = { { "bind", "usun", WAYLAND_NO_TYPES } };
static const wayland_message WL_REGISTRY_EVENTS[] = { { "global", "usu", WAYLAND_NO_TYPES }, { "global_remove", "u", WAYLAND_NO_TYPES } };
static const wayland_interface WL_REGISTRY = { "wl_registry", 1, 1, WL_REGISTRY_REQUESTS, 2, WL_REGISTRY_EVENTS };

static const wayland_message WL_CALLBACK_EVENTS[] = { { "done", "u", WAYLAND_NO_TYPES } };
static const wayland_interface WL_CALLBACK = { "wl_callback", 1, 0, 0, 1, WL_CALLBACK_EVENTS };

static const wayland_message WL_COMPOSITOR_REQUESTS[] = {
    { "create_surface", "n", (const wayland_interface* const[]){ &WL_SURFACE } },
    { "create_region", "n", (const wayland_interface* const[]){ &WL_REGION } },
};
static const wayland_interface WL_COMPOSITOR = { "wl_compositor", 6, 2, WL_COMPOSITOR_REQUESTS, 0, 0 };

static const wayland_message WL_REGION_REQUESTS[] = {
    { "destroy", "", WAYLAND_NO_TYPES }, { "add", "iiii", WAYLAND_NO_TYPES }, { "subtract", "iiii", WAYLAND_NO_TYPES },
};
static const wayland_interface WL_REGION = { "wl_region", 1, 3, WL_REGION_REQUESTS, 0, 0 };

static const wayland_message WL_SURFACE_REQUESTS[] = {
    { "destroy", "", WAYLAND_NO_TYPES },
    { "attach", "?oii", (const wayland_interface* const[]){ &WL_BUFFER, 0, 0 } },
    { "damage", "iiii", WAYLAND_NO_TYPES },
    { "frame", "n", (const wayland_interface* const[]){ &WL_CALLBACK } },
    { "set_opaque_region", "?o", (const wayland_interface* const[]){ &WL_REGION } },
    { "set_input_region", "?o", (const wayland_interface* const[]){ &WL_REGION } },
    { "commit", "", WAYLAND_NO_TYPES },
    { "set_buffer_transform", "2i", WAYLAND_NO_TYPES },
    { "set_buffer_scale", "3i", WAYLAND_NO_TYPES },
    { "damage_buffer", "4iiii", WAYLAND_NO_TYPES },
    { "offset", "5ii", WAYLAND_NO_TYPES },
};
static const wayland_message WL_SURFACE_EVENTS[] = {
    { "enter", "o", (const wayland_interface* const[]){ &WL_OUTPUT } },
    { "leave", "o", (const wayland_interface* const[]){ &WL_OUTPUT } },
    { "preferred_buffer_scale", "6i", WAYLAND_NO_TYPES },
    { "preferred_buffer_transform", "6u", WAYLAND_NO_TYPES },
};
static const wayland_interface WL_SURFACE = { "wl_surface", 6, 11, WL_SURFACE_REQUESTS, 4, WL_SURFACE_EVENTS };

static const wayland_message WL_SHM_REQUESTS[] = {
    { "create_pool", "nhi", (const wayland_interface* const[]){ &WL_SHM_POOL, 0, 0 } },
    { "release", "2", WAYLAND_NO_TYPES },
};
static const wayland_message WL_SHM_EVENTS[] = { { "format", "u", WAYLAND_NO_TYPES } };
static const wayland_interface WL_SHM = { "wl_shm", 2, 2, WL_SHM_REQUESTS, 1, WL_SHM_EVENTS };

static const wayland_message WL_SHM_POOL_REQUESTS[] = {
    { "create_buffer", "niiiiu", (const wayland_interface* const[]){ &WL_BUFFER, 0, 0, 0, 0, 0 } },
    { "destroy", "", WAYLAND_NO_TYPES },
    { "resize", "i", WAYLAND_NO_TYPES },
};
static const wayland_interface WL_SHM_POOL = { "wl_shm_pool", 2, 3, WL_SHM_POOL_REQUESTS, 0, 0 };

static const wayland_message WL_BUFFER_REQUESTS[] = { { "destroy", "", WAYLAND_NO_TYPES } };
static const wayland_message WL_BUFFER_EVENTS[] = { { "release", "", WAYLAND_NO_TYPES } };
static const wayland_interface WL_BUFFER = { "wl_buffer", 1, 1, WL_BUFFER_REQUESTS, 1, WL_BUFFER_EVENTS };

static const wayland_message WL_SEAT_REQUESTS[] = {
    { "get_pointer", "n", (const wayland_interface* const[]){ &WL_POINTER } },
    { "get_keyboard", "n", (const wayland_interface* const[]){ &WL_KEYBOARD } },
    { "get_touch", "n", (const wayland_interface* const[]){ &WL_TOUCH } },
    { "release", "5", WAYLAND_NO_TYPES },
};
static const wayland_message WL_SEAT_EVENTS[] = { { "capabilities", "u", WAYLAND_NO_TYPES }, { "name", "2s", WAYLAND_NO_TYPES } };
static const wayland_interface WL_SEAT = { "wl_seat", 9, 4, WL_SEAT_REQUESTS, 2, WL_SEAT_EVENTS };

static const wayland_message WL_POINTER_REQUESTS[] = {
    { "set_cursor", "u?oii", (const wayland_interface* const[]){ 0, &WL_SURFACE, 0, 0 } },
    { "release", "3", WAYLAND_NO_TYPES },
};
static const wayland_message WL_POINTER_EVENTS[] = {
    { "enter", "uoff", (const wayland_interface* const[]){ 0, &WL_SURFACE, 0, 0 } },
    { "leave", "uo", (const wayland_interface* const[]){ 0, &WL_SURFACE } },
    { "motion", "uff", WAYLAND_NO_TYPES },
    { "button", "uuuu", WAYLAND_NO_TYPES },
    { "axis", "uuf", WAYLAND_NO_TYPES },
    { "frame", "5", WAYLAND_NO_TYPES },
    { "axis_source", "5u", WAYLAND_NO_TYPES },
    { "axis_stop", "5uu", WAYLAND_NO_TYPES },
    { "axis_discrete", "5ui", WAYLAND_NO_TYPES },
    { "axis_value120", "8ui", WAYLAND_NO_TYPES },
    { "axis_relative_direction", "9uu", WAYLAND_NO_TYPES },
};
static const wayland_interface WL_POINTER = { "wl_pointer", 9, 2, WL_POINTER_REQUESTS, 11, WL_POINTER_EVENTS };

static const wayland_message WL_KEYBOARD_REQUESTS[] = { { "release", "3", WAYLAND_NO_TYPES } };
static const wayland_message WL_KEYBOARD_EVENTS[] = {
    { "keymap", "uhu", WAYLAND_NO_TYPES },
    { "enter", "uoa", (const wayland_interface* const[]){ 0, &WL_SURFACE, 0 } },
    { "leave", "uo", (const wayland_interface* const[]){ 0, &WL_SURFACE } },
    { "key", "uuuu", WAYLAND_NO_TYPES },
    { "modifiers", "uuuuu", WAYLAND_NO_TYPES },
    { "repeat_info", "4ii", WAYLAND_NO_TYPES },
};
static const wayland_interface WL_KEYBOARD = { "wl_keyboard", 9, 1, WL_KEYBOARD_REQUESTS, 6, WL_KEYBOARD_EVENTS };

static const wayland_message WL_TOUCH_REQUESTS[] = { { "release", "3", WAYLAND_NO_TYPES } };
static const wayland_message WL_TOUCH_EVENTS[] = {
    { "down", "uuoiff", (const wayland_interface* const[]){ 0, 0, &WL_SURFACE, 0, 0, 0 } },
    { "up", "uui", WAYLAND_NO_TYPES },
    { "motion", "uiff", WAYLAND_NO_TYPES },
    { "frame", "", WAYLAND_NO_TYPES },
    { "cancel", "", WAYLAND_NO_TYPES },
    { "shape", "6iff", WAYLAND_NO_TYPES },
    { "orientation", "6if", WAYLAND_NO_TYPES },
};
static const wayland_interface WL_TOUCH = { "wl_touch", 9, 1, WL_TOUCH_REQUESTS, 7, WL_TOUCH_EVENTS };

static const wayland_message WL_OUTPUT_REQUESTS[] = { { "release", "3", WAYLAND_NO_TYPES } };
static const wayland_message WL_OUTPUT_EVENTS[] = {
    { "geometry", "iiiiissi", WAYLAND_NO_TYPES },
    { "mode", "uiii", WAYLAND_NO_TYPES },
    { "done", "2", WAYLAND_NO_TYPES },
    { "scale", "2i", WAYLAND_NO_TYPES },
    { "name", "4s", WAYLAND_NO_TYPES },
    { "description", "4s", WAYLAND_NO_TYPES },
};
static const wayland_interface WL_OUTPUT = { "wl_output", 4, 1, WL_OUTPUT_REQUESTS, 6, WL_OUTPUT_EVENTS };

static const wayland_message XDG_WM_BASE_REQUESTS[] = {
    { "destroy", "", WAYLAND_NO_TYPES },
    { "create_positioner", "n", (const wayland_interface* const[]){ &XDG_POSITIONER } },
    { "get_xdg_surface", "no", (const wayland_interface* const[]){ &XDG_SURFACE, &WL_SURFACE } },
    { "pong", "u", WAYLAND_NO_TYPES },
};
static const wayland_message XDG_WM_BASE_EVENTS[] = { { "ping", "u", WAYLAND_NO_TYPES } };
static const wayland_interface XDG_WM_BASE = { "xdg_wm_base", 6, 4, XDG_WM_BASE_REQUESTS, 1, XDG_WM_BASE_EVENTS };

static const wayland_message XDG_POSITIONER_REQUESTS[] = {
    { "destroy", "", WAYLAND_NO_TYPES }, { "set_size", "ii", WAYLAND_NO_TYPES }, { "set_anchor_rect", "iiii", WAYLAND_NO_TYPES },
    { "set_anchor", "u", WAYLAND_NO_TYPES }, { "set_gravity", "u", WAYLAND_NO_TYPES }, { "set_constraint_adjustment", "u", WAYLAND_NO_TYPES },
    { "set_offset", "ii", WAYLAND_NO_TYPES }, { "set_reactive", "3", WAYLAND_NO_TYPES }, { "set_parent_size", "3ii", WAYLAND_NO_TYPES },
    { "set_parent_configure", "3u", WAYLAND_NO_TYPES },
};
static const wayland_interface XDG_POSITIONER = { "xdg_positioner", 6, 10, XDG_POSITIONER_REQUESTS, 0, 0 };

static const wayland_message XDG_SURFACE_REQUESTS[] = {
    { "destroy", "", WAYLAND_NO_TYPES },
    { "get_toplevel", "n", (const wayland_interface* const[]){ &XDG_TOPLEVEL } },
    { "get_popup", "n?oo", (const wayland_interface* const[]){ &XDG_POPUP, &XDG_SURFACE, &XDG_POSITIONER } },
    { "set_window_geometry", "iiii", WAYLAND_NO_TYPES },
    { "ack_configure", "u", WAYLAND_NO_TYPES },
};
static const wayland_message XDG_SURFACE_EVENTS[] = { { "configure", "u", WAYLAND_NO_TYPES } };
static const wayland_interface XDG_SURFACE = { "xdg_surface", 6, 5, XDG_SURFACE_REQUESTS, 1, XDG_SURFACE_EVENTS };

static const wayland_message XDG_TOPLEVEL_REQUESTS[] = {
    { "destroy", "", WAYLAND_NO_TYPES },
    { "set_parent", "?o", (const wayland_interface* const[]){ &XDG_TOPLEVEL } },
    { "set_title", "s", WAYLAND_NO_TYPES },
    { "set_app_id", "s", WAYLAND_NO_TYPES },
    { "show_window_menu", "ouii", (const wayland_interface* const[]){ &WL_SEAT, 0, 0, 0 } },
    { "move", "ou", (const wayland_interface* const[]){ &WL_SEAT, 0 } },
    { "resize", "ouu", (const wayland_interface* const[]){ &WL_SEAT, 0, 0 } },
    { "set_max_size", "ii", WAYLAND_NO_TYPES },
    { "set_min_size", "ii", WAYLAND_NO_TYPES },
    { "set_maximized", "", WAYLAND_NO_TYPES },
    { "unset_maximized", "", WAYLAND_NO_TYPES },
    { "set_fullscreen", "?o", (const wayland_interface* const[]){ &WL_OUTPUT } },
    { "unset_fullscreen", "", WAYLAND_NO_TYPES },
    { "set_minimized", "", WAYLAND_NO_TYPES },
};
static const wayland_message XDG_TOPLEVEL_EVENTS[] = {
    { "configure", "iia", WAYLAND_NO_TYPES },
    { "close", "", WAYLAND_NO_TYPES },
    { "configure_bounds", "4ii", WAYLAND_NO_TYPES },
    { "wm_capabilities", "5a", WAYLAND_NO_TYPES },
};
static const wayland_interface XDG_TOPLEVEL = { "xdg_toplevel", 6, 14, XDG_TOPLEVEL_REQUESTS, 4, XDG_TOPLEVEL_EVENTS };

static const wayland_message XDG_POPUP_REQUESTS[] = {
    { "destroy", "", WAYLAND_NO_TYPES },
    { "grab", "ou", (const wayland_interface* const[]){ &WL_SEAT, 0 } },
    { "reposition", "3ou", (const wayland_interface* const[]){ &XDG_POSITIONER, 0 } },
};
static const wayland_message XDG_POPUP_EVENTS[] = {
    { "configure", "iiii", WAYLAND_NO_TYPES }, { "popup_done", "", WAYLAND_NO_TYPES }, { "repositioned", "3u", WAYLAND_NO_TYPES },
};
static const wayland_interface XDG_POPUP = { "xdg_popup", 6, 3, XDG_POPUP_REQUESTS, 3, XDG_POPUP_EVENTS };

static const wayland_message ZXDG_DECORATION_MANAGER_V1_REQUESTS[] = {
    { "destroy", "", WAYLAND_NO_TYPES },
    { "get_toplevel_decoration", "no", (const wayland_interface* const[]){ &ZXDG_TOPLEVEL_DECORATION_V1, &XDG_TOPLEVEL } },
};
static const wayland_interface ZXDG_DECORATION_MANAGER_V1 = { "zxdg_decoration_manager_v1", 1, 2, ZXDG_DECORATION_MANAGER_V1_REQUESTS, 0, 0 };

static const wayland_message ZXDG_TOPLEVEL_DECORATION_V1_REQUESTS[] = {
    { "destroy", "", WAYLAND_NO_TYPES }, { "set_mode", "u", WAYLAND_NO_TYPES }, { "unset_mode", "", WAYLAND_NO_TYPES },
};
static const wayland_message ZXDG_TOPLEVEL_DECORATION_V1_EVENTS[] = { { "configure", "u", WAYLAND_NO_TYPES } };
static const wayland_interface ZXDG_TOPLEVEL_DECORATION_V1 = { "zxdg_toplevel_decoration_v1", 1, 3, ZXDG_TOPLEVEL_DECORATION_V1_REQUESTS, 1, ZXDG_TOPLEVEL_DECORATION_V1_EVENTS };

// relative-pointer-unstable-v1 (task B-21a).
static const wayland_message ZWP_RELATIVE_POINTER_MANAGER_V1_REQUESTS[] = {
    { "destroy", "", WAYLAND_NO_TYPES },
    { "get_relative_pointer", "no", (const wayland_interface* const[]){ &ZWP_RELATIVE_POINTER_V1, &WL_POINTER } },
};
static const wayland_interface ZWP_RELATIVE_POINTER_MANAGER_V1 = { "zwp_relative_pointer_manager_v1", 1, 2, ZWP_RELATIVE_POINTER_MANAGER_V1_REQUESTS, 0, 0 };

static const wayland_message ZWP_RELATIVE_POINTER_V1_REQUESTS[] = { { "destroy", "", WAYLAND_NO_TYPES } };
static const wayland_message ZWP_RELATIVE_POINTER_V1_EVENTS[] = { { "relative_motion", "uuffff", WAYLAND_NO_TYPES } };
static const wayland_interface ZWP_RELATIVE_POINTER_V1 = { "zwp_relative_pointer_v1", 1, 1, ZWP_RELATIVE_POINTER_V1_REQUESTS, 1, ZWP_RELATIVE_POINTER_V1_EVENTS };

// pointer-constraints-unstable-v1 (task B-21a): only the lock is used; the confined pointer's
// table exists because confine_pointer creates one.
static const wayland_message ZWP_POINTER_CONSTRAINTS_V1_REQUESTS[] = {
    { "destroy", "", WAYLAND_NO_TYPES },
    { "lock_pointer", "noo?ou", (const wayland_interface* const[]){ &ZWP_LOCKED_POINTER_V1, &WL_SURFACE, &WL_POINTER, &WL_REGION, 0 } },
    { "confine_pointer", "noo?ou", (const wayland_interface* const[]){ &ZWP_CONFINED_POINTER_V1, &WL_SURFACE, &WL_POINTER, &WL_REGION, 0 } },
};
static const wayland_interface ZWP_POINTER_CONSTRAINTS_V1 = { "zwp_pointer_constraints_v1", 1, 3, ZWP_POINTER_CONSTRAINTS_V1_REQUESTS, 0, 0 };

static const wayland_message ZWP_LOCKED_POINTER_V1_REQUESTS[] = {
    { "destroy", "", WAYLAND_NO_TYPES },
    { "set_cursor_position_hint", "ff", WAYLAND_NO_TYPES },
    { "set_region", "?o", (const wayland_interface* const[]){ &WL_REGION } },
};
static const wayland_message ZWP_LOCKED_POINTER_V1_EVENTS[] = { { "locked", "", WAYLAND_NO_TYPES }, { "unlocked", "", WAYLAND_NO_TYPES } };
static const wayland_interface ZWP_LOCKED_POINTER_V1 = { "zwp_locked_pointer_v1", 1, 3, ZWP_LOCKED_POINTER_V1_REQUESTS, 2, ZWP_LOCKED_POINTER_V1_EVENTS };

static const wayland_message ZWP_CONFINED_POINTER_V1_REQUESTS[] = {
    { "destroy", "", WAYLAND_NO_TYPES },
    { "set_region", "?o", (const wayland_interface* const[]){ &WL_REGION } },
};
static const wayland_message ZWP_CONFINED_POINTER_V1_EVENTS[] = { { "confined", "", WAYLAND_NO_TYPES }, { "unconfined", "", WAYLAND_NO_TYPES } };
static const wayland_interface ZWP_CONFINED_POINTER_V1 = { "zwp_confined_pointer_v1", 1, 2, ZWP_CONFINED_POINTER_V1_REQUESTS, 2, ZWP_CONFINED_POINTER_V1_EVENTS };

// Every table, for the host check and the self-consistency test.
static const wayland_interface* const WAYLAND_INTERFACES[] = {
    &WL_REGISTRY, &WL_CALLBACK, &WL_COMPOSITOR, &WL_REGION, &WL_SURFACE, &WL_SHM, &WL_SHM_POOL, &WL_BUFFER, &WL_SEAT, &WL_POINTER,
    &WL_KEYBOARD, &WL_TOUCH, &WL_OUTPUT, &XDG_WM_BASE, &XDG_POSITIONER, &XDG_SURFACE, &XDG_TOPLEVEL, &XDG_POPUP,
    &ZXDG_DECORATION_MANAGER_V1, &ZXDG_TOPLEVEL_DECORATION_V1, &ZWP_RELATIVE_POINTER_MANAGER_V1, &ZWP_RELATIVE_POINTER_V1,
    &ZWP_POINTER_CONSTRAINTS_V1, &ZWP_LOCKED_POINTER_V1, &ZWP_CONFINED_POINTER_V1,
};

// ---------------------------------------------------------------- libxkbcommon ABI
typedef struct wayland_xkb_context wayland_xkb_context;
typedef struct wayland_xkb_keymap wayland_xkb_keymap;
typedef struct wayland_xkb_state wayland_xkb_state;
enum { WAYLAND_XKB_KEYMAP_FORMAT_TEXT_V1 = 1 };

// ---------------------------------------------------------------- state
static struct {
    bmf_library lib_wayland, lib_xkb;   // loaded once, never unloaded (A-16)
    b32 load_tried;
    struct {
        wayland_display* (*wl_display_connect)(const char* name);
        void (*wl_display_disconnect)(wayland_display* display);
        i32 (*wl_display_get_fd)(wayland_display* display);
        i32 (*wl_display_roundtrip)(wayland_display* display);
        i32 (*wl_display_dispatch_pending)(wayland_display* display);
        i32 (*wl_display_flush)(wayland_display* display);
        i32 (*wl_display_prepare_read)(wayland_display* display);
        i32 (*wl_display_read_events)(wayland_display* display);
        void (*wl_display_cancel_read)(wayland_display* display);
        i32 (*wl_display_get_error)(wayland_display* display);
        u32 (*wl_display_get_protocol_error)(wayland_display* display, const wayland_interface** interface, u32* id);
        wayland_proxy* (*wl_proxy_marshal_array_flags)(wayland_proxy* proxy, u32 opcode, const wayland_interface* interface, u32 version, u32 flags, wayland_argument* args);
        i32 (*wl_proxy_add_listener)(wayland_proxy* proxy, wayland_listener_fn* implementation, void* data);
        void (*wl_proxy_destroy)(wayland_proxy* proxy);
        u32 (*wl_proxy_get_version)(wayland_proxy* proxy);
        // libxkbcommon (optional: without it keys still arrive, text does not)
        wayland_xkb_context* (*xkb_context_new)(i32 flags);
        wayland_xkb_keymap* (*xkb_keymap_new_from_string)(wayland_xkb_context* context, const char* text, i32 format, i32 flags);
        void (*xkb_keymap_unref)(wayland_xkb_keymap* keymap);
        wayland_xkb_state* (*xkb_state_new)(wayland_xkb_keymap* keymap);
        void (*xkb_state_unref)(wayland_xkb_state* state);
        i32 (*xkb_state_update_mask)(wayland_xkb_state* state, u32 depressed, u32 latched, u32 locked, u32 depressed_layout, u32 latched_layout, u32 locked_layout);
        u32 (*xkb_state_key_get_utf32)(wayland_xkb_state* state, u32 keycode);
        i32 (*xkb_keymap_key_repeats)(wayland_xkb_keymap* keymap, u32 keycode);
    } api;
    b32 api_complete, xkb_complete;
    wayland_xkb_context* xkb_context;    // made at the first keymap, kept for later windows
    b32 keep_running_on_error;           // tests: report a dead connection instead of exiting, and wait at close for the compositor
    i32 last_close_error;                // the connection's error when the last window closed (0: none)
    u32 last_protocol_error_code, last_protocol_error_id;
    const char* last_protocol_error_interface;
} linux_wayland_lib;

// The window's objects and state, all zero without a window.
static struct {
    wayland_display* display;
    wayland_proxy *registry, *compositor, *shm, *seat, *wm_base, *decoration_manager;
    wayland_proxy *relative_manager, *constraints;   // task B-21a, 0 when the compositor has none
    wayland_proxy *surface, *xdg_surface, *toplevel, *decoration;
    wayland_proxy *pointer, *keyboard, *touch;
    wayland_proxy *relative_pointer;     // zwp_relative_pointer_v1 of `pointer` (task B-21a)
    wayland_proxy *locked_pointer;       // the capture's lock, from the request until it ends
    wayland_proxy *cursor_surface, *cursor_buffer;   // the arrow (made at the first pointer enter)
    u32 pointer_serial;                  // the last wl_pointer.enter's serial (set_cursor needs it)
    b32 pointer_inside;
    wayland_proxy *buffer;               // the black placeholder buffer, 0 when none is attached
    i32 buffer_width, buffer_height;
    i32 placeholder_attaches;            // black buffers attached (tests: none while a GPU presents, task 3-27)
    struct { wayland_proxy* proxy; u32 name; i32 scale; b32 entered; } outputs[WAYLAND_OUTPUT_MAX];
    i32 preferred_scale;                 // wl_surface.preferred_buffer_scale, 0 when not sent
    i32 scale;                           // the buffer scale in use
    b32 hidden;                          // no buffer (bmf_window_desc.hidden)
    b32 configured;                      // the first xdg_surface.configure was answered
    i32 logical_width, logical_height;   // the surface size in surface units
    i32 windowed_width, windowed_height; // the size to go back to when the compositor leaves the choice to us
    i32 pending_width, pending_height;   // from xdg_toplevel.configure, applied at xdg_surface.configure
    b32 pending_fixed, pending_suspended;  // fixed: maximized, fullscreen or tiled (the size is not the window's own)
    f32 wheel_value[2];                  // pointer frame: axis values (surface units) and discrete steps
    i32 wheel_steps[2];
    b32 wheel_discrete[2];
    // keyboard
    wayland_xkb_keymap* keymap;
    wayland_xkb_state* xkb_state;
    i32 repeat_rate, repeat_delay_ms;    // repeat_info; rate 0 = no repeat
    u32 repeat_key;                      // evdev code of the repeating key, 0 = none
    i64 repeat_next_ns;
    // errors
    i32 error;                           // wl_display_get_error once the connection failed (EPROTO: a protocol error)
    u32 protocol_error_code, protocol_error_id;
    const char* protocol_error_interface;
} linux_wayland;

// ---------------------------------------------------------------- requests
// Sends request `opcode` on `proxy` with `args`; `created` is the interface of a new_id argument
// (0 when none). New objects get the proxy's version unless `version` is given (registry binds).
static wayland_proxy* wayland_send(wayland_proxy* proxy, u32 opcode, const wayland_interface* created, u32 version, u32 flags, wayland_argument* args) {
    if (version == 0) version = linux_wayland_lib.api.wl_proxy_get_version(proxy);
    return linux_wayland_lib.api.wl_proxy_marshal_array_flags(proxy, opcode, created, version, flags, args);
}

static void wayland_send_simple(wayland_proxy* proxy, u32 opcode, u32 flags) {
    wayland_argument none[1];
    bmf_memset(none, 0, sizeof none);
    wayland_send(proxy, opcode, 0, 0, flags, none);
}

static void wayland_destroy(wayland_proxy** proxy, u32 destroy_opcode, b32 has_destructor) {
    if (!*proxy) return;
    if (has_destructor) wayland_send_simple(*proxy, destroy_opcode, WAYLAND_MARSHAL_FLAG_DESTROY);
    else linux_wayland_lib.api.wl_proxy_destroy(*proxy);
    *proxy = 0;
}

// ---------------------------------------------------------------- loading
static b32 linux_wayland_load(void) {
    if (linux_wayland_lib.load_tried) return linux_wayland_lib.api_complete;
    linux_wayland_lib.load_tried = 1;
    linux_wayland_lib.lib_wayland = bmf_platform_library_load("libwayland-client.so.0");
    if (!linux_wayland_lib.lib_wayland) return 0;
    struct { void** slot; const char* name; } symbols[] = {
        { (void**)&linux_wayland_lib.api.wl_display_connect, "wl_display_connect" },
        { (void**)&linux_wayland_lib.api.wl_display_disconnect, "wl_display_disconnect" },
        { (void**)&linux_wayland_lib.api.wl_display_get_fd, "wl_display_get_fd" },
        { (void**)&linux_wayland_lib.api.wl_display_roundtrip, "wl_display_roundtrip" },
        { (void**)&linux_wayland_lib.api.wl_display_dispatch_pending, "wl_display_dispatch_pending" },
        { (void**)&linux_wayland_lib.api.wl_display_flush, "wl_display_flush" },
        { (void**)&linux_wayland_lib.api.wl_display_prepare_read, "wl_display_prepare_read" },
        { (void**)&linux_wayland_lib.api.wl_display_read_events, "wl_display_read_events" },
        { (void**)&linux_wayland_lib.api.wl_display_cancel_read, "wl_display_cancel_read" },
        { (void**)&linux_wayland_lib.api.wl_display_get_error, "wl_display_get_error" },
        { (void**)&linux_wayland_lib.api.wl_display_get_protocol_error, "wl_display_get_protocol_error" },
        { (void**)&linux_wayland_lib.api.wl_proxy_marshal_array_flags, "wl_proxy_marshal_array_flags" },
        { (void**)&linux_wayland_lib.api.wl_proxy_add_listener, "wl_proxy_add_listener" },
        { (void**)&linux_wayland_lib.api.wl_proxy_destroy, "wl_proxy_destroy" },
        { (void**)&linux_wayland_lib.api.wl_proxy_get_version, "wl_proxy_get_version" },
    };
    b32 complete = 1;
    for (i32 i = 0; i < (i32)(sizeof symbols / sizeof symbols[0]); i++) {
        *symbols[i].slot = bmf_platform_library_symbol(linux_wayland_lib.lib_wayland, symbols[i].name);
        if (!*symbols[i].slot) complete = 0;
    }
    linux_wayland_lib.api_complete = complete;
    linux_wayland_lib.lib_xkb = bmf_platform_library_load("libxkbcommon.so.0");
    if (linux_wayland_lib.lib_xkb) {
        struct { void** slot; const char* name; } xkb_symbols[] = {
            { (void**)&linux_wayland_lib.api.xkb_context_new, "xkb_context_new" },
            { (void**)&linux_wayland_lib.api.xkb_keymap_new_from_string, "xkb_keymap_new_from_string" },
            { (void**)&linux_wayland_lib.api.xkb_keymap_unref, "xkb_keymap_unref" },
            { (void**)&linux_wayland_lib.api.xkb_state_new, "xkb_state_new" },
            { (void**)&linux_wayland_lib.api.xkb_state_unref, "xkb_state_unref" },
            { (void**)&linux_wayland_lib.api.xkb_state_update_mask, "xkb_state_update_mask" },
            { (void**)&linux_wayland_lib.api.xkb_state_key_get_utf32, "xkb_state_key_get_utf32" },
            { (void**)&linux_wayland_lib.api.xkb_keymap_key_repeats, "xkb_keymap_key_repeats" },
        };
        b32 xkb_complete = 1;
        for (i32 i = 0; i < (i32)(sizeof xkb_symbols / sizeof xkb_symbols[0]); i++) {
            *xkb_symbols[i].slot = bmf_platform_library_symbol(linux_wayland_lib.lib_xkb, xkb_symbols[i].name);
            if (!*xkb_symbols[i].slot) xkb_complete = 0;
        }
        linux_wayland_lib.xkb_complete = xkb_complete;
    }
    return complete;
}

// ---------------------------------------------------------------- errors
// Why the connection died, as text (libwayland's errno: EPROTO for an interface's protocol error,
// EINVAL or ENOMEM for the wl_display errors invalid_object/invalid_method and no_memory).
static void linux_wayland_error_text(char* out, i32 capacity) {
    i32 error = linux_wayland.error;
    if (error == 71) bmf_fmt_buf(out, capacity, "Wayland protocol error %u on %s@%u", linux_wayland.protocol_error_code, linux_wayland.protocol_error_interface, linux_wayland.protocol_error_id);
    else if (error == 22) bmf_fmt_buf(out, capacity, "the Wayland compositor refused a request (wl_display error invalid_object or invalid_method)");
    else if (error == 12) bmf_fmt_buf(out, capacity, "the Wayland compositor ran out of memory (wl_display error no_memory)");
    else bmf_fmt_buf(out, capacity, "the Wayland connection failed (errno %i)", error);
}

// Records why the connection died (a protocol error from the compositor, or the socket closed:
// no more events will come), once. With `may_exit` (the event pump) it then prints the error line
// and exits 1, unless a test asked to keep running.
static void linux_wayland_check_error(b32 may_exit) {
    if (!linux_wayland.display) return;
    if (!linux_wayland.error) {
        i32 error = linux_wayland_lib.api.wl_display_get_error(linux_wayland.display);
        if (!error) return;
        linux_wayland.error = error;
        const wayland_interface* interface = 0;
        u32 id = 0;
        if (error == 71) {   // EPROTO
            linux_wayland.protocol_error_code = linux_wayland_lib.api.wl_display_get_protocol_error(linux_wayland.display, &interface, &id);
            linux_wayland.protocol_error_id = id;
            linux_wayland.protocol_error_interface = interface ? interface->name : "?";
        }
    }
    if (!may_exit || linux_wayland_lib.keep_running_on_error) return;
    char why[192];
    linux_wayland_error_text(why, (i32)sizeof why);
    char line[320];
    i32 length = bmf_fmt_buf(line, (i32)sizeof line, "{\"event\":\"error\",\"error\":\"display_lost\",\"detail\":\"%s\"}\n", why);
    bmf_platform_write(BMF_STREAM_STDOUT, line, length);
    bmf_platform_exit(1);
}

// ---------------------------------------------------------------- the surface's buffer and scale
// Attaches a black XRGB8888 wl_shm buffer of the surface's size in buffer pixels (a memfd the
// kernel fills with zeros; nothing is written or mapped here) and commits. The previous buffer is
// destroyed after the commit. Until a GPU presents into the surface (task 3-27: the Vulkan
// swapchain, bmf_linux_window_gpu_presents) this is what the compositor shows; a hidden window gets none.
static void linux_wayland_attach_black(void) {
    i32 width = linux_wayland.logical_width * linux_wayland.scale, height = linux_wayland.logical_height * linux_wayland.scale;
    if (linux_wayland.hidden || width <= 0 || height <= 0 || (i64)width * height * 4 > 0x7FFFFFFF) return;
    wayland_proxy* old = linux_wayland.buffer;
    if (!old || width != linux_wayland.buffer_width || height != linux_wayland.buffer_height) {
        i64 fd = linux_syscall2(LINUX_SYS_memfd_create, (i64)"bmf-wayland", LINUX_MFD_CLOEXEC);
        if (fd < 0) return;
        i32 size = width * height * 4;
        if (linux_syscall2(LINUX_SYS_ftruncate, fd, size) < 0) { linux_syscall1(LINUX_SYS_close, fd); return; }
        wayland_argument pool_args[3];
        pool_args[0].n = 0;
        pool_args[1].h = (i32)fd;
        pool_args[2].i = size;
        wayland_proxy* pool = wayland_send(linux_wayland.shm, WL_SHM_CREATE_POOL, &WL_SHM_POOL, 0, 0, pool_args);
        linux_syscall1(LINUX_SYS_close, fd);   // the library sent a duplicate
        wayland_argument buffer_args[6];
        buffer_args[0].n = 0;
        buffer_args[1].i = 0;                  // offset
        buffer_args[2].i = width;
        buffer_args[3].i = height;
        buffer_args[4].i = width * 4;          // stride
        buffer_args[5].u = WAYLAND_SHM_FORMAT_XRGB8888;
        linux_wayland.buffer = wayland_send(pool, WL_SHM_POOL_CREATE_BUFFER, &WL_BUFFER, 0, 0, buffer_args);
        wayland_send_simple(pool, WL_SHM_POOL_DESTROY, WAYLAND_MARSHAL_FLAG_DESTROY);   // the buffer keeps the memory
        linux_wayland.buffer_width = width;
        linux_wayland.buffer_height = height;
    }
    wayland_argument attach[3];
    attach[0].o = linux_wayland.buffer;
    attach[1].i = 0;
    attach[2].i = 0;
    wayland_send(linux_wayland.surface, WL_SURFACE_ATTACH, 0, 0, 0, attach);
    linux_wayland.placeholder_attaches++;
    wayland_argument damage[4];
    damage[0].i = 0;
    damage[1].i = 0;
    damage[2].i = linux_wayland.logical_width;
    damage[3].i = linux_wayland.logical_height;
    wayland_send(linux_wayland.surface, WL_SURFACE_DAMAGE, 0, 0, 0, damage);
    wayland_send_simple(linux_wayland.surface, WL_SURFACE_COMMIT, 0);
    if (old && old != linux_wayland.buffer) wayland_send_simple(old, WL_BUFFER_DESTROY, WAYLAND_MARSHAL_FLAG_DESTROY);
}

// The scale the surface should use: the compositor's preferred one, else the largest of the
// outputs it is on, else of all outputs, else 1.
static i32 linux_wayland_pick_scale(void) {
    if (linux_wayland.preferred_scale > 0) return linux_wayland.preferred_scale;
    i32 entered = 0, any = 0;
    for (i32 i = 0; i < WAYLAND_OUTPUT_MAX; i++) {
        if (!linux_wayland.outputs[i].proxy) continue;
        i32 scale = linux_wayland.outputs[i].scale;
        if (scale > any) any = scale;
        if (linux_wayland.outputs[i].entered && scale > entered) entered = scale;
    }
    return entered > 0 ? entered : any > 0 ? any : 1;
}

// Applies the scale and the logical size: the buffer scale request and RESIZED when either changed;
// once configured, a new buffer and a commit when the buffer size changed, or when `commit` asks for
// one (an acknowledged configure needs a commit).
static void linux_wayland_apply_size(b32 commit) {
    i32 scale = linux_wayland_pick_scale();
    if (scale != linux_wayland.scale && linux_wayland.surface) {
        linux_wayland.scale = scale;
        if (linux_wayland_lib.api.wl_proxy_get_version(linux_wayland.surface) >= 3) {
            wayland_argument args[1];
            args[0].i = scale;
            wayland_send(linux_wayland.surface, WL_SURFACE_SET_BUFFER_SCALE, 0, 0, 0, args);
        }
    }
    linux_input_resize(linux_wayland.logical_width * linux_wayland.scale, linux_wayland.logical_height * linux_wayland.scale, (f32)linux_wayland.scale);
    b32 new_size = linux_wayland.logical_width * linux_wayland.scale != linux_wayland.buffer_width ||
                   linux_wayland.logical_height * linux_wayland.scale != linux_wayland.buffer_height;
    // While the GPU presents into the surface (task 3-27: the Vulkan swapchain's buffers) only an
    // acknowledged configure needs a commit of ours; the next present brings the new size.
    if (linux_window.gpu_presents) {
        if (linux_wayland.configured && commit) wayland_send_simple(linux_wayland.surface, WL_SURFACE_COMMIT, 0);
        return;
    }
    if (linux_wayland.configured && (commit || new_size)) linux_wayland_attach_black();
}

// ---------------------------------------------------------------- listeners
// Each listener table lists a function for every event of its interface, in order. libwayland
// calls them with (user data, the object, the event's arguments).
static void wayland_registry_global(void* data, wayland_proxy* registry, u32 name, const char* interface, u32 version);
static void wayland_registry_global_remove(void* data, wayland_proxy* registry, u32 name);
static const wayland_listener_fn WAYLAND_REGISTRY_LISTENER[2] = {
    (wayland_listener_fn)wayland_registry_global, (wayland_listener_fn)wayland_registry_global_remove,
};

static void wayland_output_geometry(void* data, wayland_proxy* output, i32 x, i32 y, i32 width_mm, i32 height_mm, i32 subpixel, const char* make, const char* model, i32 transform) {
    (void)data; (void)output; (void)x; (void)y; (void)width_mm; (void)height_mm; (void)subpixel; (void)make; (void)model; (void)transform;
}
static void wayland_output_mode(void* data, wayland_proxy* output, u32 flags, i32 width, i32 height, i32 refresh) {
    (void)data; (void)output; (void)flags; (void)width; (void)height; (void)refresh;
}
static void wayland_output_done(void* data, wayland_proxy* output) {
    (void)data; (void)output;
    if (linux_wayland.surface) linux_wayland_apply_size(0);
}
static void wayland_output_scale(void* data, wayland_proxy* output, i32 factor) {
    (void)output;
    i32 slot = (i32)(i64)data;
    if (slot >= 0 && slot < WAYLAND_OUTPUT_MAX && factor >= 1) linux_wayland.outputs[slot].scale = factor;
}
static void wayland_output_text(void* data, wayland_proxy* output, const char* text) { (void)data; (void)output; (void)text; }
static const wayland_listener_fn WAYLAND_OUTPUT_LISTENER[6] = {
    (wayland_listener_fn)wayland_output_geometry, (wayland_listener_fn)wayland_output_mode, (wayland_listener_fn)wayland_output_done,
    (wayland_listener_fn)wayland_output_scale, (wayland_listener_fn)wayland_output_text, (wayland_listener_fn)wayland_output_text,
};

static void wayland_surface_enter(void* data, wayland_proxy* surface, wayland_proxy* output) {
    (void)data; (void)surface;
    for (i32 i = 0; i < WAYLAND_OUTPUT_MAX; i++) if (output && linux_wayland.outputs[i].proxy == output) linux_wayland.outputs[i].entered = 1;
    linux_wayland_apply_size(0);
}
static void wayland_surface_leave(void* data, wayland_proxy* surface, wayland_proxy* output) {
    (void)data; (void)surface;
    for (i32 i = 0; i < WAYLAND_OUTPUT_MAX; i++) if (output && linux_wayland.outputs[i].proxy == output) linux_wayland.outputs[i].entered = 0;
    linux_wayland_apply_size(0);
}
static void wayland_surface_preferred_scale(void* data, wayland_proxy* surface, i32 factor) {
    (void)data; (void)surface;
    if (factor >= 1) linux_wayland.preferred_scale = factor;
    linux_wayland_apply_size(0);
}
static void wayland_surface_preferred_transform(void* data, wayland_proxy* surface, u32 transform) { (void)data; (void)surface; (void)transform; }
static const wayland_listener_fn WAYLAND_SURFACE_LISTENER[4] = {
    (wayland_listener_fn)wayland_surface_enter, (wayland_listener_fn)wayland_surface_leave,
    (wayland_listener_fn)wayland_surface_preferred_scale, (wayland_listener_fn)wayland_surface_preferred_transform,
};

static void wayland_wm_base_ping(void* data, wayland_proxy* wm_base, u32 serial) {
    (void)data;
    wayland_argument args[1];
    args[0].u = serial;
    wayland_send(wm_base, XDG_WM_BASE_PONG, 0, 0, 0, args);
}
static const wayland_listener_fn WAYLAND_WM_BASE_LISTENER[1] = { (wayland_listener_fn)wayland_wm_base_ping };

// xdg_toplevel.configure: the size (0 = ours to choose) and the states, applied at the
// xdg_surface.configure that follows.
static void wayland_toplevel_configure(void* data, wayland_proxy* toplevel, i32 width, i32 height, wayland_array* states) {
    (void)data; (void)toplevel;
    linux_wayland.pending_width = width;
    linux_wayland.pending_height = height;
    linux_wayland.pending_fixed = 0;
    linux_wayland.pending_suspended = 0;
    const u32* state = (const u32*)states->data;
    for (u64 i = 0; i < states->size / 4; i++) {
        u32 s = state[i];
        if (s == WAYLAND_XDG_STATE_MAXIMIZED || s == WAYLAND_XDG_STATE_FULLSCREEN || (s >= WAYLAND_XDG_STATE_TILED_LEFT && s <= WAYLAND_XDG_STATE_TILED_BOTTOM))
            linux_wayland.pending_fixed = 1;
        if (state[i] == WAYLAND_XDG_STATE_SUSPENDED) linux_wayland.pending_suspended = 1;
    }
}
static void wayland_toplevel_close(void* data, wayland_proxy* toplevel) { (void)data; (void)toplevel; linux_push_simple(BMF_EVENT_CLOSE_REQUESTED); }
static void wayland_toplevel_bounds(void* data, wayland_proxy* toplevel, i32 width, i32 height) { (void)data; (void)toplevel; (void)width; (void)height; }
static void wayland_toplevel_capabilities(void* data, wayland_proxy* toplevel, wayland_array* capabilities) { (void)data; (void)toplevel; (void)capabilities; }
static const wayland_listener_fn WAYLAND_TOPLEVEL_LISTENER[4] = {
    (wayland_listener_fn)wayland_toplevel_configure, (wayland_listener_fn)wayland_toplevel_close,
    (wayland_listener_fn)wayland_toplevel_bounds, (wayland_listener_fn)wayland_toplevel_capabilities,
};

static void wayland_xdg_surface_configure(void* data, wayland_proxy* xdg_surface, u32 serial) {
    (void)data;
    wayland_argument args[1];
    args[0].u = serial;
    wayland_send(xdg_surface, XDG_SURFACE_ACK_CONFIGURE, 0, 0, 0, args);
    if (linux_wayland.pending_width > 0 && linux_wayland.pending_height > 0) {
        linux_wayland.logical_width = linux_wayland.pending_width;
        linux_wayland.logical_height = linux_wayland.pending_height;
        if (!linux_wayland.pending_fixed) {
            linux_wayland.windowed_width = linux_wayland.pending_width;
            linux_wayland.windowed_height = linux_wayland.pending_height;
        }
    } else {   // the compositor leaves the size to us: the windowed one
        linux_wayland.logical_width = linux_wayland.windowed_width;
        linux_wayland.logical_height = linux_wayland.windowed_height;
    }
    linux_input_suspend(linux_wayland.pending_suspended);
    linux_wayland.configured = 1;
    linux_wayland_apply_size(1);
    if (linux_wayland.hidden) wayland_send_simple(linux_wayland.surface, WL_SURFACE_COMMIT, 0);   // the ack still needs a commit
}
static const wayland_listener_fn WAYLAND_XDG_SURFACE_LISTENER[1] = { (wayland_listener_fn)wayland_xdg_surface_configure };

static void wayland_decoration_configure(void* data, wayland_proxy* decoration, u32 mode) { (void)data; (void)decoration; (void)mode; }
static const wayland_listener_fn WAYLAND_DECORATION_LISTENER[1] = { (wayland_listener_fn)wayland_decoration_configure };

// ---------------------------------------------------------------- cursor and capture (task B-21a)
// The arrow: rows of 'X' (black), '.' (white) and ' ' (transparent), the hot spot at (0, 0).
static const char* const WAYLAND_ARROW[] = {
    "X           ", "XX          ", "X.X         ", "X..X        ", "X...X       ", "X....X      ", "X.....X     ",
    "X......X    ", "X.......X   ", "X........X  ", "X.........X ", "X......XXXXX", "X...X..X    ", "X..XX..X    ",
    "X.X  X..X   ", "XX   X..X   ", "X     X..X  ", "      X..X  ", "       XX   ",
};
enum { WAYLAND_ARROW_WIDTH = 12, WAYLAND_ARROW_HEIGHT = (i32)(sizeof WAYLAND_ARROW / sizeof WAYLAND_ARROW[0]) };

// Makes the arrow's surface and ARGB8888 buffer once (a memfd we write through a shared mapping).
static void linux_wayland_make_arrow(void) {
    if (linux_wayland.cursor_surface || !linux_wayland.compositor || !linux_wayland.shm) return;
    i32 size = WAYLAND_ARROW_WIDTH * WAYLAND_ARROW_HEIGHT * 4;
    i64 fd = linux_syscall2(LINUX_SYS_memfd_create, (i64)"bmf-cursor", LINUX_MFD_CLOEXEC);
    if (fd < 0) return;
    if (linux_syscall2(LINUX_SYS_ftruncate, fd, size) < 0) { linux_syscall1(LINUX_SYS_close, fd); return; }
    i64 map = linux_syscall6(LINUX_SYS_mmap, 0, size, LINUX_PROT_READ | LINUX_PROT_WRITE, LINUX_MAP_SHARED, fd, 0);
    if (map < 0 && map > -4096) { linux_syscall1(LINUX_SYS_close, fd); return; }
    u32* pixels = (u32*)map;
    for (i32 y = 0; y < WAYLAND_ARROW_HEIGHT; y++)
        for (i32 x = 0; x < WAYLAND_ARROW_WIDTH; x++) {
            char c = WAYLAND_ARROW[y][x];
            pixels[y * WAYLAND_ARROW_WIDTH + x] = c == 'X' ? 0xFF000000u : c == '.' ? 0xFFFFFFFFu : 0u;   // premultiplied ARGB
        }
    linux_syscall2(LINUX_SYS_munmap, map, size);
    wayland_argument pool_args[3];
    pool_args[0].n = 0;
    pool_args[1].h = (i32)fd;
    pool_args[2].i = size;
    wayland_proxy* pool = wayland_send(linux_wayland.shm, WL_SHM_CREATE_POOL, &WL_SHM_POOL, 0, 0, pool_args);
    linux_syscall1(LINUX_SYS_close, fd);
    wayland_argument buffer_args[6];
    buffer_args[0].n = 0;
    buffer_args[1].i = 0;
    buffer_args[2].i = WAYLAND_ARROW_WIDTH;
    buffer_args[3].i = WAYLAND_ARROW_HEIGHT;
    buffer_args[4].i = WAYLAND_ARROW_WIDTH * 4;
    buffer_args[5].u = 0;   // WL_SHM_FORMAT_ARGB8888
    linux_wayland.cursor_buffer = wayland_send(pool, WL_SHM_POOL_CREATE_BUFFER, &WL_BUFFER, 0, 0, buffer_args);
    wayland_send_simple(pool, WL_SHM_POOL_DESTROY, WAYLAND_MARSHAL_FLAG_DESTROY);
    wayland_argument none[1];
    none[0].n = 0;
    linux_wayland.cursor_surface = wayland_send(linux_wayland.compositor, WL_COMPOSITOR_CREATE_SURFACE, &WL_SURFACE, 0, 0, none);
    wayland_argument attach[3];
    attach[0].o = linux_wayland.cursor_buffer;
    attach[1].i = 0;
    attach[2].i = 0;
    wayland_send(linux_wayland.cursor_surface, WL_SURFACE_ATTACH, 0, 0, 0, attach);
    wayland_argument damage[4];
    damage[0].i = 0;
    damage[1].i = 0;
    damage[2].i = WAYLAND_ARROW_WIDTH;
    damage[3].i = WAYLAND_ARROW_HEIGHT;
    wayland_send(linux_wayland.cursor_surface, WL_SURFACE_DAMAGE, 0, 0, 0, damage);
    wayland_send_simple(linux_wayland.cursor_surface, WL_SURFACE_COMMIT, 0);
}

// Sets the cursor for the pointer over our surface: none while captured or hidden, else the arrow.
static void linux_wayland_show_cursor(void) {
    if (!linux_wayland.pointer || !linux_wayland.pointer_inside) return;
    b32 hidden = linux_window.captured || linux_wayland.locked_pointer || linux_window.cursor_hidden;
    if (!hidden) linux_wayland_make_arrow();
    wayland_argument args[4];
    args[0].u = linux_wayland.pointer_serial;
    args[1].o = hidden ? 0 : linux_wayland.cursor_surface;
    args[2].i = 0;
    args[3].i = 0;
    wayland_send(linux_wayland.pointer, WL_POINTER_SET_CURSOR, 0, 0, 0, args);
    linux_wayland_lib.api.wl_display_flush(linux_wayland.display);
}

static void wayland_relative_motion(void* data, wayland_proxy* relative, u32 time_hi, u32 time_lo, i32 dx, i32 dy, i32 dx_unaccel, i32 dy_unaccel) {
    (void)data; (void)relative; (void)time_hi; (void)time_lo; (void)dx; (void)dy;
    if (!linux_window.focused) return;
    linux_window.raw_dx += (f64)dx_unaccel / 256.0;   // wl_fixed_t: 24.8
    linux_window.raw_dy += (f64)dy_unaccel / 256.0;
}
static const wayland_listener_fn WAYLAND_RELATIVE_POINTER_LISTENER[1] = { (wayland_listener_fn)wayland_relative_motion };

static void wayland_locked(void* data, wayland_proxy* locked) {
    (void)data;
    if (locked != linux_wayland.locked_pointer || linux_window.captured) return;
    linux_window.captured = 1;
    linux_wayland_show_cursor();
    linux_push_simple(BMF_EVENT_MOUSE_CAPTURED);
}
// The compositor ended the lock (a one-shot lock is dead now: destroyed here).
static void wayland_unlocked(void* data, wayland_proxy* locked) {
    (void)data;
    if (locked != linux_wayland.locked_pointer) return;
    wayland_destroy(&linux_wayland.locked_pointer, ZWP_LOCKED_POINTER_V1_DESTROY, 1);
    b32 was = linux_window.captured;
    linux_window.captured = 0;
    linux_wayland_show_cursor();
    if (was || linux_window.focused) linux_push_simple(BMF_EVENT_MOUSE_RELEASED);
}
static const wayland_listener_fn WAYLAND_LOCKED_POINTER_LISTENER[2] = { (wayland_listener_fn)wayland_locked, (wayland_listener_fn)wayland_unlocked };

static b32 linux_wayland_capture_pending(void) { return linux_wayland.locked_pointer != 0; }

// capture = 1 (focused, not captured: linux_window.c checks): a one-shot lock on our surface; the
// answer comes as `locked` (MOUSE_CAPTURED) or `unlocked`; without the protocol (or a pointer) it is
// refused at once. capture = 0: the lock goes, no event (the caller sends it when it is one).
static void linux_wayland_capture(b32 capture) {
    if (!capture) {
        wayland_destroy(&linux_wayland.locked_pointer, ZWP_LOCKED_POINTER_V1_DESTROY, 1);
        linux_window.captured = 0;
        linux_wayland_show_cursor();
        return;
    }
    if (linux_wayland.locked_pointer) return;   // asked already: the answer is on its way
    if (!linux_wayland.constraints || !linux_wayland.pointer) {
        linux_push_simple(BMF_EVENT_MOUSE_RELEASED);
        return;
    }
    wayland_argument args[5];
    args[0].n = 0;
    args[1].o = linux_wayland.surface;
    args[2].o = linux_wayland.pointer;
    args[3].o = 0;   // the whole surface
    args[4].u = WAYLAND_POINTER_CONSTRAINT_LIFETIME_ONESHOT;
    linux_wayland.locked_pointer = wayland_send(linux_wayland.constraints, ZWP_POINTER_CONSTRAINTS_V1_LOCK_POINTER, &ZWP_LOCKED_POINTER_V1, 0, 0, args);
    linux_wayland_lib.api.wl_proxy_add_listener(linux_wayland.locked_pointer, (wayland_listener_fn*)WAYLAND_LOCKED_POINTER_LISTENER, 0);
    linux_wayland_lib.api.wl_display_flush(linux_wayland.display);
}

// Pointer: surface coordinates (24.8 fixed point) times the buffer scale.
static void wayland_pointer_enter(void* data, wayland_proxy* pointer, u32 serial, wayland_proxy* surface, i32 x, i32 y) {
    (void)data; (void)pointer;
    if (surface != linux_wayland.surface) return;
    linux_wayland.pointer_serial = serial;
    linux_wayland.pointer_inside = 1;
    linux_wayland_show_cursor();   // the cursor image is ours to set at every enter
    linux_input_mouse_move((f32)x / 256.0f * (f32)linux_wayland.scale, (f32)y / 256.0f * (f32)linux_wayland.scale);
}
static void wayland_pointer_leave(void* data, wayland_proxy* pointer, u32 serial, wayland_proxy* surface) {
    (void)data; (void)pointer; (void)serial;
    if (surface != linux_wayland.surface) return;
    linux_wayland.pointer_inside = 0;
    linux_push_simple(BMF_EVENT_MOUSE_LEAVE);   // task B-07
}
static void wayland_pointer_motion(void* data, wayland_proxy* pointer, u32 time, i32 x, i32 y) {
    (void)data; (void)pointer; (void)time;
    linux_input_mouse_move((f32)x / 256.0f * (f32)linux_wayland.scale, (f32)y / 256.0f * (f32)linux_wayland.scale);
}
static void wayland_pointer_button(void* data, wayland_proxy* pointer, u32 serial, u32 time, u32 button, u32 state) {
    (void)data; (void)pointer; (void)serial; (void)time;
    bmf_mouse_button mapped = BMF_MOUSE_BUTTON_COUNT;
    if (button == WAYLAND_BTN_LEFT) mapped = BMF_MOUSE_BUTTON_LEFT;
    else if (button == WAYLAND_BTN_RIGHT) mapped = BMF_MOUSE_BUTTON_RIGHT;
    else if (button == WAYLAND_BTN_MIDDLE) mapped = BMF_MOUSE_BUTTON_MIDDLE;
    else if (button == WAYLAND_BTN_SIDE) mapped = BMF_MOUSE_BUTTON_X1;
    else if (button == WAYLAND_BTN_EXTRA) mapped = BMF_MOUSE_BUTTON_X2;
    if (mapped != BMF_MOUSE_BUTTON_COUNT) linux_input_mouse_button(mapped, state == 1);
}
static void wayland_pointer_axis(void* data, wayland_proxy* pointer, u32 time, u32 axis, i32 value) {
    (void)data; (void)pointer; (void)time;
    if (axis < 2) linux_wayland.wheel_value[axis] += (f32)value / 256.0f;
}
// The end of a pointer event group: one wheel event, in notches (+y away from the user; Wayland's
// vertical axis is positive towards the user). Discrete steps when the compositor sent them,
// else the axis value in units of 10 (libinput's value for one wheel notch).
static void wayland_pointer_frame(void* data, wayland_proxy* pointer) {
    (void)data; (void)pointer;
    f32 notches[2];
    for (i32 axis = 0; axis < 2; axis++)
        notches[axis] = linux_wayland.wheel_discrete[axis] ? (f32)linux_wayland.wheel_steps[axis] : linux_wayland.wheel_value[axis] / 10.0f;
    if (notches[0] != 0.0f || notches[1] != 0.0f) linux_input_wheel(notches[1], -notches[0]);
    bmf_memset(linux_wayland.wheel_value, 0, sizeof linux_wayland.wheel_value);
    bmf_memset(linux_wayland.wheel_steps, 0, sizeof linux_wayland.wheel_steps);
    bmf_memset(linux_wayland.wheel_discrete, 0, sizeof linux_wayland.wheel_discrete);
}
static void wayland_pointer_axis_source(void* data, wayland_proxy* pointer, u32 source) { (void)data; (void)pointer; (void)source; }
static void wayland_pointer_axis_stop(void* data, wayland_proxy* pointer, u32 time, u32 axis) { (void)data; (void)pointer; (void)time; (void)axis; }
static void wayland_pointer_axis_discrete(void* data, wayland_proxy* pointer, u32 axis, i32 discrete) {
    (void)data; (void)pointer;
    if (axis >= 2) return;
    linux_wayland.wheel_steps[axis] += discrete;
    linux_wayland.wheel_discrete[axis] = 1;
}
static void wayland_pointer_axis_two(void* data, wayland_proxy* pointer, u32 a, u32 b) { (void)data; (void)pointer; (void)a; (void)b; }
static const wayland_listener_fn WAYLAND_POINTER_LISTENER[11] = {
    (wayland_listener_fn)wayland_pointer_enter, (wayland_listener_fn)wayland_pointer_leave, (wayland_listener_fn)wayland_pointer_motion,
    (wayland_listener_fn)wayland_pointer_button, (wayland_listener_fn)wayland_pointer_axis, (wayland_listener_fn)wayland_pointer_frame,
    (wayland_listener_fn)wayland_pointer_axis_source, (wayland_listener_fn)wayland_pointer_axis_stop,
    (wayland_listener_fn)wayland_pointer_axis_discrete, (wayland_listener_fn)wayland_pointer_axis_two, (wayland_listener_fn)wayland_pointer_axis_two,
};

// Keyboard: the keymap arrives as a file descriptor (xkb text, NUL-terminated, `size` bytes).
static void wayland_keyboard_keymap(void* data, wayland_proxy* keyboard, u32 format, i32 fd, u32 size) {
    (void)data; (void)keyboard;
    if (format == WAYLAND_KEYMAP_FORMAT_XKB_V1 && linux_wayland_lib.xkb_complete && size > 0) {
        i64 map = linux_syscall6(LINUX_SYS_mmap, 0, size, LINUX_PROT_READ, LINUX_MAP_PRIVATE, fd, 0);
        if (map > 0 || map < -4095) {
            if (!linux_wayland_lib.xkb_context) linux_wayland_lib.xkb_context = linux_wayland_lib.api.xkb_context_new(0);
            wayland_xkb_keymap* keymap = linux_wayland_lib.xkb_context
                ? linux_wayland_lib.api.xkb_keymap_new_from_string(linux_wayland_lib.xkb_context, (const char*)map, WAYLAND_XKB_KEYMAP_FORMAT_TEXT_V1, 0) : 0;
            linux_syscall2(LINUX_SYS_munmap, map, size);
            if (keymap) {
                wayland_xkb_state* state = linux_wayland_lib.api.xkb_state_new(keymap);
                if (state) {
                    if (linux_wayland.xkb_state) linux_wayland_lib.api.xkb_state_unref(linux_wayland.xkb_state);
                    if (linux_wayland.keymap) linux_wayland_lib.api.xkb_keymap_unref(linux_wayland.keymap);
                    linux_wayland.keymap = keymap;
                    linux_wayland.xkb_state = state;
                } else {
                    linux_wayland_lib.api.xkb_keymap_unref(keymap);
                }
            }
        }
    }
    linux_syscall1(LINUX_SYS_close, fd);
}
static void wayland_keyboard_enter(void* data, wayland_proxy* keyboard, u32 serial, wayland_proxy* surface, wayland_array* keys) {
    (void)data; (void)keyboard; (void)serial; (void)keys;
    if (surface == linux_wayland.surface) linux_input_focus(1);
}
static void wayland_keyboard_leave(void* data, wayland_proxy* keyboard, u32 serial, wayland_proxy* surface) {
    (void)data; (void)keyboard; (void)serial; (void)surface;
    linux_wayland.repeat_key = 0;
    linux_input_focus(0);
}
// Text of an evdev key from the keymap (xkb keycodes are evdev codes + 8).
static void wayland_key_text(u32 key) {
    if (!linux_wayland.xkb_state) return;
    u32 codepoint = linux_wayland_lib.api.xkb_state_key_get_utf32(linux_wayland.xkb_state, key + 8);
    if (codepoint < 0x20 || codepoint == 0x7F || codepoint > 0x10FFFF) return;
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = BMF_EVENT_TEXT;
    event.text.codepoint = codepoint;
    platform_event_push(&event);
}
static void wayland_keyboard_key(void* data, wayland_proxy* keyboard, u32 serial, u32 time, u32 key, u32 state) {
    (void)data; (void)keyboard; (void)serial; (void)time;
    b32 down = state != 0;   // 1 pressed (2 repeated, wl_keyboard v10: not bound)
    linux_input_key(bmf_linux_key_from_evdev(key), down);
    if (down) {
        wayland_key_text(key);
        b32 repeats = linux_wayland.keymap && linux_wayland_lib.api.xkb_keymap_key_repeats(linux_wayland.keymap, key + 8);
        if (repeats && linux_wayland.repeat_rate > 0) {
            linux_wayland.repeat_key = key;
            linux_wayland.repeat_next_ns = bmf_platform_time_ns() + (i64)linux_wayland.repeat_delay_ms * 1000000;
        }
    } else if (key == linux_wayland.repeat_key) {
        linux_wayland.repeat_key = 0;
    }
}
static void wayland_keyboard_modifiers(void* data, wayland_proxy* keyboard, u32 serial, u32 depressed, u32 latched, u32 locked, u32 group) {
    (void)data; (void)keyboard; (void)serial;
    if (linux_wayland.xkb_state) linux_wayland_lib.api.xkb_state_update_mask(linux_wayland.xkb_state, depressed, latched, locked, 0, 0, group);
}
static void wayland_keyboard_repeat_info(void* data, wayland_proxy* keyboard, i32 rate, i32 delay) {
    (void)data; (void)keyboard;
    linux_wayland.repeat_rate = rate > 0 ? rate : 0;
    linux_wayland.repeat_delay_ms = delay > 0 ? delay : 0;
    if (rate <= 0) linux_wayland.repeat_key = 0;
}
static const wayland_listener_fn WAYLAND_KEYBOARD_LISTENER[6] = {
    (wayland_listener_fn)wayland_keyboard_keymap, (wayland_listener_fn)wayland_keyboard_enter, (wayland_listener_fn)wayland_keyboard_leave,
    (wayland_listener_fn)wayland_keyboard_key, (wayland_listener_fn)wayland_keyboard_modifiers, (wayland_listener_fn)wayland_keyboard_repeat_info,
};

// Touch: surface coordinates times the buffer scale, by contact id.
static void wayland_touch_down(void* data, wayland_proxy* touch, u32 serial, u32 time, wayland_proxy* surface, i32 id, i32 x, i32 y) {
    (void)data; (void)touch; (void)serial; (void)time;
    if (surface != linux_wayland.surface) return;
    linux_input_touch(BMF_EVENT_POINTER_DOWN, (u32)id, (f32)x / 256.0f * (f32)linux_wayland.scale, (f32)y / 256.0f * (f32)linux_wayland.scale);
}
static void wayland_touch_up(void* data, wayland_proxy* touch, u32 serial, u32 time, i32 id) {
    (void)data; (void)touch; (void)serial; (void)time;
    linux_input_touch_end((u32)id);
}
static void wayland_touch_motion(void* data, wayland_proxy* touch, u32 time, i32 id, i32 x, i32 y) {
    (void)data; (void)touch; (void)time;
    linux_input_touch(BMF_EVENT_POINTER_MOVE, (u32)id, (f32)x / 256.0f * (f32)linux_wayland.scale, (f32)y / 256.0f * (f32)linux_wayland.scale);
}
static void wayland_touch_frame(void* data, wayland_proxy* touch) { (void)data; (void)touch; }
static void wayland_touch_cancel(void* data, wayland_proxy* touch) {
    (void)data; (void)touch;
    for (i32 s = 0; s < BMF_POINTER_MAX; s++) if (linux_window.touches[s].active) linux_input_touch_end(linux_window.touches[s].id);
}
static void wayland_touch_shape(void* data, wayland_proxy* touch, i32 id, i32 major, i32 minor) { (void)data; (void)touch; (void)id; (void)major; (void)minor; }
static void wayland_touch_orientation(void* data, wayland_proxy* touch, i32 id, i32 orientation) { (void)data; (void)touch; (void)id; (void)orientation; }
static const wayland_listener_fn WAYLAND_TOUCH_LISTENER[7] = {
    (wayland_listener_fn)wayland_touch_down, (wayland_listener_fn)wayland_touch_up, (wayland_listener_fn)wayland_touch_motion,
    (wayland_listener_fn)wayland_touch_frame, (wayland_listener_fn)wayland_touch_cancel, (wayland_listener_fn)wayland_touch_shape,
    (wayland_listener_fn)wayland_touch_orientation,
};

static void wayland_release_device(wayland_proxy** device, u32 release_opcode) {
    if (!*device) return;
    wayland_destroy(device, release_opcode, linux_wayland_lib.api.wl_proxy_get_version(*device) >= 3);
}

// wl_seat.capabilities: devices appear and disappear.
static void wayland_seat_capabilities(void* data, wayland_proxy* seat, u32 capabilities) {
    (void)data;
    wayland_argument none[1];
    none[0].n = 0;
    if ((capabilities & WAYLAND_SEAT_POINTER) && !linux_wayland.pointer) {
        linux_wayland.pointer = wayland_send(seat, WL_SEAT_GET_POINTER, &WL_POINTER, 0, 0, none);
        linux_wayland_lib.api.wl_proxy_add_listener(linux_wayland.pointer, (wayland_listener_fn*)WAYLAND_POINTER_LISTENER, 0);
        if (linux_wayland.relative_manager) {   // relative motion of this pointer (task B-21a)
            wayland_argument args[2];
            args[0].n = 0;
            args[1].o = linux_wayland.pointer;
            linux_wayland.relative_pointer = wayland_send(linux_wayland.relative_manager, ZWP_RELATIVE_POINTER_MANAGER_V1_GET_RELATIVE_POINTER, &ZWP_RELATIVE_POINTER_V1, 0, 0, args);
            linux_wayland_lib.api.wl_proxy_add_listener(linux_wayland.relative_pointer, (wayland_listener_fn*)WAYLAND_RELATIVE_POINTER_LISTENER, 0);
        }
    } else if (!(capabilities & WAYLAND_SEAT_POINTER)) {
        wayland_destroy(&linux_wayland.locked_pointer, ZWP_LOCKED_POINTER_V1_DESTROY, 1);
        wayland_destroy(&linux_wayland.relative_pointer, ZWP_RELATIVE_POINTER_V1_DESTROY, 1);
        wayland_release_device(&linux_wayland.pointer, WL_POINTER_RELEASE);
    }
    if ((capabilities & WAYLAND_SEAT_KEYBOARD) && !linux_wayland.keyboard) {
        linux_wayland.keyboard = wayland_send(seat, WL_SEAT_GET_KEYBOARD, &WL_KEYBOARD, 0, 0, none);
        linux_wayland_lib.api.wl_proxy_add_listener(linux_wayland.keyboard, (wayland_listener_fn*)WAYLAND_KEYBOARD_LISTENER, 0);
    } else if (!(capabilities & WAYLAND_SEAT_KEYBOARD)) {
        wayland_release_device(&linux_wayland.keyboard, WL_KEYBOARD_RELEASE);
    }
    if ((capabilities & WAYLAND_SEAT_TOUCH) && !linux_wayland.touch) {
        linux_wayland.touch = wayland_send(seat, WL_SEAT_GET_TOUCH, &WL_TOUCH, 0, 0, none);
        linux_wayland_lib.api.wl_proxy_add_listener(linux_wayland.touch, (wayland_listener_fn*)WAYLAND_TOUCH_LISTENER, 0);
    } else if (!(capabilities & WAYLAND_SEAT_TOUCH)) {
        wayland_release_device(&linux_wayland.touch, WL_TOUCH_RELEASE);
    }
}
static void wayland_seat_name(void* data, wayland_proxy* seat, const char* name) { (void)data; (void)seat; (void)name; }
static const wayland_listener_fn WAYLAND_SEAT_LISTENER[2] = { (wayland_listener_fn)wayland_seat_capabilities, (wayland_listener_fn)wayland_seat_name };

static u32 wayland_min(u32 a, u32 b) { return a < b ? a : b; }

static wayland_proxy* wayland_bind(wayland_proxy* registry, u32 name, const wayland_interface* interface, u32 version) {
    wayland_argument args[4];
    args[0].u = name;
    args[1].s = interface->name;
    args[2].u = version;
    args[3].n = 0;
    return wayland_send(registry, WL_REGISTRY_BIND, interface, version, 0, args);
}

static void wayland_registry_global(void* data, wayland_proxy* registry, u32 name, const char* interface, u32 version) {
    (void)data;
    if (bmf_cstr_eq(interface, "wl_compositor") && !linux_wayland.compositor) {
        linux_wayland.compositor = wayland_bind(registry, name, &WL_COMPOSITOR, wayland_min(version, 6));
    } else if (bmf_cstr_eq(interface, "wl_shm") && !linux_wayland.shm) {
        linux_wayland.shm = wayland_bind(registry, name, &WL_SHM, 1);
    } else if (bmf_cstr_eq(interface, "wl_seat") && !linux_wayland.seat) {
        linux_wayland.seat = wayland_bind(registry, name, &WL_SEAT, wayland_min(version, 5));
        linux_wayland_lib.api.wl_proxy_add_listener(linux_wayland.seat, (wayland_listener_fn*)WAYLAND_SEAT_LISTENER, 0);
    } else if (bmf_cstr_eq(interface, "xdg_wm_base") && !linux_wayland.wm_base) {
        linux_wayland.wm_base = wayland_bind(registry, name, &XDG_WM_BASE, wayland_min(version, 6));
        linux_wayland_lib.api.wl_proxy_add_listener(linux_wayland.wm_base, (wayland_listener_fn*)WAYLAND_WM_BASE_LISTENER, 0);
    } else if (bmf_cstr_eq(interface, "zxdg_decoration_manager_v1") && !linux_wayland.decoration_manager) {
        linux_wayland.decoration_manager = wayland_bind(registry, name, &ZXDG_DECORATION_MANAGER_V1, 1);
    } else if (bmf_cstr_eq(interface, "zwp_relative_pointer_manager_v1") && !linux_wayland.relative_manager) {
        linux_wayland.relative_manager = wayland_bind(registry, name, &ZWP_RELATIVE_POINTER_MANAGER_V1, 1);
    } else if (bmf_cstr_eq(interface, "zwp_pointer_constraints_v1") && !linux_wayland.constraints) {
        linux_wayland.constraints = wayland_bind(registry, name, &ZWP_POINTER_CONSTRAINTS_V1, 1);
    } else if (bmf_cstr_eq(interface, "wl_output")) {
        for (i32 i = 0; i < WAYLAND_OUTPUT_MAX; i++) {
            if (linux_wayland.outputs[i].proxy) continue;
            linux_wayland.outputs[i].proxy = wayland_bind(registry, name, &WL_OUTPUT, wayland_min(version, 4));
            linux_wayland.outputs[i].name = name;
            linux_wayland.outputs[i].scale = 1;
            linux_wayland.outputs[i].entered = 0;
            linux_wayland_lib.api.wl_proxy_add_listener(linux_wayland.outputs[i].proxy, (wayland_listener_fn*)WAYLAND_OUTPUT_LISTENER, (void*)(i64)i);
            break;
        }
    }
}

static void wayland_registry_global_remove(void* data, wayland_proxy* registry, u32 name) {
    (void)data; (void)registry;
    for (i32 i = 0; i < WAYLAND_OUTPUT_MAX; i++) {
        if (!linux_wayland.outputs[i].proxy || linux_wayland.outputs[i].name != name) continue;
        wayland_release_device(&linux_wayland.outputs[i].proxy, WL_OUTPUT_RELEASE);
        linux_wayland.outputs[i].entered = 0;
        if (linux_wayland.surface) linux_wayland_apply_size(0);
    }
}

// ---------------------------------------------------------------- window
static void linux_wayland_close(void) {
    if (!linux_wayland.display) return;
    if (!linux_wayland.error) {
        wayland_destroy(&linux_wayland.decoration, ZXDG_TOPLEVEL_DECORATION_V1_DESTROY, 1);
        wayland_destroy(&linux_wayland.toplevel, XDG_TOPLEVEL_DESTROY, 1);
        wayland_destroy(&linux_wayland.xdg_surface, XDG_SURFACE_DESTROY, 1);
        wayland_destroy(&linux_wayland.surface, WL_SURFACE_DESTROY, 1);
        wayland_destroy(&linux_wayland.buffer, WL_BUFFER_DESTROY, 1);
        wayland_destroy(&linux_wayland.locked_pointer, ZWP_LOCKED_POINTER_V1_DESTROY, 1);
        wayland_destroy(&linux_wayland.relative_pointer, ZWP_RELATIVE_POINTER_V1_DESTROY, 1);
        wayland_destroy(&linux_wayland.cursor_surface, WL_SURFACE_DESTROY, 1);
        wayland_destroy(&linux_wayland.cursor_buffer, WL_BUFFER_DESTROY, 1);
        wayland_release_device(&linux_wayland.pointer, WL_POINTER_RELEASE);
        wayland_release_device(&linux_wayland.keyboard, WL_KEYBOARD_RELEASE);
        wayland_release_device(&linux_wayland.touch, WL_TOUCH_RELEASE);
        for (i32 i = 0; i < WAYLAND_OUTPUT_MAX; i++) wayland_release_device(&linux_wayland.outputs[i].proxy, WL_OUTPUT_RELEASE);
        if (linux_wayland.seat) wayland_destroy(&linux_wayland.seat, WL_SEAT_RELEASE, linux_wayland_lib.api.wl_proxy_get_version(linux_wayland.seat) >= 5);
        wayland_destroy(&linux_wayland.decoration_manager, ZXDG_DECORATION_MANAGER_V1_DESTROY, 1);
        wayland_destroy(&linux_wayland.constraints, ZWP_POINTER_CONSTRAINTS_V1_DESTROY, 1);
        wayland_destroy(&linux_wayland.relative_manager, ZWP_RELATIVE_POINTER_MANAGER_V1_DESTROY, 1);
        wayland_destroy(&linux_wayland.wm_base, XDG_WM_BASE_DESTROY, 1);
        wayland_destroy(&linux_wayland.shm, 0, 0);
        wayland_destroy(&linux_wayland.compositor, 0, 0);
        wayland_destroy(&linux_wayland.registry, 0, 0);
        // Tests wait for the compositor to answer the destroys (an error would be here now); a run
        // only sends them (the round trip took up to 0.2 s under WSLg at quit).
        if (linux_wayland_lib.keep_running_on_error) {
            linux_wayland_lib.api.wl_display_roundtrip(linux_wayland.display);
            linux_wayland_check_error(0);
        } else {
            linux_wayland_lib.api.wl_display_flush(linux_wayland.display);
        }
    }
    linux_wayland_lib.api.wl_display_disconnect(linux_wayland.display);
    if (linux_wayland.xkb_state) linux_wayland_lib.api.xkb_state_unref(linux_wayland.xkb_state);
    if (linux_wayland.keymap) linux_wayland_lib.api.xkb_keymap_unref(linux_wayland.keymap);
    linux_wayland_lib.last_close_error = linux_wayland.error;
    linux_wayland_lib.last_protocol_error_code = linux_wayland.protocol_error_code;
    linux_wayland_lib.last_protocol_error_id = linux_wayland.protocol_error_id;
    linux_wayland_lib.last_protocol_error_interface = linux_wayland.protocol_error_interface;
    bmf_memset(&linux_wayland, 0, sizeof linux_wayland);   // the libraries and the xkb context stay (linux_wayland_lib)
}

static b32 linux_wayland_open(const bmf_window_desc* desc) {
    if (!linux_wayland_load()) {
        linux_window_fail(linux_wayland_lib.lib_wayland ? "libwayland-client.so.0 lacks a function the window needs (1.20 or newer)"
                                                    : "libwayland-client.so.0 could not be loaded (no Wayland client library)");
        return 0;
    }
    wayland_display* display = linux_wayland_lib.api.wl_display_connect(0);
    if (!display) {
        linux_window_fail("no Wayland display: wl_display_connect failed (WAYLAND_DISPLAY unset or no compositor)");
        return 0;
    }
    linux_wayland.display = display;
    linux_wayland.error = 0;
    wayland_argument none[1];
    none[0].n = 0;
    linux_wayland.registry = wayland_send((wayland_proxy*)display, WAYLAND_DISPLAY_GET_REGISTRY, &WL_REGISTRY, 0, 0, none);
    linux_wayland_lib.api.wl_proxy_add_listener(linux_wayland.registry, (wayland_listener_fn*)WAYLAND_REGISTRY_LISTENER, 0);
    linux_wayland_lib.api.wl_display_roundtrip(display);   // the globals (bound in the listener)
    linux_wayland_lib.api.wl_display_roundtrip(display);   // their first events: seat capabilities, output scales
    if (!linux_wayland.compositor || !linux_wayland.wm_base || !linux_wayland.shm) {
        linux_window_fail(!linux_wayland.wm_base ? "the Wayland compositor has no xdg_wm_base (xdg-shell)" : "the Wayland compositor lacks wl_compositor or wl_shm");
        linux_wayland_close();
        return 0;
    }

    linux_wayland.hidden = desc->hidden;
    linux_wayland.logical_width = linux_wayland.windowed_width = desc->width;
    linux_wayland.logical_height = linux_wayland.windowed_height = desc->height;
    linux_wayland.scale = 1;
    linux_wayland.surface = wayland_send(linux_wayland.compositor, WL_COMPOSITOR_CREATE_SURFACE, &WL_SURFACE, 0, 0, none);
    linux_wayland_lib.api.wl_proxy_add_listener(linux_wayland.surface, (wayland_listener_fn*)WAYLAND_SURFACE_LISTENER, 0);
    wayland_argument xdg_args[2];
    xdg_args[0].n = 0;
    xdg_args[1].o = linux_wayland.surface;
    linux_wayland.xdg_surface = wayland_send(linux_wayland.wm_base, XDG_WM_BASE_GET_XDG_SURFACE, &XDG_SURFACE, 0, 0, xdg_args);
    linux_wayland_lib.api.wl_proxy_add_listener(linux_wayland.xdg_surface, (wayland_listener_fn*)WAYLAND_XDG_SURFACE_LISTENER, 0);
    linux_wayland.toplevel = wayland_send(linux_wayland.xdg_surface, XDG_SURFACE_GET_TOPLEVEL, &XDG_TOPLEVEL, 0, 0, none);
    linux_wayland_lib.api.wl_proxy_add_listener(linux_wayland.toplevel, (wayland_listener_fn*)WAYLAND_TOPLEVEL_LISTENER, 0);
    wayland_argument text[1];
    text[0].s = desc->title ? desc->title : "bmf";
    wayland_send(linux_wayland.toplevel, XDG_TOPLEVEL_SET_TITLE, 0, 0, 0, text);
    text[0].s = "bmf";
    wayland_send(linux_wayland.toplevel, XDG_TOPLEVEL_SET_APP_ID, 0, 0, 0, text);
    if (linux_wayland.decoration_manager) {
        wayland_argument decoration_args[2];
        decoration_args[0].n = 0;
        decoration_args[1].o = linux_wayland.toplevel;
        linux_wayland.decoration = wayland_send(linux_wayland.decoration_manager, ZXDG_DECORATION_MANAGER_V1_GET_TOPLEVEL_DECORATION,
                                                &ZXDG_TOPLEVEL_DECORATION_V1, 0, 0, decoration_args);
        linux_wayland_lib.api.wl_proxy_add_listener(linux_wayland.decoration, (wayland_listener_fn*)WAYLAND_DECORATION_LISTENER, 0);
        wayland_argument mode[1];
        mode[0].u = WAYLAND_DECORATION_SERVER_SIDE;
        wayland_send(linux_wayland.decoration, ZXDG_TOPLEVEL_DECORATION_V1_SET_MODE, 0, 0, 0, mode);
    }
    // The initial scale guess (the largest output's) so the first size is right on HiDPI screens.
    linux_wayland.scale = 0;
    linux_wayland_apply_size(0);
    wayland_send_simple(linux_wayland.surface, WL_SURFACE_COMMIT, 0);   // no buffer yet: asks for the first configure

    linux_window.native.kind = BMF_LINUX_WINDOW_KIND_WAYLAND;
    linux_window.native.display = display;
    linux_window.native.wayland_surface = linux_wayland.surface;
    // The first configure (answered in the listener: ack, then the black buffer and a commit), then
    // one more round trip so the compositor has mapped the surface when this returns.
    i64 deadline = bmf_platform_time_ns() + 1000000000ll;
    while (!linux_wayland.configured && bmf_platform_time_ns() < deadline && linux_wayland_lib.api.wl_display_roundtrip(display) >= 0) {}
    linux_wayland_lib.api.wl_display_roundtrip(display);
    linux_wayland_check_error(0);
    if (linux_wayland.error) {
        char why[192];
        linux_wayland_error_text(why, (i32)sizeof why);
        bmf_fmt_buf(linux_window.failure, (i32)sizeof linux_window.failure, "while the window opened: %s", why);
        linux_wayland_close();
        return 0;
    }
    return 1;
}

static void linux_wayland_set_fullscreen(b32 fullscreen) {
    if (fullscreen) {
        wayland_argument output[1];
        output[0].o = 0;   // the compositor picks the output
        wayland_send(linux_wayland.toplevel, XDG_TOPLEVEL_SET_FULLSCREEN, 0, 0, 0, output);
    } else {
        wayland_send_simple(linux_wayland.toplevel, XDG_TOPLEVEL_UNSET_FULLSCREEN, 0);
    }
    linux_wayland_lib.api.wl_display_flush(linux_wayland.display);
}

// Client-side key repeat (Wayland has none in the server): the held key repeats from
// repeat_info's delay at its rate, at most 4 repeats per poll.
static void linux_wayland_repeat(void) {
    if (!linux_wayland.repeat_key || linux_wayland.repeat_rate <= 0) return;
    i64 now = bmf_platform_time_ns();
    i64 period = 1000000000ll / linux_wayland.repeat_rate;
    for (i32 n = 0; n < 4 && now >= linux_wayland.repeat_next_ns; n++) {
        linux_input_key(bmf_linux_key_from_evdev(linux_wayland.repeat_key), 1);
        wayland_key_text(linux_wayland.repeat_key);
        linux_wayland.repeat_next_ns += period;
    }
    if (now >= linux_wayland.repeat_next_ns) linux_wayland.repeat_next_ns = now + period;   // far behind: no burst
}

// Reads what the socket holds without blocking, then runs the listeners.
static void linux_wayland_poll(void) {
    wayland_display* display = linux_wayland.display;
    if (linux_wayland.error) return;
    while (linux_wayland_lib.api.wl_display_prepare_read(display) != 0) linux_wayland_lib.api.wl_display_dispatch_pending(display);
    linux_wayland_lib.api.wl_display_flush(display);
    linux_pollfd pfd = { linux_wayland_lib.api.wl_display_get_fd(display), LINUX_POLLIN, 0 };
    linux_timespec zero = { 0, 0 };
    if (linux_syscall5(LINUX_SYS_ppoll, (i64)&pfd, 1, (i64)&zero, 0, 8) > 0) linux_wayland_lib.api.wl_display_read_events(display);
    else linux_wayland_lib.api.wl_display_cancel_read(display);
    linux_wayland_lib.api.wl_display_dispatch_pending(display);
    linux_wayland_check_error(1);
    linux_wayland_repeat();
}
