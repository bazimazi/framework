// serve_main.c: serve.exe, the dev server for web builds (task 1B-45, SPEC §12.4). build.c builds
// it (out/tools/win64-debug/serve.exe, a tool on the engine like the baker, linked with ws2_32)
// and runs it for `build serve`.
//
//   serve.exe <dir> [--port N] [--control | --test] [--browser edge|chrome] [--gpu] [--scale F] [--timeout S] [-- <game flags>]
//
// --scale F: the browser's device pixel ratio (--force-device-scale-factor), to test high-DPI paths.
//
// Test mode (--test, task 1B-46): as control mode (a headless browser, the page's output on this
// process's stdout and stderr, its exit code as ours), but the page gets only the game flags (no
// `control`) and stdin is not read: for runs that end by themselves, like `--replay F --verify`.
//
// Static mode (no --control): serves <dir> (a `build wasm` output folder) on 127.0.0.1:<port>
// (default 8080) until killed; prints {"serve":"listening","url":...} on stdout; pages that
// connect to /ws reload when a file in <dir> changes, and their output lines appear on stdout.
//
// Control mode (--control): an ephemeral port (unless --port), a headless browser (Edge, else
// Chrome; with --gpu its hardware adapter, else SwiftShader: the same rasterizer everywhere)
// opened at index.html?control&<game flags>, and the control protocol bridged: stdin goes to the
// page, the page's stdout and stderr lines come out of this process's stdout and stderr exactly
// as a native `game.exe --control` prints them. The exit code is the game's. Errors of the server
// itself print {"serve":"error","error":CODE,"detail":...} on stderr and exit 3 (no browser, the
// page never connects within 30 s, the browser died, --timeout seconds passed).
//
// The page side is in src/platform/web/bmf_web.js. WebSocket text messages, first byte = kind:
//   server -> page: 'i' request bytes, 'e' end of input, 'r' reload
//   page -> server: 'h' hello (the page is the bridge), 'o' stdout text, 'e' stderr text, 'x' exit code,
//                   'f' a file (binary: u32 path length, path, contents)

#include "serve_win32.h"
#include "serve_core.c"

enum {
    SERVE_MAX_CLIENTS = 32,
    SERVE_CLIENT_BUFFER = 1 << 30,     // address space per client buffer: one WebSocket frame or message (a page's shot PNG can be 256 MiB)
    SERVE_RECV_CHUNK = 1 << 20,        // bytes asked of recv at once (buffers are committed as they fill)
    SERVE_COMMIT_STEP = 1 << 20,
    SERVE_STDIN_RING = 1 << 20,
    SERVE_CONNECT_TIMEOUT_MS = 30000,
    SERVE_EXIT_ERROR = 3,
};

typedef struct serve_client {
    SOCKET socket;
    b32 used;
    b32 websocket;
    b32 bridge;        // the page that said 'h' (control mode: the browser's page)
    i32 length;        // bytes in `buffer`
    i32 message_length;   // a fragmented WebSocket message assembled so far (at the start of `message`)
    u8* buffer;        // SERVE_CLIENT_BUFFER bytes of address space each, reserved when the slot is first used,
    u8* message;       // committed as they fill and given back when the connection closes
    i64 buffer_committed, message_committed;
} serve_client;

// Commits *base up to `need` bytes (in SERVE_COMMIT_STEP steps). Returns 0 when that fails.
static b32 serve_commit(u8* base, i64* committed, i64 need) {
    if (need <= *committed) return 1;
    i64 target = (need + SERVE_COMMIT_STEP - 1) / SERVE_COMMIT_STEP * SERVE_COMMIT_STEP;
    if (!bmf_platform_commit(base + *committed, target - *committed)) return 0;
    *committed = target;
    return 1;
}

static struct {
    const char* dir;
    b32 control;
    b32 test;           // --test: control mode's browser and bridge, without the protocol
    SOCKET listener;
    i32 port;
    serve_client clients[SERVE_MAX_CLIENTS];
    bmf_arena arena;            // per request (file reads)
    // stdin -> page (control mode): a byte ring filled by the reader thread
    u8 ring[SERVE_STDIN_RING];
    i64 ring_written, ring_read;
    i32 ring_signal;            // bumped when the main thread takes bytes (the reader waits on it when full)
    i32 stdin_ended;
    b32 end_sent;
    // the browser
    HANDLE job, browser_process;
    char profile_dir[BMF_PLATFORM_PATH_MAX];
    // file watch
    bmf_file_watch watches[8];
    i32 watch_count;
    i64 next_watch_ns;
} serve;

static void serve_error(const char* error, const char* detail) {
    char line[2048];
    bmf_json_writer w;
    bmf_json_init(&w, line, (i32)sizeof line - 2);
    bmf_json_object_begin(&w);
    bmf_json_key(&w, "serve"); bmf_json_string(&w, "error");
    bmf_json_key(&w, "error"); bmf_json_string(&w, error);
    bmf_json_key(&w, "detail"); bmf_json_string(&w, detail);
    bmf_json_object_end(&w);
    line[w.len++] = '\n';
    bmf_platform_write(BMF_STREAM_STDERR, line, w.len);
    bmf_platform_flush(BMF_STREAM_STDERR);
}

// ---------------------------------------------------------------- sockets
static b32 serve_send_all(SOCKET s, const void* data, i64 length) {
    const char* p = (const char*)data;
    while (length > 0) {
        i32 chunk = length > (1 << 30) ? 1 << 30 : (i32)length;
        i32 sent = send(s, p, chunk, 0);
        if (sent <= 0) return 0;
        p += sent;
        length -= sent;
    }
    return 1;
}

static void serve_close(serve_client* c) {
    closesocket(c->socket);
    if (c->buffer_committed) bmf_platform_decommit(c->buffer, c->buffer_committed);
    if (c->message_committed) bmf_platform_decommit(c->message, c->message_committed);
    c->buffer_committed = 0;
    c->message_committed = 0;
    c->used = 0;
    c->websocket = 0;
    c->bridge = 0;
    c->length = 0;
    c->message_length = 0;
}

static b32 serve_ws_send(serve_client* c, i32 opcode, const void* data, i64 length) {
    u8 head[10];
    i32 n = serve_ws_frame_head(head, opcode, length);
    return serve_send_all(c->socket, head, n) && serve_send_all(c->socket, data, length);
}

// A text message of `kind` + data to every WebSocket client (bridge_only: just the bridge page).
static void serve_ws_broadcast(char kind, const void* data, i64 length, b32 bridge_only) {
    static u8 message[SERVE_STDIN_RING + 1];
    if (length > SERVE_STDIN_RING) length = SERVE_STDIN_RING;
    message[0] = (u8)kind;
    if (length > 0) bmf_memcpy(message + 1, data, length);
    for (i32 i = 0; i < SERVE_MAX_CLIENTS; i++) {
        serve_client* c = &serve.clients[i];
        if (!c->used || !c->websocket || (bridge_only && !c->bridge)) continue;
        if (!serve_ws_send(c, SERVE_WS_TEXT, message, length + 1)) serve_close(c);
    }
}

static serve_client* serve_bridge(void) {
    for (i32 i = 0; i < SERVE_MAX_CLIENTS; i++)
        if (serve.clients[i].used && serve.clients[i].bridge) return &serve.clients[i];
    return 0;
}

// ---------------------------------------------------------------- the browser
static void serve_end(i32 code);

// Writes UTF-8 `text` as UTF-16 into out at *at (NUL-terminated after). Returns 0 when it does not fit.
static b32 serve_put_wide(WCHAR* out, i32 capacity, i32* at, const char* text) {
    i32 n = bmf_utf8_to_utf16(bmf_str_from_cstr(text), (u16*)out + *at, capacity - *at - 1);
    if (n < 0 || *at + n >= capacity) return 0;
    *at += n;
    out[*at] = 0;
    return 1;
}

static const char* serve_find_browser(const char* which) {
    static char found[BMF_PLATFORM_PATH_MAX];
    WCHAR value[BMF_PLATFORM_PATH_MAX];
    u32 n = GetEnvironmentVariableW(L"BMF_BROWSER", value, BMF_PLATFORM_PATH_MAX);
    if (n > 0 && n < BMF_PLATFORM_PATH_MAX) {
        i32 len = WideCharToMultiByte(WIN32_CP_UTF8, 0, value, (i32)n, found, (i32)sizeof found - 1, 0, 0);
        found[len > 0 ? len : 0] = 0;
        return found;
    }
    static const char* const edge[] = { "C:\\Program Files (x86)\\Microsoft\\Edge\\Application\\msedge.exe", "C:\\Program Files\\Microsoft\\Edge\\Application\\msedge.exe", 0 };
    static const char* const chrome[] = { "C:\\Program Files\\Google\\Chrome\\Application\\chrome.exe", "C:\\Program Files (x86)\\Google\\Chrome\\Application\\chrome.exe", 0 };
    bmf_file_info info;
    for (i32 pass = 0; pass < 2; pass++) {
        b32 want_edge = pass == 0 ? !bmf_cstr_eq(which, "chrome") : 0;
        b32 want_chrome = pass == 0 ? bmf_cstr_eq(which, "chrome") : !bmf_cstr_eq(which, "edge");
        const char* const* list = want_edge ? edge : want_chrome ? chrome : 0;
        for (i32 i = 0; list && list[i]; i++)
            if (bmf_platform_file_info(list[i], &info) == BMF_OK) return list[i];
        if (pass == 0 && which[0]) break;   // a browser was named: no fallback
    }
    return 0;
}

// Deletes the folder tree at `path` (the browser profile). Best effort.
static void serve_delete_tree(const WCHAR* path) {
    WCHAR pattern[BMF_PLATFORM_PATH_MAX];
    i32 n = 0;
    while (path[n] && n < BMF_PLATFORM_PATH_MAX - 4) { pattern[n] = path[n]; n++; }
    pattern[n] = '\\'; pattern[n + 1] = '*'; pattern[n + 2] = 0;
    WIN32_FIND_DATAW fd;
    HANDLE find = FindFirstFileW(pattern, &fd);
    if (find != WIN32_INVALID_HANDLE_VALUE) {
        do {
            const WCHAR* name = fd.cFileName;
            if (name[0] == '.' && (name[1] == 0 || (name[1] == '.' && name[2] == 0))) continue;
            WCHAR child[BMF_PLATFORM_PATH_MAX];
            i32 k = 0;
            for (i32 i = 0; i < n && k < BMF_PLATFORM_PATH_MAX - 2; i++) child[k++] = path[i];
            child[k++] = '\\';
            for (i32 i = 0; name[i] && k < BMF_PLATFORM_PATH_MAX - 1; i++) child[k++] = name[i];
            child[k] = 0;
            if (fd.dwFileAttributes & WIN32_FILE_ATTRIBUTE_DIRECTORY) serve_delete_tree(child);
            else DeleteFileW(child);
        } while (FindNextFileW(find, &fd));
        FindClose(find);
    }
    RemoveDirectoryW(path);
}

static b32 serve_launch_browser(const char* browser, b32 gpu, const char* scale, const char* query) {
    // A fresh profile per run, so runs never share state (or a profile lock).
    WCHAR temp[BMF_PLATFORM_PATH_MAX];
    u32 temp_len = GetTempPathW(BMF_PLATFORM_PATH_MAX, temp);
    if (temp_len == 0 || temp_len >= BMF_PLATFORM_PATH_MAX - 64) return 0;
    char temp_utf8[BMF_PLATFORM_PATH_MAX];
    i32 len = WideCharToMultiByte(WIN32_CP_UTF8, 0, temp, (i32)temp_len, temp_utf8, (i32)sizeof temp_utf8 - 1, 0, 0);
    temp_utf8[len > 0 ? len : 0] = 0;
    bmf_fmt_buf(serve.profile_dir, (i32)sizeof serve.profile_dir, "%sbmf_serve_%u", temp_utf8, GetCurrentProcessId());

    static WCHAR cmd[8192];
    i32 at = 0;
    char part[2048];
    bmf_fmt_buf(part, (i32)sizeof part, "\"%s\" --headless=new \"--user-data-dir=%s\" --no-first-run --no-default-browser-check --disable-extensions "
                "--disable-background-timer-throttling --disable-renderer-backgrounding --disable-backgrounding-occluded-windows --autoplay-policy=no-user-gesture-required --enable-unsafe-webgpu %s%s%s",
                browser, serve.profile_dir, gpu ? "" : "--use-webgpu-adapter=swiftshader", scale[0] ? " --force-device-scale-factor=" : "", scale);
    if (!serve_put_wide(cmd, 8192, &at, part)) return 0;
    bmf_fmt_buf(part, (i32)sizeof part, " \"http://127.0.0.1:%i/index.html?%s\"", serve.port, query);
    if (!serve_put_wide(cmd, 8192, &at, part)) return 0;

    // The browser's own console output must not mix with the game's lines: its stdio goes to NUL.
    SECURITY_ATTRIBUTES sa = { sizeof(SECURITY_ATTRIBUTES), 0, 1 };
    HANDLE nul = CreateFileW(L"NUL", (u32)WIN32_GENERIC_READ | (u32)WIN32_GENERIC_WRITE, WIN32_FILE_SHARE_READ | WIN32_FILE_SHARE_WRITE, &sa, WIN32_OPEN_EXISTING, 0, 0);
    STARTUPINFOW si;
    bmf_memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = WIN32_STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = nul;
    si.hStdError = nul;
    PROCESS_INFORMATION pi;
    bmf_memset(&pi, 0, sizeof pi);
    serve.job = CreateJobObjectW(0, 0);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits;
    bmf_memset(&limits, 0, sizeof limits);
    limits.LimitFlags = WIN32_JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!serve.job || !SetInformationJobObject(serve.job, WIN32_JOB_OBJECT_EXTENDED_LIMIT_INFORMATION_CLASS, &limits, (u32)sizeof limits)) return 0;
    // Suspended until it is in the job, so no child process it starts escapes the kill.
    if (!CreateProcessW(0, cmd, 0, 0, 1, WIN32_CREATE_SUSPENDED, 0, 0, &si, &pi)) return 0;
    CloseHandle(nul);
    if (!AssignProcessToJobObject(serve.job, pi.hProcess)) { TerminateProcess(pi.hProcess, 1); return 0; }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    serve.browser_process = pi.hProcess;
    return 1;
}

// Ends the run: flushes, kills the browser (closing the job), removes its profile, exits.
static void serve_end(i32 code) {
    bmf_platform_flush(BMF_STREAM_STDOUT);
    bmf_platform_flush(BMF_STREAM_STDERR);
    if (serve.job) {
        CloseHandle(serve.job);   // KILL_ON_JOB_CLOSE: the browser and its children end now
        if (serve.browser_process) WaitForSingleObject(serve.browser_process, 5000);
        WCHAR profile_path[BMF_PLATFORM_PATH_MAX];
        i32 n = bmf_utf8_to_utf16(bmf_str_from_cstr(serve.profile_dir), (u16*)profile_path, BMF_PLATFORM_PATH_MAX - 1);
        if (n > 0 && n < BMF_PLATFORM_PATH_MAX) {
            profile_path[n] = 0;
            for (i32 attempt = 0; attempt < 5 && GetFileAttributesW(profile_path) != 0xFFFFFFFFu; attempt++) {
                serve_delete_tree(profile_path);
                if (GetFileAttributesW(profile_path) != 0xFFFFFFFFu) bmf_platform_sleep_ns(100000000);
            }
        }
    }
    bmf_platform_exit(code);
}

// ---------------------------------------------------------------- stdin (control mode)
static void serve_stdin_reader(void* user) {
    (void)user;
    for (;;) {
        i64 written = serve.ring_written;
        i64 room = SERVE_STDIN_RING - (written - bmf_atomic_load_i64(&serve.ring_read));
        if (room <= 0) {
            i32 signal = bmf_atomic_load_i32(&serve.ring_signal);
            if (SERVE_STDIN_RING - (written - bmf_atomic_load_i64(&serve.ring_read)) <= 0) bmf_platform_futex_wait(&serve.ring_signal, signal);
            continue;
        }
        i64 at = written % SERVE_STDIN_RING;
        i64 contiguous = SERVE_STDIN_RING - at < room ? SERVE_STDIN_RING - at : room;
        i32 got = bmf_platform_stdin_read(serve.ring + at, contiguous > 65536 ? 65536 : (i32)contiguous);
        if (got <= 0) break;
        bmf_atomic_store_i64(&serve.ring_written, written + got);
    }
    bmf_atomic_store_i32(&serve.stdin_ended, 1);
}

// Sends queued stdin bytes to the bridge page, then the end once everything went.
static void serve_forward_stdin(void) {
    serve_client* bridge = serve_bridge();
    if (!bridge) return;
    i64 written = bmf_atomic_load_i64(&serve.ring_written);
    while (serve.ring_read < written) {
        i64 at = serve.ring_read % SERVE_STDIN_RING;
        i64 n = written - serve.ring_read;
        if (n > SERVE_STDIN_RING - at) n = SERVE_STDIN_RING - at;
        serve_ws_broadcast('i', serve.ring + at, n, 1);
        bmf_atomic_store_i64(&serve.ring_read, serve.ring_read + n);
        bmf_atomic_add_i32(&serve.ring_signal, 1);
        bmf_platform_futex_wake_all(&serve.ring_signal);
    }
    if (bmf_atomic_load_i32(&serve.stdin_ended) && serve.ring_read == bmf_atomic_load_i64(&serve.ring_written) && !serve.end_sent) {
        serve_ws_broadcast('e', 0, 0, 1);
        serve.end_sent = 1;
    }
}

// ---------------------------------------------------------------- HTTP
static void serve_respond(serve_client* c, const char* status, const char* type, const void* body, i64 body_length, b32 keep_alive) {
    char head[1024];
    i32 n = bmf_fmt_buf(head, (i32)sizeof head,
                        "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %li\r\nCache-Control: no-store\r\n"
                        "Cross-Origin-Opener-Policy: same-origin\r\nCross-Origin-Embedder-Policy: require-corp\r\n"
                        "Connection: %s\r\n\r\n", status, type, body_length, keep_alive ? "keep-alive" : "close");
    if (!serve_send_all(c->socket, head, n) || (body_length > 0 && !serve_send_all(c->socket, body, body_length)) || !keep_alive) serve_close(c);
}

static void serve_http(serve_client* c, const serve_http_request* r) {
    if (r->websocket && bmf_cstr_eq(r->path, "/ws")) {
        char accept[29];
        serve_ws_accept(r->websocket_key, bmf_cstr_len(r->websocket_key), accept);
        char head[256];
        i32 n = bmf_fmt_buf(head, (i32)sizeof head, "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n", accept);
        if (!serve_send_all(c->socket, head, n)) { serve_close(c); return; }
        c->websocket = 1;
        return;
    }
    if (!bmf_cstr_eq(r->method, "GET") && !bmf_cstr_eq(r->method, "HEAD")) {
        static const char body[] = "method not allowed\n";
        serve_respond(c, "405 Method Not Allowed", "text/plain; charset=utf-8", body, (i64)sizeof body - 1, 0);
        return;
    }
    const char* path = bmf_cstr_eq(r->path, "/") ? "/index.html" : r->path;
    char full[BMF_PLATFORM_PATH_MAX];
    bmf_fmt_buf(full, (i32)sizeof full, "%s%s", serve.dir, path);
    bmf_arena_reset(&serve.arena);
    bmf_str file;
    if (bmf_platform_file_read(full, &serve.arena, &file) != BMF_OK) {
        static const char body[] = "not found\n";
        serve_respond(c, "404 Not Found", "text/plain; charset=utf-8", body, (i64)sizeof body - 1, r->keep_alive);
        return;
    }
    serve_respond(c, "200 OK", serve_mime_type(path), bmf_cstr_eq(r->method, "HEAD") ? 0 : file.ptr,
                  bmf_cstr_eq(r->method, "HEAD") ? 0 : file.len, r->keep_alive);
}

// ---------------------------------------------------------------- WebSocket messages from pages
static void serve_page_message(serve_client* c, const u8* data, i64 length) {
    if (length < 1) return;
    char kind = (char)data[0];
    if (kind == 'h') { c->bridge = 1; return; }
    if (kind == 'o' || kind == 'e') {
        bmf_stream stream = kind == 'o' ? BMF_STREAM_STDOUT : BMF_STREAM_STDERR;
        bmf_platform_write(stream, (const char*)data + 1, (i32)(length - 1));
        bmf_platform_flush(stream);
        return;
    }
    if (kind == 'f' && length >= 5) {
        // A file the game wrote (a `shot`, a recording): u32 path length, path, contents. Written
        // relative to this process's working directory, as a native run writes relative to its own.
        u32 path_length = (u32)data[1] | (u32)data[2] << 8 | (u32)data[3] << 16 | (u32)data[4] << 24;
        if (path_length == 0 || path_length >= BMF_PLATFORM_PATH_MAX || 5 + (i64)path_length > length) return;
        char path[BMF_PLATFORM_PATH_MAX];
        bmf_memcpy(path, data + 5, path_length);
        path[path_length] = 0;
        if (bmf_platform_file_write_atomic(path, data + 5 + path_length, length - 5 - path_length) != BMF_OK) {
            char detail[BMF_PLATFORM_PATH_MAX + 64];
            bmf_fmt_buf(detail, (i32)sizeof detail, "cannot write '%s' for the page", path);
            serve_error("file_write_failed", detail);
        }
        return;
    }
    if (kind == 'x' && c->bridge && serve.control) {
        i32 code = 0;
        bmf_parse_i32(bmf_str_make((const char*)data + 1, (i32)(length - 1)), &code);
        serve_end(code);
    }
}

// Handles every complete frame in c->buffer. Returns 0 when the connection must close.
static b32 serve_ws_frames(serve_client* c) {
    i32 at = 0;
    for (;;) {
        serve_ws_frame f;
        i32 parsed = serve_ws_parse(c->buffer + at, c->length - at, &f);
        if (parsed < 0 || (parsed == 1 && !f.masked)) return 0;   // clients must mask (RFC 6455 5.1)
        if (parsed == 0 || f.header_length + f.payload_length > c->length - at) break;
        u8* payload = c->buffer + at + f.header_length;
        serve_ws_unmask(payload, f.payload_length, f.mask, 0);
        if (f.opcode == SERVE_WS_CLOSE) {
            u8 head[2];
            serve_send_all(c->socket, head, serve_ws_frame_head(head, SERVE_WS_CLOSE, 0));
            return 0;
        }
        if (f.opcode == SERVE_WS_PING) {
            if (!serve_ws_send(c, SERVE_WS_PONG, payload, f.payload_length)) return 0;
        } else if (f.opcode == SERVE_WS_TEXT || f.opcode == SERVE_WS_BINARY || f.opcode == SERVE_WS_CONTINUATION) {
            if (c->message_length + f.payload_length > SERVE_CLIENT_BUFFER) return 0;
            if (!serve_commit(c->message, &c->message_committed, c->message_length + f.payload_length)) return 0;
            bmf_memcpy(c->message + c->message_length, payload, f.payload_length);
            c->message_length += (i32)f.payload_length;
            if (f.fin) {
                serve_page_message(c, c->message, c->message_length);
                c->message_length = 0;
            }
        }
        at += f.header_length + (i32)f.payload_length;
    }
    bmf_memmove(c->buffer, c->buffer + at, c->length - at);
    c->length -= at;
    if (c->length == SERVE_CLIENT_BUFFER) return 0;   // a frame larger than the buffer
    return 1;
}

static void serve_receive(serve_client* c) {
    i32 room = SERVE_CLIENT_BUFFER - c->length < SERVE_RECV_CHUNK ? SERVE_CLIENT_BUFFER - c->length : SERVE_RECV_CHUNK;
    if (room <= 0 || !serve_commit(c->buffer, &c->buffer_committed, (i64)c->length + room)) { serve_close(c); return; }
    i32 got = recv(c->socket, (char*)c->buffer + c->length, room, 0);
    if (got <= 0) { serve_close(c); return; }
    c->length += got;
    if (c->websocket) {
        if (!serve_ws_frames(c)) serve_close(c);
        return;
    }
    while (c->used && !c->websocket) {
        serve_http_request r;
        i32 parsed = serve_http_parse((const char*)c->buffer, c->length, &r);
        if (parsed == 0) return;
        if (parsed < 0) {
            static const char body[] = "bad request\n";
            serve_respond(c, "400 Bad Request", "text/plain; charset=utf-8", body, (i64)sizeof body - 1, 0);
            return;
        }
        i64 consumed = r.head_length + r.content_length;   // request bodies are ignored
        if (consumed > c->length) return;
        bmf_memmove(c->buffer, c->buffer + consumed, c->length - (i32)consumed);
        c->length -= (i32)consumed;
        serve_http(c, &r);
    }
    if (c->used && c->websocket && c->length > 0 && !serve_ws_frames(c)) serve_close(c);
}

// ---------------------------------------------------------------- file watch
static void serve_watch_init(void) {
    static const char* const names[] = { "index.html", "bmf_web.js", "game.wasm", "game.pak" };
    static char paths[4][BMF_PLATFORM_PATH_MAX];
    i64 now = bmf_platform_time_ns();
    for (i32 i = 0; i < 4; i++) {
        bmf_fmt_buf(paths[i], BMF_PLATFORM_PATH_MAX, "%s/%s", serve.dir, names[i]);
        bmf_platform_file_watch_init(&serve.watches[serve.watch_count++], paths[i], now);
    }
}

static void serve_watch_poll(void) {
    i64 now = bmf_platform_time_ns();
    b32 changed = 0;
    for (i32 i = 0; i < serve.watch_count; i++) changed |= bmf_platform_file_watch_poll(&serve.watches[i], now);
    // A rebuild writes several files: reload once they have been stable for one interval.
    if (changed) serve.next_watch_ns = now + (i64)BMF_FILE_WATCH_INTERVAL_MS * 1000000;
    else if (serve.next_watch_ns && now >= serve.next_watch_ns) {
        serve.next_watch_ns = 0;
        serve_ws_broadcast('r', 0, 0, 0);
    }
}

// ---------------------------------------------------------------- entry
static void serve_usage(void) {
    serve_error("usage", "serve <dir> [--port N] [--control | --test] [--browser edge|chrome] [--gpu] [--scale F] [--timeout S] [-- <game flags>]");
    bmf_platform_exit(2);
}

void bmf_win32_entry(void);
void bmf_win32_entry(void) {
    bmf_platform_init();
    bmf_platform_args args = bmf_platform_get_args();
    const char* browser_name = "";
    const char* scale = "";
    b32 gpu = 0;
    i32 port = -1, timeout_s = 0;
    char query[2048] = { 0 };
    i32 query_length = 0;
    for (i32 i = 1; i < args.count; i++) {
        const char* a = args.values[i];
        if (bmf_cstr_eq(a, "--control")) serve.control = 1;
        else if (bmf_cstr_eq(a, "--test")) { serve.control = 1; serve.test = 1; }
        else if (bmf_cstr_eq(a, "--gpu")) gpu = 1;
        else if (bmf_cstr_eq(a, "--browser") && i + 1 < args.count) browser_name = args.values[++i];
        else if (bmf_cstr_eq(a, "--scale") && i + 1 < args.count) { f32 v = 0.0f; scale = args.values[++i]; if (bmf_parse_f32(bmf_str_from_cstr(scale), &v) != BMF_OK || v < 0.25f || v > 8.0f) serve_usage(); }
        else if (bmf_cstr_eq(a, "--port") && i + 1 < args.count) { if (bmf_parse_i32(bmf_str_from_cstr(args.values[++i]), &port) != BMF_OK || port < 0 || port > 65535) serve_usage(); }
        else if (bmf_cstr_eq(a, "--timeout") && i + 1 < args.count) { if (bmf_parse_i32(bmf_str_from_cstr(args.values[++i]), &timeout_s) != BMF_OK || timeout_s < 1) serve_usage(); }
        else if (bmf_cstr_eq(a, "--")) {
            // Game flags become the page's query: --seed 3 --headless -> seed=3&headless.
            for (i32 k = i + 1; k < args.count; k++) {
                const char* flag = args.values[k];
                if (flag[0] != '-' || flag[1] != '-' || !flag[2]) serve_usage();
                query_length += bmf_fmt_buf(query + query_length, (i32)sizeof query - query_length, "%s%s", query_length ? "&" : "", flag + 2);
                if (k + 1 < args.count && args.values[k + 1][0] != '-')
                    query_length += bmf_fmt_buf(query + query_length, (i32)sizeof query - query_length, "=%s", args.values[++k]);
            }
            break;
        }
        else if (!serve.dir && a[0] != '-') serve.dir = a;
        else serve_usage();
    }
    if (!serve.dir) serve_usage();
    bmf_file_info info;
    char index[BMF_PLATFORM_PATH_MAX];
    bmf_fmt_buf(index, (i32)sizeof index, "%s/index.html", serve.dir);
    if (bmf_platform_file_info(index, &info) != BMF_OK) {
        serve_error("no_index", "the folder has no index.html (serve the output folder of `build wasm`)");
        bmf_platform_exit(SERVE_EXIT_ERROR);
    }
    i64 arena_size = 512ll << 20;
    u8* arena_base = (u8*)bmf_platform_reserve(arena_size + BMF_PAGE_GRANULE);
    if (!arena_base) { serve_error("out_of_memory", "reserving the file arena failed"); bmf_platform_exit(SERVE_EXIT_ERROR); }
    bmf_arena_init(&serve.arena, "serve.files", arena_base, arena_size);

    WSADATA wsa;
    if (WSAStartup(0x0202, &wsa) != 0) { serve_error("winsock", "WSAStartup failed"); bmf_platform_exit(SERVE_EXIT_ERROR); }
    serve.listener = socket(WIN32_AF_INET, WIN32_SOCK_STREAM, WIN32_IPPROTO_TCP);
    SOCKADDR_IN address;
    bmf_memset(&address, 0, sizeof address);
    address.sin_family = WIN32_AF_INET;
    u16 want = (u16)(port >= 0 ? port : serve.control ? 0 : 8080);
    address.sin_port = (u16)((want >> 8) | (want << 8));
    address.sin_addr = 0x0100007Fu;   // 127.0.0.1 in network byte order: never reachable from other machines
    if (serve.listener == WIN32_INVALID_SOCKET || bind(serve.listener, &address, (i32)sizeof address) != 0 || listen(serve.listener, 64) != 0) {
        char detail[128];
        bmf_fmt_buf(detail, (i32)sizeof detail, "cannot listen on 127.0.0.1:%i (WSA error %i)", (i32)want, WSAGetLastError());
        serve_error("listen_failed", detail);
        bmf_platform_exit(SERVE_EXIT_ERROR);
    }
    i32 address_length = (i32)sizeof address;
    getsockname(serve.listener, &address, &address_length);
    serve.port = (i32)(u16)((address.sin_port >> 8) | (address.sin_port << 8));
    serve_watch_init();

    char line[1024];
    if (serve.control) {
        const char* browser = serve_find_browser(browser_name);
        if (!browser) { serve_error("no_browser", "neither Edge nor Chrome found (or set BMF_BROWSER to a Chromium-based browser)"); bmf_platform_exit(SERVE_EXIT_ERROR); }
        char page_query[2200];
        if (serve.test) bmf_fmt_buf(page_query, (i32)sizeof page_query, "%s", query);
        else bmf_fmt_buf(page_query, (i32)sizeof page_query, "control%s%s", query_length ? "&" : "", query);
        if (!serve_launch_browser(browser, gpu, scale, page_query)) { serve_error("browser_failed", browser); serve_end(SERVE_EXIT_ERROR); }
        if (serve.test) bmf_atomic_store_i32(&serve.stdin_ended, 1);   // no requests: the run ends by itself
        else bmf_platform_thread_start(serve_stdin_reader, 0, 64 * 1024, "serve stdin");
        i32 n = bmf_fmt_buf(line, (i32)sizeof line, "{\"serve\":\"listening\",\"url\":\"http://127.0.0.1:%i/index.html?%s\",\"mode\":\"%s\"}\n", serve.port, page_query, serve.test ? "test" : "control");
        bmf_platform_write(BMF_STREAM_STDERR, line, n);
        bmf_platform_flush(BMF_STREAM_STDERR);
    } else {
        i32 n = bmf_fmt_buf(line, (i32)sizeof line, "{\"serve\":\"listening\",\"url\":\"http://127.0.0.1:%i/\",\"mode\":\"static\"}\n", serve.port);
        bmf_platform_write(BMF_STREAM_STDOUT, line, n);
        bmf_platform_flush(BMF_STREAM_STDOUT);
    }

    i64 start = bmf_platform_time_ns();
    for (;;) {
        WSAPOLLFD fds[SERVE_MAX_CLIENTS + 1];
        i32 map[SERVE_MAX_CLIENTS + 1];
        u32 count = 0;
        fds[count].fd = serve.listener; fds[count].events = WIN32_POLLRDNORM; fds[count].revents = 0; map[count++] = -1;
        for (i32 i = 0; i < SERVE_MAX_CLIENTS; i++) {
            if (!serve.clients[i].used) continue;
            fds[count].fd = serve.clients[i].socket; fds[count].events = WIN32_POLLRDNORM; fds[count].revents = 0; map[count++] = i;
        }
        i32 ready = WSAPoll(fds, count, 10);
        for (u32 k = 0; ready > 0 && k < count; k++) {
            if (!fds[k].revents) continue;
            if (map[k] < 0) {
                SOCKET s = accept(serve.listener, 0, 0);
                if (s == WIN32_INVALID_SOCKET) continue;
                i32 slot = -1;
                for (i32 i = 0; i < SERVE_MAX_CLIENTS && slot < 0; i++) if (!serve.clients[i].used) slot = i;
                if (slot < 0) { closesocket(s); continue; }
                i32 one = 1;
                setsockopt(s, WIN32_IPPROTO_TCP, WIN32_TCP_NODELAY, (const char*)&one, (i32)sizeof one);
                serve_client* c = &serve.clients[slot];
                if (!c->buffer) {
                    c->buffer = (u8*)bmf_platform_reserve(SERVE_CLIENT_BUFFER);
                    c->message = (u8*)bmf_platform_reserve(SERVE_CLIENT_BUFFER);
                    if (!c->buffer || !c->message) { closesocket(s); continue; }
                }
                c->socket = s;
                c->used = 1;
                c->websocket = 0;
                c->bridge = 0;
                c->length = 0;
                c->message_length = 0;
            } else {
                serve_client* c = &serve.clients[map[k]];
                if (fds[k].revents & (WIN32_POLLRDNORM | WIN32_POLLHUP | WIN32_POLLERR)) serve_receive(c);
                else if (fds[k].revents & WIN32_POLLNVAL) serve_close(c);
            }
        }
        if (serve.control) {
            serve_forward_stdin();
            i64 elapsed_ms = (bmf_platform_time_ns() - start) / 1000000;
            if (!serve_bridge() && !serve.end_sent && elapsed_ms > SERVE_CONNECT_TIMEOUT_MS) {
                serve_error("page_timeout", "the page did not connect to /ws within 30 s");
                serve_end(SERVE_EXIT_ERROR);
            }
            if (timeout_s > 0 && elapsed_ms > (i64)timeout_s * 1000) { serve_error("timeout", "--timeout passed before the game exited"); serve_end(SERVE_EXIT_ERROR); }
            if (serve.browser_process && WaitForSingleObject(serve.browser_process, 0) == WIN32_WAIT_OBJECT_0) {
                serve_error("browser_exited", "the browser ended before the game exited");
                serve_end(SERVE_EXIT_ERROR);
            }
        }
        serve_watch_poll();
    }
}
