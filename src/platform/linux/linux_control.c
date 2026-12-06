// linux_control.c: the control protocol over a socket instead of stdin and stdout (task 3-35,
// `--control socket`), Linux and Android. The APK has no stdin or stdout an agent could reach (its
// descriptors 1 and 2 go to logcat): with `--control socket` the run listens on the abstract Unix
// socket @bmf.<game> (no file: the name lives in the kernel's abstract namespace, given as a
// sun_path that starts with a zero byte), and `build android-control` reaches it from the PC
// through `adb forward tcp:N localabstract:bmf.<game>`. The adb shell runner and Linux take the
// flag too (the host check linux_control_socket runs a session through it in WSL).
//
// One connection per run, accepted on the protocol's reader thread (bmf_platform_stdin_read): the
// listening socket is closed right after the accept, so a second client is refused. What the run
// writes to stdout before the connection (the start line, early log lines) waits in a 64 KiB
// buffer and goes out first; it is also written where stdout normally goes (logcat in the APK), so
// a run that fails before a client connects still shows why. Once connected, stdout lines go only
// to the socket (stderr is unchanged: logcat in the APK). The client's end of input ends the run
// like the end of stdin, and so does an EOT byte (0x04: adb forward cannot pass on a half-close,
// so the bridge ends its input with EOT); the run then still answers what came before and writes
// its quit line. At the run's end (bmf_platform_control_socket_close, after the quit line) the
// connection is shut down, which also wakes a reader still waiting in accept or read.
// Writes use MSG_NOSIGNAL: a client that went away loses the output (as a closed pipe) and never
// raises SIGPIPE.
// Threads: open and close on the main thread; the reader thread accepts and reads. A descriptor is
// never closed under a waiting call: the reader closes the listening socket after its accept, and
// the connection when close() shut it down while it read; close() closes the connection itself
// when the reader already saw the end of input. stdout writes (main thread) and the reader's
// flush of the waiting output share a futex lock.

enum {
    LINUX_CONTROL_PENDING_MAX = 64 * 1024,
    LINUX_CONTROL_NAME_MAX = 100,           // the abstract name (sun_path holds 108 bytes with the leading zero)
    LINUX_AF_UNIX = 1, LINUX_SOCK_STREAM = 1, LINUX_SOCK_CLOEXEC = 0x80000, LINUX_SHUT_RDWR = 2, LINUX_MSG_NOSIGNAL = 0x4000,
};

typedef struct linux_sockaddr_un { u16 family; char path[108]; } linux_sockaddr_un;   // struct sockaddr_un
_Static_assert(sizeof(linux_sockaddr_un) == 110, "sockaddr_un layout");

static struct {
    i32 active;           // atomic: 1 between open and close (stdin and stdout go through the socket)
    i32 listen_fd;        // -1: none (the reader closes it after its accept)
    i32 connection_fd;    // -1: not connected yet; -2: the connection ended (output is dropped)
    b32 reader_done;      // the reader saw the end of input (under the lock): close() closes the connection
    b32 input_ended;      // reader thread: an EOT byte came (the end of input)
    i32 lock;             // futex lock: 0 free, 1 held, 2 held with waiters
    i32 pending_length;   // stdout bytes waiting for the connection (under the lock)
    i64 pending_dropped;  // bytes that did not fit
    char name[LINUX_CONTROL_NAME_MAX + 1];
} linux_control = { 0, -1, -1, 0, 0, 0, 0, 0, { 0 } };
static char linux_control_pending[LINUX_CONTROL_PENDING_MAX];   // zero-initialized apart (.bss): the struct above is in .data

static void linux_control_lock(void) {
    if (bmf_atomic_cas_i32(&linux_control.lock, 0, 1)) return;
    while (bmf_atomic_exchange_i32(&linux_control.lock, 2) != 0) bmf_platform_futex_wait(&linux_control.lock, 2);
}

static void linux_control_unlock(void) {
    if (bmf_atomic_exchange_i32(&linux_control.lock, 0) == 2) bmf_platform_futex_wake_one(&linux_control.lock);
}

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

// Sends all bytes on a connected socket (MSG_NOSIGNAL). 0 when the peer is gone.
static b32 linux_control_send(i32 fd, const char* data, i64 length) {
    while (length > 0) {
        i64 sent = linux_syscall6(LINUX_SYS_sendto, fd, (i64)data, length, LINUX_MSG_NOSIGNAL, 0, 0);
        if (sent == -LINUX_EINTR) continue;
        if (sent <= 0) return 0;
        data += sent;
        length -= sent;
    }
    return 1;
}

bmf_err bmf_platform_control_socket_open(const char* name, char* error, i32 error_capacity) {
    BMF_ASSERT(bmf_platform_is_main_thread() && name && error && error_capacity > 0);
    error[0] = 0;
    if (linux_control.listen_fd >= 0) linux_syscall1(LINUX_SYS_close, linux_control.listen_fd);   // left by a run that ended before its protocol started (APK)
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
    bmf_memcpy(linux_control.name, name, n + 1);
    linux_control.listen_fd = (i32)fd;
    linux_control.connection_fd = -1;
    linux_control.pending_length = 0;
    linux_control.reader_done = 0;
    linux_control.input_ended = 0;
    linux_control.pending_dropped = 0;
    bmf_atomic_store_i32(&linux_control.active, 1);
    return BMF_OK;
}

void bmf_platform_control_socket_close(void) {
    BMF_ASSERT(bmf_platform_is_main_thread());
    if (!bmf_atomic_load_i32(&linux_control.active)) return;
    bmf_platform_flush(BMF_STREAM_STDOUT);   // the quit line goes out first
    linux_control_lock();
    bmf_atomic_store_i32(&linux_control.active, 0);
    // Shutting down wakes the reader in accept or read; it closes the descriptors itself.
    if (linux_control.connection_fd >= 0) linux_syscall2(LINUX_SYS_shutdown, linux_control.connection_fd, LINUX_SHUT_RDWR);
    if (linux_control.connection_fd >= 0 && linux_control.reader_done) {   // the reader returned for good: the descriptor is ours
        linux_syscall1(LINUX_SYS_close, linux_control.connection_fd);
        linux_control.connection_fd = -2;
    }
    if (linux_control.listen_fd >= 0) linux_syscall2(LINUX_SYS_shutdown, linux_control.listen_fd, LINUX_SHUT_RDWR);
    linux_control_unlock();
}

static b32 linux_control_active(void) { return bmf_atomic_load_i32(&linux_control.active) != 0; }

// stdout bytes (linux_stdio_out, main thread). Returns 1 when they went to the connection (the
// caller writes nothing else); 0 when they wait for it or the connection ended (the caller also
// writes them where stdout normally goes).
static b32 linux_control_stdout(const char* data, i64 length) {
    linux_control_lock();
    b32 sent = 0;
    if (linux_control.connection_fd >= 0) {
        sent = linux_control_send(linux_control.connection_fd, data, length);
    } else if (linux_control.connection_fd == -1) {
        i64 room = LINUX_CONTROL_PENDING_MAX - linux_control.pending_length;
        i64 take = length < room ? length : room;
        bmf_memcpy(linux_control_pending + linux_control.pending_length, data, take);
        linux_control.pending_length += (i32)take;
        linux_control.pending_dropped += length - take;
    }
    linux_control_unlock();
    return sent;
}

// stdin (bmf_platform_stdin_read, the protocol's reader thread): the first call accepts the one
// connection (blocking) and sends what waited; then the client's bytes. Returns 0 at the client's
// end of input, -1 when the socket failed or the run is closing it.
static i32 linux_control_read(void* buffer, i32 capacity) {
    if (linux_control.connection_fd == -1) {
        i64 connection = -1;
        for (;;) {
            connection = linux_syscall4(LINUX_SYS_accept4, linux_control.listen_fd, 0, 0, LINUX_SOCK_CLOEXEC);
            if (connection != -LINUX_EINTR) break;
        }
        linux_control_lock();
        linux_syscall1(LINUX_SYS_close, linux_control.listen_fd);   // one connection per run: the name is free again
        linux_control.listen_fd = -1;
        if (connection >= 0 && bmf_atomic_load_i32(&linux_control.active)) {
            if (linux_control.pending_length > 0) linux_control_send((i32)connection, linux_control_pending, linux_control.pending_length);
            if (linux_control.pending_dropped > 0) {
                char line[160];
                i32 n = bmf_fmt_buf(line, (i32)sizeof line, "{\"event\":\"log\",\"level\":\"warn\",\"tick\":0,\"msg\":\"control socket: %li bytes of early output dropped\"}\n",
                                    linux_control.pending_dropped);
                linux_control_send((i32)connection, line, n);
            }
            linux_control.pending_length = 0;
            linux_control.connection_fd = (i32)connection;
        } else {
            if (connection >= 0) linux_syscall1(LINUX_SYS_close, connection);
            linux_control.connection_fd = -2;
        }
        linux_control_unlock();
        if (linux_control.connection_fd < 0) return -1;
    }
    if (linux_control.connection_fd < 0) return -1;
    for (;;) {
        i64 got = linux_control.input_ended ? 0 : linux_syscall3(LINUX_SYS_read, linux_control.connection_fd, (i64)buffer, capacity);
        if (got == -LINUX_EINTR) continue;
        // An EOT byte (0x04) is the end of input too: adb forward cannot pass on a half-close (it
        // drops the whole connection), so the bridge sends EOT at the end of its stdin instead.
        for (i64 i = 0; i < got; i++) {
            if (((const u8*)buffer)[i] != 4) continue;
            linux_control.input_ended = 1;
            got = i;
            break;
        }
        if (got > 0) return (i32)got;
        // The end of input: the run goes on answering (its quit line still goes out), so the
        // descriptor stays open for writes and close() closes it; after close()'s shutdown (the run
        // is ending) it is ours to close.
        linux_control_lock();
        if (bmf_atomic_load_i32(&linux_control.active)) {
            linux_control.reader_done = 1;
        } else {
            linux_syscall1(LINUX_SYS_close, linux_control.connection_fd);
            linux_control.connection_fd = -2;
        }
        linux_control_unlock();
        return got == 0 ? 0 : -1;
    }
}
