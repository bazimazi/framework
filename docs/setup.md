# Machine setup

bmf needs only the clang/LLVM toolchain and the Windows SDK import libraries (D-02, D-05). Nothing else is installed or downloaded by the build.

## 1. LLVM (exact version pinned in `toolchain.txt`)

```
winget install --id LLVM.LLVM -e --version 23.1.6
```

Default install path: `C:\Program Files\LLVM\bin`. The build program finds clang through the `CLANG` env var, then `PATH`, then that default path. Adding it to `PATH` is optional.

A different LLVM version is a determinism event (D-37 rule 14): do not upgrade without the owner, and update `toolchain.txt` only together with a full golden re-verification on every target.

## 2. Windows SDK

Needed for import libraries only (`kernel32.lib`, `user32.lib`, `gdi32.lib`, `ole32.lib`, `d3d11.lib`, `dxgi.lib`, `avrt.lib`, `ntdll.lib`). No SDK headers are used by the runtime.

Install through the Visual Studio Installer ("Windows 11 SDK") or `winget install Microsoft.WindowsSDK.10.0.26100`. Expected path:

```
C:\Program Files (x86)\Windows Kits\10\Lib\10.0.26100.0\um\x64
```

The build program picks the newest folder under `Windows Kits\10\Lib`. Override with the `BMF_WINSDK` env var (path to the `um\x64` folder).

## 3. System components (ship with Windows)

- `C:\Windows\System32\D3DCompiler_47.dll`: build-time HLSL compiler (D-14).
- `C:\Windows\System32\d3d10warp.dll`: WARP software rasterizer for headless rendering and golden images.
- `C:\Windows\System32\XInput1_4.dll`: gamepads.
- Microsoft Edge (or Chrome): headless web tests (D-04).

## 4. Verify

Run from a Git Bash or PowerShell prompt:

```
"C:\Program Files\LLVM\bin\clang.exe" --version          # first line must match toolchain.txt
dir "C:\Program Files\LLVM\bin\lld-link.exe"              # must exist
dir "C:\Program Files\LLVM\bin\wasm-ld.exe"               # must exist
"C:\Program Files\LLVM\bin\clang.exe" --print-targets     # must list wasm32 and x86-64
dir "C:\Program Files\LLVM\lib\clang\23\lib\windows\clang_rt.builtins-x86_64.lib"
```

Note: LLVM's Windows installer ships compiler-rt builtins for x86_64 Windows only. There are no wasm32 builtins; the runtime provides what it needs itself (see `docs/spikes/wasm32.md`).

## 5. Bootstrap the build program

```
bootstrap.bat            (PowerShell: .\bootstrap.bat; builds build.exe, CRT-free, no Visual Studio needed)
```

Re-run it after every change to `build.c`. `build win64 debug games/_empty` checks the whole pipeline (clang, SDK, linker) in about 0.3 s.

## 6. Optional: Visual Studio C++ headers

`build test` runs a host check (`vtable_slots`) that compares the hand-written COM declarations in `src/platform/win32/win32_api.h` with the Windows SDK headers. It needs the MSVC C headers of a Visual Studio install (the newest `VC\Tools\MSVC\<ver>`, or the `BMF_MSVC` env var pointing at that folder). Without them the check is skipped and says so; nothing else needs Visual Studio.

## 7. Optional: WSL2 for Linux runs (task 3-21)

Linux binaries (`build linux64`) are cross-built on Windows with the pinned clang and `ld.lld` (no Linux SDK, no compiler-rt: the link stubs come from `src/platform/linux/linux_imports.txt`). Running them needs WSL2 with a glibc distro:
- `wsl --install -d Ubuntu` (checked with Ubuntu 24.04, glibc 2.39). WSLg gives X11 and Wayland for windowed runs (task 3-24 onward); lavapipe (`mesa-vulkan-drivers`) is the Vulkan device in WSL (3-27).
- The distro name is `Ubuntu` unless the `BMF_WSL_DISTRO` env var names another one.
- build.c runs Linux programs as `wsl.exe -d <distro> -- <command>` with `C:\` mapped to `/mnt/c/`. A line `wsl: Failed to mount E:\, see dmesg for more details` (a drive WSL cannot mount) is harmless; build.c filters wsl.exe's own `wsl: ` lines.
- Without WSL or the distro, the checks that run Linux binaries (`linux_help`) pass with `"skipped":REASON`; the build and the ELF checks (`linux_elf`) need nothing from WSL.
- Optional (O-7, task 3-36): `sudo apt install qemu-user libc6-arm64-cross` in the distro turns on the arm64 pre-gate `golden.<g>.<replay>.arm64_emu` (each golden replay on the `build linux-arm64` build under `qemu-aarch64 -L /usr/aarch64-linux-gnu`); without them it is skipped with that reason. `BMF_QEMU_AARCH64` and `BMF_AARCH64_SYSROOT` (WSL paths) point elsewhere.

## 7a. Optional: Android (tasks 3-30, 3-31; O-8)

`build android debug|release games/<g>` needs nothing beyond the pinned clang and `ld.lld`: no NDK, no SDK build tools, no JDK (A-17 route B; the APK is written and signed by `tools/apk`). Installing and running needs only `adb` from the Android SDK platform tools and a phone (arm64, Android 10 or later, USB debugging on).
- The debug signing key is `keys/android_debug.pem` (git-ignored), made by the first `build android` from the CPU's RDSEED. To sign with your own key instead, set `BMF_ANDROID_KEY` to an unencrypted PEM RSA key (`openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:2048 -out my.pem`, or `-----BEGIN RSA PRIVATE KEY-----` files); a Java keystore cannot be read. An app installed with one key must be uninstalled before an APK signed with another installs.
- Install and start: `adb install -r out/<g>/android-arm64-debug/game.apk`, `adb shell am start -n org.bmf.<g>/android.app.NativeActivity` (a game folder not starting with a letter gets a `g`: `org.bmf.g_assets`), `adb logcat -s bmf`.
- The headless runner: `adb push out/<g>/android-arm64-debug/game /data/local/tmp/`, the same for `game.pak` when the game has one, `adb shell chmod 755 /data/local/tmp/game` (a push from Windows carries no execute bit), then `adb shell /data/local/tmp/game --help`.
- The unit tests on the phone (task 3-32): `build test host.android_build` builds `out/test/android-arm64-debug/test`. The tests read the framework's files relative to the root, and the runner finds the root from its own folder, so copy the tree and keep the runner at its place: from Git Bash in the framework folder `tar -cf ../bmf_tree.tar tests games shaders tools src/bmf.h API.md`, `adb shell mkdir -p /data/local/tmp/bmf/out/test/android-arm64-debug`, `adb push ../bmf_tree.tar /data/local/tmp/bmf/`, `adb push out/test/android-arm64-debug/test /data/local/tmp/bmf/out/test/android-arm64-debug/`, `adb shell "cd /data/local/tmp/bmf && tar xf bmf_tree.tar && chmod 755 out/test/android-arm64-debug/test && ./out/test/android-arm64-debug/test --no-host-checks > units.txt 2>&1; tail -1 units.txt"` (the last line is `{"tests":N,"passed":P,...}`; `adb pull /data/local/tmp/bmf/units.txt` for the failing lines).
- The lifecycle in logcat (task 3-32): `adb logcat -s bmf` shows one line per callback (`android: pause -> suspended, window 1080x2400`) and the run's start and quit lines; the tick in each line shows that nothing ticks while suspended.
- Crashes in the APK (task 3-32c): a fault, a trap or an abort() writes `{"event":"crash",...}` to logcat (tag `bmf`, ERROR) and the crash dump under the app's data folder, then Android's tombstone follows (`adb logcat -b crash`); fetch a dump with `adb exec-out run-as org.bmf.<g> cat files/crash/<name>.bmfr > crash.bmfr` (debug APKs: `run-as` needs debuggable) and replay it anywhere: `out/<g>/win64-debug/game.exe --headless --replay crash.bmfr`.
- GPU on the phone (task 3-33): the APK renders with Vulkan (logcat: the `vulkan: '<device>' ...` line, `"gpu":"vulkan"` in the start line, `vulkan: window surface released/made again` at home, lock and back; a `gpu: vulkan unavailable ...` warning when it fell back to the null GPU). The golden shots on the phone's GPU: copy the tree as for the unit tests, `build android release <dir> --agent` for each game and bench scene with goldens and push each `out/<g>/android-arm64-release-agent/game` (and its `game.pak`) to the same path under `/data/local/tmp/bmf/` (`chmod 755`), then `adb shell "cd /data/local/tmp/bmf && ./out/test/android-arm64-debug/test --golden-linux"` (the last line: `{"linux_golden_images":124,"passed":...}`).
- Drive a run from the PC (task 3-35, the device control bridge): `build android-control games/<g>` builds the debug APK, installs it, starts it with `--control socket` and connects your stdin and stdout to its control protocol (type `step 60`, `get tick`, `hash`, `shot out/a.png`, `audio`, `quit`; the shot is copied to the PC). `build android-control games/<g> --runner` does the same with the headless runner through `adb shell`. Several devices: `--serial <id>` (from `adb devices`). adb is found under `ANDROID_HOME`, `ANDROID_SDK_ROOT`, `%LOCALAPPDATA%\Android\Sdk`, `%ProgramFiles(x86)%\Android\android-sdk` or on PATH; `BMF_ADB` names it directly.
- An emulator (no phone): an x86_64 system image of API 30 or later runs arm64 apps and executables through ndk_translation; useful for the APK, lifecycle and protocol checks, not for timing results (binary translation). FP: task 3-36 measured that ndk_translation executes FMADD fused (a planted FMA contraction failed every physics replay), so the emulator is a usable arm64 pre-gate for replays, but not proof for non-default FPCR modes or NEON corner cases.
- The arm64 pre-gate on the emulator (task 3-36): create a throwaway AVD outside `~/.android/avd`, boot it headless, run the gate, delete it. From Git Bash: `export ANDROID_AVD_HOME=<scratch>/avd JAVA_HOME="C:/Program Files/Android/openjdk/jdk-21.0.8"`, `echo no | "$SDK/cmdline-tools/latest/bin/avdmanager.bat" create avd -n bmf_gate -k "system-images;android-36;google_apis_playstore;x86_64" -p <scratch>/avd/bmf_gate.avd`, `"$SDK/emulator/emulator.exe" -avd bmf_gate -no-window -no-audio -no-snapshot -no-boot-anim -gpu swiftshader_indirect -port 5584 &`, wait until `adb shell getprop sys.boot_completed` prints 1 (about 3 minutes here), then `build test golden.arm64` (summary `{"arm64_android_goldens":79,"passed":79,...,"device":"emulator","native_bridge":"libndk_translation.so"}`), then `adb -s emulator-5584 emu kill` and delete the AVD folder. With a phone attached instead, the same command is the D-18 determinism gate path (3-37).

## 8. Everyday commands

Every command prints one JSON line per result and exits nonzero on any failure.

```
build win64 debug games/hello            # out/hello/win64-debug: game.exe + game.dll (hot reload)
build win64 release games/hello          # out/hello/win64-release: one static exe
build win64 release games/hello --agent  # out/hello/win64-release-agent: release with BMF_AGENT=1 (protocol, profiler)
build linux64 debug|release games/hello  # out/hello/linux64-<config>: game (+ game.so in debug), run in WSL2 (section 7)
build test [filter]                      # host checks, unit tests, goldens, perf budgets (tools/test/README.md)
build test host.<name>                   # one host check alone (e.g. host.linux_elf)
build test --update-golden NAME          # rewrite the named goldens (always name them in the change summary)
build api                                # regenerate API.md and API-physics.md from src/bmf.h (build test fails while they are stale)
build shaders                            # HLSL to bytecode headers (also run by the other commands)
build clean                              # delete out/
```

Run a game headless under agent control: `out/hello/win64-debug/game.exe --headless --control` (protocol in SPEC §11.2, `hello` lists the commands).

Test environment notes:
- Golden images render on WARP (`d3d10warp.dll`), so they need no GPU.
- `gpu.d3d11_surface_present` shows a real window and needs an unlocked interactive session; it fails while the workstation is locked (LogonUI running).
- Perf budgets run release `BMF_AGENT=1` builds on the null GPU backend; heavy load from other processes can still push a run over budget, which is why a failing run is repeated up to 3 times.
