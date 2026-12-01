// serve_core.h: the OS-independent parts of the dev server (task 1B-45): SHA-1 and base64 (for the
// WebSocket handshake, written from FIPS 180-4 and RFC 4648), WebSocket frames (RFC 6455), HTTP
// request heads and the MIME table. No I/O: serve_main.c does the sockets; the unit tests
// (tests/test_serve.c) check these against published vectors.
#ifndef BMF_SERVE_CORE_H
#define BMF_SERVE_CORE_H

#include "../../src/bmf.h"

// SHA-1 of data[0..len) into out[20]. O(len).
void serve_sha1(const void* data, i64 len, u8 out[20]);

// Base64 (standard alphabet, '=' padding) of data[0..len) into out (NUL-terminated). Returns the
// length without the NUL, or -1 when capacity < 4 * ceil(len / 3) + 1. O(len).
i32 serve_base64_encode(const u8* data, i32 len, char* out, i32 capacity);

// Sec-WebSocket-Accept for a client's Sec-WebSocket-Key: base64(SHA-1(key + RFC 6455 GUID)).
// out receives 28 characters plus a NUL. O(key_len).
void serve_ws_accept(const char* key, i32 key_len, char out[29]);

enum {
    SERVE_WS_CONTINUATION = 0x0, SERVE_WS_TEXT = 0x1, SERVE_WS_BINARY = 0x2,
    SERVE_WS_CLOSE = 0x8, SERVE_WS_PING = 0x9, SERVE_WS_PONG = 0xA,
};

typedef struct serve_ws_frame {
    b32 fin;
    i32 opcode;
    b32 masked;
    u8 mask[4];
    i32 header_length;    // bytes before the payload
    i64 payload_length;
} serve_ws_frame;

// Parses a frame head at data[0..len). Returns 1 with *out filled when the whole head is there,
// 0 when more bytes are needed, -1 for a frame this server refuses (reserved bits set, an unknown
// opcode, a control frame over 125 bytes or fragmented, a 64-bit length with the top bit set).
// The payload follows at data + out->header_length once payload_length more bytes arrived. O(1).
i32 serve_ws_parse(const u8* data, i64 len, serve_ws_frame* out);

// XORs payload[0..len) with the frame's mask (offset: the payload position of payload[0]). O(len).
void serve_ws_unmask(u8* payload, i64 len, const u8 mask[4], i64 offset);

// Writes an unmasked server frame head (FIN set) for `opcode` and payload_length into out
// (capacity >= 10). Returns its length (2, 4 or 10). O(1).
i32 serve_ws_frame_head(u8* out, i32 opcode, i64 payload_length);

enum { SERVE_HTTP_PATH_MAX = 1024 };

typedef struct serve_http_request {
    i32 head_length;                 // bytes up to and including the blank line
    char method[8];                  // "GET", "POST", ...
    char path[SERVE_HTTP_PATH_MAX];  // decoded, without the query; "/" stays "/"
    char query[SERVE_HTTP_PATH_MAX]; // after '?', raw (empty when none)
    i64 content_length;              // 0 when absent
    b32 keep_alive;                  // HTTP/1.1 default, unless "Connection: close"
    b32 websocket;                   // "Upgrade: websocket" with a key
    char websocket_key[64];
} serve_http_request;

// Parses an HTTP/1.x request head at data[0..len). Returns 1 when the head is complete and valid,
// 0 when more bytes are needed (no blank line yet; at most 16 KiB), -1 when it is malformed or
// too long (a 400 answer). Header names are case-insensitive. Percent escapes in the path are
// decoded; a path with "..", a backslash, a NUL or no leading '/' is malformed. O(len).
i32 serve_http_parse(const char* data, i32 len, serve_http_request* out);

// The Content-Type for a file name by its extension ("application/octet-stream" when unknown). O(1).
const char* serve_mime_type(const char* path);

#endif // BMF_SERVE_CORE_H
