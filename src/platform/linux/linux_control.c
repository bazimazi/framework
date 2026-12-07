// linux_control.c: the control protocol over a socket instead of stdin and stdout (task 3-35,
// `--control socket`), Linux and Android. The APK has no stdin or stdout an agent could reach (its
// descriptors 1 and 2 go to logcat): with `--control socket` the run listens on the abstract Unix
// socket @bmf.<game> (no file: the name lives in the kernel's abstract namespace, given as a
// sun_path that starts with a zero byte), and `build android-control` reaches it from the PC
// through `adb forward tcp:N localabstract:bmf.<game>`. The adb shell runner and Linux take the
// flag too (the host check linux_control_socket runs a session through it in WSL).
//
// This file makes the listening socket and gives the shared rules (src/platform/control_socket.c,
// task 3-45a: one connection, the waiting early output, EOT as the end of input, the shutdown
// after the quit line; also macOS's and iOS's) their five calls as raw system calls. Writes use
// MSG_NOSIGNAL: a client that went away loses the output (as a closed pipe) and never raises
// SIGPIPE.

enum {
    LINUX_CONTROL_NAME_MAX = 100,           // the abstract name (sun_path holds 108 bytes with the leading zero)
    LINUX_AF_UNIX = 1, LINUX_SOCK_STREAM = 1, LINUX_SOCK_CLOEXEC = 0x80000, LINUX_SHUT_RDWR = 2, LINUX_MSG_NOSIGNAL = 0x4000,
};

typedef struct linux_sockaddr_un { u16 family; char path[108]; } linux_sockaddr_un;   // struct sockaddr_un
_Static_assert(sizeof(linux_sockaddr_un) == 110, "sockaddr_un layout");

static bmf_control_socket linux_control;   // .bss: the 64 KiB waiting buffer is zero-initialized apart
static b32 linux_control_opened;          // an earlier open in this process (the APK can run twice): its fields are set

// The abstract address of `name`: family AF_UNIX, sun_path = a zero byte and the name (no
// terminator). Returns the address length for bind and connect.
static i32 linux_control_address(const char* name, linux_sockaddr_un* out) {
    bmf_memset(out, 0, sizeof *out);
    out->family = LINUX_AF_UNIX;
    i32 n = bmf_cstr_len(name);
    out->path[0] = 0;   // the abstract namespace
    bmf_memcpy(out->path + 1, name, n);
    return 2 + 1 + n;
}

// ---------------------------------------------------------------- the shared rules' calls
static i64 linux_control_accept(i64 listen_fd) {
    for (;;) {
        i64 connection = linux_syscall4(LINUX_SYS_accept4, listen_fd, 0, 0, LINUX_SOCK_CLOEXEC);
        if (connection != -LINUX_EINTR) return connection;
    }
}

static i64 linux_control_read_fd(i64 fd, void* buffer, i32 capacity) {
    for (;;) {
        i64 got = linux_syscall3(LINUX_SYS_read, fd, (i64)buffer, capacity);
        if (got != -LINUX_EINTR) return got;
    }
}

// Sends all bytes on a connected socket (MSG_NOSIGNAL). 0 when the peer is gone.
static b32 linux_control_send(i64 fd, const char* data, i64 length) {
    while (length > 0) {
        i64 sent = linux_syscall6(LINUX_SYS_sendto, fd, (i64)data, length, LINUX_MSG_NOSIGNAL, 0, 0);
        if (sent == -LINUX_EINTR) continue;
        if (sent <= 0) return 0;
        data += sent;
        length -= sent;
    }
    return 1;
}

static void linux_control_shutdown(i64 fd) { linux_syscall2(LINUX_SYS_shutdown, fd, LINUX_SHUT_RDWR); }
static void linux_control_close(i64 fd) { linux_syscall1(LINUX_SYS_close, fd); }

bmf_err bmf_platform_control_socket_open(const char* name, char* error, i32 error_capacity) {
    BMF_ASSERT(bmf_platform_is_main_thread() && name && error && error_capacity > 0);
    error[0] = 0;
    if (linux_control_opened && linux_control.listen_fd >= 0) linux_syscall1(LINUX_SYS_close, linux_control.listen_fd);   // left by a run that ended before its protocol started (APK)
    linux_control.listen_fd = -1;
    i32 n = bmf_cstr_len(name);
    if (n < 1 || n > LINUX_CONTROL_NAME_MAX) {
        bmf_fmt_buf(error, error_capacity, "the socket name '%s' must have 1..%i bytes", name, (i32)LINUX_CONTROL_NAME_MAX);
        return BMF_ERR_INVALID;
    }
    linux_sockaddr_un address;
    i32 address_length = linux_control_address(name, &address);
    i64 fd = linux_syscall3(LINUX_SYS_socket, LINUX_AF_UNIX, LINUX_SOCK_STREAM | LINUX_SOCK_CLOEXEC, 0);
    i64 bound = fd >= 0 ? linux_syscall3(LINUX_SYS_bind, fd, (i64)&address, address_length) : fd;
    i64 listening = bound >= 0 ? linux_syscall2(LINUX_SYS_listen, fd, 1) : bound;
    if (listening < 0) {
        if (fd >= 0) linux_syscall1(LINUX_SYS_close, fd);
        bmf_fmt_buf(error, error_capacity, "%s of the abstract socket @%s failed (errno %i%s)", fd < 0 ? "socket" : bound < 0 ? "bind" : "listen", name,
                    (i32)-listening, listening == -98 ? ": another run listens on it" : "");   // EADDRINUSE: 98 on both architectures
        return BMF_ERR_IO;
    }
    static const bmf_control_socket_ops ops = { linux_control_accept, linux_control_read_fd, linux_control_send, linux_control_shutdown, linux_control_close };
    bmf_control_socket_start(&linux_control, &ops, fd);
    linux_control_opened = 1;
    return BMF_OK;
}

void bmf_platform_control_socket_close(void) {
    BMF_ASSERT(bmf_platform_is_main_thread());
    if (!bmf_control_socket_active(&linux_control)) return;
    bmf_platform_flush(BMF_STREAM_STDOUT);   // the quit line goes out first
    bmf_control_socket_stop(&linux_control);
}

static b32 linux_control_active(void) { return bmf_control_socket_active(&linux_control); }

// stdout bytes (linux_stdio_out, main thread): 1 when they went to the connection.
static b32 linux_control_stdout(const char* data, i64 length) { return bmf_control_socket_stdout(&linux_control, data, length); }

// stdin (bmf_platform_stdin_read, the protocol's reader thread).
static i32 linux_control_read(void* buffer, i32 capacity) { return bmf_control_socket_read(&linux_control, buffer, capacity); }
