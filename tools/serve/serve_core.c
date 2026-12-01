// serve_core.c: SHA-1, base64, WebSocket frames, HTTP request heads, MIME types (task 1B-45).
// Contract in serve_core.h.

#include "serve_core.h"

// ---------------------------------------------------------------- SHA-1 (FIPS 180-4, section 6.1)
static u32 serve_rotl(u32 x, i32 n) { return (x << n) | (x >> (32 - n)); }

static void serve_sha1_block(u32 h[5], const u8* block) {
    u32 w[80];
    for (i32 t = 0; t < 16; t++)
        w[t] = (u32)block[t * 4] << 24 | (u32)block[t * 4 + 1] << 16 | (u32)block[t * 4 + 2] << 8 | (u32)block[t * 4 + 3];
    for (i32 t = 16; t < 80; t++) w[t] = serve_rotl(w[t - 3] ^ w[t - 8] ^ w[t - 14] ^ w[t - 16], 1);
    u32 a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (i32 t = 0; t < 80; t++) {
        u32 f, k;
        if (t < 20)      { f = (b & c) | (~b & d);          k = 0x5A827999u; }
        else if (t < 40) { f = b ^ c ^ d;                   k = 0x6ED9EBA1u; }
        else if (t < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDCu; }
        else             { f = b ^ c ^ d;                   k = 0xCA62C1D6u; }
        u32 temp = serve_rotl(a, 5) + f + e + k + w[t];
        e = d; d = c; c = serve_rotl(b, 30); b = a; a = temp;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}

void serve_sha1(const void* data, i64 len, u8 out[20]) {
    u32 h[5] = { 0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u };
    const u8* p = (const u8*)data;
    i64 full = len / 64 * 64;
    for (i64 i = 0; i < full; i += 64) serve_sha1_block(h, p + i);
    // Padding: 0x80, zeros, then the bit length as a 64-bit big-endian number (one or two blocks).
    u8 tail[128];
    bmf_memset(tail, 0, sizeof tail);
    i64 rest = len - full;
    bmf_memcpy(tail, p + full, rest);
    tail[rest] = 0x80;
    i32 tail_blocks = rest + 1 + 8 <= 64 ? 1 : 2;
    u64 bits = (u64)len * 8;
    for (i32 i = 0; i < 8; i++) tail[tail_blocks * 64 - 1 - i] = (u8)(bits >> (8 * i));
    for (i32 b = 0; b < tail_blocks; b++) serve_sha1_block(h, tail + b * 64);
    for (i32 i = 0; i < 5; i++) {
        out[i * 4] = (u8)(h[i] >> 24); out[i * 4 + 1] = (u8)(h[i] >> 16);
        out[i * 4 + 2] = (u8)(h[i] >> 8); out[i * 4 + 3] = (u8)h[i];
    }
}

// ---------------------------------------------------------------- base64 (RFC 4648, section 4)
i32 serve_base64_encode(const u8* data, i32 len, char* out, i32 capacity) {
    static const char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    i32 need = (len + 2) / 3 * 4;
    if (capacity < need + 1) return -1;
    i32 o = 0;
    for (i32 i = 0; i < len; i += 3) {
        u32 n = (u32)data[i] << 16 | (i + 1 < len ? (u32)data[i + 1] << 8 : 0) | (i + 2 < len ? (u32)data[i + 2] : 0);
        out[o++] = alphabet[(n >> 18) & 63];
        out[o++] = alphabet[(n >> 12) & 63];
        out[o++] = i + 1 < len ? alphabet[(n >> 6) & 63] : '=';
        out[o++] = i + 2 < len ? alphabet[n & 63] : '=';
    }
    out[o] = 0;
    return o;
}

// ---------------------------------------------------------------- WebSocket (RFC 6455)
void serve_ws_accept(const char* key, i32 key_len, char out[29]) {
    static const char guid[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    char joined[128 + 36];
    if (key_len > 128) key_len = 128;
    bmf_memcpy(joined, key, key_len);
    bmf_memcpy(joined + key_len, guid, 36);
    u8 digest[20];
    serve_sha1(joined, key_len + 36, digest);
    serve_base64_encode(digest, 20, out, 29);
}

i32 serve_ws_parse(const u8* data, i64 len, serve_ws_frame* out) {
    if (len < 2) return 0;
    u8 b0 = data[0], b1 = data[1];
    if (b0 & 0x70) return -1;   // RSV1..3: no extensions were negotiated
    i32 opcode = b0 & 0x0F;
    b32 control = opcode >= 0x8;
    if (!(opcode <= 0x2 || (opcode >= 0x8 && opcode <= 0xA))) return -1;
    out->fin = (b0 & 0x80) != 0;
    out->opcode = opcode;
    out->masked = (b1 & 0x80) != 0;
    i64 length = b1 & 0x7F;
    i32 at = 2;
    if (length == 126) {
        if (len < 4) return 0;
        length = (i64)data[2] << 8 | data[3];
        at = 4;
    } else if (length == 127) {
        if (len < 10) return 0;
        if (data[2] & 0x80) return -1;
        length = 0;
        for (i32 i = 0; i < 8; i++) length = length << 8 | data[2 + i];
        at = 10;
    }
    if (control && (length > 125 || !out->fin)) return -1;
    if (out->masked) {
        if (len < at + 4) return 0;
        bmf_memcpy(out->mask, data + at, 4);
        at += 4;
    } else {
        bmf_memset(out->mask, 0, 4);
    }
    out->header_length = at;
    out->payload_length = length;
    return 1;
}

void serve_ws_unmask(u8* payload, i64 len, const u8 mask[4], i64 offset) {
    for (i64 i = 0; i < len; i++) payload[i] ^= mask[(offset + i) & 3];
}

i32 serve_ws_frame_head(u8* out, i32 opcode, i64 payload_length) {
    out[0] = (u8)(0x80 | (opcode & 0x0F));
    if (payload_length < 126) { out[1] = (u8)payload_length; return 2; }
    if (payload_length < 65536) { out[1] = 126; out[2] = (u8)(payload_length >> 8); out[3] = (u8)payload_length; return 4; }
    out[1] = 127;
    for (i32 i = 0; i < 8; i++) out[2 + i] = (u8)(payload_length >> (56 - 8 * i));
    return 10;
}

// ---------------------------------------------------------------- HTTP
static char serve_lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

// 1 when line[0..n) starts with `name` (lowercase) followed by ':', case-insensitive; *value is
// then the trimmed rest.
static b32 serve_header(const char* line, i32 n, const char* name, const char** value, i32* value_len) {
    i32 k = 0;
    while (name[k]) {
        if (k >= n || serve_lower(line[k]) != name[k]) return 0;
        k++;
    }
    if (k >= n || line[k] != ':') return 0;
    k++;
    while (k < n && (line[k] == ' ' || line[k] == '\t')) k++;
    i32 end = n;
    while (end > k && (line[end - 1] == ' ' || line[end - 1] == '\t')) end--;
    *value = line + k;
    *value_len = end - k;
    return 1;
}

// 1 when the comma-separated list value[0..n) contains `token` (lowercase), case-insensitive.
static b32 serve_has_token(const char* value, i32 n, const char* token) {
    i32 t = bmf_cstr_len(token);
    for (i32 i = 0; i < n;) {
        while (i < n && (value[i] == ' ' || value[i] == ',')) i++;
        i32 start = i;
        while (i < n && value[i] != ',') i++;
        i32 end = i;
        while (end > start && value[end - 1] == ' ') end--;
        if (end - start == t) {
            b32 same = 1;
            for (i32 k = 0; k < t && same; k++) same = serve_lower(value[start + k]) == token[k];
            if (same) return 1;
        }
    }
    return 0;
}

static i32 serve_hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

i32 serve_http_parse(const char* data, i32 len, serve_http_request* out) {
    enum { HEAD_MAX = 16 * 1024 };
    i32 head = -1;
    for (i32 i = 3; i < len && i < HEAD_MAX; i++)
        if (data[i - 3] == '\r' && data[i - 2] == '\n' && data[i - 1] == '\r' && data[i] == '\n') { head = i + 1; break; }
    if (head < 0) return len >= HEAD_MAX ? -1 : 0;
    bmf_memset(out, 0, sizeof *out);
    out->head_length = head;
    // Request line: METHOD SP target SP HTTP/1.x
    i32 i = 0, m = 0;
    while (i < head && data[i] != ' ') { if (m >= 7) return -1; out->method[m++] = data[i++]; }
    if (i >= head || m == 0) return -1;
    i++;
    if (data[i] != '/') return -1;
    i32 p = 0;
    while (i < head && data[i] != ' ' && data[i] != '?') {
        char c = data[i++];
        if (c == '%') {
            if (i + 1 >= head) return -1;
            i32 hi = serve_hex(data[i]), lo = serve_hex(data[i + 1]);
            if (hi < 0 || lo < 0) return -1;
            c = (char)(hi * 16 + lo);
            i += 2;
        }
        if (c == 0 || c == '\\' || p >= SERVE_HTTP_PATH_MAX - 1) return -1;
        out->path[p++] = c;
    }
    if (i < head && data[i] == '?') {
        i++;
        i32 q = 0;
        while (i < head && data[i] != ' ') {
            if (q >= SERVE_HTTP_PATH_MAX - 1) return -1;
            out->query[q++] = data[i++];
        }
    }
    for (i32 k = 0; k + 1 < p; k++) if (out->path[k] == '.' && out->path[k + 1] == '.') return -1;
    if (i >= head || data[i] != ' ') return -1;
    i++;
    if (head - i < 10 || data[i] != 'H' || data[i + 1] != 'T' || data[i + 2] != 'T' || data[i + 3] != 'P' || data[i + 4] != '/' || data[i + 5] != '1' || data[i + 6] != '.') return -1;
    b32 http11 = data[i + 7] == '1';
    while (i < head && data[i] != '\n') i++;
    i++;
    out->keep_alive = http11;
    b32 upgrade = 0, connection_upgrade = 0;
    while (i < head - 2) {
        i32 start = i;
        while (i < head && data[i] != '\r') i++;
        i32 n = i - start;
        i += 2;
        const char* value;
        i32 value_len;
        if (serve_header(data + start, n, "content-length", &value, &value_len)) {
            i64 v = 0;
            for (i32 k = 0; k < value_len; k++) {
                if (value[k] < '0' || value[k] > '9' || v > (1ll << 40)) return -1;
                v = v * 10 + (value[k] - '0');
            }
            out->content_length = v;
        } else if (serve_header(data + start, n, "connection", &value, &value_len)) {
            if (serve_has_token(value, value_len, "close")) out->keep_alive = 0;
            if (serve_has_token(value, value_len, "keep-alive")) out->keep_alive = 1;
            if (serve_has_token(value, value_len, "upgrade")) connection_upgrade = 1;
        } else if (serve_header(data + start, n, "upgrade", &value, &value_len)) {
            upgrade = serve_has_token(value, value_len, "websocket");
        } else if (serve_header(data + start, n, "sec-websocket-key", &value, &value_len)) {
            if (value_len <= 0 || value_len >= (i32)sizeof out->websocket_key) return -1;
            bmf_memcpy(out->websocket_key, value, value_len);
            out->websocket_key[value_len] = 0;
        }
    }
    out->websocket = upgrade && connection_upgrade && out->websocket_key[0];
    return 1;
}

const char* serve_mime_type(const char* path) {
    static const struct { const char* ext; const char* type; } types[] = {
        { ".html", "text/html; charset=utf-8" }, { ".js", "text/javascript; charset=utf-8" },
        { ".mjs", "text/javascript; charset=utf-8" }, { ".css", "text/css; charset=utf-8" },
        { ".json", "application/json" }, { ".wasm", "application/wasm" }, { ".png", "image/png" },
        { ".wav", "audio/wav" }, { ".txt", "text/plain; charset=utf-8" }, { ".svg", "image/svg+xml" },
        { ".ico", "image/x-icon" }, { ".pak", "application/octet-stream" }, { ".bmfr", "application/octet-stream" },
    };
    i32 n = bmf_cstr_len(path);
    for (i32 t = 0; t < (i32)(sizeof types / sizeof types[0]); t++) {
        i32 e = bmf_cstr_len(types[t].ext);
        if (n < e) continue;
        b32 same = 1;
        for (i32 k = 0; k < e && same; k++) same = serve_lower(path[n - e + k]) == types[t].ext[k];
        if (same) return types[t].type;
    }
    return "application/octet-stream";
}
