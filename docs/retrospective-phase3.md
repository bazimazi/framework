# Phase 3 retrospective (task 3-90, 2026-12-06)

Phase 3 ran from 2026-12-05 (the detailed plan, PLAN §6 "Phase 3", and the amendments A-14 to A-20) to 2026-12-06. Every agent-checkable part of M19 to M23 is done: the shader language with four back ends, Vulkan (Windows, Linux, Android), Metal, the Linux, Android, macOS and iOS platform layers, their audio backends and input, the device control bridges and the determinism gates that run here. Phase 3 is **not complete**: the cells marked owner-pending below need hardware this machine does not have (an audio device, an Android phone, a Mac, an iPhone with a signing identity). Phase 3's box and M24 stay open until those are in (3-90's acceptance; SPEC §18: a target that has not passed D-18 on hardware does not ship).

## 1. Status per platform

Evidence is the task's acceptance in PLAN §6 and its entry in docs/progress.md. "owner-pending" names the task whose **Owner hardware** box holds the check and the owner item it needs.

| | Linux x64 | Android arm64 | macOS (arm64, x86_64) | iOS arm64 |
|---|---|---|---|---|
| Platform layer | done (3-20 to 3-22: dynamic ELF at our own `_start`, files, threads, crash lines, hot reload; `host.linux_unit` 385/385 in WSL2) | owner-pending: 3-32 (3-32a/b/c boxes: unit tests on a phone, the lifecycle checklist, the crash line on a phone; O-8). Emulator evidence: lifecycle, crash line and tombstone | owner-pending: 3-42 (unit tests, every replay and a headless session on a Mac; O-9). Built and checked here: `apple_build` (Mach-O rules, imports, FPU disassembly) | owner-pending: 3-45 (the app on an iPhone; O-9, O-5). Built here: `build ios-check` 13 bundles |
| GPU backend | done (3-27: Vulkan on lavapipe in WSL, headless and windowed; the backend also ran on the Intel driver on Windows, 3-13 to 3-15). Optional owner box: a desktop GPU (3-29) | owner-pending: 3-33 (golden shots, the four games and `profile` on a phone's GPU; O-8). Emulator with the host GPU: 124/124 shots | owner-pending: 3-43 (shots at the parity tolerance, timings, the MSL compile cost on a Mac; O-9; 3-05's Mac box is the same run) | owner-pending: 3-43 / 3-46 (Metal on the phone; O-9) |
| Audio backend | owner-pending: 3-28 (10-minute PipeWire and ALSA soak with a device switch; postponed with 1B-22: no audio device; the ALSA-to-WSLg check needs O-7's libasound) | owner-pending: 3-34 (soak and headphone reopen; postponed, no audio device; O-8) | owner-pending: 3-44 (soak and a device switch; postponed; O-9) | owner-pending: 3-44 (iOS session, interruptions; postponed; O-9) |
| Input | done: X11 and Wayland in WSLg (3-24, 3-25: keys, text, mouse, wheel, touch, focus, resize; Wayland input from recorded sequences), evdev pads from recorded streams (3-26); optional owner boxes: desktop Wayland input (3-25) and a real pad (3-26), WSL has no `/dev/input`; Wayland XML table check needs O-7 | owner-pending: 3-32b (1B-44's touch checklist on a phone; O-8). Rules unit-tested on every OS, emulator touch evidence | owner-pending: 3-42 (keys, mouse, pads on a Mac; O-9). Rules unit-tested on every OS | owner-pending: 3-45 (touch, rotation, lifecycle) and 3-45a (a pad and a hardware keyboard; O-9). Rules unit-tested on every OS |
| Determinism gate on real hardware | done: `.linux` gate in WSL2 on this machine's x86-64 CPU, 79/79 replays with the win64 hashes in every full run since 3-23 (a desktop distro is optional, 3-29) | owner-pending: 3-37 (every replay through the `adb shell` runner on a phone; O-8). Pre-gate done on the emulator's ndk_translation: 79/79 (3-36, `build test golden.arm64`), not the D-18 gate | owner-pending: 3-46 (`sh out/test/apple_check/run.sh`: every replay natively and under `arch -x86_64`; O-9) | owner-pending: 3-46 (`out/test/ios_check/run.sh`: every bundled replay on the phone; O-9, O-5) |
| Golden image check | done: 124/124 shots on lavapipe at the parity tolerance (`golden.<g>.<shot>.linux`) and the stored `vulkan` set (`vulkan.goldens`) | owner-pending: 3-33 / 3-37 (`test --golden-linux` with the Android runners on the phone; O-8) | owner-pending: 3-43 / 3-46 (`test --golden-macos` in apple-check's run.sh; O-9) | owner-pending: 3-46 (shots on the phone's Metal; O-9) |
| The protocol | done: `host.linux_protocol` (a `--control` session response by response against win64) and `host.linux_control_socket` (`--control socket` through the bridge) | owner-pending: 3-35 (an agent session through `build android-control` on a phone; O-8). Emulator: the full session from the APK and `--runner` | owner-pending: 3-42 (a headless session on a Mac; O-9); `--control socket` and the `--local` bridge: 3-45a | owner-pending: 3-45a (a session through `control.sh` and usbmuxd; O-9) |
| The four games | done in WSL: every replay verifies (`.linux`) and every golden shot matches on lavapipe (3-29: InfiniteBounce 36, Emberdeck 26, Voltswarm 16, Marblewright 8). Optional owner box: InfiniteBounce played on a desktop Linux (3-29) | owner-pending: 3-37 (playable from their APKs, shots on the phone; O-8). APKs build (3-33 sizes) | owner-pending: 3-46 (playable, shots at parity on Metal; O-9) | owner-pending: 3-45 / 3-46 (on an iPhone; O-9, O-5) |

Linux x64 is the one platform whose gates all ran here; what it lacks is the audio soak (postponed with every other audio-device check) and the optional desktop boxes. Android, macOS and iOS are complete as far as anything here can run them, and each has one owner session that closes most of its cells (3-37, 3-46).

## 2. Perf and size by task

From each task's "Perf / size" item in docs/progress.md (medians unless noted; "here" = the i9-14900K with the UHD 770).

| Task | Perf and size |
|---|---|
| 3-20 spike | vDSO `clock_gettime` 12.6 ns vs syscall 82..99 ns; process start with our `_start` 267..279 us (`/bin/true` 239..247); `vkCreateInstance` 11..15 ms, `vkCreateDevice` 8..16 ms on lavapipe; minimal dynamic exe 2 168 bytes |
| 3-01 shader front end | shader.exe compiles draw2d.bsl in 80 us; `--check` of all files 1 ms; -O0 draw2d compile 1.36 -> 0.40 ms (lexer word table) |
| 3-02, 3-03 HLSL/WGSL | `build shaders` regenerate 87..108 ms (hand-written before: 86..193), up to date 35 ms; hello debug rebuild after a .bsl change 1.13..1.19 -> 1.26..1.49 s, then 1.03..1.06 s with the header-input fix; byte-identical images, perf 14/14 |
| 3-04 SPIR-V | draw2d modules 1 791 + 2 018 words, emitted in 115..121 us; checker ~90 us per module; `shaders_vulkan.h` 49.6 KB |
| 3-05 MSL | `--emit` of six sources with four targets 12..15 ms; `build shaders` 68..118 ms |
| 3-10 `--gpu` | `bmf_gpu_draw` null 3.85 -> 4.03 ns (code layout), WARP 2.92 -> 2.88 us, UHD 770 82 -> 76 ns; sprites10k `draw2d_flush` p50 null 46.3 -> 47.1 us |
| 3-11 Vulkan init | instance 22.2 ms, device 7.2 ms, memory 4.5 ms; start line 45.7 ms (D3D11 47.4, WARP 24.0, null 10.9; SPEC §12.3 < 100 ms) |
| 3-12 resources | 1000 create/destroy cycles 83 ms (UHD 770), 18 ms (SwiftShader) |
| 3-13 draws | sprites10k on the UHD 770: Vulkan `draw2d_flush` p50 68.0 us vs D3D11 92.5 us (0.74x), frame 7.27 vs 7.52 ms; 392 ns per draw same state (D3D11 360) |
| 3-14 swapchain | windowed (locked console) frame p50 D3D11 255.6 ms vs Vulkan 31.9 ms (both pace off-screen; see friction) |
| 3-15 timing gate | sprites10k `draw2d_flush` Vulkan 68.2 vs D3D11 94.9 us (0.72x, gate 1.10x), GPU `core.frame` 7.28 vs 7.53 ms (0.97x, gate 1.25x); InfiniteBounce 29.3 vs 37.8 us, 1.533 vs 1.600 ms |
| 3-21 linux64 | hello release 100 352 bytes (win64 217 088); debug build 1.1 s, release 2.0 s |
| 3-22 Linux core | `bmf_platform_time_ns` 14.3 ns (vDSO); thread start ~60 us; semaphore round trip 22 us (win64 0.4 us; no spin needed, 3-22c); marblewright tick 0.50 us vs win64 0.55 us |
| 3-23 Linux gate | `.linux` gate 6.7 s warm in the golden phase (+3.5 %); jobs circles2k tick at `--jobs 0/1/3/7` 527/516/530/534 us vs win64 587/541/530/536 |
| 3-24..3-28 Linux window, pads, Vulkan, audio | release hello 136 440 (X11) -> 176 864 (Wayland) -> 184 488 (evdev) -> 245 520 (Vulkan) -> 257 664 bytes (PipeWire, ALSA), under SPEC §12.3's 300 KB; X11 pump 290..307 ns, Wayland 150..396 ns per idle poll; lavapipe sprites10k `core.frame` p50 13.4 ms, `draw2d_flush` 77.7 us; null-pace audio thread 5.7..6.4 ms CPU per 10 s |
| 3-29 Linux acceptance | every budgeted zone p50/p99 recorded win64 next to Linux (e.g. circles2k tick 236.5/1277.1 vs 289.8/1389.7 us of 2000; bullets1k 187.6/304.8 vs 182.2/385.9 of 1000); linux perf 14/14 |
| 3-29a sprites10k | Linux `draw` p50 150..154 -> 57 us (the scene's own float selects compiled to branches), win64 67.4 -> 66.2 us |
| 3-30, 3-31 APK | spike APK 22 115 bytes; hello release runner 234 960, APK 39 227 (engine not yet in the library); `build android` debug 2.9 s, release 4.7 s, up to date 0.34 s; key generation 186 ms |
| 3-32a..c Android platform | hello release runner 171 024 -> 171 136, libbmf.so 178 664 -> 191 664, APK 196 587 -> 209 587 bytes |
| 3-33 Vulkan on Android | APKs: hello 212 715, InfiniteBounce 522 043, Emberdeck 292 187, Marblewright 322 691, Voltswarm 294 720 bytes; emulator (translated CPU) sprites10k `core.frame` 5.95 ms (not a phone figure) |
| 3-34 AAudio | data callback 83 ns per call (win64 -O0), 66 ns (linux64), 98 us under translation |
| 3-35 bridge | `get tick` round trip p50 0.28 ms through WSL, 112 ms (APK) and 109 ms (runner) on the emulator; libbmf.so 203 096 bytes (the 64 KiB waiting buffer moved to .bss: it was 268 648) |
| 3-36, 3-36a arm64 | 79 replays on the emulator in 151 s; one wsl.exe probe (~0.2 s) per golden phase; callbacks gain one register read (87 ns per call) |
| 3-40..3-45 Apple | hello release universal 266 432 (3-40) -> 320 256 (3-42) -> 370 080 (3-43) -> 404 656 bytes (3-44; two slices of 187 584 and 191 664, each under 300 KB); iOS 135 344 -> 207 600 (3-45) -> 207 808 (3-45a); macOS test runner 8.7 -> 9.19 MB; CoreAudio callback 102 ns (win64 -O0), 81 ns (WSL); `apple_build` 21.6 s cold |
| 3-45a | no hot path; iOS hello release +208 bytes; the control rules unchanged on Linux (`linux_control_socket` session 977 ms through the bridge) |

Not measured here (owner): every figure on a phone, a Mac or an iPhone (3-33, 3-37, 3-43, 3-46: sprites10k and the four games against SPEC §12.3's mobile and desktop targets, the MSL compile cost at startup).


## 3. Friction of Phase 3, triaged

Source: docs/friction.md from "3-01 shader language" to the end (120 entries, 2026-12-05 and 2026-12-06), each given one outcome as in 1B-52. Follow-ups were checked against PLAN, docs/progress.md and docs/decisions.md (3-22c, 3-29a, 3-36a and 3-45a are done).

| Outcome | Entries |
|---|---|
| Fixed | 54 |
| Owner (waits on an owner item or Owner hardware box) | 19 |
| Task proposed (agent-side work left) | 8 entries, 6 tasks |
| Won't fix (by design, environment, agent tooling) | 39 |

### Fixed (54)

- **Shader compiler (6):** a tool local shadowing an engine global (renamed); the -O0 fuzz loop 51 -> 5.4 s (hashed word table); a planted `nointerpolation` drop invisible in draw2d images (new `gpu.d3d11_flat_varying` test); the SPIR-V checker's signed literal indices (unsigned compare, 400k mutations pass); two id-creating calls in one argument list giving different SPIR-V on Linux (one call per statement, Linux module identity check, the pointer rule of `lint.arg_order`); fixtures broken by the `.w` rule (rewritten).
- **Build and tests (11):** shader.exe built and run by `build shaders` (two entries); tools no longer need the generated shader header (fresh checkouts bootstrap); `build test host.<name>` (two entries); shader headers are inputs of the runtime and test runner only, guarded by `build_inputs` (two entries); random draws in one argument list refused by `lint.arg_order.<root>`; the plan's invisible raw-cast plant replaced by one a replay reaches (and 3-22d's golden); the pointer rule's false hits on expressions (tighter rule, 3 real findings fixed); Git Bash rewriting `BMF_QEMU_AARCH64` (documented, printed in the skip line).
- **Linux (9):** random draws in one argument list (one per statement, AGENTS.md, the lint); relative test paths in WSL (`/usr/bin/env -C <root>`); `window_failed` in a profile run (X11 window, scripts pass `--headless`); XTest input reaching the wrong window (XSendEvent); weston's late answers (tests wait with timeouts); EINVAL instead of EPROTO named in the error; the "Wayland stall" diagnosed as WSLg's slow start; sprites10k draw 2.2x slower on Linux and the LTO-dependent branch behind it (3-29a, two entries).
- **Vulkan (7):** Intel's sRGB encoding of 0.5 (test accepts 187 or 188); a typedef and a function sharing a name; a mismatched descriptor set layout crashing the driver silently (debug assert against the SPIR-V bindings); a test copy racing host writes (VkEvent); swapchain resize hang (oldSwapchain kept until after the create); `--replay --verify` opening no display (`.vulkan` checks use `--control` and `profile`); stale timestamp slots (read after the frame's fence).
- **Android (9):** x86_64 syscall numbers in tests (named numbers); Vulkan tests without a device (3-33, `gpu.vulkan_*` 18/18 on the emulator's host GPU); x86_64 `O_DIRECTORY` on arm64 breaking folder listings (per architecture); no touches before a first buffer (placeholder frame); back-as-Escape keeping the activity (the bridge's `quit` finishes it); adb forward dropping a half-closed connection (EOT); line splits across reads untested (`BMF_BRIDGE_CHUNK=7`); AAudio's stall rule reopening a healthy stream (time stored before the render); mksh's 32-bit arithmetic in the device script.
- **Apple (11):** the Windows build path in ld64.lld's code signature (forward-slash output path, identifier checked); Darwin link quirks (`bzero`, `dyld_stub_binder`, flags); `__stubs` targets unnamed by llvm-objdump (matched through `--indirect-symbols`); test frames over 32 KiB (static or excluded; `apple_build` flags new ones); LTO frame warnings (`-fatal_warnings`); `metal` used as an invalid backend name in a test; call-shape row capacity (10, 38 shapes disassembly-checked); weak dylibs refused by the reader (allowed when listed and fully weak); fixed result buffers overflowing on a 7-slice failure; the library cap (24); headless control blocking UIKit's main thread (3-45a: 1 ms steps, at most 16 ms).
- **Docs (1):** MSYS rewriting `/mnt/c` paths (`MSYS_NO_PATHCONV=1` in AGENTS.md).

### Owner (19)

- O-7 (WSL packages): `vulkan_core.h` for `vk_layout` (two entries: the missing header, and member swaps only it catches), the Wayland XML table check, libpipewire and libasound (with the postponed device check, 1B-22), qemu-user and an aarch64 glibc.
- A-18 components: the Khronos validation layer; Apple's Metal Developer Tools (or a Mac) for MSL compiles.
- Owner hardware: a real pad on Linux (3-26); a phone for the arm64 `_start` and signal offsets, the aarch64 vDSO clock, SIGABRT/SIGTRAP paths and AAudio and bridge figures (3-30, 3-31, 3-32a, 3-32c, 3-35; O-8); a Mac for the Mach-O signature, AppKit, GameController, Metal and the AudioUnit (3-40, 3-42, 3-43, 3-44; O-9); an iPhone for UIKit, the usbmuxd bridge and devicectl paths (3-45, 3-45a two entries; O-9, O-5).

### Tasks proposed (6; for the owner's or the lead's next plan, not opened in the tracker here)

1. **build.exe re-bootstraps or refuses when build.c is newer than itself** (3-13, 3-30: a stale build.exe ignored a new input, and a plant looked uncaught). Small, agent-only, high value.
2. **A build-only and filtered mode for the Linux test runner** (`host.linux_unit.<filter>`; 3-24, 3-28: every Linux test iteration costs 90 to 100 s).
3. **Rerun 3-14's windowed measurements on an unlocked desktop** (3-14: pacing and the presented image were measured on a locked console session). Needs the owner to leave the session unlocked; no hardware.
4. **`%a` (hex float) in `bmf_fmt_buf`**, or the documented `bmf_f32_bits` with `%x` idiom (3-23).
5. **`lint.arg_order`: an argument that reads a variable whose address another argument passes** (3-30: `bmf_check(t, f(&why), ..., why)` reads `why` before `f` runs on win64).
6. **Android text input** through an InputConnection over JNI, only when a game needs text (3-32b; post-v1 backlog rule).

### Won't fix (39)

- **Agent shell tooling (17):** heredocs collapsing backslashes, `python -c` backticks, quoting through `wsl.exe bash -c`, `ENAMETOOLONG`, commands backgrounded after 3 minutes, perl `s|..|..|` with `\|\|` (3-36a, 3-45a). Kept as notes; the rule "write scripts and C edits with the file and Edit tools" goes into AGENTS.md now (§4 lessons).
- **Planting technique (5):** plants that stop the build before the check (3-04, 3-05, 3-24, 3-45: plant inside `#if 0`, `if (0) f();` or a test-only guard, and confirm the plant was built); one build.c plant at a time (3-21).
- **By design or measured (8):** no SPIR-V validator (R1; three drivers accept the modules); a new golden must not change the state layout (R5); the semaphore round trip on WSL2 (3-22c: no spin needed); the runner prints only the first failed check; the 18 s swapchain test kept as the acceptance; audio-open warnings in the log ring (`log`, `counts.warn`), also for the audio thread on Android; the shape-table test kept next to the disassembly check (3-41).
- **Environment (9):** no Wayland input injection, weston's slow round trips and lavapipe's unpaced X11 presents under WSLg; no gdb, strace or perf in WSL; the emulator's binfmt `/proc/self/exe`, its `-gpu` setting and SwiftShader's range, audioserver refusing the first opens after an install (the retry rule covers it); the corrected note that an SDK and emulator exist (evidence only); the 3-10 scratch-game benchmark needed nothing.

### Recurring themes

- Owner hardware is the bottleneck: Metal and all of iOS have never run, Android only on an emulator.
- Argument evaluation order was the top determinism hazard (four times); the lint grew twice and one shape is still open (task 5).
- Plants found gaps in the checks (unreached values, builds stopping before the check, whole-line reads hiding split lines): confirm a plant was built and its values are reached.
- Iteration speed: a stale build.exe (twice) and the 90 s Linux suite are the cheapest agent-side fixes left (tasks 1, 2).
- Target-specific toolchain quirks (ld64 signature paths, weak dylibs, LTO frame warnings, a vectorizer-dependent branch) were caught by structural checks before any device existed.
## 4. Lessons

- **The replays are the contract, and they held.** No golden replay was re-recorded for a new target in Phase 3; Linux (WSL2), the Android emulator's arm64 translation and every web run verified the win64 hashes. The divergences that did appear were real code bugs found by the gates: argument evaluation order (right to left on win64, left to right elsewhere: a lint now refuses two stream-drawing calls in one argument list), raw float-to-int saturation (a golden replay now drives it out of range), FMA contraction through a pragma (a lint now refuses FP-mode pragmas).
- **Pure rules plus recorded sequences carry platforms nobody here can run.** Every input, lifecycle, audio-callback and bridge rule of Android, macOS and iOS lives in a pure file compiled into every test runner (android_input.c, macos_input.c, ios_input.c, apple_audio.c's fake AudioUnit, control_socket.c, ios_bridge.c's parsers). The parts that touch the OS are thin and checked structurally (imports, disassembly of the FPU setup, Objective-C call shapes and encodings, Mach-O signatures). What remains unproven is listed per task and waits for one owner session per device.
- **Emulators are evidence, not gates.** The Android emulator ran the APK, the bridge, 124 golden shots and all 79 replays (and caught a planted FMA), but it is binary translation on x86-64: 3-37's phone gate stays the D-18 gate. WSL2 is real x86-64 hardware with a real Linux kernel, so Linux's gate counts; its GPU (lavapipe only) and its missing audio and input devices do not.
- **Owner hardware is the bottleneck, again.** Phase 1 left five tasks on hardware; Phase 3 adds every Android and Apple acceptance plus four audio soaks. Batching them into one session per device (3-37, 3-46, the audio session) and giving each box exact commands keeps the owner's time small; ssh access to a Mac or a phone on this machine would let agents run them.
- **Shared code needs a fake to be tested where it cannot run.** The `--control socket` rules were written for Linux in 3-35; moving them into one file with a five-call table (3-45a) let the same rules serve iOS and be tested on every OS. The same pattern (a table of OS calls, a fake in tests) already served AAudio and CoreAudio.
- **Size targets per platform need a rule for universal binaries.** The macOS hello release is 404 656 bytes as a universal binary (two slices of about 190 KB each, each under SPEC §12.3's 300 KB); §12.3 does not say which counts (open issue below).
- **Agents should edit files with the file tools.** Seventeen of the won't-fix friction entries are shell tooling (heredocs collapsing backslashes, perl `s|..|..|` with `||` turning into alternation and writing at offset 0 of a file). AGENTS.md now says it once (3-90): write scripts and C edits with the Write and Edit tools, not heredocs or one-liners.

## 5. Owner actions that close Phase 3

Grouped by the hardware or item each needs; every command is in the named PLAN box and in docs/setup.md (section 7 for WSL, 7a for Android, 7b for Apple). An agent with ssh access to a Mac, or a phone attached to this machine, can run most of them itself and paste the output into the boxes' evidence; the boxes themselves are the owner's.

1. **An audio output device** (postponed by the owner since 2026-12-05; one session covers all):
   - 1B-22, 2-30 (win64): `out/test/win64-debug/test.exe --audio-soak 600` and `--music-soak 180` (`platform.audio` 4/4, 0 underruns).
   - 3-28 (Linux desktop): `BMF_AUDIO_BACKEND=pipewire out/test/linux64-debug/test --audio-soak 600`, the same with `=alsa`, one device switch during each.
   - 3-34 (phone): `build android-control games/_assets`, then `run`, wait 10 minutes, `audio` (`"mode":"aaudio"`, `"underruns":0`, `"opens":1`); unplug and plug headphones (`opens` grows, no underruns).
   - 3-44 (Mac, iPhone): `build macos release games/_assets --agent`, copy `out/_assets/macos-release-agent/`, then `(echo run; sleep 600; echo audio; echo log; echo quit) | ./_assets.app/Contents/MacOS/game --control` with one default-device switch; on the iPhone through `control.sh _assets` (interruptions: a call or Siri).
2. **O-7, optional WSL packages** (network for `apt` in WSL): `sudo apt install vulkan-validationlayers libvulkan-dev wayland-protocols libwayland-dev libasound2t64 libasound2-plugins qemu-user libc6-arm64-cross libpipewire-0.3-0`. Then `build test` runs what it now skips loudly: the validation layer's zero-message check (3-12, 3-13), `vk_layout` (3-11), `platform.wayland_xml` (3-25), the ALSA stream to WSLg's PulseAudio (3-28: `BMF_AUDIO_BACKEND=alsa out/test/linux64-debug/test --audio-soak 10`), the `.arm64_emu` gate (3-36).
3. **O-8, an Android phone** (arm64, Android 10+, Vulkan 1.1, USB debugging; adb is found under the SDK or PATH; the debug key `keys/android_debug.pem` is made by the first `build android`). One session, in this order:
   - 3-30, 3-31: `adb install -r out/hello/android-arm64-debug/game.apk`, `adb shell am start -n org.bmf.hello/android.app.NativeActivity`, `adb logcat -d -s bmf` (the spike APK the same way, docs/spikes/android-apk.md).
   - 3-32a/b: the unit tests on the phone (`build test host.android_build`, push the tree and `out/test/android-arm64-debug/test`, run with `--no-host-checks`; PLAN 3-32a), the lifecycle checklist, 1B-44's touch checklist.
   - 3-32c: the crash line, dump and tombstone (`adb shell run-as org.bmf.hello kill -SEGV ...`, PLAN 3-32c).
   - 3-33: `vulkan.goldens` and `test --golden-linux` with the Android runners on the phone, the four games render, `profile` (PLAN 3-33).
   - 3-35: `printf 'step 60\nget tick\nhash\nshot out/phone_hello.png\nquit\n' | build android-control games/hello` (hash `099fb6b1cb9149cb`), then with `--runner`.
   - 3-37 (the D-18 gate on hardware): `build test golden.arm64` with only the phone attached (or `ANDROID_SERIAL`): every replay through the adb runner (`"device":"device"` in the summary, 79/79); the four games played from their APKs; perf of sprites10k and the games' replays against SPEC §12.3; 3-34's soak.
   - 1B-41, 1B-42, 1B-44 (web on Android Chrome) in the same session.
4. **O-9, a Mac** (Apple silicon; Xcode 16+ for devicectl; ssh access lets an agent run it): here `build apple-check` and `build ios-check`, copy the framework folder with `out/`, there `sh out/test/apple_check/run.sh` (3-41, 3-42, 3-43 and 3-05's Mac images, 3-46's macOS replays: the last line `apple_check replays passed 79 failed 0, unit tests native exit 0 x86_64 exit 0, Metal shots exit 0`), a window for 3-41/3-42 (`open out/hello/macos-debug/hello.app`), `LOCAL=1 sh out/test/ios_check/control.sh hello` for 3-45a's local bridge, and 3-44's soak. Optional: Apple's Metal Developer Tools for Windows (A-18) for `msl_compile` here.
5. **O-9 with O-5, an iPhone and a signing identity** (an Apple Development identity, a development provisioning profile covering `org.bmf.*` or `BUNDLE_PREFIX`, Developer Mode on the phone): on the Mac `DEVICE=<udid> IDENTITY="Apple Development: ..." PROFILE=<file>.mobileprovision sh out/test/ios_check/run.sh` (3-45, 3-46: 79 `@@ golden.<g>.<replay>.ios 0` lines), then `printf 'step 60\nget tick\nhash\nshot out/phone_hello.png\nquit\n' | DEVICE=<udid> sh out/test/ios_check/control.sh hello` (3-45a), the four games from the home screen with touch, rotation, lock, the app switcher, a pad and a hardware keyboard (3-45, 3-45a), perf against SPEC §12.3 (3-46).
6. **Optional desktop Linux** (3-25, 3-26, 3-29): Wayland input, a real pad (`/dev/input`), InfiniteBounce under X11 and Wayland on a desktop GPU.
7. **O-10, before a public release**: register a SPIR-V generator id with Khronos (0x424D0001 is used unregistered).

When 3-37 and 3-46 are in (and the postponed soaks, or the owner's decision to waive them), M22, M23, M24 and Phase 3 can be ticked.


## 6. SPEC and AGENTS.md brought up to date with 3-90

SPEC (only what approved and logged decisions already say; no D-xx changed):
- §1: nothing outstanding. A-16, A-17 (route B), A-18 and the D-03 amendment of 2026-12-06 were applied when approved.
- §3 layout: `src/platform/linux/`, `android/`, `apple/` and `control_socket.c`; `src/gpu/vulkan/` and `metal/`; the shader compiler's four outputs; `tools/apk/` (A-14, A-16, A-17); the generated API-texgen.md, API-audio.md and API-simd.md (Phase 2).
- §4: the Phase 3 build commands and the cross-build rule (the build decision of 2026-12-05).
- §9: the stdio contract names `--control socket` (3-35, 3-45a); new §9.4 Android and §9.5 macOS and iOS, as §9.3 summarises Linux (A-16, A-17 route B, A-20, the D-03 and D-14 amendments of 2026-12-06, the tasks' platform decisions).
- §12.1: D-26 as built: `--gpu` names a backend, each platform's default, the null fallback (3-10 to 3-15, 3-27, 3-33, 3-43).
- §15 item 4: the `.linux`, `.resized` and arm64 pre-gates and the owner's device gates (2026-12-05 tests decision, 3-23, 3-36, 3-42, 3-45).
- §18 Phase 3: the exit criteria of 3-90 and where the status lives.

AGENTS.md: "How to verify" now has one quick reference for every target (win64, wasm, linux64, linux-arm64, android, macOS, iOS: build command, how to run and drive it, its gates, what is owner-only) and short notes for WSL, argument order, Android, Apple and `--control socket`; the long per-platform paragraphs moved out (their content is in src/platform/README.md, docs/setup.md 7 to 7b and the PLAN tasks). AGENTS.md shrank from 34 400 to about 27 000 bytes. "How to write code here" gained the file-tools rule (§4).

## 7. Open issues and proposals (none changes a D-xx)

- SPEC §12.3's "< 300 KB exe" for a macOS universal binary: hello release is 404 736 bytes as a universal file, about 190 KB per slice. Proposal for the owner: the target applies per architecture slice.
- The six task proposals of §3 (build.exe staleness, a filtered Linux runner, 3-14's windowed rerun on an unlocked desktop, `%a` in `bmf_fmt_buf`, one more `lint.arg_order` shape, Android text input on demand).
- usbmuxd's protocol is not documented by Apple; the iOS bridge depends on it (3-45a). If a future macOS changes it, the fallback is the device's Wi-Fi address with the port opened beyond 127.0.0.1, which would need a decision (it exposes the protocol on the network).
- Phase 2's exit (2-30's music playback) and Phase 1b's (1B-22, 1B-41, 1B-42, 1B-44) still wait on the same owner sessions as §5 items 1 and 3.
- A transient lock on the debug loader's hot-reload copy (`game_0.dll`) failed two emberdeck shots once in the 3-90 run (passed on rerun; docs/friction.md); a short retry or the next free `game_<n>.dll` name if it recurs.
