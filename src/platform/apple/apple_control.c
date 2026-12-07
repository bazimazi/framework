// apple_control.c: `--control socket` on macOS and iOS (task 3-45a). An iOS app started from the
// home screen or by `xcrun devicectl` has no stdin an agent could write to, so the protocol needs a
// socket, as Android's APK (task 3-35). Darwin has no abstract Unix sockets and an app's sandbox
// path is unknown outside the phone, so the run listens on the loopback TCP port
// bmf_control_tcp_port("bmf.<game>") (47000..47999, from the name Android's socket has; 127.0.0.1
// only: nothing on the network can reach it). From the Mac, usbmuxd's Connect message reaches a
// device's loopback port over USB (the device side connects to 127.0.0.1:<port> for it): the
// macOS test runner's `--ios-bridge` mode (tools/test/ios_bridge.c) does that and relays stdin and stdout, and with `--local` it
// connects to 127.0.0.1 directly (a macOS run with `--control socket`). Everything past the
// listening socket (one connection, the waiting early output, EOT as the end of input, the
// shutdown after the quit line) is the shared code in src/platform/control_socket.c.
//
// Calls (libSystem's system-call wrappers, apple_imports.txt): socket, setsockopt (SO_REUSEADDR on
// the listening socket, so a run started right after the last one can bind while the old
// connection is in TIME_WAIT; SO_NOSIGPIPE on the connection: Darwin's send has no MSG_NOSIGNAL
// before macOS 15, so a client that went away loses the output and never raises SIGPIPE), bind,
// listen, accept, read, send, shutdown, close.

extern i32 socket(i32 domain, i32 type, i32 protocol);
extern i32 setsockopt(i32 fd, i32 level, i32 name, const void* value, u32 length);
extern i32 bind(i32 fd, const void* address, u32 length);
extern i32 listen(i32 fd, i32 backlog);
extern i32 accept(i32 fd, void* address, u32* length);
extern i64 send(i32 fd, const void* data, u64 length, i32 flags);
extern i32 shutdown(i32 fd, i32 how);

enum {
    APPLE_AF_INET = 2, APPLE_SOCK_STREAM = 1, APPLE_SOL_SOCKET = 0xFFFF, APPLE_SO_REUSEADDR = 0x0004, APPLE_SO_NOSIGPIPE = 0x1022,
    APPLE_SHUT_RDWR = 2, APPLE_EADDRINUSE = 48,
};

static bmf_control_socket apple_control;   // zero-initialized (.bss): the 64 KiB waiting buffer
static b32 apple_control_opened;

static i64 apple_control_accept(i64 listen_fd) {
    for (;;) {
        i32 connection = accept((i32)listen_fd, 0, 0);
        if (connection >= 0) {
            i32 one = 1;
            setsockopt(connection, APPLE_SOL_SOCKET, APPLE_SO_NOSIGPIPE, &one, sizeof one);
            return connection;
        }
        if (*__error() != APPLE_EINTR) return -1;
    }
}

static i64 apple_control_read_fd(i64 fd, void* buffer, i32 capacity) {
    for (;;) {
        i64 got = read((i32)fd, buffer, (u64)capacity);
        if (got >= 0 || *__error() != APPLE_EINTR) return got;
    }
}

static b32 apple_control_send(i64 fd, const char* data, i64 length) {
    while (length > 0) {
        i64 sent = send((i32)fd, data, (u64)length, 0);
        if (sent < 0 && *__error() == APPLE_EINTR) continue;
        if (sent <= 0) return 0;
        data += sent;
        length -= sent;
    }
    return 1;
}

static void apple_control_shutdown(i64 fd) { shutdown((i32)fd, APPLE_SHUT_RDWR); }
static void apple_control_close(i64 fd) { close((i32)fd); }

bmf_err bmf_platform_control_socket_open(const char* name, char* error, i32 error_capacity) {
    BMF_ASSERT(bmf_platform_is_main_thread() && name && error && error_capacity > 0);
    error[0] = 0;
    if (apple_control_opened && apple_control.listen_fd >= 0) close((i32)apple_control.listen_fd);   // left by a run that ended before its protocol started
    apple_control.listen_fd = -1;
    if (bmf_cstr_len(name) < 1) {
        bmf_fmt_buf(error, error_capacity, "the game has no name for its control port");
        return BMF_ERR_INVALID;
    }
    i32 port = bmf_control_tcp_port(name);
    u8 address[16];
    bmf_control_loopback_address(port, address);   // struct sockaddr_in for 127.0.0.1:port (control_socket.c, tested everywhere)
    i32 fd = socket(APPLE_AF_INET, APPLE_SOCK_STREAM, 0);
    i32 one = 1;
    if (fd >= 0) setsockopt(fd, APPLE_SOL_SOCKET, APPLE_SO_REUSEADDR, &one, sizeof one);
    i32 bound = fd >= 0 ? bind(fd, address, sizeof address) : -1;
    i32 listening = bound == 0 ? listen(fd, 1) : -1;
    if (listening != 0) {
        i32 code = *__error();
        if (fd >= 0) close(fd);
        bmf_fmt_buf(error, error_capacity, "%s of 127.0.0.1:%i (the control port of %s) failed (errno %i%s)", fd < 0 ? "socket" : bound != 0 ? "bind" : "listen", port, name,
                    code, code == APPLE_EADDRINUSE ? ": another run listens on it" : "");
        return BMF_ERR_IO;
    }
    static const bmf_control_socket_ops ops = { apple_control_accept, apple_control_read_fd, apple_control_send, apple_control_shutdown, apple_control_close };
    bmf_control_socket_start(&apple_control, &ops, fd);
    apple_control_opened = 1;
    return BMF_OK;
}

void bmf_platform_control_socket_close(void) {
    BMF_ASSERT(bmf_platform_is_main_thread());
    if (!bmf_control_socket_active(&apple_control)) return;
    bmf_platform_flush(BMF_STREAM_STDOUT);   // the quit line goes out first
    bmf_control_socket_stop(&apple_control);
}

static b32 apple_control_active(void) { return bmf_control_socket_active(&apple_control); }
static b32 apple_control_stdout(const char* data, i64 length) { return bmf_control_socket_stdout(&apple_control, data, length); }
static i32 apple_control_read(void* buffer, i32 capacity) { return bmf_control_socket_read(&apple_control, buffer, capacity); }
