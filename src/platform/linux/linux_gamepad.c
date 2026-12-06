// linux_gamepad.c: the gamepads of platform.h on Linux through evdev (task 3-26). Raw system calls
// only (D-03 as amended by A-16): no libevdev, no libudev, no SDL mapping database.
//
// Devices: /dev/input/event* opened read-only and non-blocking. A device is a gamepad when its
// EVIOCGBIT bits have BTN_SOUTH (BTN_GAMEPAD) and the axes ABS_X and ABS_Y (this leaves out
// keyboards, mice, touchpads and a pad's separate motion-sensor and touchpad devices).
// Mapping (the kernel's Documentation/input/gamepad.rst, positional like XInput's Xbox names):
//   BTN_SOUTH A, BTN_EAST B, BTN_NORTH Y (top), BTN_WEST X (left); xpad and Microsoft devices
//   report the Xbox labels instead (BTN_X = BTN_NORTH for the left button), so for them BTN_NORTH
//   is X and BTN_WEST Y (docs/decisions.md 2026-12-05);
//   BTN_TL/TR shoulders, BTN_SELECT back, BTN_START start, BTN_THUMBL/R stick buttons;
//   the D-pad from ABS_HAT0X/HAT0Y (sign: -1 left/up) and from BTN_DPAD_* buttons;
//   the left stick ABS_X/ABS_Y; the right stick ABS_RX/ABS_RY, else ABS_Z/ABS_RZ (generic HID
//   pads); the triggers ABS_Z/ABS_RZ when the right stick is on RX/RY, else ABS_BRAKE/ABS_GAS,
//   else the digital BTN_TL2/BTN_TR2 (1.0 when held).
// Values: every axis is scaled from its EVIOCGABS [minimum, maximum] to XInput's raw ranges
// (sticks -32768..32767 with +y up: evdev's y grows down; triggers 0..255) in integers, then
// XInput's own rules as win32_window.c: the radial dead zones 7849 and 8689 rescaled to [0, 1],
// the trigger threshold 30. So a pad gives bmf_input the values win64 would for the same position.
// State is taken per SYN_REPORT frame (evdev's atomic unit); after SYN_DROPPED the frame's events
// are skipped and the whole state is read again with EVIOCGKEY/EVIOCGABS.
// Hot plug: an inotify watch on /dev/input (IN_CREATE, IN_ATTRIB: udev grants access after the
// node appears, IN_MOVED_TO) marks a rescan due; a rescan runs at most once a second (XInput's
// probe rule in win32_window.c); without the watch (no /dev/input, as in WSL) one runs every
// second. A read giving ENODEV (or end of file) is an unplug. Pads take the first free slot
// 0..3 in event-number order. Read only while a window is open (platform.h), so headless and
// agent runs never see a real pad.

enum {
    LINUX_EV_SYN = 0x00, LINUX_EV_KEY = 0x01, LINUX_EV_ABS = 0x03,
    LINUX_SYN_REPORT = 0, LINUX_SYN_DROPPED = 3,
    LINUX_ABS_X = 0x00, LINUX_ABS_Y = 0x01, LINUX_ABS_Z = 0x02, LINUX_ABS_RX = 0x03, LINUX_ABS_RY = 0x04,
    LINUX_ABS_RZ = 0x05, LINUX_ABS_GAS = 0x09, LINUX_ABS_BRAKE = 0x0a, LINUX_ABS_HAT0X = 0x10, LINUX_ABS_HAT0Y = 0x11,
    LINUX_ABS_COUNT = 0x40,
    LINUX_BTN_SOUTH = 0x130, LINUX_BTN_EAST = 0x131, LINUX_BTN_NORTH = 0x133, LINUX_BTN_WEST = 0x134,
    LINUX_BTN_TL = 0x136, LINUX_BTN_TR = 0x137, LINUX_BTN_TL2 = 0x138, LINUX_BTN_TR2 = 0x139,
    LINUX_BTN_SELECT = 0x13a, LINUX_BTN_START = 0x13b, LINUX_BTN_THUMBL = 0x13d, LINUX_BTN_THUMBR = 0x13e,
    LINUX_BTN_DPAD_UP = 0x220, LINUX_BTN_DPAD_DOWN = 0x221, LINUX_BTN_DPAD_LEFT = 0x222, LINUX_BTN_DPAD_RIGHT = 0x223,
    LINUX_KEY_COUNT = 0x300,                 // KEY_CNT: the EV_KEY bit set is 96 bytes
    LINUX_USB_VENDOR_MICROSOFT = 0x045e,
};

// ioctl numbers: _IOC(dir, 'E', nr, size) = dir << 30 | size << 16 | 'E' << 8 | nr, dir 2 = read
// (the generic encoding of x86_64 and aarch64).
static inline u32 linux_evdev_ioc(u32 nr, u32 size) { return (2u << 30) | (size << 16) | (0x45u << 8) | nr; }
static inline u32 linux_eviocgid(void) { return linux_evdev_ioc(0x02, 8); }                 // struct input_id
static inline u32 linux_eviocgkey(u32 bytes) { return linux_evdev_ioc(0x18, bytes); }       // keys held
static inline u32 linux_eviocgbit(u32 type, u32 bytes) { return linux_evdev_ioc(0x20 + type, bytes); }
static inline u32 linux_eviocgabs(u32 axis) { return linux_evdev_ioc(0x40 + axis, 24); }    // struct input_absinfo

typedef struct linux_input_event { i64 seconds, microseconds; u16 type, code; i32 value; } linux_input_event;
BMF_STATIC_ASSERT(sizeof(linux_input_event) == 24, "struct input_event on 64-bit Linux");
typedef struct linux_absinfo { i32 value, minimum, maximum, fuzz, flat, resolution; } linux_absinfo;
BMF_STATIC_ASSERT(sizeof(linux_absinfo) == 24, "struct input_absinfo");

// What a device offers: filled from the ioctls, or by hand in the tests.
typedef struct linux_pad_caps {
    u64 keys[LINUX_KEY_COUNT / 64];          // EVIOCGBIT(EV_KEY): codes the device has
    u64 keys_down[LINUX_KEY_COUNT / 64];     // EVIOCGKEY: codes held now
    u64 axes;                                // EVIOCGBIT(EV_ABS)
    linux_absinfo abs[LINUX_ABS_COUNT];      // EVIOCGABS of each axis present (value = now)
    b32 xbox_labels;                         // xpad or Microsoft: BTN_NORTH is the left button (X)
} linux_pad_caps;

// The axis roles of a pad, in this order in linux_pad.axis_*.
enum {
    LINUX_PAD_LEFT_X, LINUX_PAD_LEFT_Y, LINUX_PAD_RIGHT_X, LINUX_PAD_RIGHT_Y,
    LINUX_PAD_LEFT_TRIGGER, LINUX_PAD_RIGHT_TRIGGER, LINUX_PAD_HAT_X, LINUX_PAD_HAT_Y, LINUX_PAD_AXIS_COUNT
};
enum { LINUX_PAD_BIT_TL2 = 14, LINUX_PAD_BIT_TR2 = 15, LINUX_PAD_BUTTON_MAX = 18 };

// One open pad: its layout (from linux_pad_layout) and its raw state.
typedef struct linux_pad {
    i32 fd;                                  // -1: no device (tests feed events by hand)
    i32 device;                              // N of /dev/input/eventN
    i16 axis_code[LINUX_PAD_AXIS_COUNT];     // ABS code per role, -1 when the pad has none
    i32 axis_min[LINUX_PAD_AXIS_COUNT], axis_max[LINUX_PAD_AXIS_COUNT];
    i32 button_count;
    struct { u16 code; u8 bit; } buttons[LINUX_PAD_BUTTON_MAX];   // bit: bmf_gamepad_button index, or TL2/TR2
    i32 axis_value[LINUX_PAD_AXIS_COUNT];    // as of the last SYN_REPORT
    u32 button_bits;
    i32 pending_axis[LINUX_PAD_AXIS_COUNT];  // the frame being read
    u32 pending_bits;
    b32 dropped;                             // SYN_DROPPED seen: skip to the next SYN_REPORT, then resync
    i32 resyncs;                             // SYN_DROPPED recoveries (tests, stats)
} linux_pad;

static b32 linux_bit(const u64* bits, u32 index) { return (bits[index >> 6] >> (index & 63)) & 1; }

// The layout of a device, or 0 when it is not a gamepad. O(1).
static b32 linux_pad_layout(const linux_pad_caps* caps, linux_pad* pad) {
    if (!linux_bit(caps->keys, LINUX_BTN_SOUTH)) return 0;
    if (!((caps->axes >> LINUX_ABS_X) & 1) || !((caps->axes >> LINUX_ABS_Y) & 1)) return 0;
    bmf_memset(pad, 0, sizeof *pad);
    pad->fd = -1;
    pad->device = -1;
    b32 has_rx = ((caps->axes >> LINUX_ABS_RX) & 1) && ((caps->axes >> LINUX_ABS_RY) & 1);
    b32 has_z = ((caps->axes >> LINUX_ABS_Z) & 1) && ((caps->axes >> LINUX_ABS_RZ) & 1);
    b32 has_pedals = ((caps->axes >> LINUX_ABS_BRAKE) & 1) && ((caps->axes >> LINUX_ABS_GAS) & 1);
    i32 codes[LINUX_PAD_AXIS_COUNT] = {
        LINUX_ABS_X, LINUX_ABS_Y,
        has_rx ? LINUX_ABS_RX : has_z ? LINUX_ABS_Z : -1, has_rx ? LINUX_ABS_RY : has_z ? LINUX_ABS_RZ : -1,
        has_rx && has_z ? LINUX_ABS_Z : has_pedals ? LINUX_ABS_BRAKE : -1,
        has_rx && has_z ? LINUX_ABS_RZ : has_pedals ? LINUX_ABS_GAS : -1,
        LINUX_ABS_HAT0X, LINUX_ABS_HAT0Y,
    };
    for (i32 role = 0; role < LINUX_PAD_AXIS_COUNT; role++) {
        i32 code = codes[role];
        if (code < 0 || !((caps->axes >> code) & 1) || caps->abs[code].maximum <= caps->abs[code].minimum) {
            pad->axis_code[role] = -1;
            continue;
        }
        pad->axis_code[role] = (i16)code;
        pad->axis_min[role] = caps->abs[code].minimum;
        pad->axis_max[role] = caps->abs[code].maximum;
        pad->axis_value[role] = caps->abs[code].value;
    }
    static const struct { u16 code; u8 bit; } MAP[LINUX_PAD_BUTTON_MAX] = {
        { LINUX_BTN_SOUTH, 0 },  { LINUX_BTN_EAST, 1 },   { LINUX_BTN_WEST, 2 },    { LINUX_BTN_NORTH, 3 },   // A B X Y
        { LINUX_BTN_TL, 4 },     { LINUX_BTN_TR, 5 },     { LINUX_BTN_SELECT, 6 },  { LINUX_BTN_START, 7 },
        { LINUX_BTN_THUMBL, 8 }, { LINUX_BTN_THUMBR, 9 },
        { LINUX_BTN_DPAD_UP, 10 }, { LINUX_BTN_DPAD_DOWN, 11 }, { LINUX_BTN_DPAD_LEFT, 12 }, { LINUX_BTN_DPAD_RIGHT, 13 },
        { LINUX_BTN_TL2, LINUX_PAD_BIT_TL2 }, { LINUX_BTN_TR2, LINUX_PAD_BIT_TR2 }, { 0, 0 }, { 0, 0 },
    };
    for (i32 m = 0; m < LINUX_PAD_BUTTON_MAX; m++) {
        if (!MAP[m].code || !linux_bit(caps->keys, MAP[m].code)) continue;
        u8 bit = MAP[m].bit;
        if (caps->xbox_labels && bit == 2) bit = 3;        // BTN_WEST (BTN_Y) is Y
        else if (caps->xbox_labels && bit == 3) bit = 2;   // BTN_NORTH (BTN_X) is X
        pad->buttons[pad->button_count].code = MAP[m].code;
        pad->buttons[pad->button_count].bit = bit;
        pad->button_count++;
        if (linux_bit(caps->keys_down, MAP[m].code)) pad->button_bits |= 1u << bit;
    }
    bmf_memcpy(pad->pending_axis, pad->axis_value, sizeof pad->pending_axis);
    pad->pending_bits = pad->button_bits;
    return 1;
}

// Reads the whole state again (EVIOCGKEY, EVIOCGABS) after SYN_DROPPED. A pad without a device
// (tests) keeps its last state.
static void linux_pad_resync(linux_pad* pad) {
    pad->resyncs++;
    if (pad->fd < 0) return;
    u64 keys_down[LINUX_KEY_COUNT / 64];
    bmf_memset(keys_down, 0, sizeof keys_down);
    if (linux_syscall3(LINUX_SYS_ioctl, pad->fd, linux_eviocgkey((u32)sizeof keys_down), (i64)keys_down) >= 0) {
        pad->button_bits = 0;
        for (i32 b = 0; b < pad->button_count; b++)
            if (linux_bit(keys_down, pad->buttons[b].code)) pad->button_bits |= 1u << pad->buttons[b].bit;
    }
    for (i32 role = 0; role < LINUX_PAD_AXIS_COUNT; role++) {
        if (pad->axis_code[role] < 0) continue;
        linux_absinfo info;
        if (linux_syscall3(LINUX_SYS_ioctl, pad->fd, linux_eviocgabs((u32)pad->axis_code[role]), (i64)&info) >= 0)
            pad->axis_value[role] = info.value;
    }
    bmf_memcpy(pad->pending_axis, pad->axis_value, sizeof pad->pending_axis);
    pad->pending_bits = pad->button_bits;
}

// Applies evdev events in order: EV_KEY and EV_ABS change the frame being read, SYN_REPORT makes
// it the pad's state, SYN_DROPPED skips to the next SYN_REPORT and then reads the state again.
// O(count * buttons).
static void linux_pad_feed(linux_pad* pad, const linux_input_event* events, i32 count) {
    for (i32 i = 0; i < count; i++) {
        const linux_input_event* e = &events[i];
        if (e->type == LINUX_EV_SYN) {
            if (e->code == LINUX_SYN_DROPPED) {
                pad->dropped = 1;
            } else if (e->code == LINUX_SYN_REPORT) {
                if (pad->dropped) {
                    pad->dropped = 0;
                    linux_pad_resync(pad);
                } else {
                    bmf_memcpy(pad->axis_value, pad->pending_axis, sizeof pad->axis_value);
                    pad->button_bits = pad->pending_bits;
                }
            }
            continue;
        }
        if (pad->dropped) continue;
        if (e->type == LINUX_EV_KEY) {
            for (i32 b = 0; b < pad->button_count; b++) {
                if (pad->buttons[b].code != e->code) continue;
                u32 bit = 1u << pad->buttons[b].bit;
                if (e->value) pad->pending_bits |= bit; else pad->pending_bits &= ~bit;   // 2 (autorepeat) is held
            }
        } else if (e->type == LINUX_EV_ABS) {
            for (i32 role = 0; role < LINUX_PAD_AXIS_COUNT; role++)
                if (pad->axis_code[role] == (i16)e->code) pad->pending_axis[role] = e->value;
        }
    }
}

// The radial dead zone of bmf_win32_stick (win32_window.c), the same code on XInput's raw values:
// inside `dead_zone` 0, outside the magnitude rescaled from [dead_zone, 32767] to [0, 1].
static void linux_stick(i32 raw_x, i32 raw_y, i32 dead_zone, f32* out_x, f32* out_y) {
    f32 x = (f32)raw_x, y = (f32)raw_y;
    f32 magnitude = bmf_sqrtf(x * x + y * y);
    *out_x = 0.0f;
    *out_y = 0.0f;
    if (magnitude <= (f32)dead_zone) return;
    f32 clamped = magnitude > 32767.0f ? 32767.0f : magnitude;
    f32 scale = (clamped - (f32)dead_zone) / (32767.0f - (f32)dead_zone) / magnitude;
    *out_x = bmf_clampf(x * scale, -1.0f, 1.0f);
    *out_y = bmf_clampf(y * scale, -1.0f, 1.0f);
}

// win32_trigger's rule on XInput's 0..255: at or below 30 it reads 0, above rescaled to (0, 1].
static f32 linux_trigger(i32 raw) {
    if (raw <= 30) return 0.0f;
    return (f32)(raw - 30) / (f32)(255 - 30);
}

// An axis value scaled from [minimum, maximum] to XInput's stick range -32768..32767 (integer,
// clamped). `flip` negates it (evdev's y grows down, XInput's up; -32768 becomes 32767).
static i32 linux_pad_stick_raw(const linux_pad* pad, i32 role, b32 flip) {
    if (pad->axis_code[role] < 0) return 0;
    i64 low = pad->axis_min[role], high = pad->axis_max[role];
    i64 v = pad->axis_value[role];
    v = v < low ? low : v > high ? high : v;
    i64 raw = (v - low) * 65535 / (high - low) - 32768;
    if (flip) raw = raw == -32768 ? 32767 : -raw;
    return (i32)raw;
}

// The bmf_gamepad of a pad's state (connected = 1). O(1).
static void linux_pad_state(const linux_pad* pad, bmf_gamepad* out) {
    bmf_memset(out, 0, sizeof *out);
    out->connected = 1;
    out->buttons = pad->button_bits & 0x3FFFu;
    if (pad->axis_code[LINUX_PAD_HAT_X] >= 0) {
        i32 x = pad->axis_value[LINUX_PAD_HAT_X];
        if (x < 0) out->buttons |= BMF_GAMEPAD_DPAD_LEFT;
        if (x > 0) out->buttons |= BMF_GAMEPAD_DPAD_RIGHT;
    }
    if (pad->axis_code[LINUX_PAD_HAT_Y] >= 0) {
        i32 y = pad->axis_value[LINUX_PAD_HAT_Y];
        if (y < 0) out->buttons |= BMF_GAMEPAD_DPAD_UP;
        if (y > 0) out->buttons |= BMF_GAMEPAD_DPAD_DOWN;
    }
    linux_stick(linux_pad_stick_raw(pad, LINUX_PAD_LEFT_X, 0), linux_pad_stick_raw(pad, LINUX_PAD_LEFT_Y, 1), 7849, &out->left_x, &out->left_y);
    linux_stick(linux_pad_stick_raw(pad, LINUX_PAD_RIGHT_X, 0), linux_pad_stick_raw(pad, LINUX_PAD_RIGHT_Y, 1), 8689, &out->right_x, &out->right_y);
    for (i32 side = 0; side < 2; side++) {
        i32 role = side == 0 ? LINUX_PAD_LEFT_TRIGGER : LINUX_PAD_RIGHT_TRIGGER;
        f32 value;
        if (pad->axis_code[role] >= 0) {
            i64 low = pad->axis_min[role], high = pad->axis_max[role];
            i64 v = pad->axis_value[role];
            v = v < low ? low : v > high ? high : v;
            value = linux_trigger((i32)((v - low) * 255 / (high - low)));
        } else {
            value = (pad->button_bits >> (side == 0 ? LINUX_PAD_BIT_TL2 : LINUX_PAD_BIT_TR2)) & 1 ? 1.0f : 0.0f;
        }
        if (side == 0) out->left_trigger = value; else out->right_trigger = value;
    }
}

// Reads what the device has queued (non-blocking) into the pad. Returns 0 when the device is
// gone: ENODEV (unplugged) or end of file (a pipe in the tests), or any other read error.
static b32 linux_pad_read(linux_pad* pad) {
    linux_input_event events[64];
    for (;;) {
        i64 got = linux_syscall3(LINUX_SYS_read, pad->fd, (i64)events, (i64)sizeof events);
        if (got == -LINUX_EINTR) continue;
        if (got == -LINUX_EAGAIN) return 1;
        if (got <= 0) return 0;
        linux_pad_feed(pad, events, (i32)(got / (i64)sizeof(linux_input_event)));   // evdev reads whole events
        if (got < (i64)sizeof events) return 1;
    }
}

// ---------------------------------------------------------------- slots and hot plug
enum { LINUX_GAMEPAD_RESCAN_NS = 1000000000, LINUX_GAMEPAD_DEVICES_MAX = 64 };

static struct {
    b32 started;                             // the watch made (a window is open)
    i32 notify_fd;                           // inotify on /dev/input, -1 without one
    b32 rescan_due;
    i64 next_scan_ns;
    i32 scans;                               // rescans run (tests)
    b32 used[BMF_GAMEPAD_MAX];
    linux_pad pads[BMF_GAMEPAD_MAX];
    bmf_gamepad states[BMF_GAMEPAD_MAX];
} linux_gamepad;

static void linux_gamepad_push(bmf_event_type type, i32 index) {
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = type;
    event.gamepad.index = index;
    platform_event_push(&event);
}

// Puts an opened pad into the first free slot: GAMEPAD_CONNECTED. Returns the slot, -1 when all
// four are taken (the caller closes the device).
static i32 linux_gamepad_attach(const linux_pad* pad) {
    for (i32 i = 0; i < BMF_GAMEPAD_MAX; i++) {
        if (linux_gamepad.used[i]) continue;
        linux_gamepad.used[i] = 1;
        linux_gamepad.pads[i] = *pad;
        linux_pad_state(pad, &linux_gamepad.states[i]);
        linux_gamepad_push(BMF_EVENT_GAMEPAD_CONNECTED, i);
        return i;
    }
    return -1;
}

static void linux_gamepad_detach(i32 index, b32 send_event) {
    if (!linux_gamepad.used[index]) return;
    if (linux_gamepad.pads[index].fd >= 0) linux_close(linux_gamepad.pads[index].fd);
    linux_gamepad.used[index] = 0;
    bmf_memset(&linux_gamepad.pads[index], 0, sizeof linux_gamepad.pads[index]);
    bmf_memset(&linux_gamepad.states[index], 0, sizeof linux_gamepad.states[index]);
    if (send_event) linux_gamepad_push(BMF_EVENT_GAMEPAD_DISCONNECTED, index);
}

// The last path component of the driver link of /dev/input/eventN in sysfs ("xpad",
// "playstation", "hid-generic", ...); empty when unknown.
static void linux_gamepad_driver(i32 device, char* out, i32 capacity) {
    char path[96], link[256];
    out[0] = 0;
    bmf_fmt_buf(path, (i32)sizeof path, "/sys/class/input/event%i/device/device/driver", device);
    i64 length = linux_syscall4(LINUX_SYS_readlinkat, LINUX_AT_FDCWD, (i64)path, (i64)link, (i64)sizeof link - 1);
    if (length <= 0) return;
    link[length] = 0;
    i32 start = 0;
    for (i32 i = 0; i < (i32)length; i++) if (link[i] == '/') start = i + 1;
    bmf_fmt_buf(out, capacity, "%s", link + start);
}

// Opens /dev/input/eventN; attaches it when it is a gamepad, else closes it.
static void linux_gamepad_try(i32 device) {
    char path[64];
    bmf_fmt_buf(path, (i32)sizeof path, "/dev/input/event%i", device);
    i64 fd = linux_open(path, LINUX_O_RDONLY | LINUX_O_NONBLOCK, 0);
    if (fd < 0) return;   // EACCES for devices the user may not read (keyboards on most systems)
    linux_pad_caps caps;
    bmf_memset(&caps, 0, sizeof caps);
    u16 id[4] = { 0, 0, 0, 0 };   // struct input_id: bustype, vendor, product, version
    b32 ok = linux_syscall3(LINUX_SYS_ioctl, fd, linux_eviocgbit(LINUX_EV_KEY, (u32)sizeof caps.keys), (i64)caps.keys) >= 0 &&
             linux_syscall3(LINUX_SYS_ioctl, fd, linux_eviocgbit(LINUX_EV_ABS, (u32)sizeof caps.axes), (i64)&caps.axes) >= 0 &&
             linux_syscall3(LINUX_SYS_ioctl, fd, linux_eviocgkey((u32)sizeof caps.keys_down), (i64)caps.keys_down) >= 0;
    linux_syscall3(LINUX_SYS_ioctl, fd, linux_eviocgid(), (i64)id);
    for (u32 axis = 0; ok && axis < LINUX_ABS_COUNT; axis++)
        if ((caps.axes >> axis) & 1) linux_syscall3(LINUX_SYS_ioctl, fd, linux_eviocgabs(axis), (i64)&caps.abs[axis]);
    char driver[64];
    linux_gamepad_driver(device, driver, (i32)sizeof driver);
    caps.xbox_labels = id[1] == LINUX_USB_VENDOR_MICROSOFT || bmf_cstr_eq(driver, "xpad");
    linux_pad pad;
    if (!ok || !linux_pad_layout(&caps, &pad)) { linux_close(fd); return; }
    pad.fd = (i32)fd;
    pad.device = device;
    if (linux_gamepad_attach(&pad) < 0) linux_close(fd);
}

// One pass over /dev/input: every eventN not open yet, in number order.
static void linux_gamepad_scan(void) {
    linux_gamepad.scans++;
    i32 free_slots = 0;
    for (i32 i = 0; i < BMF_GAMEPAD_MAX; i++) free_slots += !linux_gamepad.used[i];
    if (free_slots == 0) return;
    i64 dir = linux_open("/dev/input", LINUX_O_RDONLY | LINUX_O_DIRECTORY, 0);
    if (dir < 0) return;
    i32 devices[LINUX_GAMEPAD_DEVICES_MAX];
    i32 count = 0;
    u8 records[4096];   // linux_dirent64 records
    for (;;) {
        i64 got = linux_syscall3(LINUX_SYS_getdents64, dir, (i64)records, (i64)sizeof records);
        if (got == -LINUX_EINTR) continue;
        if (got <= 0) break;
        for (i64 at = 0; at < got;) {
            const u8* record = records + at;
            u16 length;
            bmf_memcpy(&length, record + 16, 2);   // d_reclen
            at += length;
            const char* name = (const char*)(record + 19);
            if (!(name[0] == 'e' && name[1] == 'v' && name[2] == 'e' && name[3] == 'n' && name[4] == 't')) continue;
            i32 number = 0, digits = 0;
            for (const char* c = name + 5; *c >= '0' && *c <= '9' && digits < 6; c++, digits++) number = number * 10 + (*c - '0');
            if (digits == 0 || name[5 + digits] != 0 || count == LINUX_GAMEPAD_DEVICES_MAX) continue;
            devices[count++] = number;
        }
    }
    linux_close(dir);
    for (i32 i = 1; i < count; i++) {   // insertion sort: slots follow the event numbers
        i32 key = devices[i], j = i - 1;
        while (j >= 0 && devices[j] > key) { devices[j + 1] = devices[j]; j--; }
        devices[j + 1] = key;
    }
    for (i32 d = 0; d < count; d++) {
        b32 open = 0;
        for (i32 i = 0; i < BMF_GAMEPAD_MAX; i++) open |= linux_gamepad.used[i] && linux_gamepad.pads[i].device == devices[d];
        if (!open) linux_gamepad_try(devices[d]);
    }
}

// Once per bmf_platform_poll_events while a window is open: hot plug, then every pad's queued
// events. `now` is bmf_platform_time_ns (passed in for the tests).
static void linux_gamepad_poll(i64 now) {
    if (!linux_gamepad.started) {
        linux_gamepad.started = 1;
        linux_gamepad.rescan_due = 1;
        linux_gamepad.next_scan_ns = now;
        i64 fd = linux_syscall1(LINUX_SYS_inotify_init1, LINUX_O_NONBLOCK | LINUX_O_CLOEXEC);
        linux_gamepad.notify_fd = (i32)fd;
        if (fd >= 0 && linux_syscall3(LINUX_SYS_inotify_add_watch, fd, (i64)"/dev/input",
                                      LINUX_IN_CREATE | LINUX_IN_ATTRIB | LINUX_IN_MOVED_TO) < 0) {
            linux_close(fd);   // no /dev/input (WSL): the rescan once a second instead
            linux_gamepad.notify_fd = -1;
        }
        if (fd < 0) linux_gamepad.notify_fd = -1;
    }
    if (linux_gamepad.notify_fd >= 0) {
        u8 records[1024];   // inotify events: any one means /dev/input changed
        while (linux_syscall3(LINUX_SYS_read, linux_gamepad.notify_fd, (i64)records, (i64)sizeof records) > 0) linux_gamepad.rescan_due = 1;
    } else {
        linux_gamepad.rescan_due = 1;
    }
    if (linux_gamepad.rescan_due && now >= linux_gamepad.next_scan_ns) {
        linux_gamepad.rescan_due = 0;
        linux_gamepad.next_scan_ns = now + LINUX_GAMEPAD_RESCAN_NS;
        linux_gamepad_scan();
    }
    for (i32 i = 0; i < BMF_GAMEPAD_MAX; i++) {
        if (!linux_gamepad.used[i]) continue;
        if (!linux_pad_read(&linux_gamepad.pads[i])) { linux_gamepad_detach(i, 1); continue; }
        linux_pad_state(&linux_gamepad.pads[i], &linux_gamepad.states[i]);
    }
}

// The window closed: every device and the watch closed, no events (as win32 forgets its pads).
static void linux_gamepad_close_all(void) {
    for (i32 i = 0; i < BMF_GAMEPAD_MAX; i++) linux_gamepad_detach(i, 0);
    if (linux_gamepad.started && linux_gamepad.notify_fd >= 0) linux_close(linux_gamepad.notify_fd);
    linux_gamepad.started = 0;
    linux_gamepad.notify_fd = -1;
    linux_gamepad.rescan_due = 0;
}

b32 bmf_platform_gamepad_get(i32 index, bmf_gamepad* out) {
    BMF_ASSERT(index >= 0 && index < BMF_GAMEPAD_MAX && out);
    *out = linux_gamepad.states[index];
    return out->connected;
}
