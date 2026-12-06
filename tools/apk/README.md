# tools/apk

Android APK writing, signing and checking, our own (D-02 as amended by A-17, route B: no SDK build tools, no JDK, no third-party code). **Done: 3-30** `apk.{h,c}` (SHA-256, big integers, RSA, DER/X.509/PEM, binary XML manifest, stored zip, APK Signature Scheme v2, the APK step) and its unit tests (`tests/test_apk.c`, `apk.*`), used by spike 3-30 (`spikes/android/`, report `docs/spikes/android-apk.md`).

## Use
- Included after `bmf.h` and `base_builtins.c` by the test runner (`tools/test/test_main.c`) and by 3-31's `build android` (build.c). No OS calls: every function works on caller memory (`apk_buf`, stack temporaries).
- `apk_build(desc, scratch, out, &why)`: AndroidManifest.xml from `apk_manifest_desc` (task 3-32b: with `<uses-permission android:name="android.permission.VIBRATE"/>` for `bmf_vibrate`), `lib/arm64-v8a/lib<lib_name>.so`, `assets/game.pak`, signed with one v2 signer. `apk_verify_v2` and `apk_zip_read` read it back; `apk_axml_dump` prints the manifest.
- Keys: `apk_rsa_generate` (from an `apk_random` the caller seeds), `apk_key_write_pem` / `apk_key_read_pem` (unencrypted PKCS #8 `PRIVATE KEY`, or PKCS #1 `RSA PRIVATE KEY` when reading), `apk_x509_self_signed` (the certificate, a function of the key).

## Invariants
- Written from public specifications only (FIPS 180-4, RFC 8017, FIPS 186-4 C.3, RFC 5280, RFC 5208, RFC 7468, X.690, PKWARE APPNOTE, Android's APK Signature Scheme v2 page, the binary XML layout of Android's ResourceTypes.h).
- Deterministic: the same library, pak, manifest fields and key give a byte-identical APK (fixed zip time stamps 1980-01-01, deterministic PKCS #1 v1.5 signatures, a certificate derived from the key: serial = SHA-256(n)[0..8), fixed validity 2026-01-01..2056-01-01).
- Signing: v2 only, algorithm 0x0103 (RSASSA-PKCS1-v1_5, SHA-256), RSA 1024..4096 bits (2048 in use), e = 65537. minSdk 26 needs no v1 (JAR) signature; v3 only adds key rotation. A signature is verified with the public key before it is used (fault check).
- Key generation: two primes of bits/2 with the top two bits set (n has exactly `bits` bits), e not dividing p-1 or q-1, trial division by the primes below 2000 then 8 Miller-Rabin rounds, |p - q| > 2^(bits/2 - 100), d = e^-1 mod lcm(p-1, q-1) with d > 2^(bits/2) (as OpenSSL 3; `apk.rsa_openssl` checks d, dP, dQ, qInv against OpenSSL's for the same primes). Randomness comes from the caller (build.c: the CPU's RDSEED/RDRAND).
- Zip: stored entries only, no zip64, no comment, no data descriptors; an entry's data aligned with an 0xD935 extra field (apksigner's form): the library at 16 KiB (the largest Android page size; `extractNativeLibs="false"` maps it from the APK), the pak at 4 KiB, the manifest at 4. The reader refuses any mismatch between a local header and the central directory and checks every stored entry's CRC-32.
- Binary XML: a UTF-16 string pool whose first strings are the `android:` attribute names in resource-id order, a resource map of exactly those ids, one namespace, attributes sorted by resource id with plain ones (`package`) last (the framework reads attributes in id order). The dumper validates every chunk, index and order and refuses anything else.
- Private key material is never printed: the PEM writer and reader clear their stack buffers; callers write the key only to its file.

## Data layout
- `apk_bn`: 132 little-endian 32-bit limbs (4224 bits) plus the used count; limbs above the count are zero. Montgomery contexts hold the modulus, -m^-1 mod 2^32, R^2 mod m and R mod m.
- The APK: [local header + data]* (manifest, library, pak), the APK Signing Block (u64 size, one ID-value pair 0x7109871a, u64 size, "APK Sig Block 42"), the central directory, the end record (its directory offset moved past the block).

## Hot paths (build time only)
- SHA-256 of the APK in 1 MiB chunks (one pass); RSA signing is one 2048-bit Montgomery exponentiation (no CRT). Key generation runs once per machine (1.2 s for 2048 bits in the -O0 + UBSan runner).

## Limits
- At most 64 zip entries, entry names under 256 bytes when read, files under 4 GiB; manifest strings ASCII (checked by `apk_build`); keys 1024..4096 bits.
- Not proven until a phone installs an APK (3-30's open risks): no `resources.arsc`, unversioned bionic references, the manifest as the package parser reads it.
