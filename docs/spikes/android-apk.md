# Spike 3-30: Android packaging route B and an NDK-free library

Date: 2026-12-06. Toolchain: clang 23.1.6 and ld.lld on Windows (no compiler-rt for Android, no NDK, no SDK build tools, no JDK). No phone, no `adb` on this machine (O-8): everything below is checked here; installing and starting is the owner's (**Owner hardware**, end of this report). Spike code: `spikes/android/` (throwaway): `imports.txt` (the stub list), `main.c` (the NativeActivity library), `exe.c` (a plain executable, the 3-31 headless runner's shape), `apk_spike.c` (a CRT-free Windows program that writes the APK with `tools/apk`), `build.sh` (Git Bash: stubs, links, facts, APK). Outputs in the git-ignored `spikes/android/out/`.

## Result: route B (A-17) works as far as it can be checked without a phone

A `--target=aarch64-linux-android26` shared library built without the NDK (our own declarations, stubs generated from our own list, `-nostdlib`) links with `-z defs` against four stub libraries, exports only `ANativeActivity_onCreate`, imports only `__android_log_write`, has three `PT_LOAD` segments aligned to 16 KiB and no `TEXTREL`. Our own tool (`tools/apk`, about 1 800 lines with its header: SHA-256, big integers, RSA, DER, X.509, PEM, binary XML, stored zip, APK Signature Scheme v2) writes a 22 115-byte APK from it: `AndroidManifest.xml` (binary XML, stored), `lib/arm64-v8a/libbmf.so` stored at offset 16 384, `assets/game.pak` stored at offset 20 480, and a v2 signing block (1 377 bytes) with one RSA-2048 signer. Every independent check available here agrees with our own readers and verifier (section "Independent checks"). What only a phone proves is listed under "Open risks".

The APK writer is not spike code: it is `tools/apk/apk.{h,c}`, which 3-31 includes into build.c, with its unit tests (`tests/test_apk.c`, `apk.*`, 8 tests) in the runner from the start. The spike's own throwaway code is the stub script, the two native sources and the driver.

## Exact recipe

Stub list (`imports.txt`; one line per soname in DT_NEEDED order, `<soname> [<symbol> ...]`):
```
libc.so       pthread_create pthread_join pthread_attr_init pthread_attr_setstacksize pthread_attr_destroy
libdl.so      dlopen dlsym dlerror
libandroid.so ANativeActivity_finish
liblog.so     __android_log_write
```
No symbol versions: unlike glibc (3-20), bionic's linker binds an unversioned reference to a library's default version (`check_symbol_version` accepts any version when the reference has none; binaries from old NDKs carry no versions and still load). So the stubs need no version scripts, and a wrong version name cannot break loading. On bionic `dlopen`/`dlsym`/`dlerror` live in `libdl.so` and `pthread_*` in `libc.so` (API 26+).

Stub generation (per soname, 0.1 s each): a C file with `void <symbol>(void); void <symbol>(void) {}` per symbol, then
```
clang --target=aarch64-linux-android26 -fuse-ld=lld -nostdlib -ffreestanding -fPIC -O1 -shared
      -Wl,-soname,<soname> -Wl,--hash-style=gnu -Wl,--build-id=none <soname>.c -o stubs/<soname>
```
Compile (the spike's flags; 3-31 adds the runtime's D-09 set):
```
--target=aarch64-linux-android26 -std=c11 -ffreestanding -nostdlib -fno-builtin -fPIC -fvisibility=hidden
-fno-stack-protector -fstack-clash-protection -ffp-contract=off -fno-fast-math -fno-asynchronous-unwind-tables
-fno-unwind-tables -mno-outline-atomics -Wall -Wextra -Werror -O2
```
Link of the library (`libbmf.so`):
```
clang --target=aarch64-linux-android26 -fuse-ld=lld -nostdlib -shared -Wl,-soname,libbmf.so -Wl,-z,defs -Wl,-z,now
      -Wl,-z,relro -Wl,-z,noexecstack -Wl,--gc-sections -Wl,--hash-style=gnu -Wl,--build-id=sha1
      -Wl,-z,max-page-size=16384 main.o stubs/libc.so stubs/libdl.so stubs/libandroid.so stubs/liblog.so -o libbmf.so
```
The clang driver turns that into (`-v`):
```
ld.lld -EL --fix-cortex-a53-843419 -z now -z relro -z max-page-size=16384 --no-rosegment --pack-dyn-relocs=android
       --hash-style=gnu --eh-frame-hdr -m aarch64linux -shared -o libbmf.so -soname libbmf.so -z defs -z now -z relro
       -z noexecstack --gc-sections --hash-style=gnu --build-id=sha1 -z max-page-size=16384 main.o stubs/...
```
So for an Android target clang 23 already adds `-z max-page-size=16384`, the Cortex-A53 erratum 843419 workaround and Android's packed relocations (APS2, `DT_ANDROID_RELA`, read by bionic since API 23); we pass `-z max-page-size=16384` ourselves anyway so a driver change cannot lower it silently, and the check reads the result. `-z defs` makes the shared library's link fail on any symbol the stubs do not define (a shared link allows undefined symbols by default).

Link of the executable (`game`, the headless runner for `adb shell` in 3-31):
```
clang --target=aarch64-linux-android26 -fuse-ld=lld -nostdlib -pie -Wl,-e,_start -Wl,-z,now -Wl,-z,relro
      -Wl,-z,noexecstack -Wl,--gc-sections -Wl,--hash-style=gnu -Wl,--build-id=sha1 -Wl,-z,max-page-size=16384
      exe.o stubs/libc.so stubs/libdl.so -o game
```
The driver adds `-dynamic-linker /system/bin/linker64` for `-pie`. `_start` is ours (`mov x29, #0; mov x30, #0; mov x0, sp; bl spike_main; brk #0`): argc, argv, envp and auxv are on the stack as on Linux; bionic's `linker64` initializes libc.so (its TLS, the main thread's TCB) before jumping to the entry, as glibc's ld.so does (spike 3-20); `__libc_init` (what NDK executables enter through) would add only atexit handling and the exe's own constructors.

## llvm-readobj facts

`libbmf.so` (3 888 bytes, `-O2`):
- Program headers: `PT_LOAD` x3 with `Alignment: 16384` (R E at offset 0x0, RW at 0x550/0x4550, RW at 0x680/0x8680: offset and address agree modulo 16 KiB), `PT_DYNAMIC`, `PT_GNU_RELRO`, `PT_GNU_STACK` (RW, not executable), `PT_NOTE` (the build id). No `PT_INTERP`.
- Dynamic table: `NEEDED` libc.so, libdl.so, libandroid.so, liblog.so (in the list's order); `SONAME` libbmf.so; `FLAGS BIND_NOW`; `FLAGS_1 NOW`; `GNU_HASH`; no `TEXTREL`.
- Dynamic symbols: undefined `__android_log_write` only (in the stub list); defined `ANativeActivity_onCreate` only.
- Planted, caught: outline atomics left on (clang's default for aarch64 Android without `-mno-outline-atomics`): the link fails with `ld.lld: error: undefined symbol: __aarch64_ldadd4_acq_rel >>> referenced by main.c` (the `__atomic_fetch_add` of `main.c`; a compare-and-swap names `__aarch64_cas4_acq_rel`). With `-z max-page-size=4096` the three `PT_LOAD`s read `Alignment: 4096`: what 3-31's check must refuse (such a library does not load on 16 KiB-page devices, Android 15+).

`game` (2 960 bytes): `PT_INTERP` `/system/bin/linker64` (`--string-dump=.interp`), `PT_LOAD` x2 with `Alignment: 16384`, `NEEDED` libc.so and libdl.so, `FLAGS_1 NOW PIE`, undefined `dlerror` only, no exports.

## The APK

Listing (our reader, `out/listing.txt`):
```
AndroidManifest.xml      stored size 1968 data_offset 56
lib/arm64-v8a/libbmf.so  stored size 3888 data_offset 16384 (16 KiB aligned)
assets/game.pak          stored size 41   data_offset 20480 (4 KiB aligned)
```
- Every entry is stored (method 0) with fixed 1980-01-01 time stamps, so the same inputs give the same bytes. The library's data starts at a 16 KiB boundary (the largest Android page size): with `android:extractNativeLibs="false"` the platform maps it straight from the APK (API 23+; the install fails if it is compressed or misaligned). The pak starts at 4 KiB: `AAsset_getBuffer` maps a stored asset (3-32a). Padding goes into an `0xD935` extra field of the local header, the form apksigner writes.
- `AndroidManifest.xml` (our dump, `out/manifest.txt`): `<manifest package="org.bmf.spike" versionCode=1 versionName="0.1">`, `<uses-sdk minSdkVersion=26 targetSdkVersion=34>`, `<application label hasCode=false debuggable=true extractNativeLibs=false>`, `<activity android:name="android.app.NativeActivity" label exported=true configChanges=0x1ff0>` with `<meta-data android.app.lib_name="bmf">` and the MAIN/LAUNCHER intent filter. Binary XML as aapt2 writes it: a UTF-16 string pool whose first 12 strings are the `android:` attribute names in resource-id order, a resource map of those 12 ids (`android.R.attr`), one namespace, attributes per element sorted by resource id with the plain `package` last. No `resources.arsc`: the label is a plain string and there is no icon or theme reference.
- Signing: APK Signature Scheme v2 only, one signer, algorithm 0x0103 (RSASSA-PKCS1-v1_5 with SHA-256), a 2048-bit key with e = 65537, a self-signed X.509 v1 certificate (sha256WithRSAEncryption, CN only, valid 2026-01-01 to 2056-01-01). minSdk 26 means v1 (JAR) signing is not needed (v2 is verified from API 24 on), and v3 adds only key rotation.

### Why RSA PKCS #1 v1.5 with SHA-256

A-17 names "our own SHA-256 and RSA". Among the v2 algorithms (0x0101 RSA-PSS, 0x0103 RSA PKCS #1 v1.5, 0x0201 ECDSA P-256, all SHA-256, all accepted from API 24), 0x0103 is the least code that is fully testable: a signature is a deterministic function of key and message (no nonce as in ECDSA, where a deterministic nonce needs RFC 6979's HMAC-DRBG plus P-256 field and point arithmetic; no random salt and MGF1 as in PSS), so our signature of a test message must equal OpenSSL's byte for byte, and it did (`apk.rsa_openssl`). RSA also needs only one big-integer routine set (Montgomery exponentiation) for signing, verifying and Miller-Rabin. 2048 bits is what Android's own debug keys use; verification costs about 1 ms here.

## Independent checks (all passed; none is part of a build, D-05)

On this machine there is no JDK, `apksigner`, `jarsigner`, `keytool`, `aapt2` or `zipalign` (checked: `where`, no `%LOCALAPPDATA%\Android`; WSL has none either). WSL has Python 3.12.3 and OpenSSL 3.0.13, used by hand only:
- Python `zipfile` (CPython's reader): `testzip()` clean; the three entries `compress_type=0`, the same data offsets as our reader (16 384 and 20 480), CRC-32s match.
- A Python re-implementation of the v2 content digest from the scheme's description (1 MiB chunks with `0xa5`, top hash with `0x5a`, the end record's directory offset replaced by the block's): equals the digest inside the signed data.
- A Python walk of the binary XML: the same elements, attribute names, resource ids and values as our dumper.
- OpenSSL: `openssl rsa -check` on the key our code generated: `RSA key ok` (p and q prime, d, dP, dQ, qInv consistent); `openssl dgst -sha256 -verify` of the signer's signed data with the signer's public key (`openssl pkey -pubin -inform DER` reads our SubjectPublicKeyInfo): `Verified OK`; `openssl verify -check_ss_sig` of our certificate: `OK` (`openssl x509 -text`: Version 1, sha256WithRSAEncryption, 2048 bit).
- GNU `readelf -lW -dW` in WSL on `libbmf.so`: the same three `LOAD` segments with alignment 0x4000, the four `NEEDED`, no `TEXTREL`, `Machine: AArch64`.
- Unit tests (`build test unit.apk`, 8/8): SHA-256 against FIPS 180-2's examples (one block, two blocks, one million `a` in pieces) and the empty message; division, exponentiation and Miller-Rabin against Mersenne primes and known composites (Carmichael numbers, M67, F7); RSA against an OpenSSL key and signature (generated here, labeled as such in the test: not a published vector); our PKCS #8 PEM of that key is byte-identical to OpenSSL's file; key generation (deterministic from a seed, 1.2 s for 2048 bits in the -O0 + UBSan runner); the certificate's self-signature; the manifest dump against a hand-checked text; zip and v2 tampering (each digested section, the certificate, the signature, the public key, the block sizes, the magic, a foreign certificate).

## Numbers

- `build.sh` (stubs, five links, the driver build and its run, key generation included): 1.8 s.
- Sizes: `libbmf.so` 3 888 bytes, `game` 2 960, stubs 1 888..2 256 bytes each, APK 22 115 (16 384 of it is the alignment of the library's entry), signing block 1 377.

## Open risks (only a phone proves these)

1. An APK without `resources.arsc` and without `classes.dex`: believed fine (`hasCode="false"`; the asset manager treats a missing resource table as empty), not yet seen installing. Fallback: a minimal resource table with only the package name.
2. Unversioned references into bionic's versioned libraries: by bionic's lookup rule they bind to the default version.
3. Our own `_start` under `/system/bin/linker64` (no `__libc_init`): libc.so is initialized by the linker before the entry; not yet run. Fallback as D-03 describes: `_start` calls `__libc_init` (a new proposal, R8).
4. The binary XML accepted by the package parser (attribute order, UTF-16 pool, no `compileSdkVersion` attributes, no `platformBuildVersionCode`).
5. `extractNativeLibs="false"` with the 16 KiB-aligned stored library (the documented requirement; seen only on the listing here).
6. targetSdk 34 behaviors on newer Android (edge-to-edge only from 35; `exported` is explicit as 31+ requires).

## Owner hardware (O-8)

From the framework root, with a phone on USB debugging and `adb` on PATH:
```
adb install -r spikes/android/out/spike.apk
adb logcat -c
adb shell am start -n org.bmf.spike/android.app.NativeActivity
adb logcat -d -s bmf
```
Expected: `Success` from the install, and the line `I bmf : spike 3-30: ANativeActivity_onCreate reached (NDK-free, own APK writer)`. The activity then shows an empty window (the spike sets no callbacks); `adb uninstall org.bmf.spike` removes it. Optionally `adb push spikes/android/out/game /data/local/tmp/`, `adb shell chmod 755 /data/local/tmp/game` and `adb shell /data/local/tmp/game a b` print `spike 3-30 exe: argc 3, dlerror ok`. If the install fails, the `adb install` message (for example `INSTALL_PARSE_FAILED_...` or `INSTALL_FAILED_INVALID_APK`) names the rule.
