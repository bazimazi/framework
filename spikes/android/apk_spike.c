// Spike 3-30 (throwaway): writes out/spike.apk from out/libbmf.so with tools/apk (route B: our
// own stored zip, binary XML manifest and APK Signature Scheme v2 signer). CRT-free like build.c
// (D-04): kernel32 only. The signing key is a throwaway made from a fixed seed (anyone can make it
// again; it signs only this spike). Also writes the pieces the independent checks read:
// out/manifest.txt (our dump), out/cert.der, out/spki.der, out/signed_data.bin, out/signature.bin,
// out/key.pem (the throwaway key, for `openssl rsa -check`).
// Run from spikes/android (paths are relative). Prints one JSON line.
#include "../../src/bmf.h"
#include "../../src/base/base_builtins.c"
#include "../../src/platform/win32/win32_api.h"

static void spike_write_out(const char* s) {
    i32 n = 0;
    while (s[n]) n++;
    u32 written = 0;
    WriteFile(GetStdHandle((u32)WIN32_STD_OUTPUT_HANDLE), s, (u32)n, &written, 0);
}

void bmf_platform_fatal(const char* file, i32 line, const char* kind, const char* what) {
    spike_write_out("{\"spike\":\"fail\",\"detail\":\"");
    spike_write_out(what);
    spike_write_out("\"}\n");
    ExitProcess(1);
}

#include "../../tools/apk/apk.c"

static WCHAR* spike_wide(const char* s, WCHAR* out) {
    i32 i = 0;
    for (; s[i]; i++) out[i] = (WCHAR)s[i];
    out[i] = 0;
    return out;
}

static u8* spike_read(const char* path, u8* memory, i64 cap, i64* len) {
    WCHAR w[260];
    HANDLE h = CreateFileW(spike_wide(path, w), (u32)WIN32_GENERIC_READ, WIN32_FILE_SHARE_READ, 0, WIN32_OPEN_EXISTING, 0, 0);
    if (h == WIN32_INVALID_HANDLE_VALUE) return 0;
    i64 size = 0;
    GetFileSizeEx(h, &size);
    u32 got = 0;
    if (size > cap || !ReadFile(h, memory, (u32)size, &got, 0) || got != (u32)size) { CloseHandle(h); return 0; }
    CloseHandle(h);
    *len = size;
    return memory;
}

static void spike_write(const char* path, const void* data, i64 len) {
    WCHAR w[260];
    HANDLE h = CreateFileW(spike_wide(path, w), WIN32_GENERIC_WRITE, 0, 0, WIN32_CREATE_ALWAYS, 0, 0);
    u32 written = 0;
    if (h == WIN32_INVALID_HANDLE_VALUE || !WriteFile(h, data, (u32)len, &written, 0) || written != (u32)len) bmf_panic("write failed");
    CloseHandle(h);
}

static u8 spike_library[1 << 20], spike_scratch[2 << 20], spike_apk[2 << 20];

void spike_entry(void);
void spike_entry(void) {
    i64 library_len = 0;
    if (!spike_read("out/libbmf.so", spike_library, (i64)sizeof spike_library, &library_len)) bmf_panic("out/libbmf.so missing (run build.sh)");
    // The throwaway key: a fixed seed.
    u8 seed[32];
    for (i32 i = 0; i < 32; i++) seed[i] = (u8)(0x30 + i);
    apk_random random;
    apk_random_init(&random, seed);
    static apk_rsa_key key;
    if (!apk_rsa_generate(&key, 2048, &random)) bmf_panic("key");
    static u8 pem_memory[8192], cert_memory[4096], spki_memory[1024];
    apk_buf pem = apk_buf_make(pem_memory, (i64)sizeof pem_memory);
    apk_key_write_pem(&key, &pem);
    spike_write("out/key.pem", pem.data, pem.len);
    apk_buf cert = apk_buf_make(cert_memory, (i64)sizeof cert_memory);
    if (!apk_x509_self_signed(&key, "bmf spike 3-30", &cert)) bmf_panic("certificate");
    spike_write("out/cert.der", cert.data, cert.len);
    apk_buf spki = apk_buf_make(spki_memory, (i64)sizeof spki_memory);
    apk_der_public_key(&key, &spki);
    spike_write("out/spki.der", spki.data, spki.len);
    static const char pak_text[] = "spike 3-30 asset: stored, not compressed\n";
    apk_build_desc d = { { "org.bmf.spike", "bmf spike", "bmf", 1, "0.1", 26, 34, 1 },
                         spike_library, library_len, (const u8*)pak_text, (i64)sizeof pak_text - 1, &key, cert.data, cert.len };
    apk_buf scratch = apk_buf_make(spike_scratch, (i64)sizeof spike_scratch);
    apk_buf out = apk_buf_make(spike_apk, (i64)sizeof spike_apk);
    const char* why = "";
    if (!apk_build(&d, &scratch, &out, &why)) bmf_panic(why);
    spike_write("out/spike.apk", out.data, out.len);
    // Our own checks: the listing, the manifest dump, the signature.
    apk_verify_info info;
    if (!apk_verify_v2(out.data, out.len, &info, &why)) bmf_panic(why);
    apk_zip_entry entries[8];
    apk_zip_info zip;
    if (!apk_zip_read(out.data, out.len, entries, 8, &zip, &why)) bmf_panic(why);
    static u8 text_memory[1 << 16];
    apk_buf text = apk_buf_make(text_memory, (i64)sizeof text_memory);
    for (i32 i = 0; i < zip.entry_count; i++) {
        apk_text(&text, entries[i].name);
        apk_text(&text, entries[i].method == 0 ? " stored size " : " deflated size ");
        apk_text_u32(&text, (u32)entries[i].size);
        apk_text(&text, " data_offset ");
        apk_text_u32(&text, (u32)entries[i].data_offset);
        apk_text(&text, entries[i].data_offset % 16384 == 0 ? " (16 KiB aligned)\n" : entries[i].data_offset % 4096 == 0 ? " (4 KiB aligned)\n" : "\n");
    }
    spike_write("out/listing.txt", text.data, text.len);
    text.len = 0;
    if (!apk_axml_dump(out.data + entries[0].data_offset, entries[0].size, &text, &why)) bmf_panic(why);
    spike_write("out/manifest.txt", text.data, text.len);
    // The v2 signer's signed data and signature, for openssl dgst -verify (offsets as apk_sign_v2 lays them out).
    i64 signer = info.block_offset + 8 + 8 + 4 + 4 + 4;
    i64 signed_len = apk_u32(out.data + signer);
    spike_write("out/signed_data.bin", out.data + signer + 4, signed_len);
    i64 signatures = signer + 4 + signed_len;
    spike_write("out/signature.bin", out.data + signatures + 4 + 4 + 4 + 4, 256);
    text.len = 0;
    apk_text(&text, "{\"spike\":\"ok\",\"apk_bytes\":");
    apk_text_u32(&text, (u32)out.len);
    apk_text(&text, ",\"library_bytes\":");
    apk_text_u32(&text, (u32)library_len);
    apk_text(&text, ",\"entries\":");
    apk_text_u32(&text, (u32)zip.entry_count);
    apk_text(&text, ",\"signing_block\":");
    apk_text_u32(&text, (u32)info.block_size);
    apk_text(&text, "}\n");
    apk_put_u8(&text, 0);
    spike_write_out((const char*)text.data);
    ExitProcess(0);
}
