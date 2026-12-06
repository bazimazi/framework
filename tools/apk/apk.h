// apk.h: Android APK writing, signing and checking (tasks 3-30 and 3-31; D-02 as amended by A-17,
// route B: our own APK writer and signer, no SDK build tools, no JDK). Tools only: build.c (the
// `build android` APK step and the `android_build` host check) and the test runner include
// apk.c after bmf.h and base_builtins.c. No OS calls: every function works on caller memory.
//
// Written from the public specifications: FIPS 180-4 (SHA-256), RFC 8017 (RSA, PKCS #1 v1.5
// signatures, RSAPrivateKey), FIPS 186-4 appendix C.3 (Miller-Rabin), RFC 5280 (X.509), RFC 5208
// (PKCS #8), RFC 7468 (PEM), X.690 (DER), PKWARE's APPNOTE (zip), Android's APK Signature Scheme
// v2 (source.android.com/docs/security/features/apksigning/v2) and the binary XML layout of
// Android's ResourceTypes.h (format only; no code). No third-party code (R1).
//
// The pieces:
// - apk_sha256*: SHA-256.
// - apk_bn*: unsigned big integers of up to APK_BN_MAX 32-bit limbs (4224 bits), Montgomery
//   exponentiation for odd moduli. Not constant time: keys are made and used on the build machine.
// - apk_rsa_*: RSA key generation (e = 65537, two primes of bits/2 with the top two bits set,
//   trial division then 8 Miller-Rabin rounds, d = e^-1 mod lcm(p-1, q-1)), PKCS #1 v1.5 SHA-256
//   signatures (the encoded message is rebuilt and compared byte for byte when verifying).
// - apk_der_*, apk_key_*: DER, the SubjectPublicKeyInfo, a self-signed X.509 v1 certificate
//   (sha256WithRSAEncryption) and the private key as unencrypted PEM PKCS #8 (read: PKCS #8 or
//   PKCS #1), so OpenSSL can check a key made here and a key from elsewhere can be used.
// - apk_manifest_write / apk_axml_dump: AndroidManifest.xml in Android's binary XML (UTF-16 string
//   pool, resource map, android: attributes sorted by resource id, then plain ones) and a dumper
//   that validates every chunk and prints the tree as text.
// - apk_zip_*: a stored-only zip writer (fixed 1980-01-01 time stamps, each entry's data aligned
//   with an 0xD935 extra field as apksigner writes it) and a reader that checks every local header
//   against the central directory and every CRC-32.
// - apk_sign_v2 / apk_verify_v2: the APK Signing Block with one v2 signer (algorithm 0x0103,
//   RSASSA-PKCS1-v1_5 with SHA-256; content digest over 1 MiB chunks of the entries, the central
//   directory and the end record with its directory offset set to the block's) and a verifier
//   that checks everything Android's v2 verifier does for this layout.
// - apk_build: manifest, entries in a fixed order, signing: the whole APK step of `build android`.
//
// Memory: outputs go to an apk_buf (caller memory; `overflow` set instead of writing past `cap`).
// Temporaries are on the stack (at most about 70 KiB per call) or in the output buffer.
#ifndef BMF_TOOLS_APK_H
#define BMF_TOOLS_APK_H

// ---------------------------------------------------------------- output buffer
typedef struct apk_buf {
    u8* data;
    i64 len;
    i64 cap;
    b32 overflow;   // a write did not fit (nothing past cap was written)
} apk_buf;

static inline apk_buf apk_buf_make(void* memory, i64 cap) { apk_buf b = { (u8*)memory, 0, cap, 0 }; return b; }

// ---------------------------------------------------------------- SHA-256
typedef struct apk_sha256_state {
    u32 state[8];
    u64 length;      // bytes hashed so far
    u8 block[64];
    i32 used;        // bytes in block
} apk_sha256_state;

void apk_sha256_init(apk_sha256_state* h);
void apk_sha256_update(apk_sha256_state* h, const void* data, i64 len);
void apk_sha256_final(apk_sha256_state* h, u8 out[32]);
void apk_sha256(const void* data, i64 len, u8 out[32]);

// ---------------------------------------------------------------- big integers
enum { APK_BN_MAX = 132 };
typedef struct apk_bn {
    u32 v[APK_BN_MAX];   // little-endian limbs
    i32 n;               // limbs in use: v[n - 1] != 0, or n == 0 for zero
} apk_bn;

void apk_bn_from_u32(apk_bn* r, u32 value);
// Big-endian bytes (leading zeros allowed). 0 when the value needs more than APK_BN_MAX limbs.
b32 apk_bn_from_bytes(apk_bn* r, const u8* bytes, i64 len);
// Big-endian, left-padded with zeros to exactly `len` bytes. 0 when the value does not fit.
b32 apk_bn_to_bytes(const apk_bn* a, u8* out, i64 len);
i32 apk_bn_bits(const apk_bn* a);
i32 apk_bn_cmp(const apk_bn* a, const apk_bn* b);   // -1, 0, 1
// q = a / m, r = a % m (either may be 0). m != 0. Bitwise long division: O(bits(a) * limbs).
void apk_bn_divmod(apk_bn* q, apk_bn* r, const apk_bn* a, const apk_bn* m);
// r = base^exponent mod m for odd m > 1 (Montgomery, left to right). base may be >= m.
void apk_bn_modexp(apk_bn* r, const apk_bn* base, const apk_bn* exponent, const apk_bn* m);

// ---------------------------------------------------------------- random bytes
// A SHA-256 counter stream from a 32-byte seed: block i = SHA-256(seed || i as u64 LE). The
// caller seeds it (build.c: the CPU's RDSEED/RDRAND; tests: fixed seeds for repeatable keys).
typedef struct apk_random {
    u8 seed[32];
    u64 counter;
    u8 block[32];
    i32 used;        // bytes of block already handed out (32 = empty)
} apk_random;

void apk_random_init(apk_random* r, const u8 seed[32]);
void apk_random_bytes(apk_random* r, u8* out, i64 len);

// ---------------------------------------------------------------- RSA
typedef struct apk_rsa_key {
    apk_bn n, e, d, p, q, dp, dq, qinv;   // public key: n, e; the rest private (PKCS #1 names)
    i32 bits;                              // bits of n
} apk_rsa_key;

// Miller-Rabin with `rounds` random bases after trial division by the primes below 2000.
// 1 for "probably prime". w > 3.
b32 apk_bn_probably_prime(const apk_bn* w, i32 rounds, apk_random* random);
// A new key of `bits` (1024..4096, a multiple of 64) with e = 65537. 0 on a bad size.
b32 apk_rsa_generate(apk_rsa_key* key, i32 bits, apk_random* random);
// Checks the private fields against each other: n = pq, both prime (Miller-Rabin), e d = 1 mod
// lcm(p-1, q-1), dp, dq and qinv. 0 with `why` set when a rule fails.
b32 apk_rsa_check(const apk_rsa_key* key, apk_random* random, const char** why);
// RSASSA-PKCS1-v1_5 with SHA-256 of a 32-byte digest; `out` gets (bits + 7) / 8 bytes. The
// signature is verified with the public key before returning (a fault check). 0 on failure.
b32 apk_rsa_sign_sha256(const apk_rsa_key* key, const u8 digest[32], u8* out);
b32 apk_rsa_verify_sha256(const apk_bn* n, const apk_bn* e, const u8 digest[32], const u8* signature, i64 signature_len);

// ---------------------------------------------------------------- DER, certificate, key file
// A DER element: `tag` and its content (inside `data`).
typedef struct apk_der {
    u8 tag;
    const u8* content;
    i64 len;
} apk_der;

// Reads one element at data[*at] (definite lengths up to 4 bytes), advancing *at past it.
b32 apk_der_read(const u8* data, i64 len, i64* at, apk_der* out);
// SubjectPublicKeyInfo (rsaEncryption) of the key's n and e.
void apk_der_public_key(const apk_rsa_key* key, apk_buf* out);
// Reads n and e from a SubjectPublicKeyInfo.
b32 apk_der_read_public_key(const u8* data, i64 len, apk_bn* n, apk_bn* e);
// The SubjectPublicKeyInfo inside an X.509 certificate (pointer into `cert`).
b32 apk_der_certificate_public_key(const u8* cert, i64 len, const u8** spki, i64* spki_len);
// A self-signed X.509 v1 certificate for the key: subject = issuer = "CN=<common_name>", serial
// = the first 8 bytes of SHA-256(n) (top bit cleared), valid 2026-01-01 to 2056-01-01 (Android
// ignores the dates of APK signing certificates), signed sha256WithRSAEncryption. Deterministic:
// the same key always gives the same certificate (so an installed app keeps its signer).
b32 apk_x509_self_signed(const apk_rsa_key* key, const char* common_name, apk_buf* out);
// The key as PEM "PRIVATE KEY" (PKCS #8, unencrypted, RSAPrivateKey inside). Private material:
// write it only to the key file, never to a log.
void apk_key_write_pem(const apk_rsa_key* key, apk_buf* out);
// Reads a PEM "PRIVATE KEY" (PKCS #8) or "RSA PRIVATE KEY" (PKCS #1) text. 0 with `why` set.
b32 apk_key_read_pem(const u8* text, i64 len, apk_rsa_key* key, const char** why);

// ---------------------------------------------------------------- manifest (binary XML)
typedef struct apk_manifest_desc {
    const char* package;        // "org.bmf.hello"
    const char* label;          // the launcher label (a plain string: the APK has no resources)
    const char* lib_name;       // NativeActivity's android.app.lib_name: "bmf" loads libbmf.so
    i32 version_code;
    const char* version_name;
    i32 min_sdk, target_sdk;
    b32 debuggable;
} apk_manifest_desc;

// <manifest package versionCode versionName> <uses-sdk min target/> <uses-permission VIBRATE/> (3-32b)
// <application label hasCode=false
// debuggable extractNativeLibs=false> <activity android.app.NativeActivity label exported=true
// configChanges=0x1ff0> <meta-data android.app.lib_name/> <intent-filter> MAIN, LAUNCHER.
void apk_manifest_write(const apk_manifest_desc* desc, apk_buf* out);
// Validates a binary XML file chunk by chunk and prints it as indented text, one node or attribute
// per line (`E: manifest`, `A: android:minSdkVersion(0x0101020c)=26`, `A: package="..."`). 0 with
// `why` set on the first malformed part.
b32 apk_axml_dump(const u8* data, i64 len, apk_buf* text, const char** why);

// ---------------------------------------------------------------- zip
typedef struct apk_zip_input {
    const char* name;
    const u8* data;
    i64 size;
    i32 align;   // the data's offset in the file is a multiple of this (1 = none; powers of two)
} apk_zip_input;

// Stored entries, the central directory and the end record into `out` (which it resets).
// Returns the central directory's offset, or -1 (overflow, a name over 65535 bytes, > 65535 entries).
i64 apk_zip_write(const apk_zip_input* entries, i32 count, apk_buf* out);

typedef struct apk_zip_entry {
    char name[256];
    u32 method;          // 0 stored, 8 deflated
    u32 crc32;
    i64 size;            // uncompressed
    i64 compressed;
    i64 header_offset;   // local header
    i64 data_offset;
} apk_zip_entry;

typedef struct apk_zip_info {
    i64 central_offset, central_size, end_offset;
    i32 entry_count;
} apk_zip_info;

// Lists up to `cap` entries, checking: one end record at the end (no comment, no zip64), every
// central entry inside the file, local header name and sizes equal to the central ones, data
// inside the file before the central directory (or the signing block), the CRC-32 of stored data.
// 0 with `why` set.
b32 apk_zip_read(const u8* data, i64 len, apk_zip_entry* entries, i32 cap, apk_zip_info* info, const char** why);
u32 apk_crc32(u32 crc, const u8* data, i64 len);

// ---------------------------------------------------------------- APK Signature Scheme v2
enum { APK_SIG_V2_BLOCK_ID = 0x7109871a, APK_SIG_RSA_PKCS1_SHA256 = 0x0103 };

// The APK content digest of a zip whose signing block (if any) is `block_len` bytes right before
// the central directory: SHA-256 chunks of 1 MiB over [0, central_offset - block_len), the
// central directory, and the end record with its directory offset replaced by
// central_offset - block_len; then SHA-256(0x5a || chunk count || chunk digests).
b32 apk_v2_content_digest(const u8* data, i64 len, i64 block_len, u8 out[32], const char** why);
// Signs the unsigned zip in `zip` (from apk_zip_write) into `out`: entries, the signing block (one
// v2 signer: the content digest, `certificate`, no additional attributes, the PKCS #1 signature
// over the signed data, the key's SubjectPublicKeyInfo), central directory, end record with the
// moved directory offset.
b32 apk_sign_v2(const u8* zip, i64 zip_len, const apk_rsa_key* key, const u8* certificate, i64 certificate_len, apk_buf* out, const char** why);

typedef struct apk_verify_info {
    i32 signers;
    i64 block_offset, block_size;    // the APK Signing Block (offset of its first byte; total bytes)
    u8 certificate_sha256[32];       // of the first signer's first certificate
    i32 key_bits;
} apk_verify_info;

// Verifies the v2 signature the way Android does for this layout: the block found right before
// the central directory (magic, both sizes), the v2 pair, every signer: a supported algorithm
// (0x0103 only here), the signature over the signed data with the signer's public key, the same
// algorithms in digests and signatures, the content digest recomputed, the first certificate's
// public key equal to the signer's. 0 with `why` set.
b32 apk_verify_v2(const u8* data, i64 len, apk_verify_info* info, const char** why);

// ---------------------------------------------------------------- the APK step
typedef struct apk_build_desc {
    apk_manifest_desc manifest;
    const u8* library; i64 library_size;   // lib/arm64-v8a/lib<lib_name>.so, stored at a 16 KiB boundary
    const u8* pak; i64 pak_size;           // assets/game.pak, stored at a 4 KiB boundary (0 = none)
    const apk_rsa_key* key;
    const u8* certificate; i64 certificate_len;
} apk_build_desc;

// AndroidManifest.xml (stored), lib/arm64-v8a/lib<lib_name>.so, assets/game.pak, signed (v2).
// `scratch` holds the unsigned zip (at least the APK's size plus 64 KiB). 0 with `why` set.
b32 apk_build(const apk_build_desc* desc, apk_buf* scratch, apk_buf* out, const char** why);

#endif
