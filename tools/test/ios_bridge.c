// ios_bridge.c: the iOS device control bridge (task 3-45a), a mode of the macOS test runner:
//
//   test --ios-bridge GAME [--device UDID] [--bundle-id ID] [--local]
//
// An iOS run with `--control socket` (apple_control.c) serves the control protocol on the loopback
// TCP port bmf_control_tcp_port("bmf.<GAME>") (47000..47999) of the phone. The bridge runs on the
// Mac the phone is attached to and connects this process's stdin and stdout to it, so an agent
// drives the phone exactly like `game.exe --headless --control`: one request per line in, the
// run's stdout lines out (the start line, one response per request, events, the quit line), in
// order. It is Android's `build android-control` (task 3-35, build.c) for an iPhone; the Mac side
// must be a program of ours because no Apple tool forwards a device port (`xcrun devicectl`
// installs, launches and copies files, but has no port forwarding; iproxy is third-party):
//   - usbmuxd (/var/run/usbmuxd, the Unix socket Xcode and Finder reach devices through) takes a
//     16-byte header (length, version 1, message 8 = an XML property list, tag) and a plist:
//     `ListDevices` answers with the attached devices (DeviceID, Properties.SerialNumber = the
//     UDID, Properties.ConnectionType USB or Network), then on a new connection `Connect` with
//     DeviceID and PortNumber (the port in network byte order) answers `Result` with Number 0, and
//     from then on that socket is a byte stream to 127.0.0.1:<port> on the phone (Number 3: nothing
//     listens yet; the bridge retries for 30 s while the app starts). The device is the one whose
//     serial number equals --device (or $DEVICE; dashes and case ignored), else the only device on
//     USB.
//   - --local: a TCP connection to 127.0.0.1:<port> of this Mac instead (a macOS run with
//     `--control socket`: the bridge's own check without a phone; also the transport the owner can
//     test first).
// `shot PATH [W H]` lines are rewritten to `shot bmf_shot_<n>.png [W H]` (the run writes it into
// its Documents folder: relative paths are under Documents/ on iOS, apple_core.c); when the
// response comes the bridge copies the file to PATH (relative to this process's working folder)
// with `xcrun devicectl device copy from --device <UDID> --domain-type appDataContainer
// --domain-identifier <ID> --source Documents/bmf_shot_<n>.png --destination PATH` and puts PATH
// back into the response, so the line reads as a native run's; a copy that fails becomes the
// run's own error response for a file it cannot write. Without --bundle-id (and with --local)
// shot lines pass unchanged. Other file paths in requests (record, replay, audio export) are the
// phone's, relative to Documents/. The end of stdin is an EOT byte on the socket (the shared
// rule of control_socket.c; Android's bridge does the same), which ends the run as the end of its
// stdin would. Exit code: 0 when the run's quit line came, 1 when the connection ended without
// it, 3 when it never connected ({"bridge":"error",...} on stderr, as build.c's bridge).
// out/test/ios_check/control.sh (written by `build ios-check`) launches the app with `--control
// socket` through devicectl and then runs this mode.
//
// The message format and the reply parsing, the device choice and the shot rewriting are pure
// and compiled into every test runner (tests/test_apple.c "apple.ios_bridge"); the sockets and the
// copy are macOS-only.

enum {
    IOS_BRIDGE_HEADER = 16,
    IOS_BRIDGE_MESSAGE_PLIST = 8,
    IOS_BRIDGE_PATH_MAX = 1024,
    IOS_BRIDGE_SHOTS = 256,          // shot requests in flight (a ring by number)
    IOS_BRIDGE_LINE_MAX = 1 << 20,   // longer lines pass through in pieces (never a shot line)
};

// One usbmuxd request: the header and an XML plist with MessageType `type` (ListDevices or
// Connect; Connect also carries DeviceID and PortNumber = `port` in network byte order, as an
// integer). Returns the message's length, -1 when `capacity` is too small. O(length).
static i32 ios_bridge_usbmux_message(char* out, i32 capacity, u32 tag, const char* type, i32 device_id, i32 port) {
    char plist[1024];
    i32 n = bmf_fmt_buf(plist, (i32)sizeof plist,
                        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
                        "<plist version=\"1.0\">\n<dict>\n\t<key>BundleID</key>\n\t<string>org.bmf.bridge</string>\n\t<key>ClientVersionString</key>\n\t<string>bmf</string>\n"
                        "\t<key>MessageType</key>\n\t<string>%s</string>\n\t<key>ProgName</key>\n\t<string>bmf</string>\n\t<key>kLibUSBMuxVersion</key>\n\t<integer>3</integer>\n",
                        type);
    if (bmf_cstr_eq(type, "Connect")) {
        i32 swapped = ((port & 0xFF) << 8) | ((port >> 8) & 0xFF);   // usbmuxd reads PortNumber in network byte order
        n += bmf_fmt_buf(plist + n, (i32)sizeof plist - n, "\t<key>DeviceID</key>\n\t<integer>%i</integer>\n\t<key>PortNumber</key>\n\t<integer>%i</integer>\n", device_id, swapped);
    }
    n += bmf_fmt_buf(plist + n, (i32)sizeof plist - n, "</dict>\n</plist>\n");
    i32 total = IOS_BRIDGE_HEADER + n;
    if (total > capacity) return -1;
    u32 header[4] = { (u32)total, 1u, IOS_BRIDGE_MESSAGE_PLIST, tag };   // little-endian on every Apple CPU
    bmf_memcpy(out, header, sizeof header);
    bmf_memcpy(out + IOS_BRIDGE_HEADER, plist, n);
    return total;
}

// The position after the first `needle` in text[from..end), or -1.
static i32 ios_bridge_find(const char* text, i32 from, i32 end, const char* needle) {
    i32 n = bmf_cstr_len(needle);
    for (i32 i = from; i + n <= end; i++)
        if (bmf_memcmp(text + i, needle, n) == 0) return i + n;
    return -1;
}

// The value after `<key>KEY</key>` in text[from..end): an <integer> (into *number) or a <string>
// (into out[0..capacity), NUL-terminated). Returns 1 when found and well formed. O(end - from).
static b32 ios_bridge_plist_value(const char* text, i32 from, i32 end, const char* key, i64* number, char* out, i32 capacity) {
    char needle[96];
    bmf_fmt_buf(needle, (i32)sizeof needle, "<key>%s</key>", key);
    i32 at = ios_bridge_find(text, from, end, needle);
    if (at < 0) return 0;
    while (at < end && (text[at] == ' ' || text[at] == '\t' || text[at] == '\n' || text[at] == '\r')) at++;
    if (number) {
        if (ios_bridge_find(text, at, at + 9 <= end ? at + 9 : end, "<integer>") != at + 9) return 0;
        at += 9;
        b32 negative = at < end && text[at] == '-';
        if (negative) at++;
        i64 value = 0;
        i32 digits = 0;
        while (at < end && text[at] >= '0' && text[at] <= '9' && digits < 18) { value = value * 10 + (text[at++] - '0'); digits++; }
        if (digits == 0 || ios_bridge_find(text, at, at + 10 <= end ? at + 10 : end, "</integer>") != at + 10) return 0;
        *number = negative ? -value : value;
        return 1;
    }
    if (ios_bridge_find(text, at, at + 8 <= end ? at + 8 : end, "<string>") != at + 8) return 0;
    at += 8;
    i32 stop = ios_bridge_find(text, at, end, "</string>");
    if (stop < 0 || stop - 9 - at >= capacity) return 0;
    bmf_memcpy(out, text + at, stop - 9 - at);
    out[stop - 9 - at] = 0;
    return 1;
}

// 1 when two UDIDs are the same device: dashes and letter case ignored (devicectl and Finder show
// `00008110-001A...`; usbmuxd's SerialNumber may come without the dash).
static b32 ios_bridge_same_udid(const char* a, const char* b) {
    for (;;) {
        while (*a == '-') a++;
        while (*b == '-') b++;
        char x = (*a >= 'a' && *a <= 'z') ? (char)(*a - 32) : *a, y = (*b >= 'a' && *b <= 'z') ? (char)(*b - 32) : *b;
        if (x != y) return 0;
        if (!x) return 1;
        a++;
        b++;
    }
}

// The device to connect to, from a ListDevices reply (the XML plist after the header): each
// attached device is a Properties dict with DeviceID, SerialNumber and ConnectionType. With a
// `wanted` UDID: its entry (over USB if it is listed both ways, else over the network); without:
// the only device on USB. Returns the DeviceID (its serial number into picked) or -1 with the
// reason in `why`. O(length).
static i32 ios_bridge_pick_device(const char* xml, i32 length, const char* wanted, char* picked, i32 picked_capacity, char* why, i32 why_capacity) {
    if (length >= 8 && bmf_memcmp(xml, "bplist00", 8) == 0) {
        bmf_fmt_buf(why, why_capacity, "usbmuxd answered with a binary property list (the bridge reads XML replies only)");
        return -1;
    }
    i32 chosen = -1, chosen_usb = 0, usb_count = 0;
    char serials[512];
    i32 serials_length = 0;
    serials[0] = 0;
    for (i32 at = 0;;) {
        i32 start = ios_bridge_find(xml, at, length, "<key>Properties</key>");
        if (start < 0) break;
        i32 end = ios_bridge_find(xml, start, length, "</dict>");
        if (end < 0) end = length;
        at = end;
        i64 id = -1;
        char serial[128], connection[32];
        if (!ios_bridge_plist_value(xml, start, end, "DeviceID", &id, 0, 0) || !ios_bridge_plist_value(xml, start, end, "SerialNumber", 0, serial, (i32)sizeof serial)) continue;
        if (!ios_bridge_plist_value(xml, start, end, "ConnectionType", 0, connection, (i32)sizeof connection)) connection[0] = 0;
        b32 usb = bmf_cstr_eq(connection, "USB");
        if (serials_length < (i32)sizeof serials - 160)
            serials_length += bmf_fmt_buf(serials + serials_length, (i32)sizeof serials - serials_length, "%s%s (%s)", serials_length ? ", " : "", serial, connection[0] ? connection : "?");
        if (usb) usb_count++;
        if (wanted && wanted[0]) {
            if (ios_bridge_same_udid(serial, wanted) && (chosen < 0 || (usb && !chosen_usb))) { chosen = (i32)id; chosen_usb = usb; bmf_fmt_buf(picked, picked_capacity, "%s", serial); }
        } else if (usb) {
            chosen = (i32)id;
            bmf_fmt_buf(picked, picked_capacity, "%s", serial);
        }
    }
    if (wanted && wanted[0]) {
        if (chosen < 0) bmf_fmt_buf(why, why_capacity, "usbmuxd lists no device %s (attached: %s)", wanted, serials_length ? serials : "none");
        return chosen;
    }
    if (usb_count == 1) return chosen;
    bmf_fmt_buf(why, why_capacity, usb_count == 0 ? "no device on USB (attached: %s); connect the phone or set DEVICE=<udid>" : "several devices on USB (%s): set DEVICE=<udid>",
                serials_length ? serials : "none");
    return -1;
}

// usbmuxd's Result: its Number (0 connected, 2 no such device, 3 nothing listens on the port), or
// -1 when the reply is not a Result. O(length).
static i32 ios_bridge_result_number(const char* xml, i32 length) {
    char type[32];
    i64 number = -1;
    if (!ios_bridge_plist_value(xml, 0, length, "MessageType", 0, type, (i32)sizeof type) || !bmf_cstr_eq(type, "Result")) return -1;
    if (!ios_bridge_plist_value(xml, 0, length, "Number", &number, 0, 0)) return -1;
    return (i32)number;
}

// A request line (without its newline): when it is `shot PATH [W H]`, writes `shot
// bmf_shot_<number>.png [W H]` and its newline into out, PATH into local, and returns the new
// length; else -1 (the line goes out unchanged). A UTF-8 byte order mark and leading blanks are
// skipped, as the protocol does (build.c's Android bridge has the same rule). O(length).
static i32 ios_bridge_shot_request(const char* line, i32 length, i32 number, char* out, i32 capacity, char* local, i32 local_capacity) {
    i32 at = 0;
    if (length >= 3 && (u8)line[0] == 0xEF && (u8)line[1] == 0xBB && (u8)line[2] == 0xBF) at = 3;
    while (at < length && (line[at] == ' ' || line[at] == '\t')) at++;
    if (length - at <= 5 || bmf_memcmp(line + at, "shot", 4) != 0 || (line[at + 4] != ' ' && line[at + 4] != '\t')) return -1;
    i32 path_start = at + 4;
    while (path_start < length && (line[path_start] == ' ' || line[path_start] == '\t')) path_start++;
    i32 path_end = path_start;
    while (path_end < length && line[path_end] != ' ' && line[path_end] != '\t' && line[path_end] != '\r') path_end++;
    i32 path_length = path_end - path_start;
    if (path_length <= 0 || path_length >= local_capacity || length - path_end >= 2048) return -1;
    bmf_memcpy(local, line + path_start, path_length);
    local[path_length] = 0;
    i32 n = bmf_fmt_buf(out, capacity, "shot bmf_shot_%i.png", number);
    if (n + (length - path_end) + 1 > capacity) return -1;
    bmf_memcpy(out + n, line + path_end, length - path_end);
    n += length - path_end;
    out[n++] = '\n';
    return n;
}

// A response line: its shot number when it is `{"ok":1,"path":"bmf_shot_<n>.png"...` (and *rest
// = the offset after the path's closing quote), else 0. O(1).
static i32 ios_bridge_shot_response(const char* line, i32 length, i32* rest) {
    static const char prefix[] = "{\"ok\":1,\"path\":\"bmf_shot_";
    i32 at = (i32)sizeof prefix - 1;
    if (length <= at || bmf_memcmp(line, prefix, at) != 0) return 0;
    i32 number = 0, digits = 0;
    while (at < length && line[at] >= '0' && line[at] <= '9' && digits < 9) { number = number * 10 + (line[at++] - '0'); digits++; }
    if (digits == 0 || length - at < 5 || bmf_memcmp(line + at, ".png\"", 5) != 0) return 0;
    *rest = at + 5;
    return number;
}

#if BMF_OS_MACOS
// ---------------------------------------------------------------- the bridge (macOS)
extern i32 socket(i32 domain, i32 type, i32 protocol);
extern i32 connect(i32 fd, const void* address, u32 length);
typedef struct ios_bridge_pollfd { i32 fd; i16 events, revents; } ios_bridge_pollfd;
extern i32 poll(ios_bridge_pollfd* fds, u32 count, i32 timeout_ms);

static struct {
    const char* udid;          // --device or $DEVICE (0: the only device on USB)
    const char* bundle_id;     // --bundle-id: shots are copied from the app's Documents folder
    b32 local;                 // --local: 127.0.0.1 of this Mac
    i32 fd;
    i32 shot_count;
    char shot_local[IOS_BRIDGE_SHOTS][IOS_BRIDGE_PATH_MAX];
    b32 saw_quit;
    char serial[128];          // the device usbmuxd connected (devicectl's --device when no UDID was given)
    char in_line[IOS_BRIDGE_LINE_MAX + 64];
    char out_line[IOS_BRIDGE_LINE_MAX + 64];
    char rewrite[IOS_BRIDGE_PATH_MAX + 4096];
} ios_bridge;

static void ios_bridge_stderr(const char* text) { apple_write_all(2, text, bmf_cstr_len(text)); }

static i32 ios_bridge_fail(const char* error, const char* detail) {
    char line[2048];
    bmf_fmt_buf(line, (i32)sizeof line, "{\"bridge\":\"error\",\"error\":\"%s\",\"detail\":\"%s\"}\n", error, detail);
    ios_bridge_stderr(line);
    return 3;
}

// One usbmuxd exchange on a new connection: the request, then the reply's plist into reply
// (NUL-terminated). Returns the connection (open) or -1 with the reason in `why`.
static i32 ios_bridge_usbmux(const char* request, i32 request_length, char* reply, i32 capacity, char* why, i32 why_capacity) {
    u8 address[106];   // struct sockaddr_un on Darwin: sun_len, sun_family, sun_path[104]
    bmf_memset(address, 0, sizeof address);
    static const char path[] = "/var/run/usbmuxd";
    address[0] = (u8)(2 + sizeof path);
    address[1] = 1;   // AF_UNIX
    bmf_memcpy(address + 2, path, sizeof path);
    i32 fd = socket(1, 1, 0);   // AF_UNIX, SOCK_STREAM
    if (fd < 0 || connect(fd, address, (u32)(2 + sizeof path)) != 0) {
        if (fd >= 0) close(fd);
        bmf_fmt_buf(why, why_capacity, "cannot connect to /var/run/usbmuxd (errno %i): is this a Mac with the phone attached?", *__error());
        return -1;
    }
    if (!apple_write_all(fd, request, request_length)) { close(fd); bmf_fmt_buf(why, why_capacity, "usbmuxd closed the connection"); return -1; }
    u32 header[4];
    i32 got = 0;
    while (got < IOS_BRIDGE_HEADER) {
        i64 n = read(fd, (u8*)header + got, (u64)(IOS_BRIDGE_HEADER - got));
        if (n < 0 && *__error() == APPLE_EINTR) continue;
        if (n <= 0) break;
        got += (i32)n;
    }
    i32 length = got == IOS_BRIDGE_HEADER ? (i32)header[0] - IOS_BRIDGE_HEADER : -1;
    if (length < 0 || length >= capacity) { close(fd); bmf_fmt_buf(why, why_capacity, "usbmuxd's reply has no valid header"); return -1; }
    got = 0;
    while (got < length) {
        i64 n = read(fd, reply + got, (u64)(length - got));
        if (n < 0 && *__error() == APPLE_EINTR) continue;
        if (n <= 0) break;
        got += (i32)n;
    }
    reply[got] = 0;
    if (got < length) { close(fd); bmf_fmt_buf(why, why_capacity, "usbmuxd's reply ended early"); return -1; }
    return fd;
}

// One connection attempt. Returns the stream's descriptor, -1 to retry (nothing listens yet), or
// -2 with the reason in `why` (give up).
static i32 ios_bridge_connect_once(i32 port, char* why, i32 why_capacity) {
    if (ios_bridge.local) {
        u8 address[16];
        bmf_control_loopback_address(port, address);
        i32 fd = socket(APPLE_AF_INET, APPLE_SOCK_STREAM, 0);
        if (fd >= 0 && connect(fd, address, sizeof address) == 0) return fd;
        bmf_fmt_buf(why, why_capacity, "nothing listens on 127.0.0.1:%i (errno %i)", port, *__error());
        if (fd >= 0) close(fd);
        return -1;
    }
    static char reply[64 * 1024];
    char request[2048];
    i32 n = ios_bridge_usbmux_message(request, (i32)sizeof request, 1, "ListDevices", 0, 0);
    i32 fd = ios_bridge_usbmux(request, n, reply, (i32)sizeof reply, why, why_capacity);
    if (fd < 0) return -2;
    close(fd);
    i32 device = ios_bridge_pick_device(reply, bmf_cstr_len(reply), ios_bridge.udid, ios_bridge.serial, (i32)sizeof ios_bridge.serial, why, why_capacity);
    if (device < 0) return -2;
    n = ios_bridge_usbmux_message(request, (i32)sizeof request, 2, "Connect", device, port);
    fd = ios_bridge_usbmux(request, n, reply, (i32)sizeof reply, why, why_capacity);
    if (fd < 0) return -2;
    i32 number = ios_bridge_result_number(reply, bmf_cstr_len(reply));
    if (number == 0) return fd;
    close(fd);
    bmf_fmt_buf(why, why_capacity, "usbmuxd Connect to device %i port %i: Result %i%s", device, port, number, number == 3 ? " (nothing listens on the phone yet)" : "");
    return number == 3 ? -1 : -2;
}

// Copies the run's Documents/<name> to `local` with devicectl. 1 on success, else the reason in why.
static b32 ios_bridge_copy(const char* name, const char* local, char* why, i32 why_capacity) {
    char source[128];
    bmf_fmt_buf(source, (i32)sizeof source, "Documents/%s", name);
    const char* argv[] = { "/usr/bin/xcrun", "devicectl", "device", "copy", "from", "--device", ios_bridge.udid ? ios_bridge.udid : ios_bridge.serial, "--domain-type", "appDataContainer",
                           "--domain-identifier", ios_bridge.bundle_id, "--source", source, "--destination", local, 0 };
    static char output[8192];
    u32 code = test_apple_spawn(argv, "", 0, output, (i32)sizeof output);
    if (code == 0) return 1;
    i32 n = bmf_cstr_len(output);
    while (n > 0 && (output[n - 1] == '\n' || output[n - 1] == '\r')) output[--n] = 0;
    for (i32 i = 0; i < n; i++) if (output[i] == '"' || output[i] == '\\' || (u8)output[i] < 0x20) output[i] = ' ';   // into a JSON string
    bmf_fmt_buf(why, why_capacity, "bridge: copying the run's %s to '%s' failed (xcrun devicectl exit %i: %s)", name, local, (i32)code, n > 300 ? output + n - 300 : output);
    return 0;
}

static b32 ios_bridge_send(const char* data, i32 length) { return apple_control_send(ios_bridge.fd, data, length); }

// One request line (without its newline) to the run; shot paths rewritten when shots are copied.
static b32 ios_bridge_request(const char* line, i32 length) {
    if (ios_bridge.bundle_id && !ios_bridge.local) {
        i32 number = ios_bridge.shot_count + 1;
        i32 n = ios_bridge_shot_request(line, length, number, ios_bridge.rewrite, (i32)sizeof ios_bridge.rewrite, ios_bridge.shot_local[number % IOS_BRIDGE_SHOTS], IOS_BRIDGE_PATH_MAX);
        if (n > 0) {
            ios_bridge.shot_count = number;
            return ios_bridge_send(ios_bridge.rewrite, n);
        }
    }
    return ios_bridge_send(line, length) && ios_bridge_send("\n", 1);
}

// One line from the run (without its newline) to stdout; a shot response gets its file copied.
static void ios_bridge_output(const char* line, i32 length) {
    if (length >= 16 && bmf_memcmp(line, "{\"event\":\"quit\",", 16) == 0) ios_bridge.saw_quit = 1;
    i32 rest = 0;
    i32 number = ios_bridge.bundle_id && !ios_bridge.local ? ios_bridge_shot_response(line, length, &rest) : 0;
    if (number >= 1 && number <= ios_bridge.shot_count) {
        const char* local = ios_bridge.shot_local[number % IOS_BRIDGE_SHOTS];
        char name[64], why[1024];
        bmf_fmt_buf(name, (i32)sizeof name, "bmf_shot_%i.png", number);
        static char rewritten[IOS_BRIDGE_PATH_MAX + 4096];
        i32 n = 0;
        if (ios_bridge_copy(name, local, why, (i32)sizeof why)) {
            n = bmf_fmt_buf(rewritten, (i32)sizeof rewritten, "{\"ok\":1,\"path\":\"%s\"", local);
            i32 tail = length - rest < (i32)sizeof rewritten - n - 2 ? length - rest : (i32)sizeof rewritten - n - 2;
            bmf_memcpy(rewritten + n, line + rest, tail);
            n += tail;
        } else {
            n = bmf_fmt_buf(rewritten, (i32)sizeof rewritten, "{\"ok\":0,\"error\":\"io_failed\",\"detail\":\"%s\"}", why);
        }
        rewritten[n++] = '\n';
        apple_write_all(1, rewritten, n);
        return;
    }
    apple_write_all(1, line, length);
    apple_write_all(1, "\n", 1);
}

static i32 test_ios_bridge_main(i32 count, const char* const* values) {
    const char* game = count > 2 ? values[2] : "";
    for (i32 i = 3; i < count; i++) {
        if (bmf_cstr_eq(values[i], "--local")) ios_bridge.local = 1;
        else if (bmf_cstr_eq(values[i], "--device") && i + 1 < count) ios_bridge.udid = values[++i];
        else if (bmf_cstr_eq(values[i], "--bundle-id") && i + 1 < count) ios_bridge.bundle_id = values[++i];
        else return ios_bridge_fail("bad_args", "usage: test --ios-bridge GAME [--device UDID] [--bundle-id ID] [--local]");
    }
    if (!game[0]) return ios_bridge_fail("bad_args", "usage: test --ios-bridge GAME [--device UDID] [--bundle-id ID] [--local]");
    if (!ios_bridge.udid) {
        const char* device = apple_getenv("DEVICE");
        if (device && device[0]) ios_bridge.udid = device;
    }
    char socket_name[128], why[1024];
    bmf_fmt_buf(socket_name, (i32)sizeof socket_name, "bmf.%s", game);
    i32 port = bmf_control_tcp_port(socket_name);
    i64 deadline = bmf_platform_time_ns() + 30ll * 1000000000;
    why[0] = 0;
    for (;;) {
        i32 fd = ios_bridge_connect_once(port, why, (i32)sizeof why);
        if (fd >= 0) { ios_bridge.fd = fd; break; }
        if (fd == -2) return ios_bridge_fail("connect_failed", why);
        if (bmf_platform_time_ns() > deadline) return ios_bridge_fail("connect_timeout", why);
        apple_sleep_any(200000000);
    }
    char line[256];
    bmf_fmt_buf(line, (i32)sizeof line, "{\"bridge\":\"connected\",\"game\":\"%s\",\"port\":%i,\"transport\":\"%s\"}\n", game, port, ios_bridge.local ? "local" : "usbmux");
    ios_bridge_stderr(line);
    static char chunk[64 * 1024];
    i32 in_length = 0, out_length = 0;
    b32 input_open = 1;
    for (;;) {
        ios_bridge_pollfd fds[2] = { { ios_bridge.fd, 1, 0 }, { 0, 1, 0 } };   // POLLIN
        i32 ready = poll(fds, input_open ? 2u : 1u, -1);
        if (ready < 0 && *__error() == APPLE_EINTR) continue;
        if (ready < 0) break;
        if (fds[0].revents) {
            i64 got = read(ios_bridge.fd, chunk, sizeof chunk);
            if (got < 0 && *__error() == APPLE_EINTR) continue;
            if (got <= 0) break;   // the run ended the connection
            for (i64 i = 0; i < got; i++) {
                char c = chunk[i];
                if (c == '\n') { ios_bridge_output(ios_bridge.out_line, out_length); out_length = 0; continue; }
                if (out_length == IOS_BRIDGE_LINE_MAX) { apple_write_all(1, ios_bridge.out_line, out_length); out_length = 0; }
                ios_bridge.out_line[out_length++] = c;
            }
        }
        if (input_open && fds[1].revents) {
            i64 got = read(0, chunk, sizeof chunk);
            if (got < 0 && *__error() == APPLE_EINTR) continue;
            b32 open = got > 0;
            for (i64 i = 0; i < got && open; i++) {
                char c = chunk[i];
                if (c == '\n') { open = ios_bridge_request(ios_bridge.in_line, in_length); in_length = 0; continue; }
                if (in_length == IOS_BRIDGE_LINE_MAX) { open = ios_bridge_send(ios_bridge.in_line, in_length); in_length = 0; }
                ios_bridge.in_line[in_length++] = c;
            }
            if (!open) {   // the end of stdin (or the run is gone): a last line, then EOT ends the run's input
                if (in_length > 0) ios_bridge_request(ios_bridge.in_line, in_length);
                ios_bridge_send("\x04", 1);
                input_open = 0;
            }
        }
    }
    if (out_length > 0) apple_write_all(1, ios_bridge.out_line, out_length);
    close(ios_bridge.fd);
    return ios_bridge.saw_quit ? 0 : 1;
}
#endif
