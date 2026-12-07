// control_socket.c: the transport-independent part of `--control socket` (task 3-35 on Linux and
// Android, shared with macOS and iOS by task 3-45a). The OS file makes the listening socket (an
// abstract Unix socket @bmf.<game> in linux_control.c, a loopback TCP port in apple_control.c)
// and hands this file its descriptor and five calls (bmf_control_socket_ops); everything else is
// here, the same on every platform:
//
// One connection per run, accepted on the protocol's reader thread (bmf_platform_stdin_read): the
// listening socket is closed right after the accept, so a second client is refused. What the run
// writes to stdout before the connection (the start line, early log lines) waits in a 64 KiB
// buffer and goes out first; the OS file also writes it where stdout normally goes (logcat in the
// APK, the device log on iOS), so a run that fails before a client connects still shows why. Once
// connected, stdout lines go only to the socket (stderr is unchanged). The client's end of input
// ends the run like the end of stdin, and so does an EOT byte (0x04: adb forward cannot pass on a
// half-close, so the bridges end their input with EOT); the run then still answers what came
// before and writes its quit line. At the run's end (bmf_control_socket_stop, after the quit line)
// the connection is shut down, which also wakes a reader still waiting in read (and, on Linux, in
// accept; elsewhere a reader still in accept stays there until the process exits: it is never
// joined).
//
// Threads: start and stop on the main thread; the reader thread accepts and reads. A descriptor
// is never closed under a waiting call: the reader closes the listening socket after its accept,
// and the connection when stop() shut it down while it read; stop() closes the connection itself
// when the reader already saw the end of input. stdout writes (main thread) and the reader's flush
// of the waiting output share a futex lock.
//
// The calls are a table so the rules run, and are unit-tested against a fake transport, in every
// test runner (tests/test_platform.c "platform.control_socket_rules"), not only where a socket of
// the kind exists; the host check linux_control_socket runs them over a real socket in WSL.

enum {
    BMF_CONTROL_PENDING_MAX = 64 * 1024,
    BMF_CONTROL_PORT_BASE = 47000, BMF_CONTROL_PORT_RANGE = 1000,   // bmf_control_tcp_port
};

typedef struct bmf_control_socket_ops {
    i64 (*accept)(i64 listen_fd);                        // blocks; the connection, or < 0 (EINTR retried inside)
    i64 (*read)(i64 fd, void* buffer, i32 capacity);     // bytes, 0 at the client's end, < 0 failed (EINTR retried inside)
    b32 (*send)(i64 fd, const char* data, i64 length);   // every byte, or 0 when the peer is gone (never a SIGPIPE)
    void (*shutdown)(i64 fd);                            // both directions; wakes a thread waiting in read
    void (*close)(i64 fd);
} bmf_control_socket_ops;

typedef struct bmf_control_socket {
    bmf_control_socket_ops ops;
    i32 active;           // atomic: 1 between start and stop (stdin and stdout go through the socket)
    i64 listen_fd;        // -1: none (the reader closes it after its accept)
    i64 connection_fd;    // -1: not connected yet; -2: the connection ended (output is dropped)
    b32 reader_done;      // the reader saw the end of input (under the lock): stop() closes the connection
    b32 input_ended;      // reader thread: an EOT byte came (the end of input)
    i32 lock;             // futex lock: 0 free, 1 held, 2 held with waiters
    i32 pending_length;   // stdout bytes waiting for the connection (under the lock)
    i64 pending_dropped;  // bytes that did not fit
    char pending[BMF_CONTROL_PENDING_MAX];
} bmf_control_socket;

static void control_socket_lock(bmf_control_socket* s) {
    if (bmf_atomic_cas_i32(&s->lock, 0, 1)) return;
    while (bmf_atomic_exchange_i32(&s->lock, 2) != 0) bmf_platform_futex_wait(&s->lock, 2);
}

static void control_socket_unlock(bmf_control_socket* s) {
    if (bmf_atomic_exchange_i32(&s->lock, 0) == 2) bmf_platform_futex_wake_one(&s->lock);
}

// The loopback TCP port of `--control socket` where the platform has no abstract Unix socket
// (macOS and iOS, task 3-45a): BMF_CONTROL_PORT_BASE plus the game name's bmf_hash modulo
// BMF_CONTROL_PORT_RANGE (47000..47999), so two games' runs never compete for one port and the
// bridge finds it from the name alone. O(name length).
i32 bmf_control_tcp_port(const char* name) {
    u64 h = bmf_hash(name, bmf_cstr_len(name), 0);
    return BMF_CONTROL_PORT_BASE + (i32)(h % (u64)BMF_CONTROL_PORT_RANGE);
}

// Starts serving on `listen_fd` (the OS file made it: bound and listening). Main thread.
void bmf_control_socket_start(bmf_control_socket* s, const bmf_control_socket_ops* ops, i64 listen_fd) {
    BMF_ASSERT(s && ops && listen_fd >= 0);
    s->ops = *ops;
    s->listen_fd = listen_fd;
    s->connection_fd = -1;
    s->pending_length = 0;
    s->pending_dropped = 0;
    s->reader_done = 0;
    s->input_ended = 0;
    s->lock = 0;
    bmf_atomic_store_i32(&s->active, 1);
}

b32 bmf_control_socket_active(bmf_control_socket* s) { return bmf_atomic_load_i32(&s->active) != 0; }

// The run's end, after the quit line was flushed to the socket (main thread): the connection is
// shut down (the client sees its end; a reader in read wakes and closes the descriptors it waited
// on), or closed here when the reader is already done with it.
void bmf_control_socket_stop(bmf_control_socket* s) {
    if (!bmf_control_socket_active(s)) return;
    control_socket_lock(s);
    bmf_atomic_store_i32(&s->active, 0);
    if (s->connection_fd >= 0) s->ops.shutdown(s->connection_fd);
    if (s->connection_fd >= 0 && s->reader_done) {   // the reader returned for good: the descriptor is ours
        s->ops.close(s->connection_fd);
        s->connection_fd = -2;
    }
    if (s->listen_fd >= 0) s->ops.shutdown(s->listen_fd);
    control_socket_unlock(s);
}

// stdout bytes (main thread). Returns 1 when they went to the connection (the caller writes
// nothing else); 0 when they wait for it or the connection ended (the caller also writes them
// where stdout normally goes).
b32 bmf_control_socket_stdout(bmf_control_socket* s, const char* data, i64 length) {
    control_socket_lock(s);
    b32 sent = 0;
    if (s->connection_fd >= 0) {
        sent = s->ops.send(s->connection_fd, data, length);
    } else if (s->connection_fd == -1) {
        i64 room = BMF_CONTROL_PENDING_MAX - s->pending_length;
        i64 take = length < room ? length : room;
        bmf_memcpy(s->pending + s->pending_length, data, take);
        s->pending_length += (i32)take;
        s->pending_dropped += length - take;
    }
    control_socket_unlock(s);
    return sent;
}

// stdin (bmf_platform_stdin_read, the protocol's reader thread): the first call accepts the one
// connection (blocking) and sends what waited; then the client's bytes. Returns 0 at the client's
// end of input (or an EOT byte), -1 when the socket failed or the run is closing it.
i32 bmf_control_socket_read(bmf_control_socket* s, void* buffer, i32 capacity) {
    if (s->connection_fd == -1) {
        i64 connection = s->ops.accept(s->listen_fd);
        control_socket_lock(s);
        s->ops.close(s->listen_fd);   // one connection per run: the name or port is free again
        s->listen_fd = -1;
        if (connection >= 0 && bmf_control_socket_active(s)) {
            if (s->pending_length > 0) s->ops.send(connection, s->pending, s->pending_length);
            if (s->pending_dropped > 0) {
                char line[160];
                i32 n = bmf_fmt_buf(line, (i32)sizeof line, "{\"event\":\"log\",\"level\":\"warn\",\"tick\":0,\"msg\":\"control socket: %li bytes of early output dropped\"}\n",
                                    s->pending_dropped);
                s->ops.send(connection, line, n);
            }
            s->pending_length = 0;
            s->connection_fd = connection;
        } else {
            if (connection >= 0) s->ops.close(connection);
            s->connection_fd = -2;
        }
        control_socket_unlock(s);
        if (s->connection_fd < 0) return -1;
    }
    if (s->connection_fd < 0) return -1;
    i64 got = s->input_ended ? 0 : s->ops.read(s->connection_fd, buffer, capacity);
    // An EOT byte (0x04) is the end of input too: adb forward cannot pass on a half-close (it drops
    // the whole connection), so the bridges send EOT at the end of their stdin instead.
    for (i64 i = 0; i < got; i++) {
        if (((const u8*)buffer)[i] != 4) continue;
        s->input_ended = 1;
        got = i;
        break;
    }
    if (got > 0) return (i32)got;
    // The end of input: the run goes on answering (its quit line still goes out), so the
    // descriptor stays open for writes and stop() closes it; after stop()'s shutdown (the run is
    // ending) it is ours to close.
    control_socket_lock(s);
    if (bmf_control_socket_active(s)) {
        s->reader_done = 1;
    } else {
        s->ops.close(s->connection_fd);
        s->connection_fd = -2;
    }
    control_socket_unlock(s);
    return got == 0 ? 0 : -1;
}

// The 16 bytes of Darwin's struct sockaddr_in for 127.0.0.1:`port` (macOS and iOS: the run's
// listening address in apple_control.c and the bridge's --local address in tools/test/ios_bridge.c):
// sin_len 16, sin_family AF_INET (2), the port in network byte order, the address 127.0.0.1, eight
// zero bytes. Pure, so every test runner checks the bytes (a port in the wrong byte order would
// listen where no bridge looks). O(1).
void bmf_control_loopback_address(i32 port, u8 out[16]) {
    bmf_memset(out, 0, 16);
    out[0] = 16;
    out[1] = 2;
    out[2] = (u8)((port >> 8) & 0xFF);
    out[3] = (u8)(port & 0xFF);
    out[4] = 127;
    out[7] = 1;
}
