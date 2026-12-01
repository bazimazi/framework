# bmf — Implementation Plan

Status: v1 (2026-11-18). Based on `SPEC.md` v0.2.
Audience: AI agents implementing bmf, and the owner who approves decisions and owner-only actions.

This plan is executable. Each task has an ID, size, dependencies, the files it touches, steps, acceptance criteria and verification commands. An agent works on one task per session unless the task is size S and the next task is a direct continuation.

Spec decisions are cited as `D-xx`, agent rules as `R-x` (`AGENTS.md`), plan tasks as `P0-xx` / `1A-xx` / `1B-xx`, and risks as `K-xx`.

---

## 0. Progress tracker (single source of truth for status)

How to use it:
- **Resume:** the next task is the first unchecked task below whose dependencies (in its section) are all checked and that carries no `claimed` note.
- **Claim:** append ` — claimed YYYY-MM-DD` to the task line before starting.
- **Done:** change `[ ]` to `[x]` and replace the claim note with ` — done YYYY-MM-DD`. A task is done only when its Definition of Done (§8) holds.
- **Group boxes** (phases, milestones, tasks with sub-tasks) are checked only when every child is checked.
- **Inside a task section**, steps and acceptance criteria are checkboxes too. Check them as you go, so a task split across sessions resumes at the first unchecked step.
- **Blocked:** append ` — blocked: <reason>` and move on to another available task.

### Owner actions
- [x] O-1 Install LLVM (latest stable) — done 2026-11-18 (llvm 23.1.6 via winget, owner-approved)
- [x] O-2 Decide on `git init` for `_framework` — done 2026-11-18 (git init approved; no commits)
- [x] O-3 Review spike reports and amendments (after Phase 0) — done 2026-11-19 (all A-01…A-13 approved)
- [ ] O-4 Choose the Phase 1b port target (after 1B-50)
- [ ] O-5 Code signing decision (before first public release)

### Spec amendments (§9), checked when the owner approves and the change is applied to `SPEC.md`
- [x] A-01 Host tools may use the CRT and SDK headers — applied 2026-11-19
- [x] A-02 Null GPU backend and `--no-gpu` — applied 2026-11-19
- [x] A-03 Sanitizer strategy from P0-05 — applied 2026-11-19
- [x] A-04 Per-game memory budget in `bmf_game_desc` — applied 2026-11-19
- [x] A-05 `src/core/` in the layout — applied 2026-11-19
- [x] A-06 Physics sleeping and islands — applied 2026-11-19
- [x] A-07 `avrt.dll` in the system DLL list — applied 2026-11-19
- [x] A-08 Per-backend golden images — applied 2026-11-19
- [x] A-09 Ban `-mrelaxed-simd` and fast-math sub-flags — applied 2026-11-19
- [x] A-10 Web tests report page-to-server (no DevTools client) — applied 2026-11-19
- [x] A-11 `-fno-math-errno` in D-09 (from P0-06) — applied 2026-11-19
- [x] A-12 `build.c` CRT-free, bootstrapped by `bootstrap.bat` (from P0-05) — applied 2026-11-19
- [x] A-13 `ws2_32.dll` in the system DLL list (from P0-07) — applied 2026-11-19

### Phase 0 — Bootstrap and risk spikes
- [x] **Phase 0 complete** (all spike reports exist, P0-06 passed, O-3 done)
  - [x] P0-01 Toolchain pinning — done 2026-11-18
  - [x] P0-02 Repository skeleton — done 2026-11-18
  - [x] P0-03 Spike: CRT-free win32 exe — done 2026-11-18
  - [x] P0-04 Spike: freestanding wasm32 — done 2026-11-18
  - [x] P0-05 Spike: sanitizers without the CRT — done 2026-11-18
  - [x] P0-06 Spike: cross-platform float determinism — done 2026-11-18
  - [x] P0-07 Spike: headless browser test harness — done 2026-11-18
  - [x] P0-08 Spike: D3D11 at build time and headless — done 2026-11-18

### Phase 1a — Windows skeleton plus agent loop
- [x] **Phase 1a complete** (exit criteria in 1A-45) — done 2026-11-22
  - [x] **M1** Build program, base layer, tests
    - [x] 1A-01 `build.c` v1 — done 2026-11-19
    - [x] 1A-02 base: types, asserts, builtins — done 2026-11-19
    - [x] 1A-03 base: memory — done 2026-11-19
    - [x] 1A-04 base: deterministic math — done 2026-11-19
      - [x] 1A-04a scalar functions — done 2026-11-19
      - [x] 1A-04b vector and matrix types — done 2026-11-19
      - [x] 1A-04c fast tier — done 2026-11-19
    - [x] 1A-05 base: SIMD — done 2026-11-19
    - [x] 1A-06 base: strings, format, parse, JSON writer — done 2026-11-19
    - [x] 1A-07 base: hash, RNG, sort — done 2026-11-19
    - [x] 1A-08 Test runner — done 2026-11-19
  - [x] **M2** Win32 platform and GPU
    - [x] 1A-10 Win32 API declarations — done 2026-11-19
    - [x] 1A-11 Win32 platform core — done 2026-11-20
    - [x] 1A-12 Win32 window and events — done 2026-11-20
    - [x] 1A-13 GPU API (+ null backend) — done 2026-11-21
    - [x] 1A-14 D3D11 backend — done 2026-11-21
      - [x] 1A-14a device and swapchain — done 2026-11-21
      - [x] 1A-14b resources — done 2026-11-21
      - [x] 1A-14c draw, passes, readback — done 2026-11-21
    - [x] 1A-15 Build-time shader compilation — done 2026-11-21
  - [x] **M3** Engine core, input, draw2d
    - [x] 1A-20 draw2d — done 2026-11-21 (golden-image item moved to 1A-41)
      - [x] 1A-20a instances, sorting, batching — done 2026-11-21
      - [x] 1A-20b SDF shader — done 2026-11-21
      - [x] 1A-20c cameras — done 2026-11-21
    - [x] 1A-21 Stroke font — done 2026-11-21 (golden-image item moved to 1A-41)
    - [x] 1A-22 Input — done 2026-11-21
    - [x] 1A-23 Engine core and game loop — done 2026-11-22
    - [x] 1A-24 `bmf.h` public header v0 — done 2026-11-22
  - [x] **M4** Debug and agent interface
    - [x] 1A-30 Reflection — done 2026-11-22
    - [x] 1A-31 Control protocol — done 2026-11-22
    - [x] 1A-32 Headless mode and screenshots — done 2026-11-22
    - [x] 1A-33 Replay — done 2026-11-22
    - [x] 1A-34 Snapshots and hashing — done 2026-11-22
    - [x] 1A-35 Crash handling — done 2026-11-22
    - [x] 1A-36 Profiler, memory report, logging — done 2026-11-22
  - [x] **M5** Hello game, golden infrastructure, API.md
    - [x] 1A-40 `games/hello` — done 2026-11-22
    - [x] 1A-41 Golden test infrastructure — done 2026-11-22
    - [x] 1A-42 Perf budget runner and benchmark scenes — done 2026-11-22
    - [x] 1A-43 `build api` (API.md generator) — done 2026-11-22
    - [x] 1A-44 Module READMEs and docs — done 2026-11-22
    - [x] 1A-45 Phase 1a exit validation — done 2026-11-22

### Phase 1b — Full 2D stack plus web
- [ ] **Phase 1b complete** (exit criteria in 1B-51)
  - [ ] **M6** physics2d and jobs
    - [x] 1B-01 Geometry and mass — done 2026-11-22
    - [x] 1B-02 Narrowphase manifolds — done 2026-11-22
    - [x] 1B-03 World storage and API — done 2026-11-23
    - [x] 1B-04 Broadphase — done 2026-11-23
    - [x] 1B-05 Contact persistence and events — done 2026-11-23
    - [x] 1B-06 Solver — done 2026-11-23
    - [x] 1B-07 Joints — done 2026-11-24
    - [x] 1B-08 Continuous collision — done 2026-11-24
    - [x] 1B-09 Queries — done 2026-11-24
    - [x] 1B-10 Sleeping and islands — done 2026-11-24
    - [x] 1B-11 Physics debug draw and validation — done 2026-11-24
    - [x] 1B-12 Job system — done 2026-11-25
  - [ ] **M7** Audio
    - [x] 1B-20 Mixer — done 2026-11-23
    - [x] 1B-21 Procedural synth — done 2026-11-23
    - [ ] 1B-22 WASAPI backend — claimed 2026-11-23 — blocked: code and tests done; the acceptance needs a machine with an audio output device (this one has none): the owner runs `build test platform.audio` and `out/test/win64-debug/test.exe --audio-soak 600` there and unplugs or switches the device once
  - [ ] **M8** Assets
    - [x] 1B-30 Inflate, PNG and WAV decoding — done 2026-11-23
    - [x] 1B-31 Baker, pak writer, `assets.h` — done 2026-11-23
    - [x] 1B-32 Runtime pak loader — done 2026-11-23
    - [x] 1B-33 Procedural textures — done 2026-11-25
  - [ ] **M9** Web
    - [x] 1B-40 wasm build target — done 2026-11-30
    - [ ] 1B-41 Web platform (wasm side + `bmf_web.js`) — claimed 2026-11-30 — blocked: code and automated browser checks done; the acceptance is the owner's manual check of hello in Edge and Chrome on desktop and Chrome on Android, which shows something only once the WebGPU backend (1B-42) draws
    - [ ] 1B-42 WebGPU backend — claimed 2026-11-30 — blocked: goldens done; the sprites-10k mobile-web budget (< 2 ms on a mid-range 2023 Android phone in Chrome, SPEC §12.3) needs the owner's measurement on a phone
    - [ ] 1B-43 Web audio — claimed 2026-11-30 — blocked: code and automated checks done; the acceptance (no underruns in 5 minutes at a steady 60 fps) needs a browser that holds 60 fps: headless Edge here stalls frames up to ~1 s; the owner's check in a normal browser
    - [ ] 1B-44 Web input polish — claimed 2026-12-01 — blocked: code, unit test and goldens done; the acceptance is the owner's manual checklist on Android Chrome (see the 1B-44 note)
    - [x] 1B-45 Dev server — done 2026-11-30
    - [x] 1B-46 Cross-platform determinism gate — done 2026-11-30
  - [ ] **M11** Follow-ups from the owner decisions of 2026-11-23 (before the port: it needs them)
    - [x] 1B-60 Public synth API — done 2026-12-01
    - [x] 1B-61 Public sprite API — done 2026-12-01
    - [x] 1B-62 Protocol `audio` command — done 2026-11-30
    - [x] 1B-63 Golden script `expect PATH VALUE` — done 2026-12-01
    - [x] 1B-64 `--help` flag — done 2026-12-01
  - [ ] **M10** Port of an existing game
    - [ ] 1B-50 Port target selection — claimed 2026-12-01 — blocked: candidates measured and proposed in `docs/port/candidates.md` (Bounceback recommended, FluidBall second); waiting for the owner's choice (O-4), then the baseline measurements and `docs/port/<game>.md`
    - [ ] 1B-51 Port implementation
    - [ ] 1B-52 Phase 1 retrospective

### Phase 2 — Harden through real games (detailed plan written at phase start)
- [ ] **Phase 2 complete** (API v1 frozen)
  - [ ] Detailed Phase 2 plan written into this file
  - [ ] Three new agent-built games
  - [ ] TTF reader and MSDF text
  - [ ] Streaming music codec
  - [ ] GPU timestamp queries
  - [ ] AVX2 dispatch for hot kernels
  - [ ] API review and `BMF_API_VERSION 1` freeze

### Phase 3 — Platforms (detailed plan written at phase start)
- [ ] **Phase 3 complete**
  - [ ] Detailed Phase 3 plan written into this file
  - [ ] Android
  - [ ] Linux
  - [ ] macOS
  - [ ] iOS
  - [ ] Shared shader language

### Phase 4 — 3D
- [ ] Phase 4 planned
- [ ] Phase 4 complete

### Phase 5 — Consoles
- [ ] Phase 5 planned
- [ ] Phase 5 complete

---

## 1. Current environment (checked 2026-11-18)

| Item | State | Consequence |
|---|---|---|
| clang / lld / wasm-ld | **Not installed.** VS 18 Community ships only `clang-format` and `clang-tidy`. | Owner action O-1 (§2). Blocks everything. |
| Windows SDK | 10.0.26100.0 present | Import libraries for linking are available (D-02). |
| `d3dcompiler_47.dll`, `d3d10warp.dll` (WARP) | Present in System32 | Build-time shader compiler (D-14) and headless rendering (§9.1 of spec) are available. |
| Edge, Chrome | Both installed | Headless web test path (D-04) is available. Edge is the default because it ships with Windows. |
| winget | v1.29 | Can install LLVM. |
| git | 2.50 installed. `_framework` is **not** a git repository. | Owner action O-2. |
| Python, Node | Installed on machine | MUST NOT be used by bmf (D-05). |

---

## 2. Owner actions (agents cannot do these alone)

- **O-1** Install LLVM, the latest stable release: `winget install LLVM.LLVM`. Then record the exact version in `toolchain.txt` (P0-01). Agents MUST NOT install software without approval.
- **O-2** Decide whether `_framework` becomes its own git repository, and approve `git init`. Agents never create commits or branches unless asked.
- **O-3** Review the spike reports at the end of Phase 0 (§4) and approve the proposed spec amendments (§9).
- **O-4** Choose the Phase 1b port target after 1B-50 measures the candidates.
- **O-5** Decide on code signing before the first public release (K-08).

---

## 3. Overview: milestones, sizes and critical path

Size: **S** < 500 LOC (about 1 session), **M** 500–1500 LOC (1–3 sessions), **L** > 1500 LOC (split into sub-tasks when started).

| Milestone | Content | Est. LOC | Gate |
|---|---|---|---|
| **M0** Phase 0 | toolchain, skeleton, 7 risk spikes | ~1.5k (throwaway) | O-3 approves spike results |
| **M1** | `build.c`, base layer, test runner | ~6k | `build test` green |
| **M2** | win32 platform, GPU API, D3D11 backend | ~6k | window + clear color + WARP readback |
| **M3** | engine core, input, draw2d, stroke font, `bmf.h` | ~5k | game DLL draws shapes and text, with hot reload |
| **M4** | debug and agent interface | ~5k | full §11 protocol works headless |
| **M5** | `games/hello`, golden infrastructure, perf, `API.md` | ~3k | **Phase 1a exit** |
| **M6** | physics2d + jobs | ~10k | physics scenario suite + benchmarks green |
| **M7** | audio | ~3k | offline-render hashes stable |
| **M8** | assets: inflate, PNG, WAV, baker, pak | ~4k | `build bake` + runtime pak load |
| **M9** | web: wasm, JS shim, WebGPU, dev server | ~7k | hello runs in browser; win64 and wasm hashes match |
| **M10** | port of an existing game | ~3–6k (game) | **Phase 1b exit** |

Critical path: O-1, P0, then 1A-01…1A-08 (M1), 1A-10…1A-15 (M2), 1A-20…1A-24 (M3), 1A-30…1A-36 (M4), 1A-40…1A-45 (M5), M9, M10.

### Parallel lanes (after M1 is done)

Several agents can work at once without file conflicts:
- **Lane A** (critical): M2, M3, M4, M5.
- **Lane B**: M6 physics2d. It is pure computation, tested through unit and scenario tests with no window. It needs only M1. Its visualization (debug draw) waits for M3.
- **Lane C**: M8 inflate, PNG and WAV decoders, atlas packer and pak writer. Tools only, needs only M1.
- **Lane D**: M7 mixer and synth (offline rendering to a buffer). Needs only M1. The WASAPI backend waits for M2.
- **Lane E**: 1B-45 dev server (HTTP, WebSocket, SHA-1). Needs only M1.

Lane rule: each lane owns its own directories. A change to `src/bmf.h` or `src/base/` from a non-owner lane MUST be a separate small task, coordinated in `docs/progress.md`.

---

## 4. Phase 0 — Bootstrap and risk spikes

The spikes retire the biggest technical risks before any architecture code exists. Spike code lives in `spikes/<name>/` and is thrown away. Each spike's lasting output is a report `docs/spikes/<name>.md` (findings, exact flags, numbers, and a recommendation).

### P0-01 Toolchain pinning — S
- Deps: O-1.
- Files: `toolchain.txt`, `docs/setup.md`.
- Steps:
  - [x] 1. Locate clang (`where clang`, then `C:\Program Files\LLVM\bin`).
  - [x] 2. Record `clang --version` in `toolchain.txt` (one line: `llvm <version>`).
  - [x] 3. Confirm `lld-link.exe` and `wasm-ld.exe` exist, and that `clang --print-targets` lists `wasm32` and `x86-64`.
  - [x] 4. Write `docs/setup.md`: install steps, the SDK path, and how to verify.
- [x] Acceptance: all four checks pass. `docs/setup.md` lets a new machine reach the same state.

### P0-02 Repository skeleton — S
- Deps: O-2 (git part only; the folders do not need git).
- Files: the directory tree from SPEC §3 (empty dirs with `.keep`), `.gitignore` (`out/`, `spikes/*/out/`), `.gitattributes` (`* text=auto eol=lf`; `*.png *.bmfr *.pak *.state *.wav binary`), `docs/progress.md`, `docs/decisions.md` (seeded with D-01…D-37, one line each), `docs/friction.md`.
- [x] Acceptance: the tree matches the spec. `docs/decisions.md` lists every D-xx.

### P0-03 Spike: CRT-free win32 exe — S
- Goal: confirm the D-03 toolchain path.
- Steps:
  - [x] 1. Write `main.c` with entry `bmf_win32_entry`, which calls `MessageBoxA`/`CreateWindowExW` and `ExitProcess`, declared by hand (no `windows.h`).
  - [x] 2. Compile and link with `clang --target=x86_64-pc-windows-msvc -nostdlib -ffreestanding -fuse-ld=lld -Wl,/entry:bmf_win32_entry -Wl,/subsystem:windows` plus `kernel32.lib user32.lib`.
  - [x] 3. Find every unresolved symbol clang emits (`memset`, `memcpy`, `_fltused`, `__chkstk`). Decide for each: provide our own, or link `clang_rt.builtins-x86_64.lib` (compiler-rt is allowed by D-02).
  - [x] 4. Check that a large stack array triggers `__chkstk`, and document the chosen handling: own probe, or `-mstack-probe-size` plus `/STACK:reserve,commit`.
  - [x] 5. Build a DLL variant with entry `bmf_dll_entry`, load it from the exe, and call one exported function (proves hot reload works without the CRT, D-13).
  - [x] 6. Measure the exe size, and check whether Windows Defender flags it (K-08). — size done; Defender not testable on this machine (disabled), open item in report.
- [x] Report: exact flags, the list of symbols we must provide, exe size, Defender result.

### P0-04 Spike: freestanding wasm32 — S
- Steps:
  - [x] 1. `clang --target=wasm32 -nostdlib -ffreestanding -msimd128 -mbulk-memory -mnontrapping-fptoint -Wl,--no-entry -Wl,--export-dynamic -Wl,--import-memory -O2`.
  - [x] 2. Find the compiler-rt builtins clang emits (`__multi3`, `__ashlti3`, f128 helpers, `memcpy`/`memset` lowering with bulk memory). Decide: own `src/base/builtins_wasm.c`, or forbid the source pattern (e.g. no `__int128`).
  - [x] 3. Write a minimal `index.html` + JS that instantiates the module, calls an export and prints the result. Run it in Edge headless: `msedge --headless=new --disable-gpu-sandbox <url>`, with the page reporting back as in P0-07.
  - [x] 4. Confirm that `-mrelaxed-simd` is **not** enabled by default (relaxed SIMD is nondeterministic, K-03).
- [x] Report: flags, needed builtins, binary size of a trivial module.

### P0-05 Spike: sanitizers without the CRT — S
- Problem: clang's ASan runtime on Windows expects the MSVC CRT, which conflicts with D-03.
- Steps:
  - [x] 1. Try building the P0-03 exe with `-fsanitize=address` plus the CRT (`msvcrt.lib` from the VS 18 install, if present) as a **debug-sanitize-only** variant.
  - [x] 2. Try `-fsanitize=undefined -fsanitize-trap=undefined` (trap mode needs no runtime).
- Possible outcomes:
  - (a) An ASan variant links the CRT only in a `win64 sanitize` build configuration (proposed amendment A-03).
  - (b) Fallback: no ASan. Use UBSan in trap mode, plus arena guard pages and canaries (1A-03).
- [x] Report: the outcome and the recommended build configuration.

### P0-06 Spike: cross-platform float determinism — M (most important spike)
- Goal: retire K-03 before the architecture depends on it (D-36, D-37).
- Steps:
  - [x] 1. Write one C file `det.c` with:
     - draft deterministic `sinf`/`cosf`/`atan2f`/`expf`;
     - a 2000-body "toy physics" loop (circles, gravity, pairwise collision response with `sqrt` and `/`) running 10 000 ticks;
     - a hash of all state after every 100 ticks;
     - a SIMD variant using `ext_vector_type(4)` of the integration step.
  - [x] 2. Build it for win64 (`-march=x86-64-v2`) and wasm32 with the D-09 flags. Run natively and in Edge headless.
  - [x] 3. Compare the hash sequences. They MUST match exactly.
  - [x] 4. Then deliberately break each rule from SPEC §6 (enable `-ffp-contract=fast`; use `_mm_rsqrt_ps`; set FTZ; use a raw cast of an out-of-range float to int) and confirm that each one changes the hash. This proves the tests can detect violations.
- [x] Report: pass/fail per configuration, and per-tick timing on both targets.
- **If the hashes cannot be made identical, stop and escalate to the owner before Phase 1. D-37 would be reopened.**

### P0-07 Spike: headless browser test harness with no CDP client — S
- Design: the test page itself opens a WebSocket (or `fetch` POST) to the local test server and reports results. The browser is launched with only a URL, and the server exits with the test result code. No Chrome DevTools Protocol client is needed.
- Steps:
  - [x] 1. Write a minimal C HTTP server: static files plus `POST /result`. Use a plain POST in the spike; WebSocket comes in 1B-45.
  - [x] 2. Launch `msedge --headless=new --user-data-dir=<tmp> --no-first-run <url>` from the server process, wait for the result with a timeout, then kill the browser.
  - [x] 3. Check WebGPU availability in headless mode: `navigator.gpu.requestAdapter()` with default flags, with `--enable-unsafe-webgpu`, and with a software adapter (SwiftShader: `--use-webgpu-adapter=swiftshader` or the current equivalent flag). Record which flags give a working adapter **without a GPU** (needed for CI and K-04).
  - [x] 4. Read back a rendered texture (a WebGPU clear plus one triangle) to PNG bytes, and POST them.
- [x] Report: the working flags, adapter info, and timings.

### P0-08 Spike: D3D11 at build time and in headless mode — S
- Steps:
  - [x] 1. From a small C program, `LoadLibraryA("d3dcompiler_47.dll")` and call `D3DCompile` on a trivial HLSL vertex/pixel shader. Write the bytecode out as a C array.
  - [x] 2. Create a D3D11 device with `D3D_DRIVER_TYPE_WARP`, render one triangle to an offscreen texture, read it back with a staging texture and map, and write a raw dump.
  - [x] 3. Write the minimal COM vtable declarations in C (the `ID3D11Device` and `ID3D11DeviceContext` methods used), without `d3d11.h`.
- [x] Report: required vtable slots, WARP device creation time, readback correctness.

### P0 exit
Every spike report exists. O-3 has approved the amendments in §9. P0-06 passed.

---

## 5. Phase 1a — Windows skeleton plus agent loop

### M1 — Build program, base layer, tests

#### 1A-01 `build.c` v1 — M
- Deps: P0-01, P0-03, P0-05.
- Files: `build.c`.
- Steps:
  - [x] 1. Command parser: `build <target> <config> [game_dir]`, `build test [filter]`, `build shaders`, `build bake <game>`, `build api`, `build clean`. Each new command is added by the task that needs it; 1A-01 implements `win64`, `test` and `clean`.
  - [x] 2. Toolchain discovery: `CLANG` env var, then PATH, then `C:\Program Files\LLVM\bin`. Verify the version against `toolchain.txt`; on a mismatch, error out with both versions.
  - [x] 3. Windows SDK discovery: newest folder under `Windows Kits\10\Lib`, with the `um\x64` library path. Overridable through the `BMF_WINSDK` env var.
  - [x] 4. Process spawning with `CreateProcessW`, piping clang's stdout/stderr through unchanged, and exit-code propagation.
  - [x] 5. Flag sets exactly as D-09, plus the P0-03/P0-05 findings, defined in one table per (target, config).
  - [x] 6. Outputs go to `out/<game>/<target>-<config>/`. Generated files go to `out/gen/`.
  - [x] 7. Skip-if-unchanged: hash all input file contents plus the flags. If they match the last build's stamp file, print `{"build":"up_to_date"}` and exit 0.
  - [x] 8. Print one final JSON summary line: `{"build":"ok","target":...,"ms":...,"out":...}` or `{"build":"fail",...}`.
- Note: `build.c` is CRT-free (D-04, D-12 as amended by A-12) and is built by `bootstrap.bat`. It reuses `src/base/base_types.h`, `src/base/base_builtins.c` and `src/platform/win32/win32_api.h`.
- [x] Acceptance: `build win64 debug games/_empty` builds and links a trivial game against an empty runtime. A second run reports `up_to_date`. Errors pass through in `file:line:col` form.

#### 1A-02 base: types, asserts, builtins — S
- Deps: 1A-01.
- Files: `src/base/base_types.h`, `src/base/base_builtins.c`, `src/bmf.c` (unity root, initial).
- Content:
  - The typedefs from SPEC §5.1, plus `BMF_STATIC_ASSERT` checks on their sizes.
  - Platform and architecture detection (`BMF_OS_WINDOWS`, `BMF_OS_WEB`, `BMF_ARCH_X64`, `BMF_ARCH_WASM32`, `BMF_ARCH_ARM64`).
  - `BMF_ASSERT(cond)`: in debug it calls `bmf_assert_fail(file, line, expr)` (whose platform hook writes a crash dump from 1A-35 onward); in release it compiles to nothing.
  - `bmf_panic`.
  - Own `memcpy`, `memset`, `memmove`, `memcmp` for x64 and wasm, marked `__attribute__((no_builtin))` so the compiler cannot turn their loops back into calls to themselves (infinite recursion).
  - `_fltused`, plus the stack probe from P0-03.
  - The wasm builtins from P0-04.
- [x] Acceptance: unit tests for the mem functions (overlap, alignment, sizes 0–1024). No unresolved symbols on either target.

#### 1A-03 base: memory — M
- Deps: 1A-02. The virtual-memory hooks live in `src/platform/win32/win32_core.c` (the 1A-11 file) from the start.
- Files: `src/base/base_memory.{h,c}`.
- Content:
  - `bmf_arena`: reserve/commit, push with alignment, pop-to-mark, reset, high-water mark, debug fill patterns (`0xCD` on push, `0xDD` on reset).
  - Guard page after each arena's reserved range.
  - Scratch arenas `scratch_begin(conflict)` / `scratch_end`, two per thread.
  - `bmf_pool`: fixed capacity, free list, generational `u32` handles (index:20 | generation:12), `valid`, `get`, `alloc`, `free`, and dense iteration.
  - The memory budget layout of the reserved range (configurable per game through `bmf_game_desc` extensions, D-39, with defaults).
- [x] Acceptance: unit tests cover alignment, reset, high-water marks, a pool's stale-handle detection after 4096 reuse cycles, and the guard page faulting (tested via an expected-crash subprocess test).

#### 1A-04 base: deterministic math — L (split: 1A-04a scalar, 1A-04b vector and matrix, 1A-04c fast tier)
- Deps: 1A-02, P0-06 (reuse its validated functions).
- Files: `src/base/base_math.{h,c}`, `tests/test_math.c`, `tests/gen/math_ref.c` (reference generator). Also `bmf_rng_normal` (Box–Muller) in `src/base/base_rng.h`, moved here from 1A-07.
- Note (1A-04a, 2026-11-19): the reference is computed at test time by `tests/gen/math_ref.c` (big-integer pi, ln 2 and 2/pi; double-double function values) instead of being emitted as `math_ref.inc`: 100 000 samples for 13 functions would be tens of megabytes. Cross-target identity is checked through per-function output hashes in `tests/test_math.c`.
- Content:
  - **a.** `bmf_sqrtf` (instruction), `floorf`/`ceilf`/`roundf`/`truncf` (SSE4.1 `roundss` / wasm `f32.floor`, which are exact), `fabsf`, `fminf`/`fmaxf` with defined NaN behavior, `bmf_f32_to_i32` (saturating), `sinf`/`cosf`/`sincosf` (range reduction plus minimax polynomials), `tanf`, `asinf`, `acosf`, `atanf`, `atan2f`, `expf`, `exp2f`, `logf`, `log2f`, `powf`, `fmodf`, `hypotf` (scaled). Each has documented max ULP error and domain notes.
  - **b.** `bmf_v2/v3/v4` operations as `static inline` functions, `bmf_m3x2` (2D affine), `bmf_rect`, `bmf_aabb`, `bmf_rot` (cos/sin pair), lerp/clamp/smoothstep, and color pack/unpack.
  - **c.** `bmf_fast_*`: lower-precision versions for render and audio. They are listed in an internal `simulation_forbidden` table that a test greps for in sim modules (1A-41).
  - Reference generator: computes f64 results with long Taylor/Chebyshev series in double (no libm), rounds to f32, and emits `tests/gen/math_ref.inc` with 100 000 sampled inputs per function including edge cases.
- [x] Acceptance: ULP bounds hold for all samples. win64 and wasm produce identical output bits for all samples (the wasm part is verified once M9 exists; until then it is recorded as a pending check in `docs/progress.md`). (2026-11-19: ULP bounds hold, max 0.4999 ULP; win64 = wasm/Node verified on a 4 000-input driver; the full 100 000-sample wasm run is pending M9.)

#### 1A-05 base: SIMD — S
- Deps: 1A-02.
- Files: `src/base/base_simd.h`.
- Content: `bmf_f32x4`, `bmf_i32x4` and `bmf_u32x4` through `ext_vector_type`; load/store (aligned and unaligned), arithmetic, compare, select, min/max, and the `sqrt` and `/` operations only. There are deliberately **no** rcp/rsqrt operations (D-37 rule 9).
- [x] Acceptance: the tests compare every operation against the scalar path bit-for-bit.

#### 1A-06 base: strings, format, parse, JSON writer — M
- Deps: 1A-03.
- Files: `src/base/base_string.{h,c}`.
- Content:
  - `bmf_str` operations (eq, starts_with, find, split-iterator, trim), UTF-8 decode/encode, and UTF-16 to UTF-8 conversion (for Win32).
  - `bmf_fmt` into an arena or a fixed buffer, with specifiers `%i %u %x %f %s %S(bmf_str) %v2`. Float formatting must be shortest round-trip (needed for exact JSON values), via an own Ryu-style or Grisu-style algorithm implemented from the paper.
  - `bmf_parse_i32/i64/f32` (correctly rounded f32 parse).
  - `bmf_json_writer` with object/array/key/value and escaping.
  - Switch `tools/test/test_main.c` output from its local text writer to `bmf_json_writer`.
- Note (2026-11-19): the float algorithms are an own design instead of Ryu/Grisu: shortest digits by searching decimal grids inside the f32 rounding interval (computed exactly in f64) and verifying each candidate with the exact parser; parsing by an f64 fast path with an error bound plus a 768-bit integer fallback near rounding boundaries. Same guarantees (shortest, closest, exact round trip, correctly rounded parse), no generated tables, verified by the tests. `bmf_err` was added to `base_types.h` (first fallible API).
- [x] Acceptance: float format then parse round-trips every one of 10M random f32 bit patterns exactly. The tests cover every specifier and edge case.

#### 1A-07 base: hash, RNG, sort — S
- Deps: 1A-02.
- Files: `src/base/base_hash.{h,c}`, `base_rng.h`, `base_sort.{h,c}`.
- Content:
  - A 64-bit hash, designed from multiply-xorshift mixing and documented, with avalanche tests. Streaming variant: `bmf_hasher` with init/update/final.
  - CRC32 (for PNG) and Adler-32 (for zlib).
  - PCG32 `bmf_rng`: seed, next u32, f32 in [0,1), range, normal (Box–Muller using deterministic math; deferred to 1A-04a, which provides log and cos).
  - LSD radix sort for `u32` and `u64` keys with `u32` payloads (8-bit or 11-bit digits, skipping a pass when all keys share the digit); insertion sort for n ≤ 32. Both are stable.
- [x] Acceptance: published PCG32 test vectors match. The sort is verified against the insertion sort on random data, including stability.

#### 1A-08 Test runner — S
- Deps: 1A-01, 1A-06. (Done before 1A-06 on 2026-11-19 because 1A-02's acceptance needs tests; the runner uses a local text writer, and 1A-06 switches it to `bmf_json_writer`.)
- Files: `tools/test/test_main.c`, `tests/tests.c` (registry), `tests/test_*.c`.
- Content:
  - Tests are plain functions `void test_x(bmf_test* t)` listed in one explicit table. No auto-registration macros.
  - Checks: `bmf_check(t, cond, "msg")`, `bmf_check_eq_u64`, and so on, which record file and line.
  - Output: one JSON line per test, `{"test":"math.sin_ulp","ok":1,"ms":3}`, then a summary line. The exit code is the failure count, clamped to 1.
  - Expected-crash tests run in a subprocess (the runner re-invokes itself with `--run-one name`).
  - `build test [filter]` builds and runs the runner.
- [x] Acceptance: all M1 tests pass. A deliberately failing test reports its file and line.

### M2 — Win32 platform and GPU

#### 1A-10 Win32 API declarations — M
- Deps: P0-03, P0-08.
- Files: `src/platform/win32/win32_api.h`.
- Content: hand-written declarations for only the functions, structs and constants used, grouped by DLL. Each has a comment with the MSDN name. COM interfaces (`ID3D11*`, `IDXGI*`, `IMMDevice*`, `IAudioClient*`) are declared as C vtable structs **with every slot up to the last one we use, in exact order**. Slot order is verified against the SDK headers once by a test-only check (1A-14).
- [x] Acceptance: compiles with `-Werror` and has no `windows.h` include anywhere in `src/`.
- Note (1A-10): every slot, struct layout, constant, GUID and parameter list was compared with the SDK 10.0.26100 headers by a throwaway generator (two host programs, ours vs SDK, outputs diffed). For the 1A-14 test: SDK and our names collide (`HANDLE`, `RECT`, ...), so compile two separate translation units that each print the same table (offsets, sizes, constants, GUID bytes) and compare, rather than one file that includes both headers. In C mode the WASAPI IIDs and `CLSID_MMDeviceEnumerator` have no linkable definition; take them from the `MIDL_INTERFACE`/`DECLSPEC_UUID` strings, and `KSDATAFORMAT_SUBTYPE_IEEE_FLOAT` from its `STATIC_` macro.

#### 1A-11 Win32 platform core — M
- Deps: 1A-10, 1A-03.
- Files: `src/platform/platform.h` (the internal contract, SPEC §9), `src/platform/win32/win32_core.c`.
- Content:
  - Entry point; command line via `GetCommandLineW` converted to UTF-8 argv.
  - stdout/stderr through `WriteFile` (line-buffered in arena buffers).
  - `VirtualAlloc` reserve/commit/decommit; `QueryPerformanceCounter` time in nanoseconds; high-resolution waitable timer (`CREATE_WAITABLE_TIMER_HIGH_RESOLUTION`) for sleep.
  - Files: read whole file, memory-map read-only, atomic write (temp file then `MoveFileExW` with `REPLACE_EXISTING`).
  - Threads (`CreateThread` with explicit stack size), `__atomic_*` wrappers, `WaitOnAddress`/`WakeByAddress` futex, and a semaphore.
  - **FPU setup at every thread start: MXCSR = round-to-nearest, FTZ=0, DAZ=0, all exceptions masked** (D-37 rule 10). `bmf_fpu_check()` asserts this in debug at every tick.
  - DLL loading: `LoadLibraryW`, `GetProcAddress`, plus file-change polling (cheap mtime check every 250 ms).
- [x] Acceptance: unit tests for file round-trip, atomic write, a thread spawn/join with an atomic counter, and an MXCSR check inside a spawned thread.

#### 1A-12 Win32 window and events — M
- Deps: 1A-11.
- Files: `src/platform/win32/win32_window.c`.
- Content:
  - `SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)`; window class and creation; `WM_DPICHANGED` resize; borderless fullscreen toggle.
  - Raw Input registration for the mouse (relative delta); `WM_INPUT`; keyboard via `WM_KEYDOWN/UP` scancodes mapped to the `BMF_KEY_*` enum (a positional scancode table); `WM_CHAR` (UTF-16 surrogate handling) to the text queue.
  - `WM_POINTER*` for touch and pen (`EnableMouseInPointer(FALSE)`).
  - Focus loss releases all keys; `WM_SIZE` with minimize/restore and suspend.
  - XInput through `LoadLibraryW("xinput1_4.dll")`, polled per frame, with dead-zone handling.
  - Events are pushed into a fixed-size platform event queue that the input module (1A-22) consumes.
- [x] Acceptance: a manual test window prints events as JSON lines in `--control` mode. Automated tests cover the scancode mapping table and the UTF-16 surrogate decoding.
- Note (1A-12): `--control` currently means "print platform events" (manual test in `win32_main.c`); 1A-31 replaces it with the control protocol. The key enum, key names, gamepad struct and event queue live in `platform.h`/`platform_common.c` until the input module (1A-22) and `bmf.h` (1A-24) take them over.

#### 1A-13 GPU API — S
- Deps: 1A-03.
- Files: `src/gpu/gpu.h`.
- Content (D-25):
  - Handles `bmf_gpu_buffer`, `_texture`, `_sampler`, `_pipeline`, `_bindset` (u32, generational).
  - Descriptor structs: buffer (usage vertex/index/uniform/storage/instance, size, dynamic flag); texture (format: rgba8_unorm, rgba8_unorm_srgb, bgra8, r8, depth24s8; usage sampled/render-target/copy-src); pipeline (shader id, vertex layouts with instance step, blend preset premultiplied/additive/opaque, topology, cull, depth); bindset (uniform buffer range plus textures and samplers per slot).
  - Frame API: `begin_frame`, `begin_pass(target, clear)`, `set_pipeline`, `set_bindset`, `set_vertex_buffer`, `draw_instanced`, `end_pass`, `end_frame`/`present`, `write_buffer(offset, data)`, `read_texture(tex) → rgba8 pixels` (screenshots).
  - The shader id is an enum generated per backend from the `shaders/` directory listing.
  - **Null backend** `gpu_null.c`: accepts every call and renders nothing. Used for `--no-gpu` simulation-only runs and tests (amendment A-02).
- [x] Acceptance: the null backend passes an API usage test. The header has contract comments. (2026-11-21: `gpu.null_api_usage` checks exact per-frame stats over two frames; four expected-crash tests prove validation fires with the intended message.)
- Note (1A-13, 2026-11-21): deviations from the content list above, all recorded in `src/gpu/README.md`: (1) no separate `gpu_null.c`: the frontend `gpu.c` validates and counts every call and, with the null backend, makes no device calls; D3D11/WebGPU hook in at `// backend:` lines. (2) Per D-25 ("every draw states its pipeline and bindings") there are no `set_pipeline/set_bindset/set_vertex_buffer` calls: one `bmf_gpu_draw(desc)` names them all. (3) Buffer usage is VERTEX (covers instance streams; the step mode is in the pipeline) and UNIFORM only; index and storage buffers wait for a first user. (4) Bind sets are made per shader id (WebGPU bind group layouts). (5) Readback is two-phase (`read_begin`/`read_end` with `BMF_ERR_PENDING`) because WebGPU maps asynchronously. (6) Pipelines carry `color_format`/`depth_format`, and `bmf_gpu_surface()` is a texture handle for the back buffer. New `bmf_err` values `UNSUPPORTED`, `PENDING`.

#### 1A-14 D3D11 backend — L (split: 1A-14a device and swapchain, 1A-14b resources, 1A-14c draw, passes and readback)
- Deps: 1A-12, 1A-13, P0-08.
- Files: `src/gpu/d3d11/gpu_d3d11.c`.
- Content:
  - **a.** `D3D11CreateDevice` (hardware, falling back to WARP; forced WARP in headless mode); DXGI factory 2 swapchain with `FLIP_DISCARD`, 2 buffers, `FRAME_LATENCY_WAITABLE_OBJECT`, `SetMaximumFrameLatency(1)`; tearing support check; resize; device-removed detection with a clean error message.
  - **b.** Buffers (dynamic instance ring with `MAP_WRITE_DISCARD` on wrap and `NO_OVERWRITE` otherwise), textures, samplers, render targets, and an sRGB view where requested.
  - **c.** Pipeline creation from embedded bytecode (input layout plus blend, rasterizer and depth states, all created up front and cached in the pipeline); draw calls; readback through a staging texture.
  - A test-only check, `tests/test_vtable_slots.c`, compiles **with** the SDK `d3d11.h` (test build only) and asserts that our vtable offsets match the SDK's. This is a host test, not part of the runtime (amendment A-01 covers host tools).
- [x] a. device and swapchain (2026-11-21)
- [x] b. resources (2026-11-21)
- [x] c. pipelines, draws, readback, `tests/test_vtable_slots.c` (2026-11-21)
- [x] Acceptance: on WARP, a clear-color test and a one-triangle test match expected pixels exactly. A swapchain resize stress test (1000 resizes) shows no leaks (the live-object count from `ID3D11Debug` stays stable in debug). (2026-11-21, 1A-14a: the resize part passes: `gpu.d3d11_resize_stress`, 4 live objects before and after; a deliberately leaked buffer makes it fail. Pixel tests need 1A-14c readback.) (2026-11-21, 1A-14c: `gpu.d3d11_clear_pixels` and `gpu.d3d11_triangle_pixels` match exactly on WARP; both were shown to fail on a planted error; they also pass on the Intel UHD 770 hardware device.)
- Note (1A-14a, 2026-11-21): `src/gpu/d3d11/gpu_d3d11.c` is included by `bmf.c` before `gpu.c`; `gpu.c` calls `gpu_d3d11_*` at its `backend:` points inside `#if BMF_OS_WINDOWS`. Device lost = `bmf_panic` with the operation, HRESULT name and removed reason (no recovery in Phase 1). Debug-layer errors panic (they are backend bugs, the frontend validated), warnings go to stderr as JSON lines until `bmf_log` (1A-36). Flip-model `Present` never reports occlusion here, not even minimized (it returns at once), so `begin_frame` checks `IsIconic` to honor its "0 when minimized" contract. The vtable-slot test moves to 1A-14c, when every interface the backend calls is in use.
- Note (1A-14b, 2026-11-21): (1) New `gpu.h` rule: a UNIFORM buffer must be `dynamic` to be written (frontend assert, expected-crash test). The debug layer showed D3D11 allows a partial update of a default constant buffer only with `D3D11_COPY_NO_OVERWRITE`/`DISCARD`, which would race frames in flight or drop the other bytes. Constant uniform data goes in at create. (2) The backend requires the D3D11.1 runtime (`ID3D11DeviceContext1` replaces the plain context) and the `D3D11_OPTIONS` `ConstantBufferOffsetting` and `MapNoOverwriteOnDynamicConstantBuffer`; a hardware device without them falls back to WARP (this machine: Intel UHD 770 passes). `win32_api.h` gained `CheckFeatureSupport`, the `ID3D11DeviceContext1` slots 112-123 (`UpdateSubresource1`, `VSSetConstantBuffers1`, `PSSetConstantBuffers1`), its IID and `D3D11_FEATURE_DATA_D3D11_OPTIONS`, all checked against SDK 10.0.26100 `d3d11.h`/`d3d11_1.h`. (3) sRGB textures use the `_SRGB` DXGI format directly; there is no separate sRGB view of a non-sRGB texture (no user asks for one).
- Note (1A-14c, 2026-11-21): (1) Shader bytecode comes from `gpu_d3d11_shader_codes[]`, which 1A-15 must generate (`out/gen/shaders_d3d11.h`); until then tests compile their own HLSL at test time with `d3dcompiler_47.dll` (test-only, ids 60/61). (2) Bind sets AddRef the views/buffers/samplers they name, like WebGPU bind groups. (3) D3D11.1 constant-buffer ranges are rounded up to 16 constants (256 bytes); binding the last 16 bytes of a buffer works on WARP without debug-layer messages. (4) `gpu.h`: the pass `clear_color` is linear; sRGB targets encode it (0.5 -> 188), as WebGPU does. (5) The vtable-slot test is a host check run by `build test` before the unit tests (`build.c` finds MSVC headers: newest `VC\Tools\MSVC\<ver>` or `BMF_MSVC`; skipped with a message when absent). It covers 132 typed methods, 45 struct sizes and 8 D3D11/DXGI GUIDs; WASAPI GUIDs and constants stay as checked once in 1A-10.

#### 1A-15 Build-time shader compilation — S
- Deps: 1A-01, P0-08.
- Files: `build.c` (`build shaders` command, also run automatically when shader files change), `shaders/d3d11/*.hlsl`.
- Content: for each `shaders/d3d11/<name>.hlsl` with entries `vs_main`/`ps_main`, compile with `D3DCompile` (target `vs_5_0`/`ps_5_0`, `D3DCOMPILE_OPTIMIZATION_LEVEL3` in release, `DEBUG|SKIP_OPTIMIZATION` in debug) into `out/gen/shaders_d3d11.h`, which contains the `bmf_shader_id` enum and the bytecode arrays. Compiler errors are re-printed in `file:line:col: error:` form.
- [x] Acceptance: a deliberately broken shader produces a clickable error line and exit code 1. (2026-11-21: syntax error, warning, missing entry point, error inside an `#include`d file, bad file name, unsupported resource kind and out-of-range register each print `<full path>:<line>:<col>: error: ...` and exit 1, from `build shaders`, `build win64` and `build test`.)
- Note (1A-15, 2026-11-21): (1) `out/gen/shaders_d3d11.h` holds debug and release bytecode (`#if BMF_DEBUG`), so one file serves both configurations; it also carries the b/t/s registers each shader declares (read from the DXBC RDEF chunk, debug and release must agree), and the D3D11 backend now asserts in `bmf_gpu_bindset_create` that a bind set fills exactly those slots (the promise in `gpu.h`). (2) Test shaders moved from test-time `D3DCompile` to `tests/shaders/d3d11/*.hlsl`, compiled by the same generator into `out/gen/test_shaders_d3d11.h` (ids 56..63; `build test` only): one way to compile HLSL. (3) Regeneration is keyed on the contents of every file under `shaders/d3d11` plus the compiler DLL's size and time; `build win64` and `build test` run it first. (4) Strictness and warnings-as-errors are on. (5) Debug bytecode is not reproducible (`D3DCOMPILE_DEBUG` embeds a PDB GUID); release bytecode is.

### M3 — Engine core, input, draw2d

#### 1A-20 draw2d — L (split: 1A-20a instances, sorting and batching; 1A-20b SDF shader; 1A-20c cameras)
- Deps: 1A-14, 1A-15, 1A-07.
- Files: `src/draw2d/draw2d.{h,c}`, `shaders/d3d11/draw2d.hlsl`.
- Content:
  - **a.** The 48-byte instance struct (SPEC §12.2) with a `BMF_STATIC_ASSERT` on its size. Per-frame instance array in the frame arena; `u64` sort keys; radix sort; batch building (runs with equal pipeline and texture become one draw); upload to the GPU ring in one write.
  - Public calls: `bmf_draw_rect`, `_rect_rounded`, `_circle`, `_ring`, `_line` (capsule), `_triangle`, `_sprite`, `_text`. Each takes an explicit layer.
  - **b.** One HLSL pipeline: the vertex shader expands a unit quad per instance (rotation, size, padding for antialiasing); the pixel shader picks an SDF by `kind` (rounded-box, circle, ring, capsule, triangle, glyph-capsule, textured sprite), computes AA coverage with `fwidth`, and outputs premultiplied color.
  - **c.** World camera (y-up meters, default 64 px/m, D-19) and screen camera (y-down logical pixels); a camera stack per layer; `bmf_camera_world_to_screen` and `screen_to_world` (used by input for pointer mapping).
- [x] a. instances, sorting, batching (2026-11-21)
- [x] b. SDF shader (2026-11-21)
- [x] c. cameras (2026-11-21)
- [x] Acceptance:
  - [x] WARP golden images of a shape test sheet. (2026-11-22: `tests/golden/d3d11/draw2d.shapes.png` and `draw2d.cameras.png`, checked by `draw2d.d3d11_sdf_sheet` and `draw2d.d3d11_camera_pixels` (1A-41). 2026-11-21: moved to 1A-41, which needs M4 and so cannot come before 1A-20; meanwhile `draw2d.d3d11_sdf_sheet` compares every pixel of the sheet with a CPU reference and `draw2d.d3d11_pixels`/`draw2d.d3d11_camera_pixels` check exact pixels.)
  - [x] Bench sprites-10k: CPU submit plus sort < 0.5 ms (SPEC §12.3 targets), measured by the profiler once 1A-36 lands; until then by QPC around the call. (2026-11-21, 1A-20a: 74 µs for submit + sort + gather + upload + batching of 10 000 sprites on 8 layers x 4 textures, win64 -O2 LTO, null backend, best of 200, QPC around the calls in a throwaway harness; re-measure with the D3D11 ring copy in the 1A-42 bench scene. 2026-11-22, 1A-42: `tests/bench/sprites10k` with its perf.budget, null backend: draw p99 78..81 µs + draw2d_flush p99 66..81 µs; the D3D11 ring copy is not measurable headless (WARP rasterizes inside the map) and windowed only with an occluded window here: flush p50 145 µs vs 57 µs on null.)
  - [x] Draw call count for the test sheet ≤ 3. (2026-11-21, 1A-20b: `draw2d.d3d11_sdf_sheet`, every kind plus a sprite: 2 draws.)
- Note (1A-20a, 2026-11-21): (1) Instances hold target pixels (y down); cameras (1A-20c) will transform at submit, so the shader never needs a camera and layers need no uniform changes. (2) Layout: position, size, rotation (f32), color (u32, read as U8X4 and swizzled), extra f32x4 (uv rect, or the other capsule/triangle points), then two u32: kind (8 bits) + corner radius f16, stroke f16 + softness f16. The three SPEC params fit only as f16 next to a 16-byte uv rect. (3) Sort key layout as in SPEC §12.2, but depth and seq stay 0: the radix sort is stable, so submission order survives without a sequence number (and constant bytes cost no passes). (4) `bmf_draw_text` moves to 1A-21 (it needs the font). (5) `shaders/d3d11/draw2d.hlsl` exists already with per-kind quad placement and a plain fill, so the pipeline, bind set check and pixel tests run now; 1A-20b adds the SDFs. (6) Shapes sample a built-in 1x1 white texture, so shapes and sprites share one pipeline and bind set layout.
- Note (1A-20b, 2026-11-21): (1) Antialiasing does not use `fwidth`: instances are in target pixels, so each SDF is an exact pixel distance with gradient length 1, and coverage = saturate(0.5 - d / (1 + softness)). `fwidth` (the L1 norm of the screen derivatives) would widen diagonal edges by up to 1.41 and depends on each rasterizer's derivative precision, which hurts golden parity across backends (A-08). (2) A CPU twin of the distance functions in the test matches WARP exactly (max difference 0 over a 128x128 sheet with 914 edge pixels) and the Intel UHD 770 within 1. (3) The WARP golden image of the sheet waits for the golden infrastructure (1A-41); the CPU-reference comparison covers the shader meanwhile. (4) Thin shapes (< 1 px) are point-sampled: fainter than their area. (5) SPRITE edges are antialiased with the box SDF, so rotated sprites have smooth edges without texture padding.
- Note (1A-20c, 2026-11-21): (1) Cameras are applied at submit (points through an m3x2, lengths times one scale, angle = camera rotation - shape rotation); the instances and the shader stay in target pixels, so cameras never split batches. (2) `bmf_draw2d_begin_frame(frame, view)` now takes the view (physical size, DPI scale) that submits are placed for, and resets every layer's stack to the default world camera (D-19: 64 logical px/m, origin at the view center). (3) `bmf_camera` = space, position (WORLD: point at the view center; SCREEN: point at the top-left), pixels_per_unit, rotation (the view turns counter-clockwise). `bmf_camera_world_to_screen`/`screen_to_world` work in logical pixels for a given view size with deterministic math, for input (1A-22). (4) The 1A-20 golden-image acceptance item waits for 1A-41; everything else in 1A-20 is done.

#### 1A-21 Stroke font — M
- Deps: 1A-20.
- Files: `src/draw2d/font_stroke.c` (glyph data plus layout).
- Content:
  - Glyph data for ASCII 32–126 as line segments on an integer grid, authored in code.
  - Per-glyph advance width; kerning: none.
  - `bmf_text_measure` and `bmf_draw_text(pos, size, color, align, str)`; multi-line text; alignment left/center/right.
  - Stroke width as a parameter.
  - Glyph quality is reviewed by an agent viewing a `shot` of the full character sheet at 3 sizes.
- [x] Acceptance (2026-11-21):
  - [x] Every printable ASCII character renders (`draw2d.d3d11_text_sheet`, viewed at sizes 12, 20 and 32).
  - [x] Measuring is consistent with drawing (shared advance code; no ink outside the measured boxes; aligned lines reach both measured edges).
  - [x] A golden image of the character sheet. (2026-11-22: `tests/golden/d3d11/draw2d.font.png`, checked by `draw2d.d3d11_text_sheet` (1A-41). 2026-11-21: moved to 1A-41 like 1A-20's sheet; meanwhile `draw2d.d3d11_text_sheet` compares every pixel with a CPU reference.)
- Note (1A-21, 2026-11-21): (1) API: `bmf_text_measure(size, text)` and `bmf_draw_text(layer, position, size, stroke_width, color, align, text)` with `bmf_str` UTF-8 text; `size` is the line height (em) in camera units, `position` the top of the box at the left/center/right per `align`, `stroke_width` 0 = 0.08 x size. (2) Grid: em 64 units, baseline 48, caps 44, x-height 32, descender -12; points keep a 3-unit margin inside each glyph's advance cell and the line box, so default-stroke ink never leaves the measured box. (3) Glyphs are authored as readable polyline strings (`"x,y x,y|x,y"`) parsed once into a segment table on first use; 853 segments, about 9 per character. Each segment is a GLYPH instance (capsule SDF): text batches with shapes. (4) Text is upright in WORLD and SCREEN cameras (the down axis follows the sign of the camera transform's determinant) and turns with a rotated camera. (5) Glyph quality was reviewed from the WARP sheet image (no `shot` before 1A-32).

#### 1A-22 Input — M
- Deps: 1A-12, 1A-20c.
- Files: `src/input/input.{h,c}`.
- Content:
  - Action table validation: unique names, at most 64 buttons, at most 8 axes.
  - Default bindings plus a rebinding API.
  - Per-frame device state aggregated from the event queue; per-tick sampling into `bmf_input` with edges computed per tick (SPEC §10).
  - Pointer mapping to world and screen positions using the camera.
  - `bmf_input` injection API used by the protocol (1A-31) and replay (1A-33).
- [x] Acceptance: unit tests cover edge detection when frames run 0, 1 or 4 ticks; a press-and-release within one frame still produces a press on exactly one tick; and axis normalization. (2026-11-21: `input.edges_frames`, `input.short_presses`, `input.axis_normalization`, plus validation, bindings, pointers, injection and text tests.)
- Note (1A-22, 2026-11-21): (1) The module never calls the platform: the engine pumps events (`bmf_input_event`) and gamepads (`bmf_input_set_gamepads`) per frame and calls `bmf_input_sample_tick` per tick; the protocol feeds raw keys and text the same way and uses `bmf_input_inject_button/_axis/_pointer` for `press`, `axis` and `pointer`. Replay plays stored `bmf_input` directly and needs no input call. (2) Bindings are u16 values: bmf_key values, `BMF_MOUSE_*`, `BMF_PAD_*` buttons and triggers, the 2D sources `BMF_KEYS_WASD/ARROWS`, `BMF_PAD_LSTICK/RSTICK/DPAD`, and direction flags `BMF_AXIS_UP/...` that turn a digital source into one direction of an AXIS2 (so any four keys can drive an axis); 8 per action. To free the `BMF_MOUSE_LEFT...` names for bindings, the platform's `bmf_mouse_button` values became `BMF_MOUSE_BUTTON_LEFT...`. (3) Every press is counted (up to 15 waiting): a tap shorter than a frame is one pressed tick, two taps give two. Axes have no edges. (4) `BMF_ACTION_POINTER` gates `bmf_input.pointer[]` (zero without one); slot 0 is the mouse and the primary touch; `world` uses a pointer camera the game sets (`bmf_input_set_pointer_camera`, default world camera). (5) `bmf_input` is 224 bytes with an explicit `reserved` field (no implicit padding, replays compare bytes); `bmf_pointer` has `u8` flags. (6) SPEC §10's `{ "aim", BMF_ACTION_POINTER }` does not compile under the game flags (`-Wextra -Werror`, missing field initializer); tables write `{ 0 }` for empty bindings.

#### 1A-23 Engine core and game loop — M
- Deps: 1A-11, 1A-22, 1A-20.
- Files: `src/core/core.{h,c}` (new folder, proposed in amendment A-05), `src/platform/win32/win32_main.c`.
- Content:
  - `bmf_ctx`.
  - `bmf_game_desc` validation: API version, state size > 0, tick rate 30–240, field and action tables. Each failure is a startup error JSON line.
  - State-block allocation (zeroed); fixed-step loop exactly as SPEC §8.3, with `max_steps_per_frame` and spiral-of-death protection.
  - Event queue for simulation-to-presentation events (sfx; an audio stub until M7).
  - Waitable-swapchain frame pacing.
  - Static and DLL game linking modes; hot reload per SPEC §8.5 (copy the DLL to `game_<n>.dll`; compare size and layout hash; keep or reset the state).
  - The command-line flags from SPEC §11.1 parsed here.
- [x] Acceptance (2026-11-22): a template game that draws a moving circle runs. Editing its color and rebuilding the DLL hot-reloads within 1 s with the state kept. Changing the state layout triggers a reset event. (`games/_loop`, debug, headless WARP and windowed D3D11: DLL rebuild about 150 ms, then `{"event":"reload","state":"kept",...}` 322–367 ms after the build returned; layout change gives `"state":"reset"`. Unit tests in `tests/test_core.c`.)
- Note (1A-23, 2026-11-22): (1) One engine per process: in debug the game DLL compiles only the engine headers, `base_builtins.c` and the game, and imports every other engine function from the exe. build.c compiles the debug exe to an object, lists its external `bmf_*` functions from the COFF symbol table into a `.def`, links with `/def` and `/implib:game.lib`, and builds the exe before the DLL (the exe does not include the game, so a game-only change leaves it up to date and it can stay locked while running). Without this, each DLL would carry its own draw2d/input state. (2) `game.dll` is copied to `game_0.dll`/`game_1.dll` alternately and the copy is loaded; a change is loaded after one unchanged 250 ms poll. (3) The engine copies the action table (input must not point into an unloaded DLL) and re-inits input only when the table changed; `bmf_input_check_actions` (new) checks a reloaded table without touching input state. (4) `bmf_ctx` is a struct with read-only public fields (`tick`, `tick_rate`, `dt`, `seed`, `view_size` (draw only), `level`, `frame`). `bmf_field`/`bmf_field_type` and `BMF_API_VERSION` live in `core.h` until 1A-30/1A-24. (5) `bmf_sfx_play(cx, sound, volume, pan)` queues presentation events (counted, audio stub until M7). (6) `--control` and `--replay` are parsed and answered with `not_implemented` until 1A-31/1A-33; the 1A-12 event-printing `--control` test mode is removed. `--scale X` is read as real-time speed (see progress note). (7) No rendering during window drag/resize (modal loop); minimized pauses the simulation; an occluded window keeps real time and sleeps 16 ms per frame. (8) Release `_empty` grew from 53 760 to 156 160 bytes: the runtime now really uses the GPU, draw2d, font and input code.

#### 1A-24 `bmf.h` public header v0 — S
- Deps: 1A-20…1A-23.
- Files: `src/bmf.h`.
- Content: the public API assembled from module headers. Only public types and functions, each with a contract comment (SPEC §16), and `BMF_API_VERSION 0`. Internal module headers are not exposed.
- [x] Acceptance (2026-11-22): a game compiles including only `bmf.h`. Every public function has a contract comment (checked by `build api` in 1A-43; until then by review; 2026-11-22: `build api` and the `api` host check share the scan). (Checked automatically by the new `build test` host check `api`: 239 functions, each with a contract comment above it or its group; `games/_empty` and `games/_loop` compile with only a copy of `bmf.h` on the include path. Planted failures caught: a game calling `bmf_draw2d_get_stats`, a function with its comment removed.)
- Note (1A-24, 2026-11-22): (1) `src/bmf.h` holds the public declarations themselves (moved, not included): types and asserts, memory (arenas, scratch, pools, `bmf_memory_desc`), math, SIMD, hash, RNG, sort, strings and formatting, `bmf_key`, drawing (cameras, shapes, text), input (actions, bindings, `bmf_input`, run-time action calls) and the game model (`BMF_API_VERSION 0`, game limits, `bmf_field`, `bmf_ctx`, `bmf_game_desc`, `bmf_game`, `bmf_sfx_play`). Module headers keep only the engine side and include `bmf.h`; `base_types.h`, `base_math.h`, `base_simd.h`, `base_hash.h`, `base_rng.h` and `base_sort.h` were entirely public and are gone. (2) Kept internal (adding later is not a breaking change): platform, GPU, `bmf_draw_sprite` (needs a public texture handle: 1B-32/1B-33), draw2d frame/flush/stats, input feeding and injection, `bmf_core_*`, `bmf_arena_init`/`bmf_memory`, UTF-16 conversion, the JSON writer, key names. (3) The debug game DLL now compiles only `bmf.h` and `base_builtins.c`, so a game that uses an internal declaration fails its debug build. (4) build.c and `tests/test_vtable_slots.c` include `bmf.h` instead of `base_types.h`.

### M4 — Debug and agent interface

#### 1A-30 Reflection — M
- Deps: 1A-23, 1A-06.
- Files: `src/debug/reflect.{h,c}`.
- Content:
  - `bmf_field` (name, type, offset, count, count_field) and type enum (`I32, U32, I64, U64, F32, V2, V3, V4, B32, U8, HANDLE`).
  - Path parser for `name`, `name[i]` and `name[*]`.
  - Get/set with type checking and bounds checking (bounded by the live count).
  - `dump` with a prefix filter; JSON values written in shortest round-trip float form.
  - `bmf_fields_hash` (hash of names, types, offsets and counts) compared to the declared hash.
  - Built-in engine paths: `rng`, `tick`, and `phys.*` once M6 lands.
  - NaN/Inf scan over all reflected f32 fields (D-37 rule 11).
  - "Did you mean" suggestions by edit distance.
- [x] Acceptance (2026-11-22): unit tests on a synthetic state struct cover every type, out-of-range indices, live-count bounds and suggestions. (`tests/test_reflect.c`, 9 tests on a 208-byte state with all 12 field types; 8 planted bugs caught.)
- Note (1A-30, 2026-11-22): (1) `bmf_field`/`bmf_field_type` stay in `bmf.h` (since 1A-24); `bmf_field_type_size` and the field-table validation moved from core to `src/debug/reflect.c` (`bmf_reflect_check_fields`, same messages). (2) "Built-in path `rng`": the engine owns no RNG in the state block, so the engine-known sub-struct is reflected as a new field type `BMF_T_RNG` (a `bmf_rng`, value `[state, inc]`, set needs an odd inc); `BMF_T_COUNT` is now 12, `BMF_API_VERSION` stays 0 (additive, before the freeze). Built-in `tick` is read-only; the name `tick` is reserved. (3) `bmf_fields_hash` hashes name, type, offset and count per field (not `count_field`), 0 for an empty table; debug builds now reject a game whose `state_layout_hash` differs, with the value to declare in the message (`games/_loop` declares `0x8f33ca16b24c85fc`). A layout change during hot reload is therefore rejected first, then reset after the hash is updated. (4) Release builds keep the validation but not the hash check (SPEC §8.4: debug only). (5) The NaN/Inf scan is provided for the state-hash pass of 1A-34; nothing calls it per tick yet.

#### 1A-31 Control protocol — M
- Deps: 1A-30, 1A-22.
- Files: `src/debug/protocol.{h,c}`.
- Content:
  - stdin reader thread to a lock-free line queue to the main thread.
  - Tokenizer; dispatch table (command name, argument spec, handler) so adding a command is one table row.
  - The full command set from SPEC §11.2, except commands owned by later tasks (`shot` in 1A-32, `record`/`replay` in 1A-33, `snap`/`hash` in 1A-34, `profile`/`mem`/`log` in 1A-36, `phys` in 1B-11). Those return `{"ok":0,"error":"not_implemented"}` until their task lands.
  - Paused-by-default semantics in `--control` mode; `run`/`pause`.
  - Input holds (`press X N`) scheduled per tick.
  - `watch` events.
  - Strict one-response-per-request ordering; error code enum.
  - The protocol version is reported by a `hello` command: `{"ok":1,"bmf":API_VERSION,"game":name,"tick_rate":60}`.
- [x] Acceptance (2026-11-22): a scripted protocol test (the test runner spawns the game with `--headless --control --no-gpu` and pipes a command script) checks exact responses for every command. (`protocol.process` spawns the runner itself as `--game-child protocol` with a piped script; `protocol.commands` checks the exact response of every command and error code in-process; 7 planted bugs caught. Also run by hand on `games/_loop` debug: headless with `reload`, windowed with `run`/`pause`.)
- Note (1A-31, 2026-11-22): (1) `run`/`pause` answer `{"ok":1,"tick":T,"running":B}`, `set` answers the new value, `watch` the current value, `reload` `{"ok":1,"state":"kept"|"reset","tick":T}`; SPEC §11.2 leaves these open. (2) `press`/`axis` take TICKS >= 1 (default 1); holds are released by an after-tick hook in core. (3) Empty lines and `#` comments are not requests. (4) `BMF_AGENT` (default 0) and `BMF_PROTOCOL_ENABLED` live in `protocol.h`; release builds without it answer `--control` with `not_supported`. (5) New: `bmf_platform_stdin_read`, `bmf_str_edit_distance` (reflection now uses it), `bmf_core_request_quit`/`_quit_requested`, `bmf_core_dll_reload`; the test runner's `--game-child`. (6) Protocol writes (`set`, `press`, ...) are not recorded anywhere yet: replays (1A-33) must capture them.

#### 1A-32 Headless mode and screenshots — M
- Deps: 1A-14, 1A-31.
- Files: `src/debug/shot.c`, `src/base/base_png_write.c`, `src/base/base_png_read_stored.c`.
- Content:
  - `--headless` uses WARP with an offscreen target at a configurable size (default 1280×720, `--size WxH`).
  - The `shot` command calls `draw` for the current state into the offscreen target, reads it back and encodes it to PNG (stored deflate blocks, CRC32, Adler-32).
  - A minimal PNG reader for stored-deflate files only, used by golden comparisons in 1A-41. The full inflate comes in 1B-30.
  - Image diff: per-channel tolerance and differing-fraction metric; writes a diff PNG.
- [x] Acceptance (2026-11-22): `shot` output opens in standard image viewers. Encode then decode round-trips. The diff tool detects a one-pixel change. (Shots of `games/_loop` decoded by Windows GDI+ (System.Drawing) and by Python's zlib with every CRC checked: circle pixel 0x3DA5F4; `png.roundtrip`, `png.reference` (files from an independent encoder, all row filters), `shot.diff` (one channel of one pixel off by 1 found at its position); 9 planted bugs caught.)
- Note (1A-32, 2026-11-22): (1) `--size WxH` (16..8192) sets the headless target and also the initial window size. (2) `shot` responds `{"ok":1,"path":P,"width":W,"height":H,"bytes":N,"tick":T}`; errors `bad_args` (path not .png, size), `not_supported` (no display, or `--no-gpu`), `io_failed` (new error code). (3) The protocol poll moved to the start of the frame, outside the GPU frame, so `shot` renders a GPU frame of its own (`bmf_core_capture`). (4) A header `src/base/base_png.h` was added next to the two listed .c files. (5) The image diff lives in `src/debug/shot.c` (`bmf_image_diff`); golden comparison (1A-41) uses it.

#### 1A-33 Replay — M
- Deps: 1A-31, 1A-07.
- Files: `src/debug/replay.{h,c}`.
- Content:
  - The `.bmfr` format (SPEC §11.4): header including `build_id` (hash of the runtime and game sources) and `tick_rate`.
  - Input stream codec: XOR delta against the previous tick's `bmf_input`, then byte-level RLE.
  - Checkpoints every N ticks (default 60).
  - `record start/stop`; `--replay`; `--replay --verify` (exit 0 on match; on mismatch, prints the first diverging tick, both hashes, and the reflected fields that differ, using a state snapshot taken at the previous checkpoint).
  - Recording is always on in debug (ring of the full session) so crash dumps have the inputs.
- [x] Acceptance (2026-11-22): record then replay produces an identical hash sequence. Mutating one input byte makes verification fail at the expected tick with a field diff. (`replay.roundtrip`: 250 recorded ticks with every input kind and a protocol `set`, replayed from another seed, per-tick state hashes identical. `replay.mutated`: one byte of tick 139's input cleared: mismatch at checkpoint 190, last match 130, `"fields":[{"path":"jump.down","value":1,"at_last_match":0}]`; a second byte (tick 209): mismatch at 250 with `jump.presses` 42 vs 2; `--replay --verify` exits 0 / 1. `games/_loop`: 3600 ticks recorded (6781 bytes) and verified. 10 planted bugs caught.)
- Note (1A-33, 2026-11-22): (1) Format beyond SPEC §11.4: the file carries the start state (recordings can start at any tick), state-write records (protocol `set` replays exactly), and per-field hashes at every checkpoint, which is what lets the mismatch report name the fields that differ. (2) "Ring of the full session": implemented as a session recording from start (restarted by hot reload) in reserved address space (256 MiB of records, about 1 byte per idle tick), not a ring; a full buffer breaks the recording instead of dropping the oldest input. (3) The first diverging tick is reported at checkpoint precision (default every 60 ticks), with the last matching checkpoint. (4) `BMF_BUILD_ID` from build.c; a differing build id only warns. (5) `--replay --control` loads the replay and lets protocol steps consume it.

#### 1A-34 Snapshots and hashing — S
- Deps: 1A-30.
- Files: `src/debug/snap.c`.
- Content: `hash` (streaming hash of the state block plus the tick index); `snap save/load` into named slots in a debug arena (max 16); NaN scan wired into the hash pass.
- [x] Acceptance (2026-11-22): save, step 100, load, step 100 gives an identical hash. A NaN deliberately written via `set` is reported. (`snap.roundtrip`: `snap save a` at tick 10, `step 100`, `hash`, `snap load a`, `step 100`, `hash`: identical responses, and the load restores the saved hash. `snap.nonfinite`: `set numerator 0` and `set divisor 0`, one tick (the game computes ratio = 0 / 0), then `hash` answers `{"ok":0,"error":"nonfinite_state","detail":"'ratio' is NaN or Inf at tick 6: never allowed in the state (D-37 rule 11)"}`; the same for Inf; a process run to the tick-60 checkpoint stops with the debug assert naming `ratio`. `games/_loop` by hand: save at 30, hash at 130, load, hash equal to 30's, step 100, hash equal to the first 130. 10 planted bugs caught.)
- Note (1A-34, 2026-11-22): (1) `set` refuses NaN/Inf (1A-30, D-37 rule 11), so "a NaN written via `set`" is done through the game: `set` writes the operands and the tick makes the NaN; refusing NaN in `set` stays. (2) `hash` reports a NaN/Inf as the new error `nonfinite_state` (with the path) instead of hashing; `bmf_core_state_hash` itself asserts in debug builds, as D-37 rule 11 says for the state hash pass, so replay checkpoints stop a debug game within 60 ticks of a NaN. (3) `snap save/load NAME` answer `{"ok":1,"name":NAME,"tick":T}`; new error codes `unknown_snap` and `too_many_snaps`; names are 1..31 characters of `A-Z a-z 0-9 _ . -`. Slots hold the state block and tick only (not input holds or watches), are dropped when loaded into another layout and cleared by `bmf_core_start`. (4) A header `src/debug/snap.h` was added next to `snap.c`. (5) Recordings: a snapshot load (and, fixing a 1A-33 gap, a protocol `replay` load) replaces the tick as well as the state, which a state-write record cannot express; both now restart the session recording and break an explicit recording, like a hot reload (`bmf_replay_on_state_replaced` replaces `bmf_replay_on_game_swap`). (6) The test runner's `--game-child` takes `snap` as well as `protocol`.

#### 1A-35 Crash handling — S
- Deps: 1A-33, 1A-34.
- Files: `src/debug/crash.c`, `src/platform/win32/win32_crash.c`.
- Content:
  - `SetUnhandledExceptionFilter` plus the assert hook.
  - On a crash, write `out/crash/<UTC>.bmfr` (inputs from tick 0 to the crash tick) and `.state` (the last checkpoint state), and print the crash JSON line (SPEC §11.4) with exception code and address.
  - Re-entrancy guard. Crash-time code uses only pre-allocated memory.
- [x] Acceptance (2026-11-22): expected-crash tests (null dereference, assert, divide by zero via an integer path) produce a replay, and replaying it reproduces the crash at the same tick. (`crash.null_write`, `.assert`, `.divide_by_zero`, plus `.panic` and `.stack_overflow`: a `--game-child crash` process jumps, then crashes on purpose in its 75th tick; exit code = the exception code (0xC0000005, 0xC000001D, 0xC0000094, 0xC000001D, 0xC00000FD), exactly one crash line with `"tick":74,"phase":"tick","replay":...,"state":...`, the replay covers ticks 0..75, the `.state` holds the tick-60 checkpoint; `--replay DUMP --verify` crashes again with the same line content and tick. 10 planted bugs caught.)
- Note (1A-35, 2026-11-22): (1) Not `SetUnhandledExceptionFilter`: with D-09's `-fno-asynchronous-unwind-tables` our frames have no unwind data, so the system never reaches the top-level filter (verified: the process died without calling it). A vectored handler takes fault codes raised in our own modules (exe, libraries loaded through `bmf_platform_library_load`) instead; faults elsewhere go on to the normal search. (2) Dumps go to `<exe dir>/crash/<UTC>-<game>.bmfr` and `.state`, not `out/crash/`: the exe dir is known at crash time without depending on the working directory; the crash line gives the absolute paths. (3) The crash line adds to SPEC §11.4's keys `detail`, `code`/`address` (exceptions), `phase`, `state`, `dump_error`. (4) The `.state` file is a `bmf_state_file_header` (112 bytes: magic "BMFS", tick, state hash, layout hash, build id, game name) plus the state block; nothing reads it yet. (5) The crash `.bmfr` has no final checkpoint and ends after the crashing tick's input. (6) The replay writer now writes from parts (`bmf_platform_file_write_atomic_parts`) instead of assembling the file in a reserved arena. (7) New platform calls: `bmf_platform_set_crash_hook`, `bmf_platform_utc_ns`, `bmf_platform_dir_create`, `bmf_platform_file_write_atomic_parts`; core: `bmf_core_running`, `bmf_core_phase_name`. (8) Plain release builds print the crash line without a dump (no session recording there).

#### 1A-36 Profiler, memory report and logging — M
- Deps: 1A-31.
- Files: `src/debug/profile.{h,c}`, `src/debug/log.c`.
- Content:
  - Zone enum and game extension range; `bmf_zone_begin/end` as `static inline` with debug and agent builds only.
  - `rdtsc` calibrated against QPC at startup.
  - Per-tick ring of 1024 ticks; `profile N` computes calls, mean, p50, p99 and max per zone plus frame stats and counters.
  - `mem` reports every arena's used, committed and high-water values.
  - `bmf_log` ring buffer with levels; JSON lines to stderr in control mode; `log` drains it.
- [x] Acceptance (2026-11-22): profile output for a synthetic busy loop of known cost is within 5% of the expected value. A zone-nesting error is detected in debug. (`profile.busy_loop`: a game zone around a spin of 50, 200 and 1000 us timed by the clock, `profile 60` p50 within 5% (seen: 50.03, 200.01, 1000.02 us), plus a 100/300 us mix checking p50, p99, mean and max; 25 repeated runs stable. `crash.zone_order` and `crash.zone_left_open`: debug builds stop with `bmf_zone_end(game.0): the innermost open zone is game.1 (zones must nest)` and `bmf_zone_end(tick): the innermost open zone is game.0 ...`, and the crash dump replays it. 12 planted bugs caught.)
- Note (1A-36, 2026-11-22): (1) Calibration: rdtsc is measured against `bmf_platform_time_ns` (QPC) over the whole time since `bmf_core_start` instead of a wait at startup; the first report waits until 10 ms have passed. (2) "Per-tick ring of 1024 ticks": the rings hold the last 1024 calls per zone (and 1024 frame times); stats are per call, which is what `calls`/`mean_us`/`p50_us`/`p99_us`/`max_us` describe, and zones outside ticks (draw, flush, present) fit the same way. (3) `profile N` with N >= 0: a new window, N ticks, the report, a new window; `profile 0` reports what ran since the last report (useful while `run`). The report adds `ticks`, `frames`, `nesting_errors`, `counter_hz`; `bodies`/`contacts` arrive with physics (M6). (4) Public additions in bmf.h (additive, `BMF_API_VERSION` stays 0): `BMF_AGENT`/`BMF_TOOLS_ENABLED` (moved from protocol.h), `bmf_zone` with engine zones 0..4 and game zones 32..63, `bmf_zone_begin/end`, `bmf_profile_zone_begin/end`, `bmf_log_level`, `bmf_log`, `bmf_log_va`, `bmf_log_count`, and `bmf_game_desc.zone_names`/`zone_name_count`. (5) `mem` lists the game's arenas, then the replay recorders' and player's and the snapshot slots' that exist. (6) Log: 256 messages of 255 bytes; `log [LEVEL]` drains all and returns those of at least LEVEL with `dropped` and per-level `counts`; stderr echo only in `--control` runs and only from the main thread (new `bmf_platform_is_main_thread`). (7) No `src/debug/log.h`: the log's engine side is declared in `profile.h`.

### M5 — Hello game, golden infrastructure, API.md

#### 1A-40 `games/hello` — S
- Deps: M4.
- Files: `games/hello/game.c`.
- Content: N bouncing circles with manual integration (no physics module), wall collisions, a click/tap to spawn, a `jump` action to impulse all circles, a score counter, text with stroke font, field table, actions. All constants per second (D-37 rule 15).
- [x] Acceptance (2026-11-22): it runs windowed, headless and under control mode. It is used as the template for new games. (Debug DLL build: windowed free run (3 s, killed), windowed `--control` with `step 30` and a `shot` (checked by eye: 8 circles, walls, score text), headless free run, headless `--control` on WARP: `press jump` lifts every circle to the ceiling (score 0 to 5 in 40 ticks), `pointer 0 2 3 down/up` spawns circle 9 at (2, 3), `hash`, `shot` checked by eye. Release build ok. 600 ticks at 120 Hz recorded with a jump and a spawn and verified by `--replay --verify` (exit 0). The header comment walks through the parts of a game as the template; `games/_loop` points new games here.)
- Note (1A-40, 2026-11-22): (1) Score = circles reaching the ceiling (a jump is how to score). (2) Up to 64 circles; a click with 64 does nothing; 8 at start from the seed. (3) Floor bounces slower than 0.6 m/s come to rest so circles settle instead of jittering. (4) The field is a fixed 20 x 11.25 m (the default world camera at 1280 x 720); other window sizes show more or less around it. (5) Circles do not collide with each other (no physics module before M6).

#### 1A-41 Golden test infrastructure — M
- Deps: 1A-32, 1A-33, 1A-40.
- Files: `tools/test/golden.c`, `games/hello/tests/*`.
- Content:
  - `build test` discovers every `games/*/tests/*.bmfr` and runs `--replay --verify` at the game's tick rate **and** at 120 Hz, with replays recorded per rate.
  - Each `*.png` golden with a sidecar `*.shot` (tick, size) is compared using the tolerances in SPEC §15.
  - Moved here from 1A-20 and 1A-21: WARP golden images of the draw2d shape test sheet (every kind, a sprite, cameras) and of the stroke-font character sheet (every glyph at 3 sizes, the alignments).
  - `--update-golden NAME` regenerates goldens and prints each changed file.
  - A static check greps simulation code paths (`tick` call graph approximated by file list: `src/physics2d/`, and game files declared sim-only) for `bmf_fast_`, `rdtsc`, raw `(i32)` casts of floats, and `__builtin_fma`. Lint failures are test failures.
- [x] Acceptance (2026-11-22): hello goldens pass. A deliberate change of the bounce constant fails both replay and image goldens with readable output. (`games/hello/tests/bounce.script` recorded at 60 and 120 Hz with three 320x180 WARP shots each: 8 goldens pass. `HELLO_BOUNCE` 0.85 to 0.80: both replays fail with `"verify":"mismatch","tick":60,"last_match":0,...,"fields":[{"path":"position","value":[...],"at_last_match":[...]}...` (120 Hz: tick 120, last match 60), the `jump` and `end` images fail with e.g. `2266 of 57600 pixels differ by more than 2 (3.93%, at most 0.1%), largest channel difference 232, first at (62, 5); actual ..., diff ...`, `start` (before any bounce) still passes; restored: all pass. Engine goldens `draw2d.shapes`, `draw2d.cameras`, `draw2d.font` added to the WARP sheet tests; unit tests `golden.lint`, `golden.compare`, `golden.update_names`.)
- Note (1A-41, 2026-11-22): (1) Scenarios are protocol scripts (`<scenario>.script`) from which `--update-golden` records `<scenario>.<R>hz.bmfr` at the game's rate and 120 Hz (tick counts scaled) and the `golden LABEL` shots with their `.shot` sidecars (`replay`, `tick`, `size`); the task's "replays recorded per rate" is that. (2) The runner is a mode of the test runner (`test.exe --golden`, `tools/test/golden.c`); `build test` builds every game with a `tests/` folder in win64 debug first (the protocol and `--replay` need a debug or agent build). (3) Engine goldens (the moved 1A-20/1A-21 items) live in `tests/golden/d3d11/` and are checked inside their unit tests through `test_golden_image`. (4) Lint scope: `src/physics2d/*.c` plus game files marked `// bmf-lint: sim` (hello is marked); the cast check is a token heuristic (see tools/test/README.md). (5) `games/hello` now fits its field into any view (camera scale from `view_size`, the same camera for pointer input), so 320x180 goldens show the whole field. (6) Golden PNGs are stored deflate (230 KB at 320x180, 1.4 MB for hello's six) until 1B-30. (7) Paths in scripts must not contain spaces (protocol tokens).

#### 1A-42 Perf budget runner and benchmark scenes — S
- Deps: 1A-36, 1A-41.
- Files: `tools/test/perf.c`, `tests/bench/sprites10k/`, `games/hello/perf.budget`.
- Content: release `BMF_AGENT=1` build; runs the benchmark replay; parses the budget lines (`zone=<name> p99_us<=N`); appends results to `out/bench/history.jsonl` with the git revision if available, otherwise a timestamp.
- [x] Acceptance (2026-11-22): an artificially slowed zone fails its budget with the breakdown printed. (A 200 000-iteration spin planted in `games/hello`'s draw: `build test perf` exits 1 with `{"test":"perf.hello.bounce.60hz","ok":0,...,"budgets":[...{"zone":"draw","stat":"p99_us","limit_us":25,"value_us":97.20046,"ok":false}...],"profile":{"ticks":398,"zones":{"tick":{...},"draw":{"calls":398,"mean_us":87.67959,...},...},"msg":"draw p99_us 107.456245 > 25 (perf.budget line 9)"}` (both hello replays); restored: 3/3 pass; with the repeat on failure (note 6) the plant fails with `"runs":3`. Also checked by hand: a bad budget line, a missing replay, an unbuilt exe and a zone that never ran each fail with a readable message. Unit tests `perf.budget_parse`, `perf.check`; planted bugs (exclusive limit, zone-name prefix match, a budget without limits) are caught.)
- Note (1A-42, 2026-11-22): (1) `build win64 release <dir> --agent` builds with `BMF_AGENT=1` into `out/<g>/win64-release-agent`; the runtime's new `--profile` flag (with `--replay`, not `--control`/`--verify`) prints the profile report of the whole run when the replay ends. (2) The runner is `test.exe --perf` (`tools/test/perf.c`), run by `build test` after the goldens; budget files add `replay=` and `size=` lines to SPEC's `zone=<name> p99_us<=N` (also p50_us, mean_us, max_us). (3) Runs use the null GPU backend: on WARP the rasterizer runs inside the flush's buffer map (2.5 ms for sprites10k), and hardware needs a window; the budgets therefore cover CPU work only (SPEC §12.3 measures CPU submit + sort), not the ring upload. (4) `tests/bench/sprites10k` is built and golden-checked like a game (golden.c and build.c also scan `tests/bench/*`); it may use internal engine headers (the sprite call and GPU textures until 1B-32/1B-33). Its sprite paths are a closed form of the simulated time, so the state is 3 scalars and the replays are about 1 KB. Measured: draw p99 78..81 µs + draw2d_flush p99 66..81 µs, budget 250 + 250 µs. (5) hello's budget (tick 10, draw 25, draw2d_flush 25 µs at p99) runs both golden replays. (6) A replay run over budget is repeated (at most 3 runs) and passes when one run meets every limit: the first full `build test` after the release builds once saw sprites10k draw p99 648 µs with an unchanged p50 (outside load); 12 standalone runs gave 78..90 µs. The planted slowdown fails all 3 runs. (7) History lines carry the UTC time always and the HEAD commit when `.git` is readable (read directly, no git process; a dirty tree is not marked). (8) circles-2k-pile and bullets-1k (SPEC §15 point 6) need physics (M6); they are not part of this task.

#### 1A-43 `build api` (API.md generator) — S
- Deps: 1A-24.
- Files: `build.c` (api command).
- Content: parses `src/bmf.h` (simple line parser relying on the strict header formatting rules in SPEC §16) and emits `API.md`: grouped by module, signature plus contract comment, with a token estimate at the top. It fails if any public function lacks a contract comment.
- [x] Acceptance (2026-11-22): `API.md` is generated and under the 30k-token target, and the missing-comment check works. (`build api`: 246 functions, 66 461 bytes, about 19 004 tokens (bytes / 3.5); every public function name of bmf.h appears with its comment, no inline body leaks. Planted: the comment of `bmf_arena_reset` removed: `{"build":"fail","target":"api","ok":0,"error":"no_contract_comment",...,"line":190,"function":"bmf_arena_reset"}`, exit 1, API.md left unchanged; a comment edited in bmf.h without `build api`: host check `api` fails with `api_md_stale`; the token target lowered to 10 000: `api_over_token_target`, exit 1.)
- Note (1A-43, 2026-11-22): (1) API.md keeps types, enums, constants and macros as well as signatures and contracts (a game cannot be written from signatures alone); static inline functions keep only their signature. The platform/config preprocessor block stays verbatim (it shows which macros exist in which build). (2) The token estimate is bytes / 3.5 (no tokenizer in the build; C code runs denser than the usual 4 bytes per token). (3) `build test`'s `api` host check now also fails when API.md is stale or over the target, so a bmf.h change must come with `build api` (R7's contract rule is enforced by the same scan as before). (4) API.md is committed at the root (AGENTS.md and SPEC §17 point agents at it).

#### 1A-44 Module READMEs and docs — S
- Deps: all M1–M4 tasks.
- Files: `src/*/README.md`, `docs/setup.md`, `docs/decisions.md`.
- Content: per SPEC §17 (invariants, data layout, hot paths, limits, at most 60 lines each).
- [x] Acceptance (2026-11-22): every module directory has a README. They are reviewed against the code by a separate review agent. (All 11 `src/*/` folders have one, 18..58 lines, each with Invariants, Data layout, Hot paths and Limits; new placeholder READMEs for the unimplemented `asset`, `audio`, `job` and `physics2d` (status, owning tasks, the invariants their code must keep, planned layout and targets, from SPEC and PLAN). Three independent review agents checked every concrete claim of the READMEs (plus tools/test/README.md) against the code: 40-odd findings, all fixed: wrong sizes (gpu 150 to 73 KiB, d3d11 70 to 56 KiB, draw2d 66 to 56 KiB and its camera stack entry 24 to 20 B, frame arena MiB values, core action table 3.7 to 4.6 KiB, win32_core 235 to 233 KiB), outdated statements (the stdin hook as future, `--size` as future, text sheet written to a file, 1A-24 deciding textures, debug code compiled only in tool builds, replay files assembled), wrong facts (`bmf_platform_fatal` location, runtime-loaded DLLs, mutable globals in base, key range 1..117, protocol feeding text, shader id limit, `phys` task 1B-11 vs 1B-09), missing names and tests (test_png.c, the three draw2d goldens, core.h functions). Test inventories moved from Limits to a Tests section.)
- Note (1A-44, 2026-11-22): (1) Code changed with the docs: the protocol's `phys` placeholder now names 1B-09 (where `phys query` lands; `protocol.commands` expectation updated with it), comments in `input.h` (no text injection), `draw2d.h` (groups by texture slot), `perf.c` (null backend) and build.c's usage header. (2) `docs/setup.md` gained the optional MSVC headers, the everyday command list and test environment notes; `docs/decisions.md` is unchanged (no new owner decisions; D-01..D-41 all logged). (3) For the owner (not changed): SPEC §11.4 says `out/crash/<time>.bmfr` while dumps go to `<exe dir>/crash/<UTC>-<game>.bmfr`; SPEC §14.1 writes `BMF_PHYS_DECL(max_bodies, ...)` while PLAN 1B-03 has a leading `name`; the stored-deflate PNG reader is compiled into every runtime although SPEC §14.3 keeps decoders out of the runtime.

#### 1A-45 Phase 1a exit validation — S
- Deps: 1A-40…1A-44.
- Steps:
  - [x] 1. Spawn a fresh agent with **only** `AGENTS.md`, `API.md` and `games/hello`, with the task "add a lives counter that decreases when a circle touches the bottom edge, plus a game-over screen; verify through the protocol."
  - [x] 2. Record every point of friction in `docs/friction.md`.
  - [x] 3. Fix the blockers. Spec-level issues go to the owner (R8).
- [x] Exit criteria (SPEC §18) (2026-11-22): hello passes golden replay and image tests at 60 Hz and 120 Hz; the fresh agent succeeds without reading framework sources; sprites-10k meets budget. (hello: `golden.hello.bounce.60hz`/`.120hz` and the six image goldens pass; the agent (a fresh general-purpose agent allowed to read only AGENTS.md, API.md and a copy of games/hello) added lives, game over and restart, verified them through the protocol (watch, get, press, shots, a replay verified with `--replay --verify`), re-recorded its goldens with `--update-golden` and left `build test` green; checked again here: the protocol run and the game-over shot. sprites10k: draw p99 about 80 µs and draw2d_flush p99 about 75 µs against 250 + 250 µs.)
- Note (1A-45, 2026-11-22): (1) No blocker; 2 major and 12 minor frictions, all in docs/friction.md with what was done. Fixed: AGENTS.md quick reference (flags, protocol, paths, tick meaning, replays, goldens, perf.budget, filters, lint), protocol `help` and BOM skip, `build test` messages for filters that select nothing, the `state_layout_hash` comment, the games/hello button-bit naming and lint note. (2) The `build api` token estimate was wrong by 40 % (bytes / 3.5 gave 19 004; a real tokenizer count of the same file was 32 133, over SPEC §17's 30 000); it is now calibrated (bytes / 2.07) and API.md was cut to about 29 500 by the generator (no preprocessor blocks, static asserts, engine-side declarations behind wrappers, alignment spaces or spec/task references) and two bmf.h comments (the hash design moved to src/base/README.md). (3) The agent's game is kept outside the repo in out/exit-validation/hello_lives (its goldens would add 2.7 MB and 23 goldens to every build test). (4) For the owner: the API.md token target (1.7 % headroom, still two file reads), a script-level `expect` and a `--help` flag.

---

## 6. Phase 1b — Full 2D stack plus web

### M6 — physics2d and jobs (Lane B; can start after M1)

All physics code follows D-21/D-30 (state inside the block, no pointers) and SPEC §6. Every task adds tests to `tests/physics/`.

#### 1B-01 Geometry and mass — M
- Files: `src/physics2d/phys_geom.c`.
- Content: shape structs (circle, capsule, polygon ≤ 8 vertices with precomputed normals and radius, segment, chain with ghost vertices); convex hull (deterministic, gift-wrap or monotone chain); mass, centroid and inertia per shape; AABB per shape; transform helpers (`bmf_rot`).
- [x] Acceptance: mass properties match analytic values within 1e-6 relative error. The hull is correct on degenerate input (collinear, duplicate points). (2026-11-22: `physics.geom.mass_analytic`: circle, capsule on a rotated off-origin axis, box, rotated box, box at (100, -50), triangle, rounded box, rounded triangle (Steiner area); max relative error 7.6e-8. `physics.geom.hull_degenerate`: collinear, nearly collinear, coincident, welded near-duplicates, sub-slop triangles, too few / too many inputs, NaN/Inf, signed zeros; `physics.geom.hull_random`: 2 000 random sets, every hull valid, contains its input and is bit-identical under 4 permutations each. Planted bugs caught 6/6: no sort, capsule offset term dropped, sector centroid inward, polygon AABB without radius, no collinear pass, wrong open-chain ghost.)
- Note (1B-01, 2026-11-22): (1) Geometry is engine-side for now (`src/physics2d/physics2d.h`, names already `bmf_phys_*`), compiled into the runtime and the test runner but not the game DLL; 1B-03 moves what games need into `bmf.h`. Doing that will push API.md past SPEC §17's 30 000-token target (29 520 today), so the owner's answer on the API.md budget is needed before 1B-03. (2) Mass is exact for rounded polygons (edge rectangles + vertex sectors), not an approximation, and accumulated in f64 (deterministic basic operations and sqrt). (3) Chain segments are one-sided, solid on the left of point1 -> point2; open chain ends get straight-continuation ghosts. (4) The golden lint now scans `src/physics2d/phys_geom.c` (`lint.src/physics2d/phys_geom.c`, 13 goldens).

#### 1B-02 Narrowphase manifolds — L (split by shape pair)
- Files: `src/physics2d/phys_manifold.c`, `phys_distance.c`.
- Content:
  - Manifold functions for all pairs: circle–circle, circle–capsule, capsule–capsule, polygon–circle, polygon–capsule, polygon–polygon (SAT reference face plus clipping, up to 2 points), segment and chain against every shape with one-sided chain collision.
  - Feature IDs per point for warm-start matching.
  - GJK distance and a shape-cast primitive for TOI and queries.
  - Speculative distance margin parameter.
- [x] Acceptance: per-pair tests on hand-computed configurations (separated, touching, overlapping, deep, rotated); feature IDs stay stable under small motion. (2026-11-22: `physics.manifold.pairs`: 45 hand-computed cases over circle, capsule, polygon, segment and chain pairs (separated, touching, speculative, overlapping, deep, rotated, rounded, vertex-vertex), each also checked moved by a rigid transform (points and ids follow) and swapped (normal negated); `physics.manifold.feature_ids`: 6 resting setups keep their ids over 200 random motions of +-5 mm and +-0.001 rad; `physics.manifold.random_vs_gjk`: 20 000 random pairs, no missed contact, separation = distance within 2e-7 m; `physics.manifold.chain_sweep`: box, circle and rounded box slid across 7 flat joints give only vertical normals; `physics.distance.gjk` (3 000 pairs vs brute force, max error 1e-6 m) and `physics.distance.shape_cast`. Planted bugs caught 10/10.)
- Note (1B-02, 2026-11-22): (1) Two routines cover every pair: rounded segments (cores of <= 2 points) and SAT + clipping (a 3+ point core first; SAT is not valid for two degenerate cores). (2) Reference-face tie tolerance is slop / 2 (5x Box2D-style 0.1 slop): with 0.1 slop the stacked-box ids flipped under +-0.002 rad motion. (3) The random cross-check against GJK found two real bugs during the task (a missed contact when a polygon vertex sat 0.4 mm past a segment end and the clip rejected it; parallel facing edges taken as vertex-vertex); fixed by deciding vertex-vertex on "edges not parallel" instead of the normal angle. (4) Chain contacts near the face normal (within 0.05 sine) always become face contacts, so a resting shape keeps one kind of contact and stable ids. (5) Narrowphase perf is measured with the solver bench (circles-2k-pile, 1B-06); tests run in debug only.

#### 1B-03 World storage and API — M
- Files: `src/physics2d/phys_world.c`, part of `bmf.h`.
- Content:
  - `BMF_PHYS_DECL(max_bodies, max_shapes, max_joints, max_contacts)` (D-30's form) expands to an anonymous struct type holding the world header and all SoA arrays; the game names the field (`BMF_PHYS_DECL(256, 512, 32, 1024) phys;` inside its state struct). The header stores its capacities and array offsets, never pointers (D-21).
  - Body and shape pools with generational handles.
  - Create/destroy body, shape and joint; setters and getters (position, velocity, mass override, gravity scale, damping, bullet flag, sensor, filter, friction, restitution, user data `u32`).
  - Reflected paths `phys.body[i].pos` and so on (1A-30 integration).
- [x] Acceptance: create/destroy churn tests; the state block stays pointer-free (a test copies the state to a different address mid-simulation and the hashes continue identically). (2026-11-23: `physics.world.churn`: 20 000 random creates and destroys of bodies with shapes against a model (counts, shapes per body, dense iteration, stale handles invalid); `physics.world.relocate`: a scripted run (bodies created and destroyed, forces, impulses, steps) copied to another address at tick 300 continues 700 ticks with the original, identical state hashes every tick (the same final hash, d9ba361982ec1251, in the -O0 + UBSan runner and an -O2 + LTO build). Also `physics.world.layout` (64-byte-aligned arrays in order, also with odd capacities; sizeof == phys_decl_size), `bodies_shapes` (mass, center, inertia, override, fixed rotation, velocity kept when the center moves, shape list, get/set, AABB after a teleport, chains all or nothing, joints destroyed with their bodies, capacity), `integrate` (free fall bit-exact, kinematic, static, damping, force, torque, impulse at a point), `reflect` (BMF_T_PHYS paths, errors, read-only set, dump, NaN scan, dense vs slot order), two expected-crash asserts (mismatched capacities, a destroyed handle). `games/_physics` runs through the protocol (`get phys.body[1].position` falls as computed). `build test`: unit 241/241, goldens 17/17, perf 3/3; API.md 37 788 tokens. Planted bugs caught 18/18.)
- Note (1B-03, 2026-11-23): (1) `BMF_PHYS_DECL` follows D-30's form (decided 2026-11-23): an anonymous struct type with a 64-byte-aligned header and one storage array sized by per-kind byte budgets; `bmf_phys_init(world, sizeof field, desc)` asserts the size against the capacities and carves 64-byte-aligned struct-of-arrays, storing offsets (no pointers). (2) Handles reuse `bmf_pool` (one canonical way). (3) Public API (bmf.h): geometry types and builders, mass data, world desc/init/step/gravity, body create/destroy/iterate/getters/setters/forces/impulses, shapes (desc, get/set, chains), joints (desc, create/destroy/get, mouse target). Engine-only helpers moved back into physics2d.h to keep API.md lean (37 788 of 40 000 tokens; the per-module split will likely be needed before 1B-60/61, see docs/decisions.md). (4) The step integrates only until the solver (1B-06). (5) Reflection: new public field type `BMF_T_PHYS` with read-only protocol paths (`phys.body[i].position`, ...; set/watch answer `read_only`); the plan's `phys.body[i].pos` is `phys.body[i].position`. (6) AGENTS.md gained a physics line.

#### 1B-04 Broadphase — M
- Files: `src/physics2d/phys_broad.c`.
- Content: per tick, compute fattened AABBs, then `u64` cell keys (cell x, cell y, shape index) in the frame/level arena (derived data); radix sort; pair generation within cells; deduplication via sorted `(min, max)` pair keys; filter checks. Output: a sorted pair array (D-18 rule 5). The cell size heuristic is 2× the median shape size, overridable.
- [x] Acceptance: pairs equal a brute-force O(n²) reference on random scenes; output order is deterministic; 2k circles take < 0.3 ms. (2026-11-23: `physics.broad.reference`: 120 random scenes (all body and shape types, sizes from 0.05 to 4 m, long static segments taking the large-shape path, filters, groups, sensors, multi-shape bodies, churn so slots and dense order differ, automatic and fixed cell sizes): 472 037 pairs, all equal to an O(n^2) reference with its own copy of the pair rule; `physics.broad.deterministic`: identical ascending unique output for a copied world and a rebuilt scene, plus edge cases (empty, same body, two statics, the margin boundary); `physics.broad.circles_2k`: 2 000 touching circles (7 732 pairs) in 147 us in an -O2 + LTO build (1.5 ms at -O0). `build test`: unit 244/244, goldens 18/18, perf 3/3. Planted bugs caught 10/10 (the reference first shared the rule function, which hid two of them).)
- Note (1B-04, 2026-11-23): (1) Engine side (`phys_broadphase` in physics2d.h); the contact step (1B-05) calls it on a scratch arena. (2) Public addition: `bmf_phys_world_desc.cell_size` (0 = automatic). (3) Shapes covering more than 64 cells are tested against every shape (long grounds); the task's "per world cell size" heuristic is per step. (4) The fat margin is the speculative distance (0.02 m); joint collide_connected filtering happens with the contacts.

#### 1B-05 Contact persistence and events — M
- Files: `src/physics2d/phys_contact.c`.
- Content: the contact table in state, keyed by shape pair and sorted; matching new manifolds to old by feature ID for warm-start impulses; begin/end touch, hit (approach speed above threshold) and sensor enter/exit events into fixed state arrays with an overflow counter.
- [x] Acceptance: event sequences on scripted scenarios are exactly as expected; warm-start values carry across ticks. (2026-11-23: `physics.contact.touch_sequence`: a scripted ball over a box ground gives exactly nothing / nothing (beyond the speculative distance) / BEGIN + HIT (3 m/s, normal (0, 1), point midway) / nothing / nothing / END / BEGIN without HIT (0.5 m/s) / END; `physics.contact.warm_start`: impulses written to a box's two points follow their feature ids through 30 steps of small motion and reset for new features; materials mix (sqrt friction, max restitution); `physics.contact.sensors_and_rules`: sensor begin only on overlap, sensor first, end on leaving; destroying a touching body appends END at once; joints without collide_connected suppress contacts; two sensors never pair; `physics.contact.overflow`: 2 of 4 touching pairs kept in key order, 2 dropped. `games/_physics` shows begin/hit/end events through `get phys.events`. `build test`: unit 248/248, goldens 19/19, perf 3/3. Planted bugs caught 13/13.)
- Note (1B-05, 2026-11-23): (1) The contact table is a sorted array in state (not pool slots): merged with the sorted broadphase pairs each step, copied back from a scratch arena; `bmf_phys_step` now uses the scratch arenas (tests initialize engine memory). (2) Public: `bmf_phys_event` (begin/end touch, hit, sensor begin/end), `bmf_phys_event_count/at`, `bmf_phys_contact_count`, `bmf_phys_world_desc.hit_speed`; storage per contact 192 bytes (contact + two event slots). (3) Touching means manifold points within the speculative distance (Box2D v3 behavior), sensors use real overlap. (4) Events live until the next step; END events from destroying a shape are appended immediately. API.md 38 644 tokens.

#### 1B-06 Solver — L
- Files: `src/physics2d/phys_solver.c`.
- Content:
  - Soft-step substepped solver (TGS-soft family, implemented from published descriptions): per substep, integrate velocities, warm start, solve contacts with soft constraints (contact hertz and damping ratio), integrate positions, relax, then apply restitution.
  - Friction (Coulomb, with anchor), rolling resistance optional (off by default).
  - Speculative contacts.
  - Parameters: substeps (default 4), contact hertz, joint hertz, push-out max velocity.
  - Constraint ordering is deterministic (contact table order).
- [x] Acceptance:
  - [x] Scenario tests: a stack of 10 boxes stays stable for 10 s; a 2k circle pile settles without explosion; restitution 1.0 bounce height is preserved within 2% over 10 bounces; friction slope tests behave as expected at known angles. (2026-11-23, `tests/physics/test_phys_solver.c`: `box_stack` 10 unit boxes after 10 s: max |x| 0.0075 m, height error 0.033 m, angle 0.00035 rad, speed 0.0002 m/s; `circle_pile` 2 000 discs in a 30 m box after 10 s: none escaped, fastest 0.00016 m/s, peak 14.3 m/s during the fall (bound: free fall from the top, 21 m/s); `restitution` worst apex error 0.52 % over 10 bounces of a 4.5 m drop; `friction_slope` friction 0.5 holds on 20 degrees (4e-7 m/s after 2 s) and slides on 35 degrees at 1.6400 m/s after 1 s (analytic 1.6400); also `restitution_touching`, `push_out` (rise <= push speed, rest depth 9e-5 m) and `deterministic` (two runs, same state hash). Planted bugs caught 22/22.)
  - [x] Bench circles-2k-pile: tick < 2 ms on desktop. (2026-11-23, `tests/bench/circles2k`, perf.budget `zone=tick p99_us<=2000`: 600 ticks of 2 000 discs falling into a pile, win64 -O2 LTO, one thread: p50 1.35..1.40 ms, p99 1.67..1.78 ms over 7 runs.)
- Note (1B-06, 2026-11-23): (1) Restitution bounces inside the substep that closes a point's gap (mirrored gap, then -e vn after the positions), and the relax pass leaves such points alone; the step-end restitution of the published design (velocity before solving) lost about one step of travel per bounce (apexes 3.6 % lower per bounce, 32 % after 10). Points already touching keep the step-end restitution. (2) Speculative contacts reach 0.02 m + dt x relative speed, and the broadphase sweeps fat AABBs by velocity x dt (both changed in 1B-04/1B-05 code, contracts updated). (3) Public: `bmf_phys_world_desc` gained contact_hertz (30), contact_damping_ratio (10), contact_push_speed (3 m/s), restitution_threshold (1 m/s), joint_hertz (60), joint_damping_ratio (2); API.md 38 958 tokens. (4) Rolling resistance (optional) is not implemented. (5) Bench margin is about 12 % under load (the full suite once needed the runner's third run); sleeping (1B-10) and jobs (1B-12) are the planned speedups. (6) The bench replays hold the RLE start state of 2 000 bodies (294 KB each) and take 41 s to verify in the debug golden phase. (7) `build test` here ran in an RDP session: `platform.audio.device` (the Remote Audio device consumes about 45 000 frames/s, not 48 000) and `gpu.d3d11_surface_present` (an RDP session does not present a shown window) fail for the environment (earlier sessions had no audio device, so the null path ran, and presented the window).

#### 1B-07 Joints — M
- Files: `src/physics2d/phys_joint.c`.
- Content: distance (with spring and limits), revolute (limits, motor), weld (soft), mouse/target. All soft-constraint form, integrated in the solver substeps.
- [x] Acceptance: scenario tests (pendulum period within 1%, chain of 20 links stable, ragdoll-like structure, motor reaching target speed). (2026-11-24, `tests/physics/test_phys_joint.c`: `pendulum` periods within 0.0006 % (revolute, 2 m), 0.008 % (distance, 1 m) and 0.0017 % (revolute at the body origin, away from the center of mass) of the finite-amplitude values; `chain` 20 links plus a 5-link end weight released horizontally: worst anchor gap 3.2 cm over 10 s (limit 5 cm), energy never rises after 5 s by more than 1 %; `ragdoll` 10 bodies, 9 limited revolute joints, thrown onto the ground: worst limit excess 0.076 rad (limit 0.1), anchors within 3.3 cm, at rest after 6 s (fastest part 2e-5 m/s), two runs same hash; `motor` 5 rad/s within 1 % and torque-limited acceleration within 1 %; plus `distance` (spring period, rope, rod), `weld` (rigid vs soft cantilever), `mouse`, `angular_spring` (revolute and weld springs about the creation angle, across +-pi, mouse spin damping). `build test`: unit 263/263, goldens 24/24, perf 4/4. Planted bugs caught 24/24.)
- Note (1B-07, 2026-11-24): (1) Joints are solved before the contacts in each pass (after them from 1B-08, see its note), in dense joint order; the world's joint stiffness (60 Hz, ratio 2, Box2D v3 defaults) is capped at half the substep rate. (2) `bmf_phys_joint_desc` gained `min_length`, `max_length` (distance limits; with hertz 0 and limits the joint is a rope); `hertz` > 0 also gives revolute joints a spring toward the creation angle and makes welds soft; mouse joints with hertz 0 are rigid. Revolute and weld angles are relative to the creation pose (stored as the joint's reference angle), no reference-angle field. (3) Chain and ragdoll bounds (5 cm gaps, 0.1 rad limit overshoot) follow from the 60 Hz joint softness under the scenarios' loads; measured 3.2 cm and 0.076 rad. (4) `games/_physics` has a pendulum (`get phys.body[5].position`). API.md 39 156 tokens. (5) Follow-ups the same day (owner-delegated decisions, docs/decisions.md 2026-11-24): read-only protocol paths `phys.joint[i]` (type, bodies, world anchors, gap, angle, user_data), and the Physics 2D section of bmf.h moved to a generated `API-physics.md` (9 587 tokens, target 20k); API.md 29 752 tokens.

#### 1B-08 Continuous collision — M
- Files: `src/physics2d/phys_toi.c`.
- Content: TOI via conservative advancement plus GJK for `bullet` bodies against static geometry; the body is moved to the TOI pose and its remaining motion is clipped (no sub-stepping of the whole world).
- [x] Acceptance: **a ball at 100 m/s at 60 Hz never tunnels through a 0.1 m wall** over 10 000 random angles (SPEC §14.1). Bench bullets-1k stays within budget. (2026-11-24: `physics.toi.no_tunnel`: balls of radius 0.05..0.2 m at 100 m/s, -75..75 degrees, restitution 0 or 1, 10 000 shots as bullets and 10 000 as plain bodies: 0 tunnel, deepest overlap 2e-7 m; `physics.toi.spinning`, `physics.toi.lines_and_rolling` cover spinning sticks, bullets against moving bodies, one-sided chains, segments, filters, rolling, landing and squeezing. Bench `tests/bench/bullets1k` (1 000 bullet discs at 40..100 m/s in a walled arena): tick p99 0.31..0.35 ms under its 1 ms budget, no disc escapes. `build test`: unit 266/266, goldens 28/28, perf 5/5. Planted bugs caught 16/16.)
- Note (1B-08, 2026-11-24): (1) The 16 % of 100 m/s shots that went through a 0.1 m wall with speculative contacts alone came from a solver bug, not from missing CCD: contact separations used surface anchors turning with the body, so a ball spinning at hundreds of rad/s opened a false gap. The solver now measures separation from core points (surface moved in by the radius; a disc's center) and uses anchors fixed at the step start for velocities (as Box2D v3); balls then never tunnel even without CCD, and circles-2k-pile got faster (p50 1.37 -> 1.25 ms). (2) Continuous collision covers every fast dynamic body against static shapes (Box2D v3 behavior, as bmf.h's `bullet` comment promised since 1B-03), bullets also against moving bodies; the plan's text named bullets only. It is what keeps spinning thin bodies out of walls (865 -> 8 of 10 000) and crowds of fast bodies in their arena (bullets1k: 78 702 disc-ticks outside with step-start pairs only, 0 now). (3) Sweeps include rotation (conservative advancement with an angular bound), the hit pose sets center and angle. (4) Joints are now solved after the contacts in each pass and crossed joint limits remove the closing velocity at full mass: with the solver change a thrown ragdoll's anchor gap reached 6.8 cm and its limit overshoot 0.109 rad; now 2.6 cm and 0.043 rad (1B-07's records updated). (5) Replays of circles2k re-recorded (the solver change alters every contact). (6) Static candidates are found by brute-force box tests (fast shapes x static shapes); a grid is the next step if a scene needs it.

#### 1B-09 Queries — S
- Files: `src/physics2d/phys_query.c`.
- Content: raycast (closest, all-sorted), shape cast, point, and AABB overlap with filters; results sorted by `(fraction, shape index)` so ordering is deterministic. The protocol `phys query` command is added.
- [x] Acceptance: compared against brute-force references. (2026-11-24, `tests/physics/test_phys_query.c` on random worlds of circles, capsules, sharp, rounded and hull polygons, segments and chain segments, static and dynamic, with sensors and a second category: `raycast` 800 rays, 702 hits within 0.12 mm of a reference that marches 2 000 samples with an exact inside test and bisects, no missing or extra hit, normals out of the surface toward the caster, order and closest checked; `cast_shape` 240 casts of discs, boxes and capsules, every hit at or before the reference contact (GJK marching and bisection), at most 1.2 mm apart there; `overlap` 2 000 points against exact inside tests and boxes against geometry boxes, filters, sensors, capacity truncation, slot order; `protocol.phys_query` the command on a game with two physics fields. `build test`: unit 270/270, goldens 29/29, perf 5/5. Planted bugs caught 20/20, plus one equivalent mutant.)
- Note (1B-09, 2026-11-24): (1) Public: `bmf_phys_query_hit`, `bmf_phys_query_filter_all`, `bmf_phys_raycast`, `bmf_phys_raycast_closest`, `bmf_phys_cast_shape`, `bmf_phys_overlap_point`, `bmf_phys_overlap_aabb` (API-physics.md 10 883 tokens). Results go to the caller's array (at most capacity, the first in order) and the total is returned. (2) Rays are analytic for every kind (rounded polygons too: conservative advancement was 6 mm off along shallow rays); shape casts keep conservative advancement, with that contract stated. (3) Sensors: skipped by rays and casts, found by overlaps. (4) Linear scans with a box test (no persistent tree: the broadphase is rebuilt each step); fine for tens of queries per tick on thousands of shapes. (5) Protocol `phys query ray|point|aabb ... [FIELD]` (first physics field by default), 64 listed plus the count.

#### 1B-10 Sleeping and islands — M
- Files: `src/physics2d/phys_island.c`.
- Content: islands are built deterministically (union-find over contacts and joints in contact-table order); sleep timers; wake on contact or explicit API.
- This is proposed amendment A-06: the spec does not mention sleeping, but piles need it to meet budgets.
- [x] Acceptance: a settled pile goes to sleep and the cost drops by more than 80%; waking is correct; determinism holds. (2026-11-24: `physics.island.pile_sleeps`: the settled 2 000-disc pile sleeps 30 steps after sleeping is enabled, step cost 84 % less in the debug test build; release (circles2k): 0.165..0.17 ms asleep vs 1.17 ms mean awake, 85 % less. `physics.island.wake`, `wake_more`, `moving_member`: a ball landing on a sleeping stack wakes all of it in that step while another stack sleeps on; setters, impulses, `set_awake`, a destroyed support, a teleported shelf, a moving kinematic platform, joints and gravity changes wake correctly; an island with a moving member never sleeps. `physics.island.deterministic`: sleep, wake, sleep, same hash twice. `build test`: unit 275/275, goldens 30/30, perf 5/5. Planted bugs caught 19/19 plus one equivalent mutant.)
- Note (1B-10, 2026-11-24): (1) Islands are derived each step (union-find over touching contacts and joints, D-40's order), not persistent; only the asleep flag and timers are state. (2) Public: `bmf_phys_world_desc.time_to_sleep` (0.5 s; 0 = never), `bmf_phys_body_is_awake`, `bmf_phys_body_set_awake`, `bmf_phys_awake_body_count`; protocol `phys.awake_count`, `phys.body[i].awake`. (3) Inactive pairs (asleep or static on both sides) are not paired by the broadphase and their contacts are kept unchanged, so sleeping stacks stay one island and wake warm-started; teleporting or reshaping a body wakes what it touches since those kept contacts go stale. (4) Thresholds 0.05 m/s and 2 degrees/s (constants in phys_island.c). (5) Every physics replay changed (timers are state): circles2k and bullets1k re-recorded.

#### 1B-11 Physics debug draw and validation — S
- Files: `src/physics2d/phys_debug.c`.
- Content: `bmf_phys_debug_draw(world, flags)` through draw2d (shapes, AABBs, contacts, normals, joints) and a protocol toggle `phys draw on|off`.
- [x] Acceptance: golden images of the scenario scenes. (2026-11-24: `games/_physics` draws with `bmf_phys_debug_draw`; three seed-selected scenes (falling bodies and a pendulum on a chain floor; a sleeping stack, capsule, rounded box, sensor and kinematic platform; a revolute chain, welded beam, spring and mouse joint) with `falling`, `stack`, `joints` scripts: 12 shots per rate, whole and zoomed with `set view/zoom` (`golden._physics.*`, 60 and 120 Hz). `protocol.phys_draw`: the `phys draw on|off [FIELD]` overlay draws the chosen world with the game's layer-0 camera and 1.5 px lines. `build test`: unit 274/276 (the 2 failures are the RDP-session environment, as in 1B-06), goldens 61/61, perf 5/5. Planted bugs caught 14/15; the miss: drawing a touching contact's speculative points, a case no scene shows.)
- Note (1B-11, 2026-11-24): (1) Public: `bmf_phys_debug_draw(world, layer, flags, line_width)` and the `BMF_PHYS_DRAW_*` flags; engine: `bmf_draw2d_layer_camera`, `bmf_protocol_after_draw`. (2) The golden tolerance (0.1 % of pixels) hides small marks in whole-scene shots, so the test game has presentation fields `view` and `zoom` (set from scripts; a `set` takes effect with the next tick, so scripts `step 1` before the shot) and the goldens zoom on details. (3) `phys draw` is a presentation toggle: not recorded, so goldens use the game's own debug draw. (4) The protocol help line buffer grew to 256 characters (the phys usage is longer).

#### 1B-12 Job system — M
- Files: `src/job/job.{h,c}`.
- Content:
  - Worker pool (`min(cores-1, 7)`), with MXCSR set per worker (D-37 rule 10).
  - Bounded MPMC queue (own Vyukov-style ring implemented from the published algorithm), parallel-for with fixed chunk sizes, wait with participation (the caller also runs jobs).
  - The inline mode for wasm and for `--jobs 0`.
  - Physics narrowphase is parallelized over the pair array with outputs written by index (disjoint).
- [x] Acceptance: physics hashes are identical with 0, 1, 3 and 7 workers across 10 000 ticks; a speedup is measured on circles-2k-pile and recorded. (2026-11-25: `physics.jobs.deterministic`: 96 bodies (80 discs, 16 boxes) for 10 000 ticks with the narrowphase split into chunks of 64 from 32 pairs: 0 of 30 checkpoint hashes differ between 0 and 1, 3, 7 workers. Release circles2k and bullets1k replays `--verify` with `--jobs 0/1/3/7` (16 of 16 exit 0); circles2k run for 10 000 ticks gives hash d67425aac2fb146a at every count. `job.parallel_for`: 1 200 parallel-fors (up to 200 000 indices, more chunks than the 4 096-cell ring) cover every index exactly once at 0, 1, 3 and 7 workers, and workers still run chunks after the ring has wrapped. Speedup (win64 -O2 LTO, 8 threads): circles-2k-pile awake tick p50 1.24..1.26 ms inline, 1.19..1.25 ms with 7 workers (3..5 %); bullets-1k unchanged (0.19 ms). `build test`: unit 278/278, goldens 61/61, perf 5/5. Planted bugs caught 6/7, see the note.)
- Note (1B-12, 2026-11-25): (1) Engine only, no public API: `bmf_job_init/shutdown/worker_count/parallel_for` in `src/job/job.h`; the runtime starts the workers for the whole run, flag `--jobs N` (0..7, default min(cores - 1, 7)). (2) Only the narrowphase is parallel: manifolds by pair index into an arena array, then the unchanged sequential contact merge. Below 512 pairs it stays on the caller (waking workers costs more). (3) The speedup is small because the narrowphase of disc pairs is a small part of a step; the solver (parallel by graph colouring) and the contact merge are the next candidates, proposed as their own task. (4) Planted bugs (2026-11-25, one at a time): caught: last chunk not clamped, full queue overwrites (hang, stopped by the runner's timeout), chunks counted once too few, inline runs one chunk, cell freed too early (caught after adding the worker check to `job.parallel_for`: the ring stops reusing cells after one lap, so every chunk runs inline with correct results), manifold at the wrong index. Missed: a `static` local shared by all narrowphase jobs (a data race between a store and the next line's read; the window is a few instructions and the compiler may keep the value in a register, so no test sees it reliably). The README states the rule (job functions write only their own indices).

### M7 — Audio (Lane D; can start after M1; the backend needs M2)

#### 1B-20 Mixer — M
- Files: `src/audio/mixer.{h,c}`.
- Content:
  - A voice array (64): source buffer, position (fixed-point 32.32), rate, gain, pan, loop, bus.
  - Buses master/music/sfx with smoothed gain ramps (no clicks); a linear resampler; soft clipper on master.
  - Command queue simulation→audio (SPSC lock-free ring): play, stop, set-param, with voice handles.
  - Voice stealing policy: oldest lowest-priority voice.
  - Offline render API for tests.
- [x] Acceptance: offline renders hash identically across runs; there is no click at voice start or stop (checked by max sample-delta tests). (2026-11-23: `audio.mixer.render_hash`: a 1 s session (100 render calls; music and sfx, mono and stereo, 24/22.05/44.1/48 kHz sources, pitches, loops, a 70-play burst that steals 20 voices and cuts 4 tails, parameter and bus gain changes, stops) renders the same hash twice and with every call split into 100 + 256 + 124 frames; the -O0 + sanitizer runner and an -O2 + LTO build gave the same 96 000 samples. `audio.mixer.no_clicks`: max sample delta at start, stop, steal, gain/pan change and bus gain change stays within the signal's own slope plus level / 128 (a full-scale DC voice: 0.0055 per frame instead of a 0.707 jump). Also `audio.mixer.resampler` (exact samples and midpoints at 24 kHz, pitch 3, 441 Hz loop with a seamless loop point, stereo channel separation, voice end), `audio.mixer.stealing` (priority, then age; drops; 16 tails; tail cut), `audio.mixer.command_ring` (full ring refuses and counts; 150 000 plays from the main thread against a real audio thread, every one applied once, handles consecutive), `audio.mixer.soft_clip`, `audio.mixer.cost`. Planted bugs caught 14/14.)
- Note (1B-20, 2026-11-23): (1) The mixer is engine side (`src/audio/mixer.h`), not in `bmf.h`; games keep using `bmf_sfx_play`, which the backend task (1B-22) connects to the mixer (sound ids resolve with the pak in 1B-32 and baked synth sounds in 1B-21). (2) Sources are 16-bit PCM (SPEC §14.2) owned by the caller; the synth bakes to the same format. (3) Handles are issued by the producer so `play` returns at once; commands for voices that ended or were stolen are ignored. (4) Stolen and stopped voices fade out in 16 tail slots beyond the 64 playing voices, so steals do not click either; a play below every playing priority is dropped. (5) Cost: 45.5 us per 10 ms call for 64 resampled voices in -O2 + LTO (0.46 % of a core; measured with a one-off release build of the test runner, since `build test` builds debug only).

#### 1B-21 Procedural synth — M
- Files: `src/audio/synth.c`.
- Content: `bmf_sfx_desc` (SPEC §14.2): oscillators square/saw/sine/triangle/noise, duty sweep, ADSR, pitch slide and delta-slide, vibrato, low-pass and high-pass with sweep, repeat, phaser optional. `bmf_sfx_bake(desc, arena) → sample buffer` at load time. A gallery of 8 presets (jump, coin, hit, explosion, power-up, blip, laser, bounce) is exposed as starting points for agents.
- [x] Acceptance: preset renders hash stable; WAV files written for listening (agents cannot hear, but the owner can). (2026-11-23: `audio.synth.presets`: each of the 8 presets bakes twice (second bake at another arena address) to the same hash, audible (peak > 3000), ending at 0, frame count as `bmf_sfx_frame_count`; the -O0 + sanitizer runner and an -O2 + LTO build print the same 8 hashes (jump a05680c, coin 13e51a30, hit 845e250b, explosion d66af151, power_up 998b60af, blip bdd77a35, laser 77692749, bounce da406712); WAVs in `out/test/sfx_<name>.wav` (16-bit mono 48 kHz, checked with Python's `wave`: no sample clipped). Also `audio.synth.oscillators` (440 Hz on every periodic wave, sine vs analytic within 0.003, duty and duty sweep, noise mean/RMS/seed, pitched noise rate), `audio.synth.envelope` (stage frames and levels), `audio.synth.pitch` (slide, delta slide, jump, vibrato, repeat with continuous phase, 20 Hz clamp), `audio.synth.filters` (low-pass -48 dB 4 octaves up, flat pass band, resonance boost, high-pass, both sweeps). Planted bugs caught 15/15.)
- Note (1B-21, 2026-11-23): (1) Engine side for now (`src/audio/synth.h`, names `bmf_sfx_*` already): `bmf_sfx_desc` and the presets belong in `bmf.h`, which waits on the owner's API.md budget decision (the same one blocking 1B-03). (2) The desc uses physical units (seconds, Hz, octaves/s, semitones) rather than normalized 0..1 knobs, so agents can reason about values; ranges are asserted per field with the field's name. (3) The plan's list plus one field pair: `jump`/`jump_time` (a one-step pitch change, needed for coin-style two-note sounds). The optional phaser is left out. (4) Bakes use exact bmf math only, so sounds are identical across builds and targets; a bake costs about 3.3 ms per second of sound in -O2. (5) Two of the first planted bugs exposed a test gap and a contract gap: phase continuity at a repeat is now in the contract and tested (no click).

#### 1B-22 WASAPI backend — M
- Deps: M2.
- Files: `src/platform/win32/win32_audio.c`.
- Content: COM init; default device; `IAudioClient3` low-latency shared mode when available, falling back to `IAudioClient` with event callback; 48 kHz float32 stereo (with a format converter if the mix format differs); audio thread with `AvSetMmThreadCharacteristics` (avrt.dll, a system DLL; add to D-02 list via amendment A-07); device-change handling (reopen on default-device change). Headless mode uses a null audio device.
- [ ] Acceptance: measured period ≤ 10 ms when supported; unplugging or changing the device recovers within 1 s; no glitches in a 10-minute soak (underrun counter = 0). (2026-11-23: not verifiable here: the development machine has no audio output endpoint (only a disconnected S/PDIF one), so every WASAPI open fails with "not found". Ready for a machine with a device: `platform.audio.device` runs a stream for 1 s (no underrun, frames follow real time, low latency: configured and measured period <= 10 ms) and a default-device change through the registered notification object (reopened within 1 s, no underrun after); `test.exe --audio-soak 600` is the 10-minute soak (exit 0 when a device stayed open with 0 underruns); unplugging is manual. Verified here: `platform.audio.convert`, `platform.audio.underrun_rule`, `platform.audio.null_device`, the no-device branch of `platform.audio.device` (null mode, a retry every 200 ms, an immediate retry on a console-role notification only), `core.sfx_to_mixer`, headless and windowed runs of `games/hello` (start, 30 steps, quit, exit 0); `build test` unit 210/210, goldens 15/15, perf 3/3 (exit 0); planted bugs caught 15/15.)
- Note (1B-22, 2026-11-23): (1) Platform contract `bmf_platform_audio_open/close/stats/reopen` (platform.h): one 48 kHz stereo f32 stream fed by a callback on the platform audio thread; the core plays its mixer through it, opened by `bmf_core_run` (the null device with `--headless`). (2) `bmf_sfx_play` reaches the mixer when a sound is bound to the id (`bmf_core_sound_set`, engine side); ids are chosen by whoever binds (pak asset ids in 1B-32), so a game's `bmf_sfx_play` stays silent until then (`stats.sfx_silent`). `bmf.h` is unchanged (API.md stays at 29 520 tokens). (3) Format: IAudioClient3 low latency only when the mix format is f32 at 48 kHz (bmf maps stereo onto the device's channels); anything else goes through IAudioClient with `AUTOCONVERTPCM` (Windows converts rate and format). (4) Underruns: padding 0 at a wake when the buffer holds two or more periods; with a smaller buffer, a wake later than the buffer lasts (`win32_audio_is_underrun`). This rule is reasoned from the WASAPI event model, not yet confirmed on hardware. (5) `ole32` and `avrt` are now linked (D-02 lists both); new COM declarations (IAudioClient3, IMMNotificationClient, endpoint-notification slots, PROPERTYKEY) are checked by the vtable host check (148 slots, 46 structs). (6) Found while verifying: since 1B-20 the release builds failed (`mixer.c`: a variable read only by asserts, unused with BMF_DEBUG=0), and `build test` then ran the perf budgets on stale release binaries and printed `perf 3/3`, so the full-pass reports of 1B-20 and 1B-21 were wrong (that `build test` exited 1). Fixed in `mixer.c`; build.c now skips the budgets and fails the perf phase when a release build fails.

### M8 — Assets (Lane C; can start after M1)

#### 1B-30 Inflate, PNG and WAV decoding — M
- Files: `src/base/base_inflate.c` (tools only), `tools/bake/png.c`, `tools/bake/wav.c`.
- Content: a full inflate (stored, fixed and dynamic Huffman), implemented from RFC 1951; PNG per the PNG specification (all color types at bit depth 8, palette with tRNS, Adam7 interlace, all 5 filters, CRC check); WAV RIFF parse (PCM16, float32, mono/stereo, any rate with resampling to 48 kHz at bake time).
- [x] Acceptance: a test corpus of PNGs generated by our own encoder plus hand-crafted edge cases (filters, interlace, palette). Malformed files fail with an error, never a crash (fuzz loop of 100k mutated inputs). (2026-11-23: `png.decode_corpus`: 960 PNGs from the test encoder `tests/gen/deflate_ref.c` (all 5 color types x 4 sizes x interlace off/Adam7 x filters 0..4 and cycling x stored/fixed/dynamic/mixed DEFLATE, with tRNS, split IDAT and ancillary chunks) plus the runtime's stored writer decode to the expected RGBA; `png.decode_vectors`: 5 PNGs from Python's zlib (palette + tRNS + Adam7, gray key, gray + alpha, RGB key with IDAT in 10-byte chunks, RGBA 1x1 Adam7); `png.decode_errors`: 53 checks of hand-built files. Fuzz: `png.fuzz`, `inflate.fuzz`, `wav.fuzz`, 100 000 mutated inputs each (PNG: half with every chunk CRC repaired), input ending at a never-committed granule (inflate's output too): no crash, only the documented errors, the arena and output clean after every error; also in an -O2 + LTO build. Also `inflate.zlib_vectors` (Python zlib streams: levels 0/1/6/9, Huffman-only, RLE, fixed, a 32 300-byte distance), `inflate.roundtrip` (8 inputs x 5 block modes, a 32 768-byte distance), `inflate.errors` (40 checks, every truncation), `wav.formats`, `wav.resample` (8 rates incl. 44 101 Hz: max error 1 LSB vs an analytic sine; a 30 kHz tone at 96 kHz comes out at -79 dB), `wav.errors`. `build test`: unit 225/225, goldens 15/15, perf 3/3. Planted bugs caught 31/31 after the fixes listed in the Note.)
- Note (1B-30, 2026-11-23): (1) `src/base/base_inflate.{h,c}` is tools only: the test runner includes it (`tools/test/test_main.c`), the runtime does not; the baker (1B-31) will. `tools/bake/png.{h,c}` and `wav.{h,c}` likewise; build.c now hashes `tools/bake` into the runner's inputs. (2) PNG: bit depth 8 only, as planned (1/2/4/16-bit are `BMF_ERR_UNSUPPORTED`); ancillary chunks other than tRNS are skipped (no gamma or ICC). (3) WAV output is i16 at 48 kHz with the file's channel count (what the mixer plays without resampling); resampling is windowed sinc (Blackman, 16 zero crossings), deterministic, exact DC. (4) Decoders check the arena's remaining reserve before pushing and return `BMF_ERR_RANGE` instead of exhausting it (a hostile header must not panic the baker); a PNG whose header promises more data than DEFLATE could expand to is rejected before any allocation. (5) Verification history: the first planted-bug pass was invalid for PNG and WAV because build.exe had not been rebuilt after the build.c change (no rebuild when png.c/wav.c changed); after `bootstrap.bat`, 4 plants were weak or equivalent and were re-planted, and 5 test gaps were closed (over-subscribed code, HLIT 287, a code without end of block, IDAT split by an empty chunk, image data 2 bytes short). A test-helper bug (a commit inside `BMF_ASSERT`, dropped in release) showed up only in the -O2 build and was fixed.

#### 1B-31 Baker, pak writer and `assets.h` — M
- Files: `tools/bake/bake.c`, `build.c` (bake command).
- Content:
  - Scans `games/<g>/assets/` (`img/`, `sfx/`, `music/`); a skyline atlas packer (deterministic order: sorted by height, then name) with padding and extrusion.
  - Pak writer (SPEC §14.3: header with magic, version and content hash; TOC; 64-byte-aligned blobs).
  - `assets.h` with `BMF_ASSET_<TYPE>_<NAME>` IDs, sanitized names, and collision detection.
  - Incremental: skips the bake if the input hash is unchanged.
- [x] Acceptance: a deterministic pak (identical bytes across runs); an asset name typo in game code produces a compile error. (2026-11-23: `bake.fixture` bakes a fixture game twice into two folders and gets identical pak bytes; `build bake games/_assets --force` run twice (two bake.exe processes) gives identical files (content hash ddcf527d8de5b109), and the debug and release builds of `_assets` carry the same `game.pak`. Typo: `build test`'s api host check bakes every game with assets/ and compiles a probe with a misspelled `BMF_ASSET_TEX_NO_SUCH_ASSET_NAME` (must fail) and one with `BMF_ASSET_COUNT` (must compile): `"asset_typo_checked":["_assets"]`; `games/_assets/game.c` uses every id and compiles. Also `bake.fixture` (header, ids, types, every texture pixel, 1-pixel extrusion and padding rings, cells apart, tallest-first placement, sounds = decoder output, 64-byte alignment, content hash, assets.h lines, skip/rebake rules), `bake.errors` (10 cases, no pak written on an error), `bake.names`, `asset.skyline`, `platform.dir_list`. `build test`: unit 230/230, goldens 15/15, perf 3/3. Planted bugs caught 22/22 (20 in the baker, packer and listing, 2 in build.c's probe and include path).)
- Note (1B-31, 2026-11-23): (1) Asset type folders and names: `img/` gives `BMF_ASSET_TEX_<NAME>` (SPEC's TEX), `sfx/` SFX, `music/` MUSIC; <NAME> is the path below the type folder, uppercased, other bytes to `_`. Ids are sfx, then music, then textures, each sorted by name, starting at 1 (0 = `BMF_ASSET_NONE`), so sound ids stay below `BMF_CORE_MAX_SOUNDS` (1024): sound ids are bmf_sfx_play ids. (2) Pak format in `src/asset/pak.h` (64-byte header and entries, 64-byte-aligned blobs, `input_hash` for incremental bakes, `content_hash` over everything after the header); the skyline packer is `src/asset/skyline.c`, compiled into the runtime for 1B-33. (3) The baker is a separate tool, `bake.exe` (out/tools/win64-debug), built by build.c from `src/bmf.c` in a new `BMF_BUILD_TOOL` mode, because it needs the engine's base, platform and decoders while build.exe stays a small CRT-free program of its own. (4) `build win64` bakes first for a game with `assets/`, adds `out/gen/<g>/` to the game's include path and copies `game.pak` next to `game.exe`; `build bake <game_dir> [--force]` is new. (5) New platform function `bmf_platform_dir_list` (sorted, so bakes never depend on file system order). (6) build.c's `run_process` capture now takes stderr too (only `clang --version` captured before), so the expected compile error of the typo probe does not reach the output. (7) AGENTS.md's quick reference does not mention assets yet: proposed lines in the summary.

#### 1B-32 Runtime pak loader — S
- Files: `src/asset/asset.{h,c}`.
- Content: memory-map (native) or pre-fetched buffer (web); TOC validation (magic, version, bounds); GPU texture creation from atlas pages; sound lookup; `bmf_asset_sprite(id) → atlas uv rect`.
- [x] Acceptance: corrupted pak files are rejected with a clear error. (2026-11-23: `asset.corrupt`: 18 cases (short file, magic, version, truncation, entry count, id order, entry types, a texture with a blob, misaligned and out-of-file blobs, page sizes, sound channels and rate, texture page and rect, one changed pixel byte) each rejected with its own one-line message; a damaged file's message starts with its path; `asset.fuzz`: 100 000 damaged paks, half with size and hash repaired, never crash. In the runtime, a pak with one changed byte stops `games/_assets` with `{"event":"error","error":"pak_invalid","detail":"...game.pak: content hash ..., expected ...: the pak is damaged (bake again)"}` and exit 1. Also `asset.load` (file and memory, sprites, uvs, textures per page, sounds in place and bound to the core, unbound on close); the real `_assets` run reports `"assets":4`. `build test`: unit 233/233, goldens 15/15, perf 3/3. Planted bugs caught 13/13.)
- Note (1B-32, 2026-11-23): (1) Engine side (`src/asset/asset.h`): `bmf_asset_open_file/open_memory/close/validate/count/sprite/sound`. Games get the baked sounds through the existing `bmf_sfx_play` (the loader binds them with `bmf_core_sound_set`); sprites (`bmf_asset_sprite` + `bmf_draw_sprite`) wait for the owner's API.md budget decision before going into `bmf.h`. (2) `bmf_core_run` opens `<exe folder>/game.pak` when present; a damaged pak is the new startup error `pak_invalid` (exit 1). The start line gains `"assets":N` (engine contract in core.h; the pinned line in `protocol.process` was updated to include `"assets":0`). (3) The loader checks the content hash at open (one bmf_hash pass over the file) on top of the structural checks, so any damage is caught, not only damage to the table. (4) Pages upload as RGBA8_UNORM straight alpha (draw2d premultiplies in the shader). (5) No pak hot reload in debug runs yet.

#### 1B-33 Procedural textures — S
- Files: `src/asset/texgen.c`.
- Content: `bmf_tex_gen_*`: value/gradient noise (own implementation), fBm, gradients, SDF shape rasterization (circle, rounded rect, star, polygon) into an atlas region at load time, using the runtime skyline packer shared with the baker.
- [x] Acceptance: golden images. (2026-11-25: `asset.texgen_atlas`: golden `texgen.atlas`, the CPU page of a 10-image sample atlas (tileable value-noise clouds, gradient-noise marble with a radial vignette, linear sky, radial glow, outlined coin, rotated rounded button, outlined star, hexagon, soft particle, solid square), built twice with the same bytes; `asset.texgen_d3d11`: golden `texgen.sprites`, those sprites drawn on WARP through draw2d scaled, rotated and bilinear-filtered in one draw, the solid square at 4x pure red up to 1 pixel inside its edge (the extrusion ring works). `asset.texgen_noise` and `asset.texgen_shapes` check the generators against statistics and exact formulas (hard-edged areas within 0.2 %, the soft circle 1.6 %; 40 off-grid circles exact at every pixel). `build test`: unit 282/282, goldens 61/61, perf 5/5. Planted bugs caught 15/16 plus one equivalent mutant.)
- Note (1B-33, 2026-11-25): (1) Engine side, like the synth (1B-21): `src/asset/texgen.h` with the public names; 1B-61 publishes it with the sprite API (decisions.md 2026-11-25). (2) Generated sprites use ids `BMF_TEX_GEN_ID_BASE` (0x20000) + 0..1023, above every pak id, and return the same `bmf_asset_sprite_info` as pak sprites. (3) Every operation composites over the image (straight alpha), so layers combine (noise, then a vignette, then shapes); an opaque operation replaces. (4) Shapes use draw2d's coverage rule (clamp(0.5 - d / (1 + softness))), so generated and drawn shapes have the same edges. (5) Polygons are regular only (sides and a radius); arbitrary vertex lists can come when a game needs them. (6) The runtime atlas uses the baker's 2-pixel border and cuts pages to their used height; pages are CPU memory on the caller's arena until the upload.

### M9 — Web (needs M5; Lane E can start the dev server after M1)

#### 1B-40 wasm build target — S
- Files: `build.c`.
- Content: the `wasm` target with D-09 flags plus the P0-04 findings; `--import-memory` with initial and maximum memory computed from the arena budget; `-z stack-size`; exported function list; output folder with `index.html` (template), `bmf_web.js` copy, `game.wasm`, `game.pak`.
- [x] Acceptance: hello compiles to wasm with no undefined imports except the declared JS imports. (2026-11-30: `build wasm debug|release games/hello` builds `out/hello/wasm-<config>/` (game.wasm, index.html, bmf_web.js; game.pak for games with assets). After every link `build.c` reads the module's import section: only `env.memory` and the functions in `src/platform/web/imports.txt` are allowed (release imports 7 of the 8, debug 8; planted: an undeclared import used by the code fails with `wasm_imports` naming it, a link without `--import-memory` fails too). `build test` runs it as the `wasm` host check (debug and release). Sizes: release 85.7 KB, debug 638 KB; initial memory 25 and 60 pages. Both modules run in Node 24 with a stand-in for the page: the start line, 300 frames without a trap (release 0.026 ms, debug 0.17 ms per headless frame on the null GPU). `build test`: unit 282/282, goldens 61/61, perf 5/5.)
- Note (1B-40, 2026-11-30): (1) The target needed the wasm side of the platform, so `src/platform/web/web_platform.c` (platform.h on JS imports), `web_main.c` (exports `bmf_web_start`, `bmf_web_frame`), `bmf_web.js` and the `index.html` template exist now as a working skeleton; 1B-41 adds input, canvas events, crash reporting polish and the browser run. (2) `bmf_core_run` is split into `bmf_core_run_begin` / `bmf_core_frame` / `bmf_core_run_end`, so the page drives the frames. (3) Memory: the maximum is a fixed 2 GiB, not computed from the arena budget: the budget is a runtime value of `bmf_game_desc` that build.c cannot read, and untouched wasm pages cost nothing; the initial size is what wasm-ld needs (data plus the 1 MiB stack, placed first with `--stack-first` so an overflow traps instead of overwriting data), read back from the module and written into the page (decisions.md 2026-11-30). (4) Shader ids for the web come from `out/gen/shaders_web.h` (the ids of shaders/d3d11, no code) until 1B-42. (5) The debug session recorder reserves the game's own state size on the web instead of 1 GiB (no hot reload there; wasm grows memory to the highest commit): a debug page peaks at 516 MiB instead of 1.5 GiB. (6) wasm-only warnings fixed: an enum-to-int conversion in the mixer (enums are unsigned on wasm32) and an assert-only variable in release.

#### 1B-41 Web platform (wasm side plus `bmf_web.js`) — L
- Files: `src/platform/web/web_platform.c`, `src/platform/web/bmf_web.js`, `src/platform/web/index.html`.
- Content:
  - JS: feature check (WebGPU missing gives the unsupported page, D-28); fetch and instantiate; memory; time (`performance.now`); logging to the console and to the protocol bridge; a `requestAnimationFrame` loop calling the exported `bmf_web_frame(dt_ns)`; canvas sizing with `devicePixelRatio` and `ResizeObserver`; visibility change (suspend).
  - Input: keyboard (`code`-based to `BMF_KEY_*`), pointer events (mouse, touch, pen, with `setPointerCapture`), gamepad polling, text via a hidden input element for mobile keyboards. All are written into an event ring in linear memory, so there is no call per event.
  - The asset pak is fetched into linear memory before init.
  - The JS stays under the 1500-line target; whitespace stripping in release.
- [ ] Acceptance: hello runs in Edge and Chrome on desktop, and in Chrome on Android (manual check by the owner, recorded in `docs/progress.md`). (2026-11-30, agent side: hello runs in headless Edge and Chrome through `serve --control`, windowed and headless; the `web_input` host check drives DOM input (keyboard, focus loss, mouse, touch, resize, device pixel ratio 2) and compares the spawn points with the protocol's pointer; the `serve` check compares 288 protocol lines with native. Planted bugs caught 7/7. Visible output needs 1B-42, so the owner's check waits for it.)
- Note (1B-41, 2026-11-30): (1) `bmf_web_frame` takes no `dt_ns`: the core reads its own clock (`bmf_platform_time_ns` = performance.now), as natively. (2) Input goes into an event ring in linear memory (`web_platform.c`, 256 records) and pad records; key numbers come from the module (`bmf_web_key`, the protocol key names), so bmf_web.js holds no enum numbers except the event types, pinned by static asserts. (3) The canvas is the window: `bmf_platform_window_native` returns a token for it so the GPU layer makes a surface. (4) Control-mode `web ...` lines (tools/serve) give agents and tests real DOM input; each runs alone in its frame so its events are in the game's input before the next request. (5) Mobile text input: a hidden field the page shows with `bmf.textInput(true)`; no game API requests text yet (proposed with the Phase 2 text work). (6) Release copies of bmf_web.js are stripped of comment lines, blank lines and indentation (23 to 16 KB, 410 source lines).

#### 1B-42 WebGPU backend — L
- Files: `src/gpu/webgpu/gpu_webgpu.c` (command encoder), the WebGPU part of `bmf_web.js` (decoder and executor), `shaders/webgpu/draw2d.wgsl`.
- Content:
  - Resource creation via direct imports returning handles.
  - Per-frame command stream (op enum plus packed args) decoded by one JS function per frame (SPEC §9.2).
  - Instance data uploaded with one `writeBuffer`.
  - WGSL port of the draw2d shader (SDF math must match HLSL operation for operation).
  - Canvas context configuration (`premultiplied` alpha mode, preferred format).
  - Screenshot readback via `copyTextureToBuffer` and `mapAsync`, returned to wasm, encoded by our PNG writer.
  - Device-lost handling.
- [ ] Acceptance: draw2d golden images on the WebGPU backend within the per-backend tolerance (amendment A-08); sprites-10k meets the mobile-web budget. (2026-11-30, goldens part done: the `webgpu` host check renders five scenes (hello at 300x170 with text, the three `_physics` debug-draw scenes, sprites10k) natively on WARP and in headless Edge on WebGPU/SwiftShader from one protocol script each; `webgpu.goldens` compares every web image with its per-backend golden `tests/golden/webgpu/webgpu.<scene>.png` (normal tolerance) and with the WARP image at the parity tolerance: shapes, text and debug draw differ by at most 3 per channel, sprites by at most 10 (bilinear precision). Re-rendering in later runs matches the goldens. Planted bugs caught 8/8. Budget part: in desktop Edge (release-agent wasm, SwiftShader) sprites-10k `draw` p50 0.145 ms and `draw2d_flush` p50 0.27..0.38 ms (upload included), about 0.5 ms; the phone measurement is the owner's.)
- Note (1B-42, 2026-11-30): (1) The device is acquired by the page before the module starts; `bmf_wgpu_init` only reports it and the preferred canvas format. (2) WebGPU reads back asynchronously, so capture and `shot` gained two-part forms (`bmf_core_capture_begin/_end`, `bmf_shot_begin/_finish`) and the protocol defers a `shot` response until the pixels are back, running no later request meanwhile; native behavior is unchanged. (3) Files a web run writes go to the dev server (`f` message), which writes them relative to its working directory; its client buffers became 1 GiB reservations committed on demand (a 1.3 MB shot overflowed the 1 MiB buffer and closed the bridge). (4) Headless Edge loses the device as soon as a canvas presents with P0-07's `--disable-gpu`; serve now passes `--use-webgpu-adapter=swiftshader` alone (still the fallback SwiftShader adapter, checked with `web gpu`). (5) A race in bmf_web.js (the bridge's message handler was installed after awaiting the device, so early requests were dropped) made runs hang at random; the handler now goes in first. Headless pages schedule frames with setTimeout. (6) `build wasm release --agent` (release with the protocol) for measurements. (7) sprites10k's last bench texture has vertical stripes, so a transposed sprite uv shows in the images (its replays and budgets are unchanged).

#### 1B-43 Web audio — S
- Files: the audio part of `bmf_web.js`, `src/platform/web/web_audio.c`.
- Content: an AudioWorklet processor (inline Blob URL); the main-thread mixer renders about 40 ms ahead in chunks and posts them (transferable `Float32Array`); upgrades to a SharedArrayBuffer ring when `crossOriginIsolated`; resumes the AudioContext on the first user gesture.
- [ ] Acceptance: no underruns in a 5-minute play session at a steady 60 fps (counter exposed via the protocol).
- Note (1B-43, 2026-11-30): (1) `src/platform/web/web_audio.c`: the main thread renders the mixer about 40 ms ahead of what the AudioWorklet has played, in chunks of up to 1 024 frames, each posted as a transferable Float32Array; called every frame and from a 10 ms page timer (frames stall: with the timer, a one-minute run went from 3 573 underrun quanta to 3). Null mode (headless, or before the first gesture) renders in real time and discards, as natively. The worklet (an inline Blob module) counts a 128-frame quantum it cannot fill as an underrun; the protocol `audio` command (1B-62) reports it. (2) Measured in headless Edge with `games/_assets` (a sound every half second), release-agent: 5 minutes, 605 sounds, 7 underrun quanta (19 ms of silence), all during frame stalls of the headless browser (59 gaps over 40 ms, the longest 928 ms): the run was not at a steady 60 fps, so the acceptance waits for a normal browser. (3) The SharedArrayBuffer ring is not implemented: the producer is the main thread in both designs, so it would not cover a stalled main thread; postMessage costs one copy per chunk. (4) `build test` runs a 5 s `web_audio` host check (mode web, 48 kHz, sounds played; underruns reported, not checked). (5) The dev server starts browsers with `--autoplay-policy=no-user-gesture-required`; pages resume the context on the first pointer or key press.

#### 1B-44 Web input polish — S
- Content: virtual-control helpers for touch (game-side draw2d helper per SPEC §10); prevention of default browser gestures (`touch-action: none`, context menu, pinch zoom); fullscreen API; pointer lock optional.
- [ ] Acceptance: a manual checklist on Android Chrome.
- Note (1B-44, 2026-12-01): (1) Virtual controls are stateless public helpers over `bmf_input.pointer[].world` (`bmf_touch_stick`, `bmf_touch_button`) plus draw helpers (`bmf_draw_touch_stick`, `_button`): deterministic and replayed like any input; games lay them out in a window-independent camera space. (2) Browser gestures: canvas `touch-action: none`, `contextmenu`, `dblclick`, `touchmove` and `gesturestart` refused, `user-scalable=no`, `overscroll-behavior: none`, no selection or tap highlight. (3) `bmf_request_fullscreen()` (web; no-op natively): tried at once and again at the next pointer or key release. (4) Pointer lock is left out: `bmf_input` carries no relative mouse motion (a Phase 2 input change). (5) `games/_touch` (new): stick, button and fullscreen button in a 16 x 9 m field; goldens `golden._touch.controls.*` (stick held, button tap, `expect presses 1`, `expect color 1`), verified on wasm. In headless Edge through `serve --control`, DOM touches (`web pointer down X Y touch`) at the stick's and button's screen positions give stick (0.5, 0) and one press. `input.touch_controls` unit test.
  Owner checklist (Android Chrome, `build serve games/_touch` on the LAN or a deployed `out/_touch/wasm-release/`): (a) the page neither scrolls, zooms (pinch, double tap) nor shows a context menu or text selection when touching anywhere; (b) the stick moves the ball smoothly in all directions while held, and the ball stops on release; (c) the button changes the ball's color once per tap and counts `presses`, also while the stick is held with another finger; (d) the fullscreen button enters fullscreen (address bar hidden) and the back gesture leaves it, with the canvas resized both ways; (e) turning the phone resizes the canvas and the controls stay under the fingers; (f) switching apps and back pauses and resumes without stuck input.

#### 1B-45 Dev server — M (Lane E)
- Files: `tools/serve/serve.c`.
- Content:
  - HTTP/1.1 static serving (keep-alive, range not needed), MIME table (`.wasm` as `application/wasm`), COOP/COEP headers, caching disabled.
  - WebSocket (RFC 6455: own SHA-1 and base64, text frames, masking, ping/pong, close).
  - Protocol bridge: the server's stdin and stdout are connected to the page's WebSocket, so an agent drives a web build exactly like a native one (`serve games/hello --control`).
  - File-watch auto-reload (poll mtimes, then a `reload` message to the page).
  - Test mode: `serve --test <game>` launches headless Edge (Chrome as fallback) with the P0-07 flags, runs a replay-verify script, collects JSON results and exits with the result code.
- [x] Acceptance: SHA-1 against published test vectors; WebSocket interop with Edge and Chrome; the protocol test script from 1A-31 passes against the web build. (2026-11-30: `serve.sha1_base64` (FIPS 180 vectors incl. the 56- and 112-byte messages and one million 'a'; RFC 4648 section 10; the RFC 6455 accept key), `serve.websocket_frames` (the RFC 6455 section 5.7 frames, refused and incomplete heads, length boundaries), `serve.http`. The `serve` host check of `build test` runs a 1A-31-style script (the 5000-byte line, an unknown command, a comment, a blank line, watches, `set`, `hash`, a burst of 160 requests over the 64-line queue, end of input instead of `quit`) against games/hello natively and through `serve --control` in headless Edge and headless Chrome: 288 lines identical (state hashes and float text included; only the start line's link kind and the quit line's frame count are left out). Runs take about 2 s; no browser process or profile folder remains. `build test`: unit 285/285, goldens 61/61, perf 5/5, host checks api, wasm, serve, vtable_slots. Planted bugs caught 10/10.)
- Note (1B-45, 2026-11-30): (1) The bridge needed a non-thread protocol input on the web: the stdin reader is now `bmf_protocol_feed` / `bmf_protocol_feed_end` (the native reader thread calls them; the web entry exports `bmf_web_input_buffer/_capacity`, `bmf_web_input`, `bmf_web_input_end`), and `bmf_protocol_poll` never blocks on the web. (2) `build serve <game_dir> [serve flags]` builds the wasm debug build and serve.exe and runs it with this process's stdio, so agents pipe protocol requests to it like to `game.exe --control`. (3) The `serve --test` replay-verification mode is left to 1B-46, whose gate runs the replays through the browser; control mode already gives the same hashes as native (hello, seeds 0 and 7). (4) The browser runs in a Job object with kill-on-close, with a fresh temp profile that is deleted at the end, and its stdio on NUL. (5) bmf_web.js connects to `/ws` when the page comes from a server and runs without it otherwise.

#### 1B-46 Cross-platform determinism gate — S
- Files: `tools/test/golden.c` (web mode).
- Content: `build test` also builds every game for wasm and runs every golden replay through `serve --test`; the win64 and wasm hash sequences must be identical (D-18, D-36). The math reference test (1A-04) runs on wasm too. Golden images: per-backend sets (amendment A-08), plus a cross-backend parity check at looser tolerance.
- [x] Acceptance: all hashes identical. One deliberately introduced `bmf_fast_sinf` in sim code is caught by either the lint or the hash gate. (2026-11-30: all 16 golden replays (hello, `_math`, the three `_physics` scenarios, bullets1k, circles2k, sprites10k, at 60 and 120 Hz) verify on wasm in headless Edge with every checkpoint hash of the native recording (`golden.<g>.<replay>.wasm`, about 75 s). `games/_math` (new) folds sin, cos, tan, asin, acos, atan, atan2, exp, exp2, log, log2, pow, fmod and hypot over 100 000 inputs (200 000 at 120 Hz) across the whole f32 range: identical bits on win64 and wasm. Planted: `bmf_fast_sinf` in hello's tick, caught by the lint (`games/hello/game.c:118: bmf_fast_* math is not deterministic across targets`); a cross-target divergence without UB (argument evaluation order, `pair(take(s), take(s))`) re-recorded natively passes native verification and fails both wasm verifications; a corrupted replay fails on wasm as natively; a raw out-of-range float-to-int cast never gets that far (UBSan traps it in the native debug recording).)
- Note (1B-46, 2026-11-30): (1) The gate lives in build.c (`golden_wasm_gate`, after `test.exe --golden`), not in golden.c: it drives builds and the dev server, which are build.c's job. (2) Release wasm with the agent tools (`build wasm release <g> --agent`): the hashes are the same in every configuration, and release verifies the large bench replays in seconds. (3) `serve --test`: the browser and bridge without the protocol; the page fetches the `--replay` file. (4) Per-backend golden images for WebGPU are the five `webgpu.goldens` scenes of 1B-42 with the WARP parity check; game golden shots are not re-rendered on WebGPU (the replays are, by hash).

### M11 — Follow-ups from the owner decisions of 2026-11-23 (docs/decisions.md)

#### 1B-60 Public synth API — S
- Deps: 1B-21.
- Content: move `bmf_sfx_desc`, the wave enum, the presets and their names into `bmf.h` (names unchanged), plus one call that bakes a desc onto the level arena and binds it to a sound id the game chooses outside its asset ids (so `bmf_sfx_play` plays it). Allowed in init only (load time); not part of the state.
- [x] Acceptance: a game bakes a preset in init and plays it with `bmf_sfx_play`; the mixer receives the baked samples; API.md stays under the SPEC §17 target. (2026-12-01: `core.sfx_bind`: the test game's init binds the coin preset to id 900 (returns its 18 720 frames, samples on the level arena); a tick plays it; the mixer's play command carries exactly those samples (mono, 48 kHz, inside the level arena, byte-equal to a second bake); a reset start binds again. `core.sfx_bind_asset_id`: binding an id that holds an asset sound asserts. `asset.load`: a pak whose sound id 1 was bound by `bmf_sfx_bind` fails to open with the id named. `games/_assets` bakes a coin (frequency x1.25) in init and plays it every 30 ticks: `sfx_played` 3, `sfx_silent` 0 after 40 ticks natively (DLL) and on the web. API.md 32 042 tokens (target 40 000). Planted 4/4 caught: binding skipped, the pak check removed, baking onto the frame arena, the asset-id assert removed.)
- Note (1B-60, 2026-12-01): (1) The call is `i32 bmf_sfx_bind(cx, sound, desc)` (returns the frame count); the engine-side `bmf_sfx_bake(desc, arena)` keeps its name in synth.h. (2) Ids: 1..`BMF_SFX_MAX_SOUNDS`-1 (1024, public), from `BMF_ASSET_COUNT` up. Init runs before the pak opens, so the clash is checked both ways: binding over an asset sound asserts, and the pak loader refuses a bound id (`pak_invalid`). (3) Init only: the samples live on `cx->level`; a reset reload runs init again and replaces the binding (the old samples stay on the arena until the game resets it).

#### 1B-61 Public sprite API — S
- Deps: 1B-32.
- Content: a public texture/sprite handle in `bmf.h` and `bmf_draw_sprite(cx, layer, BMF_ASSET_TEX_X, center, size, rotation, tint)` (or the equivalent shape decided then) on top of `bmf_asset_sprite`; contract comments; `games/_assets` draws its sprites; golden image. Also publishes the procedural textures of 1B-33 (`bmf_tex_gen_*` from `src/asset/texgen.h`, names unchanged): a game generates them in init (load time) and draws them by their ids (`BMF_TEX_GEN_ID_BASE` + n) with the same call; the core ends the batch after init and releases it at shutdown.
- [x] Acceptance: a golden image of `games/_assets` showing its sprites with the extruded atlas edges invisible under bilinear filtering. (2026-12-01: `golden._assets.sprites.{60,120}hz.sprites`: the hero and button assets drawn 4x (one rotated, one tinted and translucent) and two textures generated in init (an outlined star, tileable gradient noise twice side by side) on a gray backdrop: no colored fringe from a neighbouring image and no dark halo at transparent edges (checked at 4x zoom). The first render showed a dark halo: pages held straight alpha, so bilinear filtering mixed edge colors with the transparent black padding; atlas pages are now premultiplied (baker and runtime atlas, pak version 2) and the shader treats sprite texels as premultiplied (D-19). API.md 35 456 tokens (target 40 000). Planted 5/5 caught: the baker without extrusion (`bake.fixture`), straight-alpha generated pages (`asset.texgen_atlas`, `texgen.sprites`, the `_assets` golden), no upload of the textures made in init before the display opened, a wrong sprite lookup, the shader multiplying texel alpha twice (the `_assets` golden).)
- Note (1B-61, 2026-12-01): (1) Public: `bmf_draw_sprite(layer, sprite, center, size, rotation, tint)` and `bmf_sprite_size(sprite)` (no `cx`, like the other draw calls), the image operations `bmf_tex_gen_image/_noise_sample/_noise/_gradient/_shape`, `bmf_tex_gen_atlas_add`, `BMF_TEX_GEN_ID_BASE`, `_MAX_TEXTURES`, `_MAX_SIZE`; draw2d's engine-side textured quad is renamed `bmf_draw_texture`. (2) The core opens the generated-texture batch before every init (pages on its own `texgen` arena: 1024 x 1024 pages, 72 MiB of address space), ends it after, uploads the pages when the display opens (init runs before it), unloads them when it closes and releases the batch before the next init (a reset reload). (3) Premultiplied pages: decided under D-19 (premultiplied blending); engine goldens `texgen.atlas` and `texgen.sprites` re-recorded. (4) build.exe's arena: a `build test` after a shader change rebuilds every game and web build and needed 281 MiB, over the 256 MiB arena; it now reserves 8 GiB and commits 64 MiB steps.

#### 1B-62 Protocol `audio` command — S
- Content: `audio` prints the stream and mixer state (mode, device format, period, frames rendered, underruns, voices playing, plays, steals, drops, silent sfx events), so an agent can check sound without hearing it. SPEC §11.2 and AGENTS.md list it.
- [x] Acceptance: protocol test of the command on the null device after `bmf_sfx_play` of a bound and an unbound id. (2026-11-30, with 1B-43: `protocol.audio`: before the stream opens the exact all-zero response with mode `closed`; after `bmf_core_audio_open(1)` and a tick that plays a bound id (a 0.1 s tone) and an unbound one: mode `null`, period 480, frames rendered, `plays` 1, `sfx_played` 2, `sfx_silent` 1 (8 of 8 repeated runs pass). Planted: mode names shifted, caught.)

#### 1B-63 Golden script `expect PATH VALUE` — S
- Content: a script line that fails the golden test unless field PATH has VALUE at that point (same value syntax as `get`), recorded into the replay as a checkpoint so `--replay --verify` checks it too.
- [x] Acceptance: a passing and a failing script in `games/hello/tests/` (the failing one in a test fixture), each reported with the field, expected and actual values. (2026-12-01: `games/hello/tests/bounce.script` has six `expect` lines (jumps, circle_count, spawns: values equal at 60 and 120 Hz); its replays (re-recorded, images unchanged) verify natively and on wasm with the expectations. The failing script is the fixture `tests/fixtures/golden/hello.expect_fail.script` (`golden.fixture.hello.expect_fail`): its recording must fail with `jumps: expected 3, actual 1`. `replay.expect`: protocol responses (match, mismatch with `PATH: expected E, actual A`, value text exact (`[0, 0]` is not `[0,0]`), unknown path, usage), a recording with two expectations verifies, a doctored expectation fails with `{"event":"replay","verify":"expect_failed","tick":8,"path":"ticks","expected":"7","actual":"8"}`, also as `--replay --verify` exit 1. Planted 4/4 caught: the player skipping expectations, `expect` never failing (unit test and fixture), expectations not recorded, a doctored hello replay (native and wasm verification fail with `expect_failed`).)
- Note (1B-63, 2026-12-01): (1) `expect` is a protocol command (usable outside scripts), so golden.c passes it through like any request. (2) Values compare as text, exactly as `get` prints them: no tolerance is needed (the simulation is bit-exact) and the text is identical across targets. (3) Replay format version 2 adds record 0x04 (path, value text) between ticks; version 1 files still play. (4) The verify event is `expect_failed` with tick, path, expected and actual (JSON strings). (5) The failing fixture lives outside `games/` (a failing golden in a game folder would fail `build test`) and runs in the golden phase, where games/hello is built.

#### 1B-64 `--help` flag — S
- Content: `game.exe --help` prints every flag with a one-line description and exits 0; `build` with no arguments prints its usage (already) plus a pointer to `--help`.
- [x] Acceptance: process test of `--help` output and exit code. (2026-12-01: host check `help` in `build test`: `out/hello/win64-debug/game.exe --help` exits 0 with the usage line and exactly one line per flag (all 12 named); `--seed x --help` gives the same text and exit code (help wins over a malformed flag); `--bogus` exits 1 with a `bad_args` line that lists the flags and points to `--help`; the web build with `?help` (serve --test, headless Edge) prints the identical text and exits 0. `core.parse_args` checks the parse side (help wins, nothing else set; the full flag list in the unknown-argument message). Planted 4/4 caught: a flag dropped from the table (host check: line count and missing `--jobs N`; unit test: flag list), `--help` exiting 1, the web entry not printing, `--help` recognized only as the first argument (unit test and host check).)
- Note (1B-64, 2026-12-01): (1) One flag table in core.c (`CORE_FLAGS`) feeds `--help` and the unknown-argument message, so the two cannot drift. (2) The help text is plain text, not JSON: it is for reading, and agents read text as well (the protocol's `help` command stays JSON). (3) `build` alone prints its usage with a pointer to `out/<game>/win64-debug/game.exe --help`.

### M10 — Port of an existing game

#### 1B-50 Port target selection — S
- Steps: measure LOC (excluding `node_modules`/`dist`) of the bounce-family games under `c:\dev\github\bazimazi\`; list their features (from source and README); propose the 2 smallest candidates with feature lists to the owner (O-4).
- [ ] Output: `docs/port/<game>.md` with the feature parity checklist and baseline measurements of the TS original: load time, bundle size, frame-time p99 in Chrome, memory.
- Note (1B-50, 2026-12-01): LOC of 15 bounce-family games measured (non-blank TS/JS lines, without node_modules, dist, configs and tests); the two smallest are Bounceback (4 486) and FluidBall (4 802). Neither has runtime dependencies or asset files; both have custom deterministic ball controllers (not the physics2d engine) and DOM UIs that must be redrawn in game. `docs/port/candidates.md` has both feature lists, the framework gaps they expose (save storage, additive blending, sustained synth voices, in-game UI, clipping) and the recommendation (Bounceback: smallest simulation, 16 scripted chamber solutions that become golden replays, 60 Hz).

#### 1B-51 Port implementation — L
- Files: `games/<port>/`.
- Content: the full feature parity checklist; golden replays covering each core mechanic; perf budget; native and web builds.
- [ ] Acceptance: SPEC §18 Phase 1b exit — parity checklist complete, perf comparison recorded in `docs/port/<game>.md`, and win64/wasm hashes matching on all goldens.

#### 1B-52 Phase 1 retrospective — S
- [ ] Output: `docs/friction.md` triaged into API changes for Phase 2; spec amendment proposals to the owner; LOC and time actuals compared with this plan's estimates.

---

## 7. Later phases (outline; detailed plan written at each phase start)

### Phase 2 — Harden through real games
1. Three new games built entirely by agents from `API.md` only; each adds a friction log.
2. TTF reader (`glyf` quadratic outlines, cmap format 4/12, hmtx) and MSDF generator in the baker; draw2d MSDF glyph kind.
3. Streaming music: own ADPCM-style codec (bake-time encoder, runtime decoder in the mixer).
4. GPU timestamp queries (D3D11 query objects; WebGPU timestamp-query where available).
5. AVX2 runtime dispatch for measured hot kernels only (sort, broadphase, instance building), with bit-identical results to the baseline path enforced by tests (D-37 rule 7).
6. API review, then `BMF_API_VERSION 1` freeze (SPEC §18).

### Phase 3 — Platforms (no start before the v1 freeze, D-35)
For each platform: platform layer, GPU backend, audio backend, input, the determinism gate (D-18) passing on real hardware, and its golden image set.
- Android: NDK `NativeActivity` (minimal manifest), Vulkan backend, AAudio, touch, and an APK packaging step in `build.c` using SDK tools (amendment needed: SDK build tools as a toolchain item, D-02).
- Linux: X11 and Wayland (dynamic loading), Vulkan, PipeWire with ALSA fallback.
- macOS/iOS: Cocoa/UIKit via `objc_msgSend` from C, Metal backend, CoreAudio.
- Shared shader language: one source producing HLSL, WGSL, MSL and SPIR-V (own compiler); the hand-written per-backend shaders are replaced only after golden parity.

### Phase 4 — 3D. Phase 5 — Consoles.
Planned when reached.

---

## 8. Process for agents

### Task lifecycle
1. **Pick:** the first unchecked, unclaimed task in the §0 tracker whose dependencies are checked. If the previous session left a task claimed but unfinished, resume it at its first unchecked step.
2. **Claim:** append ` — claimed YYYY-MM-DD` to its tracker line.
3. **Read:** this task's section, the cited SPEC sections, and the READMEs of touched modules.
4. **Implement:** only files listed in the task, plus tests. Check each step box in the task section as it is completed. Anything outside the task becomes a new task proposal in `docs/progress.md`.
5. **Verify:** run every acceptance check and check its box only after seeing it pass, plus `build test` (R6).
6. **Record:** check the task in the §0 tracker (` — done YYYY-MM-DD`), check parent milestone and phase boxes if all their children are now done, append the session summary (format in `AGENTS.md`) to `docs/progress.md`, and update module READMEs.
7. **Escalate:** spec conflicts or decision changes go to the owner (R8). Do not resolve them silently.

`docs/progress.md` is the append-only history of session summaries and task proposals. Status lives only in the §0 tracker.

### Definition of done (every task)
- The acceptance criteria are met and verified with real output.
- `build test` passes (all unit, golden, lint and perf tests).
- No new compiler warnings (they are errors anyway, D-09).
- Public API changes have contract comments, and `API.md` has been regenerated.
- The module README is current.
- Determinism holds: golden hashes are unchanged, or the update is explicitly justified (R5).

### Session sizing
A task that will not fit in one session is split at its listed sub-task boundaries (a/b/c). Each sub-task must leave `build test` green.

---

## 9. Proposed spec amendments (owner approval needed, O-3)

Writing this plan exposed gaps in `SPEC.md`. Agents MUST NOT apply these until approved (R8).

- **A-01** Host tools (`build.c`, test-only checks such as the vtable-slot test) MAY use the CRT and SDK headers. They never ship. D-03 applies to the runtime only.
- **A-02** Add a **null GPU backend** and a `--no-gpu` flag for simulation-only runs and fast tests.
- **A-03** Sanitizer strategy is decided by spike P0-05: either a `win64 sanitize` configuration that links the CRT, or no ASan with UBSan trap mode plus guard pages. This replaces the D-09 sanitizer clause.
- **A-04** The memory budget per arena is declared per game in `bmf_game_desc` (with defaults), since wasm memory must be sized at build time.
- **A-05** Add `src/core/` (engine loop, context, game loading) to the SPEC §3 layout.
- **A-06** Add **sleeping and islands** to physics2d (SPEC §14.1). They are needed for pile performance.
- **A-07** Add `avrt.dll` (audio thread priority) to the D-02 system DLL list. Later, platform SDK tools for Android packaging.
- **A-08** Golden images are kept **per backend** (`tests/golden/d3d11/`, `tests/golden/webgpu/`), because WARP and browser rasterizers differ slightly in antialiasing. A cross-backend comparison at looser tolerance checks shader parity. This refines SPEC §15 point 3.
- **A-09** D-09 adds an explicit ban on `-mrelaxed-simd` and on any `-ffast-math` sub-flag in every configuration.
- **A-10** Web tests report results from the page to the dev server (no DevTools-protocol client). This clarifies D-04.
- **A-11** (added after Phase 0, spike P0-06) D-09 adds `-fno-math-errno` to every configuration. The MSVC target defaults to `-fmath-errno`, which lets clang call a libm `sqrtf` instead of emitting the instruction.
- **A-12** (added after Phase 0, spike P0-05) `build.c` is CRT-free like the runtime, and is bootstrapped by a one-line `bootstrap.bat` that finds the newest Windows SDK and calls clang. Reason: clang 23 does not detect the VS 18 install, so the D-12 command `clang build.c -o build.exe` cannot find `stdio.h`; a CRT-free `build.c` needs only the SDK import libraries. If approved, A-01 still covers test-only host checks (vtable-slot test) and the `sanitize` configuration, which need MSVC discovery.
- **A-13** (added after Phase 0, spike P0-07) Add `ws2_32.dll` (Winsock, used by the dev server) to the D-02 system DLL list.

---

## 10. Risk register

| ID | Risk | Likelihood | Impact | Mitigation |
|---|---|---|---|---|
| K-01 | CRT-free toolchain friction (missing builtins, stack probes, DLL entry) | High | Medium | P0-03 and P0-04 spikes; a builtins file per target. |
| K-02 | ASan unusable without the CRT | High | Low | P0-05; fallback to UBSan trap mode plus guard pages and canaries. |
| K-03 | Cross-platform float determinism fails (relaxed SIMD, FMA, compiler differences) | Medium | **Critical** | P0-06 before any design work; lint (1A-41); hash gate (1B-46); escalate to the owner if it fails. |
| K-04 | WebGPU unavailable in headless CI browsers without a GPU | Medium | Medium | P0-07 tests the SwiftShader adapter; fallback is a manual web golden run on a machine with a GPU. |
| K-05 | WARP and WebGPU rasterization differences make shared goldens flaky | High | Low | A-08 per-backend goldens. |
| K-06 | Physics solver quality (stacking, jitter, tunneling) takes longer than estimated | Medium | High | Scenario suite defined first (1B-06 acceptance); physics lane starts right after M1; most time budget goes here. |
| K-07 | Agent context drift across a ~45k-LOC codebase (inconsistent conventions) | High | Medium | Module READMEs, `API.md`, one-way-only rule, review agent at each milestone. |
| K-08 | Windows Defender or SmartScreen flags small unsigned CRT-free executables | Medium | Medium | Checked in P0-03; code signing decision O-5. |
| K-09 | Hand-declared COM vtables wrong (silent crashes) | Medium | High | 1A-14 vtable-slot test against SDK headers. |
| K-10 | Web audio latency or glitches on mobile | Medium | Low | AudioWorklet + SharedArrayBuffer upgrade; underrun counter test. |
| K-11 | WebGPU coverage on mobile browsers is smaller than expected (D-34 rules out WebGL2) | Low–Medium | Medium | Measure at 1B-41 on target phones; report to the owner. |
| K-12 | Compiler upgrade changes float codegen | Low | High | Version pin (P0-01); upgrades are determinism events (D-37 rule 14). |

---

## 11. Estimates

Rough Phase 1 runtime plus tools: about **45–50k LOC** (base 6k, platform win32 4k, GPU 5k, draw2d and font 3k, core and input 2k, debug 5k, physics 10k, audio 3k, assets and baker 4k, web 7k, build and test tools 3k), plus the port game.

At a typical 500–1500 LOC per agent session including tests, Phase 1 is roughly **60–90 agent sessions**. With 3–4 parallel lanes after M1, wall-clock time is set by the critical path (M0 to M5 to M9 to M10, about 35–45 sessions).
