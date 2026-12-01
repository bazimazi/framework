// test_serve.c: the dev server's protocol pieces (tools/serve/serve_core.c, task 1B-45) against
// published vectors: SHA-1 (FIPS 180 examples), base64 (RFC 4648 section 10), the WebSocket
// accept key and frames (RFC 6455 sections 1.3 and 5.7), HTTP request heads and MIME types.

static void serve_test_hex(const u8* digest, i32 n, char* out) {
    for (i32 i = 0; i < n; i++) {
        out[i * 2] = "0123456789abcdef"[digest[i] >> 4];
        out[i * 2 + 1] = "0123456789abcdef"[digest[i] & 15];
    }
    out[n * 2] = 0;
}

// ---------------------------------------------------------------- serve.sha1_base64
static void test_serve_sha1_base64(bmf_test* t) {
    static const struct { const char* input; const char* digest; } vectors[] = {
        { "", "da39a3ee5e6b4b0d3255bfef95601890afd80709" },
        { "abc", "a9993e364706816aba3e25717850c26c9cd0d89d" },
        { "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", "84983e441c3bd26ebaae4aa1f95129e5e54670f1" },   // 56 bytes: padding in a second block
        { "abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu",
          "a49b2446a02c645bf419f995b67091253a04a259" },   // 112 bytes
        { "The quick brown fox jumps over the lazy dog", "2fd4e1c67a2d28fced849ee1bb76e7391b93eb12" },
    };
    u8 digest[20];
    char hex[41];
    for (i32 i = 0; i < (i32)(sizeof vectors / sizeof vectors[0]); i++) {
        serve_sha1(vectors[i].input, bmf_cstr_len(vectors[i].input), digest);
        serve_test_hex(digest, 20, hex);
        bmf_check(t, bmf_cstr_eq(hex, vectors[i].digest), __FILE__, __LINE__, vectors[i].input);
    }
    static u8 million[1000000];
    bmf_memset(million, 'a', sizeof million);
    serve_sha1(million, (i64)sizeof million, digest);
    serve_test_hex(digest, 20, hex);
    bmf_check(t, bmf_cstr_eq(hex, "34aa973cd4c4daa4f61eeb2bdbad27316534016f"), __FILE__, __LINE__, "one million 'a'");

    static const char* const base64[7][2] = {
        { "", "" }, { "f", "Zg==" }, { "fo", "Zm8=" }, { "foo", "Zm9v" }, { "foob", "Zm9vYg==" }, { "fooba", "Zm9vYmE=" }, { "foobar", "Zm9vYmFy" },
    };
    char out[32];
    for (i32 i = 0; i < 7; i++) {
        i32 n = serve_base64_encode((const u8*)base64[i][0], bmf_cstr_len(base64[i][0]), out, (i32)sizeof out);
        bmf_check(t, n == bmf_cstr_len(base64[i][1]) && bmf_cstr_eq(out, base64[i][1]), __FILE__, __LINE__, base64[i][1]);
    }
    bmf_check(t, serve_base64_encode((const u8*)"foobar", 6, out, 8) == -1, __FILE__, __LINE__, "no room for the NUL");

    char accept[29];
    serve_ws_accept("dGhlIHNhbXBsZSBub25jZQ==", 24, accept);
    bmf_check(t, bmf_cstr_eq(accept, "s3pPLMBiTxaQ9kYGzzhZRbK+xOo="), __FILE__, __LINE__, "RFC 6455 section 1.3 accept key");
}

// ---------------------------------------------------------------- serve.websocket_frames
static void test_serve_websocket_frames(bmf_test* t) {
    serve_ws_frame f;
    // RFC 6455 section 5.7.
    static const u8 unmasked_hello[] = { 0x81, 0x05, 0x48, 0x65, 0x6c, 0x6c, 0x6f };
    bmf_check(t, serve_ws_parse(unmasked_hello, 7, &f) == 1 && f.fin && f.opcode == SERVE_WS_TEXT && !f.masked && f.header_length == 2 && f.payload_length == 5,
              __FILE__, __LINE__, "unmasked text Hello");
    u8 masked_hello[] = { 0x81, 0x85, 0x37, 0xfa, 0x21, 0x3d, 0x7f, 0x9f, 0x4d, 0x51, 0x58 };
    bmf_check(t, serve_ws_parse(masked_hello, 11, &f) == 1 && f.masked && f.header_length == 6 && f.payload_length == 5, __FILE__, __LINE__, "masked head");
    serve_ws_unmask(masked_hello + 6, 5, f.mask, 0);
    bmf_check(t, bmf_memcmp(masked_hello + 6, "Hello", 5) == 0, __FILE__, __LINE__, "masked text Hello unmasks");
    u8 split[] = { 0x81, 0x85, 0x37, 0xfa, 0x21, 0x3d, 0x7f, 0x9f, 0x4d, 0x51, 0x58 };   // the same payload unmasked in two pieces
    serve_ws_unmask(split + 6, 2, f.mask, 0);
    serve_ws_unmask(split + 8, 3, f.mask, 2);
    bmf_check(t, bmf_memcmp(split + 6, "Hello", 5) == 0, __FILE__, __LINE__, "unmasking with an offset");
    static const u8 first_fragment[] = { 0x01, 0x03, 0x48, 0x65, 0x6c };
    static const u8 last_fragment[] = { 0x80, 0x02, 0x6c, 0x6f };
    bmf_check(t, serve_ws_parse(first_fragment, 5, &f) == 1 && !f.fin && f.opcode == SERVE_WS_TEXT && f.payload_length == 3, __FILE__, __LINE__, "first fragment");
    bmf_check(t, serve_ws_parse(last_fragment, 4, &f) == 1 && f.fin && f.opcode == SERVE_WS_CONTINUATION && f.payload_length == 2, __FILE__, __LINE__, "continuation");
    static const u8 ping[] = { 0x89, 0x05, 0x48, 0x65, 0x6c, 0x6c, 0x6f };
    bmf_check(t, serve_ws_parse(ping, 7, &f) == 1 && f.opcode == SERVE_WS_PING && f.payload_length == 5, __FILE__, __LINE__, "ping");
    static const u8 len256[] = { 0x82, 0x7E, 0x01, 0x00 };
    static const u8 len64k[] = { 0x82, 0x7F, 0, 0, 0, 0, 0, 1, 0, 0 };
    bmf_check(t, serve_ws_parse(len256, 4, &f) == 1 && f.opcode == SERVE_WS_BINARY && f.header_length == 4 && f.payload_length == 256, __FILE__, __LINE__, "256-byte length");
    bmf_check(t, serve_ws_parse(len64k, 10, &f) == 1 && f.header_length == 10 && f.payload_length == 65536, __FILE__, __LINE__, "64 KiB length");
    // Incomplete heads, then refusals.
    i32 incomplete = 0;
    for (i32 n = 0; n < 6; n++) incomplete += serve_ws_parse(masked_hello, n, &f) == 0;
    incomplete += serve_ws_parse(len256, 3, &f) == 0;
    incomplete += serve_ws_parse(len64k, 9, &f) == 0;
    bmf_check_eq_i64(t, incomplete, 8, __FILE__, __LINE__, "heads missing bytes need more");
    static const u8 reserved_bit[] = { 0xC1, 0x00 }, bad_opcode[] = { 0x83, 0x00 }, long_ping[] = { 0x89, 0x7E, 0x00, 0x7E },
                    fragmented_ping[] = { 0x09, 0x00 }, top_bit[] = { 0x82, 0x7F, 0x80, 0, 0, 0, 0, 0, 0, 0 };
    bmf_check(t, serve_ws_parse(reserved_bit, 2, &f) == -1 && serve_ws_parse(bad_opcode, 2, &f) == -1 && serve_ws_parse(long_ping, 4, &f) == -1 &&
              serve_ws_parse(fragmented_ping, 2, &f) == -1 && serve_ws_parse(top_bit, 10, &f) == -1, __FILE__, __LINE__, "refused frames");
    // Heads written by the server round-trip.
    u8 head[10];
    i64 lengths[5] = { 0, 125, 126, 65535, 65536 };
    i32 sizes[5] = { 2, 2, 4, 4, 10 };
    for (i32 i = 0; i < 5; i++) {
        i32 n = serve_ws_frame_head(head, SERVE_WS_TEXT, lengths[i]);
        bmf_check(t, n == sizes[i] && serve_ws_parse(head, n, &f) == 1 && f.fin && !f.masked && f.opcode == SERVE_WS_TEXT && f.payload_length == lengths[i] &&
                  f.header_length == n, __FILE__, __LINE__, "frame head round trip");
    }
    bmf_check(t, serve_ws_frame_head(head, SERVE_WS_TEXT, 5) == 2 && head[0] == 0x81 && head[1] == 0x05, __FILE__, __LINE__, "the RFC's unmasked Hello head");
}

// ---------------------------------------------------------------- serve.http
static void test_serve_http(bmf_test* t) {
    serve_http_request r;
    // RFC 6455 section 1.2's opening handshake (Host and Origin varied).
    const char* upgrade = "GET /ws HTTP/1.1\r\nHost: 127.0.0.1:8080\r\nUpgrade: websocket\r\nConnection: keep-alive, Upgrade\r\n"
                          "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nOrigin: http://127.0.0.1:8080\r\nSec-WebSocket-Version: 13\r\n\r\n";
    i32 n = bmf_cstr_len(upgrade);
    bmf_check(t, serve_http_parse(upgrade, n, &r) == 1 && r.head_length == n && bmf_cstr_eq(r.method, "GET") && bmf_cstr_eq(r.path, "/ws") &&
              r.websocket && bmf_cstr_eq(r.websocket_key, "dGhlIHNhbXBsZSBub25jZQ==") && r.keep_alive, __FILE__, __LINE__, "websocket upgrade");
    i32 partial = 0;
    for (i32 k = 0; k < n; k += 7) partial += serve_http_parse(upgrade, k, &r) == 0;
    bmf_check_eq_i64(t, partial, (n + 6) / 7, __FILE__, __LINE__, "partial heads need more");

    const char* plain = "GET /sub%20dir/game.wasm?seed=3&headless HTTP/1.1\r\nhost: x\r\nCONNECTION: close\r\ncontent-length: 12\r\n\r\nbody";
    bmf_check(t, serve_http_parse(plain, bmf_cstr_len(plain), &r) == 1 && bmf_cstr_eq(r.path, "/sub dir/game.wasm") && bmf_cstr_eq(r.query, "seed=3&headless") &&
              !r.keep_alive && !r.websocket && r.content_length == 12 && r.head_length == bmf_cstr_len(plain) - 4, __FILE__, __LINE__, "path, query, headers");
    const char* http10 = "GET / HTTP/1.0\r\n\r\n";
    bmf_check(t, serve_http_parse(http10, bmf_cstr_len(http10), &r) == 1 && bmf_cstr_eq(r.path, "/") && !r.keep_alive, __FILE__, __LINE__, "HTTP/1.0 closes");
    const char* upgrade_without_connection = "GET /ws HTTP/1.1\r\nUpgrade: websocket\r\nSec-WebSocket-Key: abc\r\n\r\n";
    bmf_check(t, serve_http_parse(upgrade_without_connection, bmf_cstr_len(upgrade_without_connection), &r) == 1 && !r.websocket, __FILE__, __LINE__,
              "an upgrade needs Connection: Upgrade");
    static const char* const malformed[] = {
        "GET /../secret HTTP/1.1\r\n\r\n", "GET /a/%2e%2e/b HTTP/1.1\r\n\r\n", "GET /a\\b HTTP/1.1\r\n\r\n", "GET /a%00 HTTP/1.1\r\n\r\n",
        "GET a HTTP/1.1\r\n\r\n", "GET /a FTP/1.1\r\n\r\n", "GET /%zz HTTP/1.1\r\n\r\n", "VERYLONGMETHOD / HTTP/1.1\r\n\r\n",
        "GET / HTTP/1.1\r\nContent-Length: 12x\r\n\r\n",
    };
    i32 refused = 0;
    for (i32 k = 0; k < (i32)(sizeof malformed / sizeof malformed[0]); k++) refused += serve_http_parse(malformed[k], bmf_cstr_len(malformed[k]), &r) == -1;
    bmf_check_eq_i64(t, refused, (i64)(sizeof malformed / sizeof malformed[0]), __FILE__, __LINE__, "malformed heads refused");

    bmf_check(t, bmf_cstr_eq(serve_mime_type("game.wasm"), "application/wasm") && bmf_cstr_eq(serve_mime_type("/INDEX.HTML"), "text/html; charset=utf-8") &&
              bmf_cstr_eq(serve_mime_type("bmf_web.js"), "text/javascript; charset=utf-8") && bmf_cstr_eq(serve_mime_type("game.pak"), "application/octet-stream") &&
              bmf_cstr_eq(serve_mime_type("noext"), "application/octet-stream"), __FILE__, __LINE__, "MIME types");
}
