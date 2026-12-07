# Progress log

Append-only history of session summaries and task proposals. Status lives only in the `PLAN.md` §0 tracker.

---

## 2026-11-18 — P0-02 Repository skeleton

Environment check at session start: clang, lld-link and wasm-ld are **not installed** (`C:\Program Files\LLVM` absent; VS 18 ships only clang-format and clang-tidy). Owner action O-1 is still open, so every task except P0-02 is blocked.

1. What changed:
   - `src/{base,platform/win32,platform/web,gpu/d3d11,gpu/webgpu,draw2d,physics2d,audio,input,asset,job,debug}/.keep`: SPEC §3 runtime tree.
   - `shaders/{d3d11,webgpu}/.keep`, `tools/{bake,serve,test}/.keep`, `games/hello/.keep`, `tests/.keep`: rest of the SPEC §3 tree.
   - `docs/spikes/.keep`: home for Phase 0 spike reports.
   - `.gitignore`: `out/`, `spikes/*/out/`.
   - `.gitattributes`: LF text, binary for png/bmfr/pak/state/wav.
   - `docs/decisions.md`: seeded with D-01…D-37, one line each.
   - `docs/friction.md`, `docs/progress.md`: created.
   - `src/core/` NOT created: it depends on amendment A-05, which is not yet approved.
2. Test results: no build exists yet (no toolchain). Acceptance checked by listing the tree against SPEC §3 and grepping `docs/decisions.md` for all 37 IDs.
3. Perf: n/a.
4. Golden files updated: none.
5. Open issues: O-1 (install LLVM) blocks P0-01 and everything after it. O-2 (git init) still open.

---

## 2026-11-18 — O-1, O-2, P0-01, P0-03 … P0-08 (Phase 0 spikes)

Owner approved in session: install LLVM via winget (O-1) and `git init` (O-2). LLVM 23.1.6 installed; `_framework` is now a git repository with no commits.

1. What changed:
   - `toolchain.txt`: `llvm 23.1.6`.
   - `docs/setup.md`: install, SDK path, system components, verify commands.
   - `docs/spikes/crt_free.md` (P0-03), `wasm32.md` (P0-04), `sanitize.md` (P0-05), `determinism.md` (P0-06), `webtest.md` (P0-07), `d3d11.md` (P0-08): spike reports.
   - `spikes/{crt_free,wasm32,sanitize,det,webtest,d3d11}/`, `spikes/env.sh`: throwaway spike code (outputs in gitignored `spikes/*/out/`).
   - `PLAN.md`: tracker updated; amendment proposals A-11, A-12, A-13 added to §0 and §9.
2. Test results (no `build test` exists yet; spike checks):
   - P0-03: CRT-free exe + DLL load/call: pass. Own `memset`/`memcpy`/`_fltused`/`__chkstk` needed; `-flto` needs `/include:_fltused`.
   - P0-04: wasm module in headless Edge: pass. Only `__int128` needs compiler-rt; forbid it and `long double`.
   - P0-05: UBSan trap mode CRT-free: pass (3/3 traps). ASan: works only with CRT startup and without own mem functions; proposed as a separate `sanitize` config.
   - P0-06: **PASS.** 100 checkpoint hashes over 10 000 ticks identical across win64 (scalar, SIMD, -O0, LTO, x86-64-v3) and wasm32 in Edge (scalar, SIMD, -O0). All deliberate breaks (FMA contraction, rsqrt, FTZ, raw cast, relaxed SIMD) change the hash; the raw-cast break shows only cross-target, as expected.
   - P0-07: headless Edge harness with POST reporting: pass. WebGPU without a GPU: `--enable-unsafe-webgpu --use-webgpu-adapter=swiftshader --disable-gpu`.
   - P0-08: CRT-free WARP render + readback: pass, deterministic across runs; all 18 hand-declared vtable slots match the SDK.
3. Perf: P0-06 toy sim 2 000 bodies: 0.64 ms/tick win64, 0.72 ms/tick wasm (Edge). WARP device creation 4.5–6 ms.
4. Golden files updated: none.
5. Open issues / proposals for the owner (O-3):
   - Review the six spike reports and decide amendments A-01…A-13. A-03 now has a concrete recommendation (UBSan trap in `debug`, separate ASan `sanitize` config). A-12 (CRT-free `build.c` + `bootstrap.bat`) is needed before 1A-01 can be written, because plain `clang build.c` cannot find CRT headers on this machine.
   - Windows Defender result (K-08) not testable here: Defender is disabled on this machine.
   - Phase 0 stays open until O-3 is done; 1A-01 is technically unblocked by its listed deps (P0-01, P0-03, P0-05) but depends on the A-01/A-12 decision.

---

## 2026-11-19 — O-3, amendments A-01…A-13, 1A-01, 1A-02, 1A-03, 1A-05, 1A-07, 1A-08

Owner approved all amendments A-01…A-13 (O-3). Applied to `SPEC.md` (v0.3) and logged in `docs/decisions.md` (D-02, D-04, D-09, D-12 revised; new D-38 null GPU backend, D-39 per-game memory budget, D-40 physics sleeping, D-41 per-backend goldens; `src/core/` added to the layout). Phase 0 closed.

Order note: 1A-08 (test runner) was done before 1A-06 because 1A-02's acceptance needs unit tests; the runner uses a small local text writer until `bmf_json_writer` exists (step added to 1A-06). 1A-05 and 1A-07 were done before 1A-04 (all deps met; both small).

1. What changed:
   - `SPEC.md`, `docs/decisions.md`, `PLAN.md`: amendments applied, tracker and task notes updated.
   - `bootstrap.bat`: finds clang + newest Windows SDK, builds the CRT-free `build.exe`.
   - `build.c`: `win64 debug|release <game>`, `test [filter]`, `clean`; toolchain/SDK discovery, version pin check, flag tables (D-09 as amended, banned-flag check), generated unity roots in `out/gen/`, per-binary input-hash stamps, JSON summary line.
   - `src/bmf.c`: unity root with build modes (runtime exe with DLL/static game link, game DLL, tests).
   - `src/base/base_types.h`, `base_builtins.c`, `base_memory.{h,c}`, `base_simd.h`, `base_hash.{h,c}`, `base_rng.h`, `base_sort.{h,c}`, `src/base/README.md`.
   - `src/platform/win32/win32_api.h` (kernel32 subset), `win32_core.c` (fatal hook, virtual-memory hooks), `win32_main.c` (stub entry until 1A-23), `src/platform/README.md`.
   - `tools/test/test_main.c` + `README.md`; `tests/tests.c`, `test_runner.c`, `test_base_builtins.c`, `test_base_memory.c`, `test_base_simd.c`, `test_base_hash_rng_sort.c`.
   - `games/_empty/game.c`: build-pipeline test game.
   - `.gitignore` (+`build.exe`), `.gitattributes` (+`*.bat` CRLF), `docs/setup.md` (bootstrap), `src/core/.keep`.
2. Test results: `build test` 27/27 passed (clean build). `build win64 debug games/_empty` and `release` build and run (exit 0); second run reports `up_to_date`; a game-only edit rebuilds only `game.dll`; a compile error passes through as `file:line:col: error:`; toolchain mismatch, missing clang and bad usage give JSON errors. All base modules link for wasm32 at -O0 and -O2+LTO with no undefined symbols.
3. Perf: no hot path existed before; no benchmarks yet (profiler arrives in 1A-36). Sizes: release `game.exe` for `_empty` 2 560 bytes. Build times: debug 0.3 s, up-to-date check 0.05 s, `build test` compile 0.2 s.
4. Golden files updated: none.
5. Open issues / proposals:
   - **Proposal (SPEC §16):** allow one test-only macro `BMF_CHECK(t, cond, msg)` that captures `__FILE__`/`__LINE__`. Today every check passes `__FILE__, __LINE__` explicitly because §16 allows no other function-like macro. Owner decision.
   - Scratch arenas are main-thread only. Worker threads (1B-12) need per-thread scratch: CRT-free implicit TLS needs our own `_tls_used` directory, or explicit `TlsAlloc`. To decide in 1B-12.
   - The runtime exe links with `/subsystem:console` in every config for now (agent stdio). Revisit windowed release behavior in 1A-12/1A-23.
   - Next tasks: 1A-04 (deterministic math, L, split a/b/c; includes `bmf_rng_normal`), 1A-06 (strings, shortest round-trip float format, JSON writer). Then M1 is complete.

---

## 2026-11-19 — 1A-04a deterministic scalar math

1. What changed:
   - `src/base/base_math.h`: constants, bit casts, inline exact ops (`bmf_sqrtf`, `floorf/ceilf/truncf/roundf`, `fabsf`, `fminf/fmaxf` with defined -0/NaN rules, saturating `bmf_f32_to_i32`), declarations with contract comments.
   - `src/base/base_math.c`: `sin cos sincos tan asin acos atan atan2 exp exp2 log log2 pow fmod hypot`. f64 internals, one rounding to f32. Exact trig reduction (Cody-Waite below 2^17, Payne-Hanek above); exact integer `fmod`.
   - `src/base/base_rng.h`: `bmf_rng_normal` (Box-Muller, moved here from 1A-07).
   - `src/bmf.c`: includes base_math.
   - `tests/test_math.c`, `tests/gen/math_ref.c`: ULP tests vs a big-integer + double-double reference, output-hash goldens, exact ops, special values, reduction-path agreement, constants, rng normal. `tests/tests.c`: 19 new entries.
   - `tools/test/test_main.c`: `bmf_test_note` and the `"note"` output field.
   - `src/base/README.md`, `tools/test/README.md`, `PLAN.md` (tracker, deviation note).
2. Test results: `build test` 46/46 passed. Every function: max error 0.4999 ULP, 0 of 100 000 samples not correctly rounded (13 functions). Output hashes identical at -O0 + UBSan, -O2 + LTO and `-march=x86-64-v3` (manual builds of the test runner). Extra cross-target check: a driver hashing 21 outputs (all functions plus `rng_normal`) over 4 000 inputs gives identical hashes for win64 (-O0, -O2 LTO) and wasm32 in Node 24 / V8 (-O0, -O2 LTO). The full wasm run of the 100 000-sample suite stays pending until M9 (1A-04 acceptance). wasm32 links with no imports (no libm calls). `_empty` debug and release build and run; release exe still 2 560 bytes.
3. Perf (new code, no before; win64 -O2 LTO throughput, ns/call): sqrt 0.3, floor 0.3, round 0.9 (3.9 before making it branchless), hypot 1.1, exp 5.3, exp2 4.8, log 5.0, log2 5.0, fmod 7.5, atan 7.8, tan 9.1, cos 9.7, sin 11.7, sincos 12.1, atan2 12.3, acos 13.8, asin 14.2, pow 14.9, sin with |x| >= 2^17 16.8, rng_normal 15.2.
4. Golden files updated: none. New golden constants: `MATH_OUTPUT_HASH[]` in `tests/test_math.c` (13 per-function output hashes, first recorded).
5. Open issues / proposals:
   - Deviation from the plan text: no generated `tests/gen/math_ref.inc` (would be tens of MB); the reference runs at test time. Noted in the 1A-04 section.
   - The math ULP tests take about 4 s of `build test` (debug -O0 + UBSan). If iteration speed suffers, a later `build test` could build the runner at -O2 as well (needs a decision on test configs).
   - Building the test runner with `BMF_DEBUG=0` fails on an unused variable in `tests/test_base_builtins.c` (assert test). Tests only build in debug today, so this is latent.

---

## 2026-11-19 — 1A-04b vector and matrix types

1. What changed:
   - `src/base/base_math.h`: inline scalar helpers (`bmf_lerpf`, `clampf`, `saturatef`, `smoothstepf`, `clamp/min/max_i32`), `bmf_v2/v3/v4` operations, `bmf_rot`, `bmf_m3x2` (TRS, mul, apply point/vector, determinant, inverse), `bmf_rect`, `bmf_aabb`, `bmf_color` pack/unpack/to/from v4/premultiply.
   - `src/base/base_rng.h`, `src/base/README.md`: the one-draw-per-expression rule (below).
   - `tests/test_math.c`: 6 new tests (scalar helpers, vectors, rot/transform, rect/aabb, colors, vector output hash golden); sampling fixed to one random draw per full expression. `tests/tests.c`: entries.
   - `PLAN.md`: tracker.
2. Test results: `build test` 52/52 passed. The math tests also pass in manual -O2 + LTO and `-march=x86-64-v3` builds of the runner (there `base.builtins.assert_crashes` fails as expected: `BMF_DEBUG=0` removes asserts). Vector output hash identical on win64 and wasm32 (Node/V8) at -O0 and -O2 + LTO.
3. Perf: all new code is `static inline` with no loops; no hot path uses it yet. No numbers.
4. Golden files updated: none. New golden constant: `test_math_vector_output_hash` = `0xbf5f8646f1e92864`. The 13 `MATH_OUTPUT_HASH[]` values from 1A-04a are unchanged by the sampling fix (verified).
5. Open issues / proposals:
   - **Determinism finding:** the first cross-target run of the vector hash differed between win64 and wasm. Cause: `bmf_v2_make(rng(), rng())`. C leaves argument and operand evaluation order unspecified; clang evaluates call arguments right-to-left on win64 and left-to-right on wasm32. Fixed in the tests and documented in `base_rng.h` and `src/base/README.md`. **Proposal for 1A-41 (determinism lint):** flag any full expression in simulation code that contains two or more calls to `bmf_rng_*` (or more generally two calls with side effects on the same object). Also worth a line in the game-facing `API.md` / `AGENTS.md` once those exist, because game code will hit this.

---

## 2026-11-19 — 1A-04c fast tier (1A-04 complete)

1. What changed:
   - `src/base/base_math.h`: `bmf_fast_sincosf/sinf/cosf/atan2f/exp2f/expf/log2f/logf/powf` (inline f32 polynomials, documented error bounds, not allowed in tick) and `BMF_SIMULATION_FORBIDDEN` (0-terminated name table for the 1A-41 lint: `bmf_fast_`, rsqrt/rcp intrinsics, `_mm_setcsr`, fma, `relaxed_`, `__int128`, `long double`).
   - `src/base/base_math.c`: sin/cos/sincos/tan apply the quadrant with bit selects instead of branches (same output bits: all golden hashes unchanged, win64 = wasm re-verified).
   - `tests/test_math.c`: `base.math.fast_tier` (errors vs the deterministic tier over 200 000 samples, edges, forbidden table). `tests/tests.c`: entry.
   - `src/base/README.md`, `PLAN.md` (1A-04a/b/c and 1A-04 done, acceptance noted).
2. Test results: `build test` 53/53 passed. Measured fast-tier max errors: sincos 1.2e-7 abs (|x| <= 8192), atan2 2.4e-7 abs, exp2 2.5e-7 rel, exp 6.7e-7 rel (|x| <= 10) / 3.9e-6 rel (full range), log2 1.2e-7 * (1 + |log2 x|), pow 1.7e-7 * (1 + |y log2 x|) rel. Output hashes unchanged after the branch removal; the win64/wasm driver still gives identical hashes at -O0 and -O2 + LTO. `_empty` debug and release build and run.
3. Perf (win64 -O2 LTO, random inputs, ns/call), before -> after: sin 11.7 -> 6.9, cos 9.7 -> 6.6, sincos 12.1 -> 7.8, tan 9.1 -> 7.3, rng_normal 15.2 -> 13.8. Fast tier (new): log2 1.5, exp2 2.1, exp 2.4, sincos 4.3 (8.4 with branches), sin 5.5, atan2 5.7, pow 5.8.
4. Golden files updated: none.
5. Open issues / proposals:
   - 1A-04 acceptance, wasm part: the full 100 000-sample suite on wasm is pending M9 (the runner is win64-only). A 4 000-input driver covering every function already matches.
   - `bmf_atan2f`/`asinf`/`acosf` still branch in the atan reduction (11-14 ns). Could get the same bit-select treatment if a hot path needs it.

---

## 2026-11-19 — 1A-06 strings, format, parse, JSON writer (M1 complete)

1. What changed:
   - `src/base/base_string.{h,c}`: `bmf_str` ops and split iterator, C-string helpers, UTF-8 decode/encode, UTF-16 <-> UTF-8, `bmf_fmt_buf/_va/_arena`, `bmf_f32_to_text` (shortest round-trip), exact `%.Nf`, `bmf_parse_i32/i64/f32` (correctly rounded), `bmf_json_writer`.
   - `src/base/base_types.h`: `bmf_err` (`BMF_OK`, `BMF_ERR_INVALID`, `BMF_ERR_RANGE`).
   - `src/bmf.c`: includes base_string.
   - `tools/test/test_main.c`: local text writer removed; output via `bmf_json_writer`, messages via `bmf_fmt_buf`. `tests/test_math.c`, `tests/test_runner.c`: converted.
   - `tests/test_base_string.c` (12 tests), `tests/tests.c`.
   - `src/base/README.md`, `tools/test/README.md`, `PLAN.md` (tracker, M1 checked, algorithm note).
2. Test results: `build test` 65/65 passed. 10M random f32 bit patterns (plus both mantissa ends of every exponent) format then parse back exactly; max text 22 bytes. 100k samples: no shorter decimal round-trips. 30k parse inputs (1-9, 10-29 and 100-119 digits; exact midpoints, just above, just below) agree with an exact big-integer interval check, and fast path = exact path on all of them. A win64/wasm (Node) driver hashing 300k `%f|%.3f` outputs and parse results is identical at -O0 and -O2 + LTO. The parse test found and fixed a negative-shift bug in the exact path (long digit strings with a small negative exponent). `_empty` debug/release build and run; release exe still 2 560 bytes.
3. Perf (new code; win64 -O2 LTO, random f32): `bmf_f32_to_text` 54 ns, `bmf_parse_f32` 29 ns, `bmf_fmt_buf("%i")` 21 ns. Debug -O0: 310 / 162 / 157 ns.
4. Golden files updated: none.
5. Open issues / proposals:
   - `build test` now takes about 13 s at -O0 + UBSan (math ULP ~4 s, 10M round trip ~5 s). Proposal: build the test runner at -O2 too (or a `slow` test tier run less often). Owner decision on test configs.
   - Float algorithms are an own design (grid search + exact verification), not Ryu/Grisu as the plan text suggested; noted in the 1A-06 section. Same guarantees, verified.
   - M1 is complete. Next: M2 (1A-10 Win32 API declarations, 1A-11 platform core, ...).

## 2026-11-19 — 1A-10 Win32 API declarations

1. What changed:
   - `src/platform/win32/win32_api.h` (1485 lines). Additions:
     - kernel32: file mapping, file attributes/type, pipes/console, process info, system info, waitable timers, wait functions, threads (create, priority, description, stack guarantee), semaphores and events, `FreeLibrary`/`GetModuleHandleW`, crash handling (vectored handler, unhandled filter, `RtlCaptureStackBackTrace`).
     - synchronization: `WaitOnAddress`/`WakeByAddress*`.
     - user32: DPI, window class/creation/placement, messages, cursor, Raw Input, pointer input.
     - ole32/avrt: COM init, `CoCreateInstance`, MMCSS.
     - Structs for all of the above plus XInput, WASAPI wave formats, DXGI and D3D11 descriptors.
     - COM vtables: `ID3D11Device`, `ID3D11DeviceContext`, `ID3D11Texture2D`, `ID3D11Debug`, `ID3D11InfoQueue`, `IDXGIDevice`, `IDXGIAdapter`, `IDXGIFactory2`, `IDXGIFactory5`, `IDXGISwapChain2`, `ID3DBlob`, `IMMDeviceEnumerator`, `IMMDevice`, `IAudioClient`, `IAudioRenderClient`. A shared `IUnknownVtbl` covers objects that are only released.
     - 12 GUIDs; `*_fn` typedefs for the runtime-loaded `D3D11CreateDevice`, `CreateDXGIFactory2`, `XInputGetState/SetState` and `D3DCompile`.
     - Fix: `MSG` had the SDK's `_MAC`-only `lPrivate` field (size unchanged, 48).
   - `src/platform/README.md`: file description and invariants. `PLAN.md`: tracker, acceptance, a note for the 1A-14 slot test.
2. Test results:
   - `build test` 65/65 passed. `build.exe` (bootstrap), `_empty` win64 debug and release build with `-Werror` and run.
   - No `windows.h`/SDK header include in `src/`, `build.c`, `tools/` or `tests/`.
   - SDK comparison (throwaway generator: one host program built with our header, one with SDK 10.0.26100 headers, outputs diffed): 316 vtable slots by name and order; 49 structs (size, alignment, offset and size of 301 members); 351 constants; 12 GUIDs (bytes); 5 pointer constants. Mismatches: 0.
   - Parameter lists: 119 imported functions/loader typedefs and 128 typed COM methods match the SDK in parameter count and per-parameter size class (pointer/8/4/2/1); the remaining 6 (`Co*`, `XInput*`) were checked by hand. Mismatches: 0.
   - Both checkers were shown to catch planted errors (constant value, field type, GUID byte, slot shift, missing/extra/wider parameter).
   - A CRT-free program taking the address of all 121 imports links against kernel32/user32/ole32/avrt/synchronization and loads (exit 0).
3. Perf: no hot path touched. Header parse cost is not noticeable in build times (`_empty` full rebuild: debug 0.43 s, release 0.34 s).
4. Golden files updated: none.
5. Open issues / proposals:
   - The SDK comparison was a throwaway script. 1A-14 lands the permanent `tests/test_vtable_slots.c`; the method (two translation units, diffed tables) is noted in the 1A-10 section of `PLAN.md`.
   - Parameter types of COM methods are compared by size class, not exact type (e.g. an enum vs `u32`); exact types are by review against the MSDN names.

## 2026-11-20 — 1A-11 Win32 platform core

1. What changed:
   - `src/platform/platform.h` (new): the internal platform contract for process start/arguments, buffered stdio, time/sleep, files (read, map, atomic write, delete, info), file-change polling, DLLs, futex, semaphore, threads, CPU count; inline FPU setup/check, atomics and `bmf_cpu_pause`.
   - `src/platform/win32/win32_core.c`: Win32 implementation, plus `bmf_win32_split_command_line` (UCRT argv rules).
   - `src/platform/win32/win32_main.c`: calls `bmf_platform_init`; loads `game.dll` and prints through the platform layer.
   - `tools/test/test_main.c`: uses `bmf_platform_init`, platform arguments, time, stdout and exit (its private argument parser and QPC code are gone).
   - `src/base/base_types.h`: `BMF_ERR_NOT_FOUND`, `BMF_ERR_IO`.
   - `src/bmf.c`: includes `platform/platform.h`. `build.c`: links `synchronization` (`WaitOnAddress`).
   - `tests/test_platform.c` (10 tests), `tests/tests.c`.
   - `src/platform/README.md`, `tools/test/README.md`, `PLAN.md` (tracker, acceptance).
2. Test results: `build test` 75/75 passed (10 new `platform.*`). The command-line test cases were also run through a CRT host program: the UCRT's own `argv` matches every expected result. `_empty` debug and release build and run (exit 0; debug loads `game.dll` through `bmf_platform_library_load`).
3. Perf: new code only. `bmf_platform_time_ns` 22 ns/call (debug). A 2 ms `bmf_platform_sleep_ns` returns 0.6 ms late at worst when idle (2.7 ms under a loaded test run), never early. `_empty` full rebuild after `build clean`: debug 0.56 s, release 0.52 s (was 0.43 / 0.34 s without the platform core).
4. Golden files updated: none.
5. Open issues / proposals:
   - Stdio buffers are two static 64 KiB arrays, not arena memory as the plan text says: stdout must work before the arenas exist and at crash time. Same "no heap" property.
   - `bmf_platform_write`/`flush`/`sleep_ns` are main-thread only (debug asserts). Worker logging/sleep waits for the job system (1B-12) and the open TLS question.
   - Atomic write does not flush to disk (atomic against process crash, not power loss). Say if goldens/replays need `FlushFileBuffers`.
   - The FPU test cannot prove that the thread trampoline sets MXCSR (Windows starts every thread at 0x1F80 anyway); it proves the state user code sees.
   - No stdin reading yet; it lands with the control protocol (1A-3x).

## 2026-11-20 — 1A-12 Win32 window and events

1. What changed:
   - `src/platform/platform.h`: `bmf_key` (positional, 117 keys) with `bmf_key_name`/`bmf_key_from_name`; mouse buttons; `bmf_gamepad`; window open/close/size/fullscreen/native handle; `bmf_event` (20 types) and the queue API (`bmf_platform_poll_events`, `bmf_platform_event_pop`, `bmf_platform_events_dropped`). Atomic-write contract now documents the rename retry.
   - `src/platform/platform_common.c` (new): key-name table and the 1024-entry event ring (OS-independent, reused by the web port).
   - `src/platform/win32/win32_window.c` (new): window class/creation (per-monitor DPI v2, logical size), `WM_DPICHANGED`, borderless fullscreen, keyboard through a positional scan-code table, `WM_CHAR` with surrogate joining, mouse messages plus Raw Input deltas, `WM_POINTER` touch/pen (10 slots), focus-loss release, minimize/restore as suspend/resume, Alt/F10 menu suppression, XInput (runtime-loaded, radial dead zones, empty slots probed once per second).
   - `src/platform/win32/win32_main.c`: `--control` opens a window and prints every event as a JSON line (manual test; replaced by the protocol in 1A-31).
   - `src/platform/win32/win32_core.c`: atomic write retries a transiently denied rename (backoff up to 63 ms).
   - `src/platform/win32/win32_api.h`: `WM_MENUCHAR`, `MNC_CLOSE`, `VK_PAUSE/SNAPSHOT/NUMLOCK`, `MAPVK_VK_TO_VSC_EX`, `MapVirtualKeyW`, `SendMessageW`.
   - `src/bmf.c` includes the two new files; `build.c` links `user32`.
   - `tests/test_platform_window.c` (5 tests), `tests/test_platform.c` (atomic-write failure message names the step and error), `tests/tests.c`.
   - `src/platform/README.md`, `PLAN.md` (tracker, acceptance, note).
2. Test results: `build test` 80/80 passed, then 3 more full runs and 60 runs of `build test platform` all passed. The new Win32 constants and functions were compared with SDK 10.0.26100 by the 1A-10 scripts: 357 constants and 121 functions, 0 mismatches. Manual test: `game.exe --control` (debug `_empty`) driven by posted messages from PowerShell printed window_open, resized, focus_gained, key_down/up for W and F11 (repeat flagged), text, fullscreen resize to 1920x1080 and back to 960x540, mouse_move, mouse_wheel, close_requested, and exited. `_empty` release builds and runs (exit 0).
3. Perf: no hot path. The event pump is per frame and O(messages). `_empty` release exe 53 760 bytes.
4. Golden files updated: none.
5. Open issues / proposals:
   - Flaky test found and fixed: `platform.atomic_write` failed in about 1 of 15 runs with `ERROR_ACCESS_DENIED` from `MoveFileExW` (another process, most likely the virus scanner, briefly opens the new file without delete sharing). The rename is now retried with backoff (at most 63 ms); a destination that stays locked still returns `BMF_ERR_IO`.
   - Window dragging/resizing blocks the loop (Windows modal loop). 1A-23 should decide whether to keep rendering from inside it.
   - Holding both Shift keys and releasing one gives no key-up for it (Windows quirk), until focus loss or the other Shift is released.
   - Gamepad and touch paths were exercised only through the pure functions (dead zone, triggers) and code review: no controller or touch screen is attached to this machine.
   - The key enum and gamepad types live in `platform.h` until 1A-22/1A-24 move them into the input module and `bmf.h`.

## 2026-11-21 — 1A-13 GPU API (+ null backend)

1. What changed:
   - `src/gpu/gpu.h` (new): the internal GPU API (D-25, D-38): typed generational handles, buffer/texture/sampler/pipeline/bind set descriptors, frame/pass/draw, two-phase readback, stats, portable limits. Every function has a contract comment.
   - `src/gpu/gpu.c` (new): frontend with handle pools, validation (debug asserts with `"bmf_gpu_<fn>: <rule>"` messages), frame/pass state and stats. With `BMF_GPU_BACKEND_NULL` it is the null backend; D3D11/WebGPU return `BMF_ERR_UNSUPPORTED` until 1A-14/1B-42 and hook in at `// backend:` lines.
   - `src/gpu/README.md` (new).
   - `src/base/base_types.h`: `BMF_ERR_UNSUPPORTED`, `BMF_ERR_PENDING`. `src/base/README.md`: lists the `bmf_err` values.
   - `src/bmf.c`: includes `gpu/gpu.h` and `gpu/gpu.c`.
   - `tests/test_gpu.c` (6 tests), `tests/tests.c`.
   - `PLAN.md`: tracker, acceptance, deviation note.
2. Test results: `build test` 86/86 passed (6 new `gpu.*`, 4 of them expected crashes). Each crash test was also run alone to confirm it stops on the intended assert, not some other one (draw outside a pass, pipeline/pass color format mismatch, overlapping write in one period, vertex read past the end). `_empty` win64 debug and release build (release compiles `gpu.c` with asserts removed: no warnings) and run (exit 0).
3. Perf: no hot path in use yet. `bmf_gpu_draw` in release is a handful of compares and counter updates. `_empty` release exe unchanged at 53 760 bytes (LTO drops the unused GPU code).
4. Golden files updated: none.
5. Open issues / proposals:
   - Deviations from the 1A-13 plan text (details in `PLAN.md` 1A-13 note and `src/gpu/README.md`): no `gpu_null.c` (the frontend is the null backend); one `bmf_gpu_draw(desc)` instead of `set_*` calls, following D-25's "every draw states its pipeline and bindings"; no index/storage buffers yet; bind sets per shader id; two-phase async readback for WebGPU.
   - Handles are one-member structs (`typedef struct { u32 id; } bmf_gpu_buffer;`) rather than bare `u32`, so a texture cannot be passed where a buffer is expected. The representation is still a `u32` (D-25). Owner: say if D-25 should mean bare `u32` typedefs.
   - D3D11 constant-buffer binding offsets (`BMF_GPU_UNIFORM_OFFSET_ALIGNMENT`) need `ID3D11DeviceContext1::VSSetConstantBuffers1` (the D3D11.1 runtime, present on Windows 8+ and in WARP). 1A-14 must add `ID3D11DeviceContext1` to `win32_api.h`, or bind sets must drop offsets.
   - Shader ids are only range-checked until 1A-15 generates the shader table; per-shader slot checks for bind sets come with it.

## 2026-11-21 — 1A-14a D3D11 device and swapchain

1. What changed:
   - `src/gpu/d3d11/gpu_d3d11.c` (new): D3D11 device (hardware, WARP fallback, forced WARP), DXGI flip-model swapchain (FLIP_DISCARD, 2 buffers, frame-latency waitable, maximum latency 1, tearing check), resize, occlusion handling, surface passes (targets, viewport, clears), present, debug-layer message drain, device-lost panic with HRESULT names, a test-only live-object counter.
   - `src/gpu/gpu.c`: calls the D3D11 backend at init, shutdown, resize, begin/end frame and begin pass; tracks whether the surface is usable this frame and whether a pass rendered to it (present only then); surface passes in unusable frames are validated and dropped.
   - `src/bmf.c`: includes `gpu/d3d11/gpu_d3d11.c` before `gpu/gpu.c` on Windows.
   - `src/platform/win32/win32_api.h`: `LoadLibraryExW`, `IsIconic`, `WIN32_LOAD_LIBRARY_SEARCH_SYSTEM32`, `WIN32_SW_SHOWNOACTIVATE/MINIMIZE/RESTORE`.
   - `tests/test_gpu_d3d11.c` (5 tests, 1 expected crash), `tests/tests.c`.
   - `src/gpu/README.md`, `PLAN.md` (tracker, 1A-14 sub-steps, acceptance progress, note).
2. Test results: `build test` 91/91 passed (5 new `gpu.d3d11_*`). The device-lost test was run alone: the crash line reads `bmf_gpu: D3D11 device lost in test: DXGI_ERROR_DEVICE_REMOVED (0x887a0005), removed reason S_OK (0x00000000) ...`. The leak check was proven sensitive: one deliberately leaked `ID3D11Buffer` turns 4 live objects into 5 and fails the test. `_empty` win64 debug and release build and run (exit 0).
3. Perf: no hot path yet. WARP: 1000 swapchain resizes, each followed by a cleared, presented frame, take 379 ms (debug). `_empty` release exe unchanged at 53 760 bytes (LTO drops the unused backend).
4. Golden files updated: none.
5. Open issues / proposals:
   - Device loss panics instead of recovering. Recovery would mean re-creating every resource from saved descriptors (and texture contents); propose leaving it for Phase 2 unless the owner wants it earlier.
   - Debug-layer warnings are printed as `{"event":"warning","source":"d3d11",...}` stderr lines until `bmf_log` (1A-36) exists; 1A-36 should route them through it.
   - Found while testing: on this machine a flip-model `Present` never returns `DXGI_STATUS_OCCLUDED`, not even for a minimized window, and returns at once, so a minimized game would spin unthrottled. `begin_frame` now returns 0 while `IsIconic` (test: minimized 0/10 frames usable in 0 ms, restored 10/10 presents). The `DXGI_STATUS_OCCLUDED` path stays for systems that do report it; it is covered by code review only. 1A-23 should still sleep while suspended (begin_frame returning 0 does not wait).
   - The vtable-slot test (`tests/test_vtable_slots.c`) is moved to 1A-14c, when every interface the backend calls is in use. It needs MSVC/SDK header discovery for a host build (amendments A-01/A-12).

## 2026-11-21 — 1A-14b D3D11 resources

1. What changed:
   - `src/gpu/d3d11/gpu_d3d11.c`: buffers (dynamic: `Map` WRITE_DISCARD on the first write of a frame, NO_OVERWRITE after; default: `UpdateSubresource1`; zeros without data), textures with SRV/RTV/DSV by usage (IMMUTABLE when given data and not a render target, `_SRGB` format for sRGB), samplers, per-slot native object arrays released at shutdown; device requirements (D3D11.1 context, constant buffer offsetting, NO_OVERWRITE on dynamic constant buffers) with WARP fallback; test-only buffer readback and queued-use helpers.
   - `src/gpu/gpu.c`: calls the backend for buffer/texture/sampler create, destroy and write; a buffer starts "never written" so its first write is its period's first; new assert: UNIFORM buffers must be dynamic to be written.
   - `src/gpu/gpu.h`: `bmf_gpu_buffer_write` contract states the uniform rule.
   - `src/platform/win32/win32_api.h`: `ID3D11Device::CheckFeatureSupport` (slot 33), `ID3D11DeviceContext1` slots 112-123 (`UpdateSubresource1` 116, `VSSetConstantBuffers1` 119, `PSSetConstantBuffers1` 123), `WIN32_IID_ID3D11DeviceContext1`, `D3D11_FEATURE_DATA_D3D11_OPTIONS` (56 bytes), `WIN32_D3D11_FEATURE_D3D11_OPTIONS`, `WIN32_D3D11_COPY_*`. Slot numbers, GUID, constants and struct fields were read from SDK 10.0.26100 `d3d11.h`/`d3d11_1.h`.
   - `tests/test_gpu_d3d11.c` (2 new tests; the headless note now also names the hardware adapter), `tests/test_gpu.c` (expected crash `gpu.validation_static_uniform_write`), `tests/tests.c`.
   - `src/gpu/README.md`, `PLAN.md` (tracker, sub-step, note).
2. Test results: `build test` 94/94 passed (3 new). `gpu.validation_static_uniform_write` was run alone: it stops on the intended assert. The ring test was proven sensitive: with WRITE_DISCARD forced on every write it fails ("first append survives the second: first difference at byte 0"); without the queued GPU copy between the appends WARP reused the memory and a wrong DISCARD went unnoticed, so the test now queues one. The hardware request on this machine gets "Intel(R) UHD Graphics 770", feature level 11_1, and passes the requirement check. `_empty` win64 debug and release build and run (exit 0).
3. Perf: no hot path in use yet (draw2d, 1A-20, is the first user of buffer writes). `_empty` release exe unchanged at 53 760 bytes.
4. Golden files updated: none.
5. Open issues / proposals:
   - New API rule (internal `gpu.h`, not `bmf.h`): UNIFORM buffers must be `dynamic` to be written. Found by the D3D11 debug layer (error #288): a partial update of a default constant buffer needs `D3D11_COPY_NO_OVERWRITE` or `DISCARD`, and neither keeps WebGPU queue-write semantics. draw2d will use dynamic uniform buffers anyway.
   - A hardware D3D11 device must offer constant buffer offsetting and NO_OVERWRITE maps of dynamic constant buffers, or bmf runs on WARP. That is every WDDM 1.2+ driver in practice; a machine that falls back would be slow, not broken. Owner: say if a warning line should be printed when the fallback happens.
   - Texture contents are first checked with real pixels in 1A-14c (readback). This task checked creation, views and passes through the debug layer only.

## 2026-11-21 — 1A-14c D3D11 pipelines, draws, readback (1A-14 complete)

1. What changed:
   - `src/gpu/d3d11/gpu_d3d11.c`: shader bytecode table (filled by 1A-15 later, by tests now); pipelines (shaders, `ATTR<L>` input layout with instance step, blend presets, rasterizer, depth-stencil state, topology, strides), bind sets resolved into ready-to-bind arrays that hold references, draws with a per-pass bound-state cache, SRV unbinding at each pass start, staging-texture readback with row pitch and BGRA swap; shutdown releases pipelines, bind sets and a pending readback.
   - `src/gpu/gpu.c`: calls the backend for pipeline/bind set create and destroy, draw (with vertex buffer slots) and readback; `read_begin` keeps the texture info in release builds.
   - `src/gpu/gpu.h`: the pass `clear_color` is linear (sRGB targets encode it).
   - `tests/test_vtable_slots.c` (new): host check of 132 COM method slots, 45 struct sizes and 8 GUIDs of `win32_api.h` against SDK 10.0.26100, compiled as two translation units.
   - `build.c`: `build test` builds (when inputs change) and runs the host check before the unit tests; MSVC header discovery (`BMF_MSVC` or the newest Visual Studio `VC\Tools\MSVC\<ver>`), skipped with a message when absent. `build.exe` rebuilt with `bootstrap.bat`.
   - `tests/test_gpu_d3d11.c` (4 new tests, test-time HLSL compilation through `d3dcompiler_47.dll`, readback/compare helpers), `tests/tests.c`.
   - `src/gpu/README.md`, `tools/test/README.md`, `PLAN.md` (tracker: 1A-14 done; acceptance checked; note).
2. Test results: `build test` host check ok (132 slots, 45 structs, 8 GUIDs, 0 mismatches) and 98/98 unit tests passed. Plan acceptance for 1A-14: clear-color (RGBA8, BGRA8, sRGB) and one-triangle pixels match exactly on WARP; 1000-resize leak check stable (from 1A-14a). Sensitivity: a planted vtable slot shift makes `build test` fail with `{"host_check":"vtable_slots","mismatch":"ID3D11DeviceContextVtbl.PSSetConstantBuffers1","sdk":123,"bmf":124}` (a planted struct field is already stopped by the `BMF_STATIC_ASSERT` sizes); forcing the uniform binding offset to 0 fails the triangle test (1536 bad channels); shrinking the expected coverage by one diagonal fails it (32 bad channels). With the hardware device (Intel UHD 770) instead of WARP all pixel tests also pass exactly. No debug-layer warnings in any D3D11 test. `_empty` win64 debug and release build and run (exit 0).
3. Perf (new hot path `bmf_gpu_draw` with the D3D11 backend; debug build, CPU submit time of 10 000 draws, before = no backend): Intel UHD 770 without debug layer 360 ns/draw with identical state, 670 ns/draw with pipelines alternating every draw; WARP 3.5 / 5.5 µs (software driver cost), with the debug layer 4.7 / 7.1 µs. Release numbers come with draw2d's bench scene (1A-42). `build test` with an unchanged host check adds about 0.05 s; a rebuild of it about 0.9 s. `_empty` release exe unchanged at 53 760 bytes.
4. Golden files updated: none.
5. Open issues / proposals:
   - 1A-15 must generate `gpu_d3d11_shader_codes[]` (and shader slot metadata for bind set checks). Ids 60 and 61 are used by tests; the generated enum must stay below them or the tests move.
   - The vtable host check is skipped on machines without Visual Studio C++ headers (amendment A-01 allows host tools to use them). Owner: say if it should fail instead of skip.
   - D3D11.1 constant-buffer ranges are rounded up to 256 bytes; reading past the buffer end through such a range is what WARP allowed silently. If a driver objects, uniform bindings must be 256-byte multiples (a frontend rule change).
   - Draw submit on WARP is ~10x slower than on the hardware device; headless golden runs with many draws will be CPU-bound in WARP, not in bmf.

## 2026-11-21 — 1A-15 Build-time shader compilation (M2 complete)

1. What changed:
   - `build.c`: `build shaders`; a generator that compiles every top-level `shaders/d3d11/<name>.hlsl` (`vs_main`/`ps_main`, `vs_5_0`/`ps_5_0`, strictness + warnings-as-errors; debug `DEBUG|SKIP_OPTIMIZATION`, release `OPTIMIZATION_LEVEL3`) with `D3DCompile` from System32's `d3dcompiler_47.dll` into `out/gen/shaders_d3d11.h` (`bmf_shader_id` enum, both bytecode sets under `#if BMF_DEBUG`, `gpu_d3d11_shader_codes[]` with each shader's declared b/t/s registers read from the DXBC RDEF chunk); compiler messages reprinted as `<full path>:<line>:<col>: error: <code>: <text>` (include files resolved to full paths); build-time checks for file names, resource kinds, register ranges, shader count and debug/release register agreement; regeneration keyed on the hash of every file under `shaders/d3d11` plus the compiler DLL's size and time; `build win64` and `build test` run it first and report `"shaders":"built|up_to_date"`; `build test` also generates the test shader set. The generated header is an input of the binaries' hash. `build.exe` rebuilt with `bootstrap.bat`.
   - `src/gpu/d3d11/gpu_d3d11.c`: includes the generated table (the struct gained `uniform_mask`/`texture_mask`/`sampler_mask`); `gpu_d3d11_bindset_fits_shader` debug check.
   - `src/gpu/gpu.c`: with the D3D11 backend, `bmf_gpu_bindset_create` asserts the bind set fills exactly the registers the shader declares (the rule `gpu.h` already stated).
   - `src/gpu/gpu.h`: comments name `bmf_shader_id`.
   - `tests/shaders/d3d11/color.hlsl`, `texture.hlsl` (new; moved from strings in the test file), `tests/test_gpu_d3d11.c` (test-time `D3DCompile` removed; generated test shaders copied in at ids 56/57; new `gpu.d3d11_shader_tables` and expected crash `gpu.d3d11_validation_bindset_slots`), `tests/tests.c`.
   - `src/gpu/README.md`, `tools/test/README.md`, `PLAN.md` (tracker: 1A-15 and M2 done; acceptance; note).
2. Test results: `build test` host check ok (132 slots, 45 structs, 8 GUIDs) and 100/100 unit tests passed (2 new). The expected crash stops on `bmf_gpu_bindset_create: the shader has no bytecode, or the bind set does not fill exactly the b/t/s slots it declares` (gpu.c:420). Acceptance (temporary files in `shaders/d3d11`, removed afterwards): a syntax error prints `C:\...\shaders\d3d11\broken.hlsl:1:43: error: X3000: syntax error: unexpected token '}'` and exits 1; also checked: a warning (X3206, fatal), missing `ps_main` (X3501), an error inside an `#include`d `.hlsli` (reported at the `.hlsli` full path, also through `build win64`), a `StructuredBuffer`, a `register(b5)`, a bad file name. A good temporary runtime shader with b1/t2/s3 got masks 0x2/0x4/0x8, the D3D11 tests and a win64 release build passed with it. `_empty` win64 debug and release build and run (exit 0).
3. Perf: no runtime hot path touched (the new check is debug-only, in `bindset_create`). Build: the shader step costs a few ms when up to date (`build shaders` total 37 ms, most of it `clang --version`); compiling one shader for both configurations adds about 5-10 ms. `_empty` release exe unchanged at 53 760 bytes.
4. Golden files updated: none.
5. Open issues / proposals:
   - Debug bytecode is not reproducible (`D3DCOMPILE_DEBUG` embeds a PDB GUID and time), so each regeneration rebuilds debug binaries even when the HLSL is unchanged. Release bytecode is byte-identical across runs. Keep debug info for shader debuggers, or drop `D3DCOMPILE_DEBUG` for reproducible debug builds: owner's choice; no action taken.
   - The debug/release register-agreement check never fired in practice: fxc strips unreferenced resources even with `SKIP_OPTIMIZATION`. It stays as a guard.
   - The bind set register check runs only with the D3D11 backend (the null backend has no shader metadata). When WebGPU (1B-42) arrives, `build.c` should also check that `shaders/webgpu/*.wgsl` has the same names as `shaders/d3d11/*.hlsl`, so both generated enums agree.
   - 1A-20b adds the first runtime shader (`shaders/d3d11/` is empty, so `BMF_SHADER_COUNT` is 0 today).

## 2026-11-21 — 1A-20a draw2d: instances, sorting, batching

1. What changed:
   - `src/draw2d/draw2d.h` (new): the 48-byte `bmf_draw_instance` (static assert), kinds, sort key layout, `bmf_draw_f16`, engine interface `bmf_draw2d_init/shutdown/begin_frame/flush/get_stats`, submit calls `bmf_draw_rect`, `_rect_rounded`, `_circle`, `_ring`, `_line`, `_triangle`, `_sprite` with contract comments.
   - `src/draw2d/draw2d.c` (new): per-frame instance and key arrays in the frame arena, submit with budget drops, stable u64 radix sort, gather, one ring write per flush (appending across flushes), one draw per run of equal pipeline and texture, pipeline cache per color format, bind set cache per (texture slot, flush) with retirement on slot reuse, built-in white texture for shapes.
   - `shaders/d3d11/draw2d.hlsl` (new, `BMF_SHADER_DRAW2D`): per-kind quad placement, plain premultiplied color * texture fill (SDFs: 1A-20b).
   - `src/draw2d/README.md` (new), `src/bmf.c` (includes draw2d after gpu), `tests/test_draw2d.c` (new, 8 tests), `tests/tests.c`, `PLAN.md` (tracker, sub-step boxes, bench acceptance item, note).
2. Test results: `build test` 108/108 passed (8 new), host check ok. Sensitivity: with the sort call removed, `draw2d.batches_null` (6 batches instead of 4), `draw2d.d3d11_pixels` (green over red at (0,0), 512 bad channels) and `draw2d.bench_sprites_10k` (batch count) fail; with the color swizzle removed from the shader, `draw2d.d3d11_pixels` fails (640 bad channels). `_empty` win64 debug and release build and run.
3. Perf (new hot path; before = none): 10 000 sprites, submit + sort + gather + upload + batching, null backend, best of 200, win64 -O2 LTO: 74 µs with 8 layers x 4 textures (32 draws; submit alone 21 µs), 53 µs one layer one texture, 65 µs for 10 000 circles on 8 layers. Target < 500 µs (SPEC §12.3). Debug -O0: about 800 µs (test note). Measured with a throwaway harness in the scratchpad (the runtime exe does not call the game yet, 1A-23). `_empty` release exe unchanged at 53 760 bytes.
4. Golden files updated: none.
5. Open issues / proposals:
   - SPEC §12.2 sort key: depth and seq are left 0 because `bmf_sort_u64` is stable; a seq field would only cost passes and would wrap at 65 536 instances. Proposal: reword §12.2 to "stable sort on layer | pipeline | texture | depth" (owner decision; the bits stay reserved meanwhile).
   - Overlap order inside one layer follows the key: shapes before sprites, sprite textures by GPU slot. Games must use layers for overlap between textures. This is what the SPEC key implies; stated in `draw2d.h`.
   - `bmf_draw_text` is deferred to 1A-21 (needs the stroke font).
   - The SPEC instance params (corner radius, stroke width, edge softness) are stored as f16 to fit 48 bytes; the API exposes corner radius (rounded rect) and stroke (ring) only. Softness and rect outlines wait for a user.
   - Sprites take `bmf_gpu_texture` directly; 1A-24 decides the public texture handle. One linear/clamp sampler for all textures.

## 2026-11-21 — 1A-20b draw2d: SDF shader

1. What changed:
   - `shaders/d3d11/draw2d.hlsl`: vertex shader pads each quad by 1 px + softness and passes the shape parameters (nointerpolation); pixel shader evaluates the exact signed distance per kind (rounded box for RECT/SPRITE, circle, capsule for CAPSULE/GLYPH, triangle of either winding), applies the stroke band, coverage saturate(0.5 - d / (1 + softness)), color * texture (SPRITE) * coverage, premultiplied.
   - `tests/test_draw2d.c`: `draw2d.d3d11_sdf_sheet` (CPU twins of the distance functions; per-pixel comparison of a 128x128 sheet; draw count; writes `out/test/draw2d_sdf_sheet.rgba` for viewing), `tests/tests.c`.
   - `src/draw2d/README.md`, `PLAN.md` (tracker, sub-step, draw-count acceptance item, note).
2. Test results: `build test` 109/109 passed (1 new), host check ok. The sheet matches the CPU reference exactly on WARP (max channel difference 0, 914 partially covered pixels); with the hardware device (Intel UHD 770, temporary local switch) max difference 1. The 1A-20a exact-pixel test still passes (pixel-aligned box edges stay crisp). Sensitivity: shifting the coverage ramp by 0.1 px (0.6 - d) fails both `draw2d.d3d11_pixels` (640 bad channels) and `draw2d.d3d11_sdf_sheet` (3028 bad channels). The sheet image was viewed (4x scaled PNG): shapes, rotation sense (counter-clockwise positive), ring, round caps and both triangle windings are correct.
3. Perf: CPU side unchanged (10k sprites 74 µs release, see 1A-20a). GPU pixel cost is not measured yet (no GPU timestamps until Phase 2); the pixel shader is one distance function per pixel plus one texture sample for sprites.
4. Golden files updated: none (the golden infrastructure is 1A-41; the 1A-20 golden-image acceptance item stays open until then).
5. Open issues / proposals:
   - The plan text says "AA coverage with fwidth"; the shader uses no derivatives because every distance is already an exact pixel distance (gradient length 1). This is more accurate on diagonals (fwidth's L1 norm widens them by up to 1.41) and removes a source of WARP vs WebGPU differences. The WGSL twin (1B-42) must use the same formula.
   - Shapes thinner than 1 px are point-sampled (fainter than their area). If thin lines matter (physics debug draw, 1B-11), a minimum-width rule (draw at 1 px, scale alpha by width) is a small change.

## 2026-11-21 — 1A-20c draw2d: cameras (1A-20 complete)

1. What changed:
   - `src/draw2d/draw2d.h`: `bmf_draw2d_view` (physical size, DPI scale); `bmf_draw2d_begin_frame(frame, view)` (was `(frame)`); `bmf_camera_space`, `bmf_camera` (space, position, pixels_per_unit, rotation), `bmf_camera_world_default`, `bmf_camera_screen_default`, `bmf_camera_world_to_screen`, `bmf_camera_screen_to_world`, `bmf_draw_camera_push/pop`, `BMF_DRAW_CAMERA_STACK_DEPTH` (8), `BMF_DRAW_WORLD_PIXELS_PER_METER` (64); coordinate contract rewritten for camera space.
   - `src/draw2d/draw2d.c`: per-layer camera stacks and current transforms (reset to the default world camera every frame); every submit maps points, lengths and angles to target pixels.
   - `tests/test_draw2d.c`: 4 new tests (camera math, submit mapping with push/pop at DPI 2, expected crash on an empty pop, WARP camera pixels); the 1A-20a/b tests now push the identity screen camera on every layer. `tests/tests.c`.
   - `src/draw2d/README.md`, `PLAN.md` (tracker: 1A-20c and 1A-20 done; acceptance; the golden-image item moved to 1A-41; note).
2. Test results: `build test` 113/113 passed (4 new), host check ok. Sensitivity: with the world y flip removed, `draw2d.camera_math`, `draw2d.camera_submit` and `draw2d.d3d11_camera_pixels` fail (2095 bad channels). The empty-pop crash line names the rule (`bmf_draw_camera_pop: the layer's camera stack is empty`). On WARP: world y-up placement, a rotated world camera, DPI 2 (0.25 m = 32 physical px) are exact, and a world-space sprite shows its texture upright (four corner texels).
3. Perf (submit hot path, release -O2 LTO, null backend, best of 200, 10 000 instances, scratchpad harness): 8 layers x 4 textures 74 µs before, 87-94 µs after (submit 21 -> 34 µs: the per-layer transform); one layer one texture 53 -> 57-60 µs; circles 65 -> 72-77 µs. Target < 500 µs. Debug -O0 bench note 800 -> 1700 µs (the m3x2 helpers are not inlined at -O0).
4. Golden files updated: none.
5. Open issues / proposals:
   - Plan change (owner, please confirm): the 1A-20 acceptance item "WARP golden images of a shape test sheet" moved to 1A-41. 1A-41 depends on M4, which depends on M3 and so on 1A-20: keeping it in 1A-20 would block 1A-21/1A-22/1A-23 until after M4. Until then the per-pixel CPU-reference test and the exact-pixel tests cover draw2d.
   - Submits are placed for begin_frame's view. A second flush to a target of another size (render-to-texture) needs its own view; when a user needs that, `flush` could take the view and submits could be placed per flush (one transform per layer per flush).
   - D-19 says the default camera maps world space "centered"; implemented as world origin at the view center. UI code must push a SCREEN camera on its layer (every layer defaults to WORLD).

## 2026-11-21 — 1A-21 stroke font

1. What changed:
   - `src/draw2d/font_stroke.c` (new): glyph table for ASCII 32..126 plus a replacement box, authored as polyline strings on a 64-unit em grid (baseline 48, caps 44, x-height 32, descender -12, tabular digits); parsed once into a segment table (853 segments); `bmf_text_measure` and `bmf_draw_text` (UTF-8, `\n` lines, left/center/right per line, stroke width parameter with a 0.08 x size default, one GLYPH capsule instance per segment, upright in WORLD and SCREEN cameras).
   - `src/draw2d/draw2d.h`: `bmf_text_align`, `BMF_TEXT_DEFAULT_STROKE`, `BMF_TEXT_MAX_CONTAINED_STROKE`, the two text functions with contract comments; includes `base_string.h`.
   - `src/bmf.c`: includes `draw2d/font_stroke.c`.
   - `tests/test_draw2d_text.c` (new, 5 tests), `tests/tests.c`.
   - `src/draw2d/README.md`, `PLAN.md` (tracker, acceptance, note, the character-sheet golden moved to 1A-41).
2. Test results: `build test` 118/118 passed (5 new), host check ok. Sensitivity: removing the WORLD down-axis flip fails `draw2d.text_submit` (35 instances differ); centering by a quarter instead of half the width fails `draw2d.text_submit` and `draw2d.d3d11_text_sheet` (136 stray pixels outside the measured boxes); letting `\r` take space in measure only fails `draw2d.text_measure` and `draw2d.text_submit`. The WARP sheet matches the CPU reference within 1 level once the reference models WARP's blend (shader output rounded to 8 bits before blending, result rounded after); blending in float differs by up to 3 levels where four faint capsule ends overlap. The sheet image was viewed at sizes 12, 20 and 32: every glyph renders and reads correctly.
3. Perf: new hot path (text submit). Release -O2 LTO, null backend, best of 200, scratchpad harness: 1000 characters centered on 10 lines = 9 050 instances, submit + sort + upload + batch 55-57 µs (submit 22-23 µs). Existing scenarios unchanged (10k sprites 8 layers x 4 textures 84-101 µs, one layer 56-58 µs, circles 69-72 µs). Debug -O0 note: about 1.2 ms. `_empty` release exe still 53 760 bytes.
4. Golden files updated: none.
5. Open issues / proposals:
   - Plan change (owner, please confirm): like 1A-20, the "golden image of the character sheet" acceptance item moved to 1A-41 (golden infrastructure needs M4, which needs M3). `draw2d.d3d11_text_sheet` compares every pixel with a CPU reference meanwhile.
   - Glyph review used the test's WARP image, since `shot` arrives with 1A-32.
   - Text is ASCII only, without kerning, wrapping or vertical alignment; strokes under about 1 target pixel get faint (size 12 at the default stroke is the practical minimum).

## 2026-11-21 — 1A-22 input

1. What changed:
   - `src/input/input.h` (new): `bmf_action_type`, binding values (keys, `BMF_MOUSE_*`, `BMF_PAD_*`, `BMF_KEYS_WASD/ARROWS`, `BMF_PAD_LSTICK/RSTICK/DPAD`, `BMF_AXIS_*` directions), `bmf_action`, `bmf_pointer`, `bmf_input` (224 bytes, no implicit padding), bit helpers, engine interface (init with validation, view, events, gamepads, per-tick sampling), game interface (pointer camera, action lookup, rebinding), injection calls for the protocol; contract comments throughout.
   - `src/input/input.c` (new): validation with one-line messages, bindings, device state, counted presses with per-tick edges, axis normalization, pointer slots (mouse, touch, injected), text queue.
   - `src/input/README.md` (new).
   - `src/platform/platform.h`, `src/platform/win32/win32_window.c`, `tests/test_platform_window.c`: `bmf_mouse_button` values renamed `BMF_MOUSE_LEFT...` to `BMF_MOUSE_BUTTON_LEFT...` (the short names are now the bindings).
   - `src/bmf.c`: includes the input module after draw2d.
   - `tests/test_input.c` (new, 8 tests), `tests/tests.c`.
   - `PLAN.md` (tracker, acceptance, note).
2. Test results: `build test` 126/126 passed (8 new), host check ok. Sensitivity (each restored afterwards): showing no release between a release and a re-press while held fails `input.short_presses`; dropping the press latch fails `input.short_presses`, `input.pointers` and `input.injection`; clamping axes per component instead of by length fails `input.axis_normalization`; ignoring the DPI scale fails `input.pointers`; counting auto-repeat fails `input.edges_frames`.
3. Perf: no hot path touched (a handful of events per frame, up to 4 samples, each O(actions x bindings)); not measured. `_empty` release exe still 53 760 bytes.
4. Golden files updated: none.
5. Open issues / proposals:
   - SPEC §10 shows `{ "aim", BMF_ACTION_POINTER }`, which fails under the game build flags (`-Wextra -Werror`: missing field initializer). Tables write `{ "aim", BMF_ACTION_POINTER, { 0 } }`. Proposal: correct the SPEC example (wording only; no decision changes).
   - Not in Phase 1 input: per-player gamepad assignment, 1D trigger axes, mouse wheel and raw delta in `bmf_input`, a "press the key to bind" capture, binding names for settings files. Each is a small addition when a game needs it.
   - Hot reload with a changed action table must re-run `bmf_input_init` (1A-23), which resets rebinding.

## 2026-11-22 — 1A-23 engine core and game loop

1. What changed:
   - `src/core/core.h`, `src/core/core.c` (new): `bmf_game_desc`, `bmf_ctx`, `bmf_field`, `BMF_API_VERSION`, `bmf_sfx_play`; desc validation (`bmf_core_check_game`), command line (`bmf_core_parse_args`), start (memory, zeroed 64-byte aligned state, action table copy, init), integer fixed-step clock with the 4-tick cap and drop counting, per-tick input sampling, sfx event queue (audio stub), game swap for hot reload (kept/reset/rejected), display (window, D3D11 / WARP offscreen / null), frame loop with frame-latency pacing, the run with start/quit/error JSON lines, game DLL copy/load/watch.
   - `src/core/README.md` (new).
   - `src/platform/win32/win32_main.c`: now only flags, game resolution (DLL or static) and `bmf_core_run`; the 1A-12 event-printing test mode is removed.
   - `src/bmf.c`: every header first, then the implementation; the game DLL build compiles only headers plus `base_builtins.c`. Includes `core/core.h` and `core/core.c`.
   - `build.c`: debug exe built in two steps (object, COFF scan of external `bmf_*` functions into `runtime.def`, link with `/def` and `/implib:game.lib`); the game DLL links `game.lib`; the exe is built before the DLL.
   - `src/input/input.h`, `input.c`: `bmf_input_check_actions` (the init rules without touching input state); `bmf_input_init` calls it. `src/input/README.md` updated.
   - `src/platform/README.md`: entry point and modal-loop decision.
   - `games/_empty/game.c`: now a minimal valid game. `games/_loop/game.c` (new): moving, bouncing circle with interpolation, one action, field table; the hot-reload test game.
   - `tests/test_core.c` (new, 9 tests), `tests/tests.c`.
   - `PLAN.md`: tracker, acceptance, note.
2. Test results: `build test` 134/135 passed, host check ok. Failing: `gpu.d3d11_surface_present` ("a shown window presents its frames", 0/10). The Windows session was locked during the run (`LogonUI` running, 05:18–05:30): D3D11 then reports every present as occluded. Neither the test nor the GPU code changed in this task. Please re-run `build test gpu.d3d11_surface` in an unlocked session; it passed in 1A-22. New tests: `core.check_game`, `core.parse_args`, `core.start_init`, `core.fixed_step`, `core.tick_input_events`, `core.swap`, `core.frame_null`, `core.frame_d3d11`, `core.sfx_in_draw` (expected crash), all pass. Planted bugs, each caught and then restored: no spiral cap (fixed_step), float accumulator (fixed_step), swap always keeps (swap), state not zeroed (start_init), rebinding reset on every reload (swap), input reused across ticks (tick_input_events).
   Acceptance (`games/_loop`, debug): headless WARP and windowed D3D11 both run. Color edit + `build win64 debug games/_loop` (DLL only, about 150 ms) gives `{"event":"reload","state":"kept","tick":146,"ms":266}` 362 ms after the build returned (windowed; headless: 358 ms). Adding a field and bumping `state_layout_hash` gives `{"event":"reload","state":"reset","tick":0,...}` 322 ms after the build. Windowed pacing: tick 146 about 2.4 s after start at 60 Hz. Error paths checked by hand: unknown flag, missing value, `--tick-rate 500`, `--control`, `--replay`, missing game.dll, invalid game (tick_rate 7): one `{"event":"error",...}` line each, exit 1. Release `_loop` and `_empty` run headless (static link).
3. Perf: no existing hot path touched. New loop overhead not measured separately; headless debug `_loop` on WARP runs about 7 400 tick+frame iterations per second. Release `_empty` exe 53 760 to 156 160 bytes (the loop now reaches the GPU, draw2d, font and input code); debug `game.dll` for `_loop` 10 752 bytes (it no longer carries an engine copy).
4. Golden files updated: none.
5. Open issues / proposals:
   - The debug game DLL now imports the engine from the exe (exports from a COFF scan, `game.lib`). This implements D-13/SPEC §8.5 rather than changing them, but it is a build-model detail the owner may want written into SPEC §4 (proposal, wording only).
   - SPEC §11.1 `--scale N` is not defined. Implemented as real-time speed of the windowed loop (0.01..100). If it was meant as window or render scale, say so and 1A-32 changes it.
   - `bmf_ctx` is a struct with public read-only fields and `cx->view_size` must not be read in tick (documented, not enforced). 1A-24 decides whether `bmf.h` exposes it as is.
   - Hot reload keeps the memory budget and a 256 MiB state reserve of the run; a bigger state is rejected with a message (restart needed).
   - The window drag/resize modal loop stalls the game (decided: acceptable for Phase 1a). Rendering from `WM_SIZE`/a timer during the modal loop would be a later task if wanted.
   - The DLL path of hot reload has no automated test (needs real DLL builds); a scripted check could join the protocol tests in 1A-31.

## 2026-11-22 — 1A-24 `bmf.h` public header v0

1. What changed:
   - `src/bmf.h` (new, 1 417 lines): the whole public API, declarations moved out of the module headers: types, asserts, memory, math, SIMD, hash, RNG, sort, strings and formatting, `bmf_key`, drawing (cameras, shapes, text), input (actions, bindings, `bmf_input`, run-time action calls), the game model (`BMF_API_VERSION 0`, game limits, `bmf_field`, `bmf_ctx`, `bmf_game_desc`, `bmf_game`, `bmf_sfx_play`). A header block states the conventions (contracts, "allowed in tick", threads, errors). Group comments added where functions had none (vector, rect, aabb, color, SIMD load/store groups, scratch begin/end, hasher).
   - Removed `src/base/base_types.h`, `base_math.h`, `base_simd.h`, `base_hash.h`, `base_rng.h`, `base_sort.h` (entirely public; content now only in `bmf.h`).
   - `src/base/base_memory.h`, `base_string.h`, `src/platform/platform.h`, `src/gpu/gpu.h`, `src/draw2d/draw2d.h`, `src/input/input.h`, `src/core/core.h`: only the engine side remains; each includes `bmf.h`. `bmf_draw_sprite` stays internal.
   - `src/bmf.c`: `bmf.h` first; the game DLL compiles only `bmf.h` and `base_builtins.c`.
   - `src/base/*.c`, `src/platform/win32/win32_api.h`, `win32_core.c`, `tests/test_vtable_slots.c`, `build.c`: include `bmf.h`; comments updated.
   - `build.c`: new host check `api` in `build test`: every file-scope function in `bmf.h` needs a contract comment above it or its group; every `games/*/game.c` must compile (`-fsyntax-only`, debug flags) with only a copy of `bmf.h` on the include path. `host_check_line` takes the check name.
   - `games/_empty/game.c`, `games/_loop/game.c`: `#include "bmf.h"`.
   - READMEs: `src/base`, `src/draw2d`, `src/input`, `src/core`, `src/platform`, `tools/test`. Test file header comments.
   - `PLAN.md`: tracker (1A-24 and M3 done), acceptance, note.
2. Test results: `build test` 135/135 passed (`gpu.d3d11_surface_present` passes again in an unlocked session), host checks `api` ok (239 functions; games `_empty`, `_loop`) and `vtable_slots` ok. `build win64 debug|release games/_loop` and `games/_empty` build. Hot reload re-run on the new build: color edit `kept` 318 ms after the build returned, layout change `reset` 333 ms. Planted failures, each caught and restored: `_loop` calling `bmf_draw2d_get_stats` (debug DLL build fails with "use of undeclared identifier"; host check `api` reports `game_needs_more_than_bmf_h`), the comment above `bmf_rot_identity` removed (`no_contract_comment` at its line).
3. Perf: no hot path touched; declarations moved only. Release `_empty` exe unchanged at 156 160 bytes, debug `_loop` `game.dll` 10 752 bytes.
4. Golden files updated: none.
5. Open issues / proposals:
   - `bmf_draw_sprite` is not public: it takes a `bmf_gpu_texture` and games have no way to make one. It becomes public with the asset/texture handle of 1B-32/1B-33.
   - Public surface kept small on purpose (adding is not a breaking change, removing is): the JSON writer, UTF-16 conversion, key names, `bmf_arena_init` and the draw2d/input engine calls stay internal. Say so if games should get any of them now.
   - The game limits keep their engine names (`BMF_CORE_MAX_STATE_SIZE`, `BMF_CORE_MIN_TICK_RATE`, ...). SPEC §16 asks for `BMF_<NAME>` constants, which these satisfy, but shorter names (`BMF_MAX_STATE_SIZE`) would be a breaking rename later; decide before the API freeze.
   - The contract-comment check is a line heuristic (a comment above the function or its group); `build api` (1A-43) replaces it with the real parser. `bmf.h` is about 81 KB including inline bodies; API.md (signatures and contracts only) should stay under the 30k-token target.

## 2026-11-22 — 1A-30 reflection

1. What changed:
   - `src/debug/reflect.h`, `src/debug/reflect.c` (new): field types (`bmf_field_type_size` moved from core, `_align`, `_name`), `bmf_reflect_check_fields` (the field-table rules moved from `bmf_core_check_game`, plus the reserved name `tick`), `bmf_fields_hash`, and reflection over a state block: path resolution (`name`, `name[i]`, `name[*]`, built-in read-only `tick`), live counts, `get` (JSON values, shortest floats), `set` (one element, all values checked before writing, NaN/Inf refused, count fields bounded by the arrays they count, odd RNG inc), `dump` with a prefix, the NaN/Inf scan, "did you mean" suggestions (prefix, then edit distance <= 1 + len/3), closed status codes.
   - `src/debug/README.md` (new).
   - `src/bmf.h`: `BMF_T_RNG = 11` (a `bmf_rng` in the state), `BMF_T_COUNT = 12`; `bmf_field_type_size` comment.
   - `src/core/core.c`, `core.h`: field validation through `bmf_reflect_check_fields`; debug builds check `state_layout_hash == bmf_fields_hash`; new `bmf_core_reflect()`. `src/core/README.md` updated.
   - `src/bmf.c`: includes `debug/reflect.h` and `debug/reflect.c`.
   - `games/_loop/game.c`: declares its real layout hash `0x8f33ca16b24c85fc`; comment on the hot-reload layout flow.
   - `tests/test_reflect.c` (new, 9 tests), `tests/tests.c`; `tests/test_core.c`: fixtures declare the computed hash, the unknown-type case uses `BMF_T_COUNT` (12; 11 is now RNG), the reset case changes the field table instead of only the hash, new cases for the reserved name and a hash mismatch.
   - `PLAN.md`: tracker, acceptance, note.
2. Test results: `build test` 144/144 passed (9 new `reflect.*`), host checks `api` (239 functions, games `_empty`, `_loop`) and `vtable_slots` ok. Debug and release builds of `_loop` and `_empty` succeed; release `_empty` runs. Planted bugs, each caught and restored: live count not clamped (arrays), index bounded by capacity instead of live count (arrays, set), hash ignoring offsets (fields_hash), NaN scan over live elements only (nonfinite), set accepting NaN (set), count field not bounded (set), set writing before every value is checked (set), no prefix suggestion (suggest). Hot reload on `games/_loop`: color edit `kept` 334 ms after the build; field added to struct and table: `rejected` with `set it to 0xb05310747d854939` (292 ms); hash updated: `reset` 332 ms.
3. Perf: no hot path. Reflection runs at protocol rate. Release `_empty` exe unchanged at 156 160 bytes (unused reflection is dropped by LTO); release `_loop` 168 960 bytes.
4. Golden files updated: none. (New pinned constant in `reflect.fields_hash`: the layout hash of the test table, 0x32c35914c1f6e7cb.)
5. Open issues / proposals:
   - SPEC §8.4 / plan "built-in path `rng`": the engine owns no RNG in the state, so I added the field type `BMF_T_RNG` (a game reflects its `bmf_rng` as `[state, inc]`). Additive change to `bmf.h` (`BMF_T_COUNT` 11 to 12), API version kept at 0. If the owner meant an engine-owned RNG (e.g. one the engine keeps in a reserved part of the state and seeds from `--seed`), that is a design change to propose separately.
   - The declared `state_layout_hash` is now enforced in debug builds: every game must declare the exact `bmf_fields_hash` value (the error tells it). Games with no fields declare 0.
   - `set` writes the state between ticks; replays (1A-33) must record protocol writes or `set` breaks replay determinism. To be decided in 1A-31/1A-33.

## 2026-11-22 — 1A-31 control protocol

1. What changed:
   - `src/debug/protocol.h`, `src/debug/protocol.c` (new): stdin reader thread and SPSC line queue (64 x 4 KiB, futex waits), tokenizer, dispatch table (one row per command: name, argument range, handler, usage, owning task), commands `hello step run pause press axis pointer key get set dump watch unwatch reload quit`, `not_implemented` rows for `shot record replay snap hash profile mem log phys`, input holds released by an after-tick hook, watch events, closed error-code set, "did you mean" for commands, `BMF_AGENT`/`BMF_PROTOCOL_ENABLED`.
   - `src/core/core.c`, `core.h`: `--control` runs the protocol (paused at start; `run` ticks in real time, also headless; headless and paused, the frame blocks for the next request); after-tick hook; `bmf_core_request_quit`/`_quit_requested`; `bmf_core_dll_reload` (forced reload, the DLL poll now shares `core_dll_reload_now`); release builds without `BMF_AGENT` answer `--control` with `not_supported`. README updated.
   - `src/platform/platform.h`, `win32/win32_core.c`: `bmf_platform_stdin_read`. README updated.
   - `src/base/base_string.h/.c`: `bmf_str_edit_distance`; `src/debug/reflect.c` uses it instead of its own copy. README updated.
   - `src/bmf.c`: includes the protocol.
   - `tools/test/test_main.c`: `--game-child GAME FLAGS...`. README updated.
   - `tests/test_protocol.c` (new: `protocol.commands`, `protocol.large_response`, `protocol.process`), `tests/tests.c`.
   - `src/debug/README.md`, `PLAN.md`.
2. Test results: `build test` 147/147 passed, host checks `api` and `vtable_slots` ok. Planted bugs, each caught and restored: holds never end (commands, process), watch reports unchanged values (commands, process), starts running (commands), last line without newline lost at EOF (process), long lines truncated and executed (process), quit keeps reading (process), response before the step's events (commands, process). By hand on `games/_loop` debug: headless `hello`, `step 60`, `get`, `watch`, `press reverse` (reversals 1), `reload` (`kept`, event line before the response), `dump`, `quit` (exit 0, 1 frame); windowed `step 30`, `run`, 1 s, `pause` (tick 89: real time), `quit`. Release `_loop` with `--control`: `not_supported`, exit 1.
3. Perf: no hot path changed. Every tick now calls `bmf_protocol_after_tick` in debug and agent builds (returns at once when the protocol is inactive). Release builds without `BMF_AGENT` do not compile the call.
4. Golden files updated: none.
5. Open issues / proposals:
   - SPEC §11.2 does not define the responses of `run`, `pause`, `set`, `watch`, `unwatch`, `reload`, `press`, `axis`, `pointer`, `key`, `quit`; the chosen shapes are in the PLAN note and `protocol.h`. Proposal: copy them into SPEC §11.2.
   - Protocol writes into the state (`set`) and injected input are not recorded yet; `record`/`replay` (1A-33) must include them or a replay of a protocol session diverges.
   - The stdin reader thread is never joined (it blocks in `ReadFile` until the process exits); this is the one exception to "join every started thread".

## 2026-11-22 — 1A-32 headless mode and screenshots

1. What changed:
   - `src/base/base_png.h`, `base_png_write.c`, `base_png_read_stored.c` (new): stored-deflate PNG encoder (exact size known up front) and a decoder for stored-deflate PNGs (RGBA/RGB, row filters 0..4, every checksum verified), `bmf_png_info`.
   - `src/debug/shot.h`, `shot.c` (new): `bmf_shot_save` and `bmf_image_diff`.
   - `src/core/core.c`, `core.h`: `--size WxH`; `bmf_core_capture` (render the current state into an offscreen target and read it back, outside the engine frame); `bmf_core_memory`, `bmf_core_display_is_open`; the protocol poll now runs at the start of the frame, outside the GPU frame.
   - `src/debug/protocol.c`, `protocol.h`: `shot PATH.png [W H]`; new error code `io_failed`.
   - `src/bmf.c`: includes the new files.
   - `tests/test_png.c` (new: `png.roundtrip`, `png.reference`, `png.errors`), `tests/test_shot.c` (new: `shot.diff`, `shot.size_flag`, `shot.capture`, `shot.no_gpu`), `tests/test_protocol.c` (the test game draws a circle; shot error cases), `tests/tests.c`.
   - READMEs: `src/base`, `src/core`, `src/debug`. `PLAN.md`.
2. Test results: `build test` 154/154 passed, host checks ok. External decoders: `_loop` shots (640x360, 200x100, 1280x720) open in Windows GDI+ (System.Drawing: 32bppArgb, circle pixel 61,165,244) and decode with Python zlib with every chunk CRC valid. The 1280x720 shot shows the circle and the "bmf _loop" text. A shot from a windowed (hardware) run differs from the headless WARP one in 1 pixel by 1 level. Planted bugs, each caught and restored: Adler-32 missing the filter byte (png.roundtrip, shot.*), BFINAL on every block (png.roundtrip, shot.capture), Paeth predictor wrong (png.reference), average filter rounding (png.reference), Adler-32 not checked (png.errors), diff tolerance off by one (shot.diff), view not restored after a capture (crash in a later check), `--size` ignored (shot.capture), shot memory not returned (shot.capture).
3. Perf: no existing hot path changed. New: about 29 ms per 1280x720 shot (debug build, WARP: render, readback, encode, atomic write of 3.7 MB), measured over 20 shots.
4. Golden files updated: none. (New pinned constant in `png.roundtrip`: the 94-byte encoding of a 3x2 test image hashes to 0x4a6286d8f9e3dfdf.)
5. Open issues / proposals:
   - SPEC §11.1 does not list `--size WxH` yet (only PLAN 1A-32 does); proposal: add it to the run-mode flags.
   - Stored-deflate PNGs are as large as the raw pixels (3.7 MB per 1280x720 shot). Fine for goldens and agents; real compression comes with the inflate/deflate work of 1B-30 if wanted.
   - Shots borrow the permanent arena; the largest shot is limited by its free space (64 MiB default: about 2900 x 2900).

## 2026-11-22 — 1A-33 replay

1. What changed:
   - `src/debug/replay.h`, `replay.c` (new): `.bmfr` format (176-byte header, RLE start state, record stream: XOR-delta+RLE inputs, unchanged-input marker, state writes; checkpoints with state hash and per-field hashes), RLE codec, `bmf_replay_input_offset`, the always-on session recorder, `record start/stop`, `bmf_replay_write_session` (for crash dumps, 1A-35), the player (`--replay`, `--replay --verify`, protocol `replay`) with verification and the mismatch report (fields that differ, their replayed values and their values in the snapshot of the last matching checkpoint).
   - `src/core/core.c`, `core.h`: replay input / recording / after-tick hooks in every tick; session recording from `bmf_core_start`, restarted by a game swap; `bmf_core_state_hash`, `bmf_core_load_state`, `bmf_core_build_id` (with the game DLL's `bmf_game_build_id`); `--replay` modes; README updated.
   - `src/debug/protocol.c`, `protocol.h`: `record start PATH`, `record stop`, `replay PATH`; `set` is reported to the recorders; `bmf_protocol_write_event`; error codes `record_failed`, `replay_failed`.
   - `src/debug/reflect.c`, `reflect.h`: `bmf_reflect_target_bytes`.
   - `build.c`: `BMF_BUILD_ID` in every generated root (location-independent source hash); the debug game DLL exports `bmf_game_build_id()`; `starts_with` moved up.
   - `src/bmf.c`: includes the replay module.
   - `tests/test_replay.c` (new: `replay.rle`, `.roundtrip`, `.mutated`, `.session`, `.errors`), `tests/tests.c`, `tests/test_protocol.c` (record/replay no longer `not_implemented`).
   - `src/debug/README.md`, `PLAN.md`.
2. Test results: `build test` 159/159 passed, host checks ok. Acceptance as in the PLAN note. `games/_loop` debug: `record start`, `press`, `set`, 3600 ticks, `record stop` (6781 bytes, 61 checkpoints); `--replay --verify` exit 0; `--replay --headless` plays and quits at tick 3620. Planted bugs, each caught and restored: raw input instead of XOR delta, state records ignored, verification never failing, field diff listing every field, no snapshot at matching checkpoints (needed a second mutation case: the first one's value at the last match equalled the start value), no start checkpoint, RLE runs one byte short, state records applied one tick early (found as a real bug first, then fixed), protocol `set` not recorded. The roundtrip test found that real bug: state records were applied right after the previous tick instead of just before the next input.
3. Perf: every tick in debug and agent builds now records its input. `_loop` debug, no GPU, 3 M ticks: 819 ms without the recorder, 3680 ms with a first version (byte-wise XOR), 1517 ms after XOR in u64 words: 0.23 us/tick of recording. Release builds without `BMF_AGENT` are unchanged (not compiled).
4. Golden files updated: none.
5. Open issues / proposals:
   - SPEC §11.4 describes the `.bmfr` as header, inputs and `(tick, hash)` checkpoints. The implementation adds the start state, state-write records and per-field hashes per checkpoint (reasons in the PLAN note); proposal: update SPEC §11.4 to this format (wording only, no decision change).
   - PLAN asks for "a ring of the full session"; implemented as a full-session recording in 256 MiB of reserved space (about 50 days of idle 60 Hz input) that breaks instead of wrapping. A real ring would need periodic state keyframes; say if that is wanted.
   - The first diverging tick is reported at checkpoint precision (60 ticks). Exact ticks would need per-tick hashes (8 bytes per tick) or a bisecting re-run; not done.
   - `--replay --verify` prints only the verdict line (no start line).

## 2026-11-22 — 1A-34 snapshots and hashing

1. What changed:
   - `src/debug/snap.h`, `snap.c` (new): `bmf_snap_hash` (NaN/Inf scan, then `bmf_core_state_hash`), `bmf_snap_save`, `bmf_snap_load`, `bmf_snap_clear`; 16 named slots, each reserving address space for the largest state and committing the state size.
   - `src/debug/protocol.c`, `protocol.h`: `hash` and `snap save|load NAME` implemented; error codes `unknown_snap`, `too_many_snaps`, `nonfinite_state`.
   - `src/core/core.c`, `core.h`: the debug state hash pass asserts on NaN/Inf with the path (D-37 rule 11); `bmf_core_start` clears the snapshot slots; README updated.
   - `src/debug/replay.c`, `replay.h`: `bmf_replay_on_state_replaced(reason, broken)` replaces `bmf_replay_on_game_swap`; protocol `replay` now restarts the session recording instead of recording a state write (the tick jump made the session file unreplayable).
   - `src/bmf.c`: includes the snap module.
   - `tests/test_snap.c` (new: `snap.roundtrip`, `.slots`, `.nonfinite`, `.recordings`), `tests/tests.c`, `tests/test_protocol.c` (`hash`/`snap` error responses instead of `not_implemented`, command list, `--game-child snap`, `test_spawn_game`).
   - `src/debug/README.md`, `PLAN.md`.
2. Test results: `build test` 163/163 passed, host checks ok. Acceptance as in the PLAN note. Planted bugs, each caught and restored: load keeps the current tick, save copies nothing, `hash` without the NaN scan (the in-process hash then hits the debug assert and the runner dies), no layout check on load, one slot short, load without restarting recordings, slots not cleared by `bmf_core_start`, no debug NaN assert, session not restarted on state replacement, protocol `replay` recording a state write (the 1A-33 behavior).
3. Perf: the debug checkpoint hash (every 60 ticks) now scans the reflected floats. `_loop` debug, no GPU, 3 M ticks: 1368..1430 ms (3 runs) against 1517 ms measured for 1A-33: no measurable change. Release builds without `BMF_AGENT` unchanged.
4. Golden files updated: none.
5. Open issues / proposals:
   - The acceptance's "NaN written via `set`" conflicts with `set` refusing NaN (1A-30, D-37 rule 11); the test makes the game produce the NaN from values written by `set`. No change proposed.
   - In debug builds a NaN in the state now stops the game at the next replay checkpoint (assert, then a crash dump from 1A-35 on), as D-37 rule 11 says. An agent stepping a buggy game sees a crash line on stderr rather than a response.
   - An explicit recording cannot span a `snap load` or `replay` (it breaks, like across a hot reload). Supporting it would need a "tick set" record in the `.bmfr` stream; not done.

## 2026-11-22 — 1A-35 crash handling

1. What changed:
   - `src/platform/win32/win32_crash.c` (new): `bmf_platform_fatal` (moved from `win32_core.c`), vectored exception handler for faults in our own modules, first-crash-wins guard, crash line with code/address and the hook's keys, 64 KiB stack guarantee, exit with the exception code.
   - `src/platform/win32/win32_core.c`, `win32_api.h`, `platform.h`: `bmf_platform_set_crash_hook`, `bmf_platform_utc_ns`, `bmf_platform_dir_create`, `bmf_platform_file_write_atomic_parts` (the single-buffer write now calls it); library load/unload register module ranges; stack guarantee on platform threads; `GetSystemTimeAsFileTime`.
   - `src/debug/crash.h`, `crash.c` (new): the crash hook writing `<exe dir>/crash/<UTC>-<game>.bmfr` and `.state`, and the `tick`/`phase`/`replay`/`state`/`dump_error` keys.
   - `src/debug/replay.c`, `replay.h`: input record count per recorder, end tick from it; `bmf_replay_write_crash` (no final checkpoint); the session recorder keeps a copy of the state at its last checkpoint (`bmf_replay_session_last_state`); the writer writes from parts (the assembled-file arena is gone).
   - `src/core/core.c`, `core.h`: `bmf_core_running`, `bmf_core_phase_name`; `bmf_core_start` registers the crash hook.
   - `src/bmf.c`: includes `win32_crash.c` and the crash module.
   - `tests/test_crash.c` (new: `crash.null_write`, `.assert`, `.divide_by_zero`, `.panic`, `.stack_overflow`), `tests/tests.c`, `tests/test_protocol.c` (`--game-child crash`), `tests/test_snap.c` (deletes its dump), `tools/test/test_main.c` (expected-crash children: their dumps are deleted).
   - READMEs (platform, debug, core, tools/test), `PLAN.md`.
2. Test results: `build test` 168/168 passed, host checks ok, no files left in the crash folder. Acceptance as in the PLAN note. Planted bugs, each caught and restored: inputs counted only when they change, end tick from the core tick, a final checkpoint in the crash dump, no state copy at checkpoints, `.state` from the crashing state, crash hook never registered, own-module check inverted, no re-entry guard (second line after an assert), no stack guarantee (stack overflow unreported), a 48-byte number buffer (truncated address: a real bug found by reading the first crash line, then pinned by a test).
3. Perf: the session recorder now copies the state block at each checkpoint (every 60 ticks). `_loop` debug, no GPU, 3 M ticks: 1367..1499 ms (3 runs) against 1368..1430 ms before: no measurable change. Release builds without `BMF_AGENT` unchanged (no recorder).
4. Golden files updated: none.
5. Open issues / proposals:
   - SPEC §11.4 / PLAN say `out/crash/<time>.bmfr` and `SetUnhandledExceptionFilter`; the implementation uses `<exe dir>/crash/` and a vectored handler (reasons in the PLAN note). Proposal: update the SPEC wording; no D-xx change (the vectored handler is what keeps D-09's flags as they are).
   - A crash in the debug game DLL is covered by the module table (the DLL is loaded through `bmf_platform_library_load`) but not tested yet: the test games link statically into the test runner. `games/hello` (1A-40) can add a DLL crash test.
   - Plain release builds print the crash line without dump files.

## 2026-11-22 — 1A-36 profiler, memory report and logging

1. What changed:
   - `src/bmf.h`: section "Profiling and logging": `bmf_zone` (engine zones tick, draw, draw2d_flush, gpu_end_frame, debug_hooks; game zones 32..63), `bmf_zone_begin/end` (static inline, nothing without tools), `bmf_profile_zone_begin/end`, `bmf_log_level`, `bmf_log` (static inline varargs), `bmf_log_va`, `bmf_log_count`; `BMF_AGENT` and `BMF_TOOLS_ENABLED` moved here from protocol.h; `bmf_game_desc.zone_names`/`zone_name_count`.
   - `src/debug/profile.h`, `profile.c` (new): zone stack and nesting errors, per-zone call rings, frame ring, calibrated report, `mem` report.
   - `src/debug/log.c` (new): log ring, counts, drain, stderr echo.
   - `src/debug/protocol.c`, `protocol.h`: `profile N`, `mem`, `log [LEVEL]` implemented.
   - `src/debug/replay.c`, `replay.h`, `snap.c`, `snap.h`: `bmf_replay_arenas`, `bmf_snap_arenas` (named arenas for `mem`).
   - `src/core/core.c`: engine zones, frame times, profiler start and log clear in `bmf_core_start`, log echo in `--control` runs, `zone_names` validation.
   - `src/platform/platform.h`, `win32_core.c`: `bmf_platform_is_main_thread`.
   - `src/bmf.c`: includes the profile and log modules.
   - `tests/test_profile.c` (new: `profile.busy_loop`, `.report`, `log.ring`, `log.echo`), `tests/test_crash.c` (`crash.zone_order`, `crash.zone_left_open`), `tests/test_protocol.c` (error responses instead of `not_implemented`, command list, `--game-child profile`), `tests/tests.c`.
   - READMEs (debug, core, tools/test), `PLAN.md`.
2. Test results: `build test` 174/174 passed, host checks ok (api: 246 functions). Acceptance as in the PLAN note. The first version of the two-cost check flaked (1 in 12, then 4 in 20 with tighter bounds: a preempted tick lands in the upper percentiles); only p50 keeps a two-sided 5% bound now, the others lower bounds; 25 runs in a row passed. Planted bugs, each caught and restored: fixed 3 GHz instead of calibration, p50 = highest sample, p99 = median, mean not divided by calls, no nesting check, `profile N` without a new window (caught after adding ticks before the window), drain ignoring the level, full ring without dropping, no echo in `--control` runs, log not cleared at start, `mem` high water = used (caught after giving the permanent arena a high water above its use), no tick zone.
3. Perf: three zone pairs per tick in debug and agent builds. `_loop` debug, no GPU, 3 M ticks: 1568..1716 ms vs 1367..1499 ms before (about 0.06 us per tick, 10 ns per pair at -O0). `profile 1000` on `_loop`: tick p50 0.027 us, debug_hooks p50 0.20 us. Release builds without `BMF_AGENT`: zones compile to nothing.
4. Golden files updated: none.
5. Open issues / proposals:
   - SPEC §11.3 "per-tick ring buffer of 1024 ticks": implemented as per-zone rings of the last 1024 calls (stats are per call); proposal: SPEC wording to match. Report fields beyond §11.3 listed in the PLAN note.
   - `bodies` and `contacts` in the report wait for physics (M6).
   - `BMF_AGENT=1` is not settable through build.c yet (no agent config); the flag only exists as a define.

## 2026-11-22 — M4 closed; 1A-40 games/hello

1. What changed:
   - `PLAN.md`: M4 checked (all its tasks done); 1A-40 claimed and done.
   - `games/hello/game.c` (new): bouncing circles with semi-implicit Euler, gravity, wall bounces with restitution, resting on the floor, click/tap spawn (POINTER action), `jump` impulse (space, gamepad A), score of ceiling hits, stroke-font text, field table (with `circle_count` as the live count of three arrays), actions, constants per second; the header comment is the guide for new games.
2. Test results: `build test` 174/174 passed, host checks ok (the api check now also compiles `games/hello` with only `bmf.h`). Acceptance as in the PLAN note: windowed (free and `--control`), headless (free, `--control`, WARP shots looked at), release build, a 120 Hz recording verified.
3. Perf: no engine hot path touched.
4. Golden files updated: none (the golden infrastructure is 1A-41).
5. Open issues: none.

## 2026-11-22 — 1A-41 golden test infrastructure

1. What changed:
   - `tools/test/golden.c` (new): `test.exe --golden` (lint, replay verification, image goldens per game), the scenario recorder for `--update-golden`, `test_golden_image` for unit tests, the image comparison (SPEC §15 tolerances, actual and diff PNGs on failure), the simulation lint.
   - `tools/test/test_main.c`: `--golden` and `--update-golden NAME` arguments; includes golden.c.
   - `build.c`: `build test [filter] [--update-golden NAME]`; after the unit tests it builds every game with a `tests/` folder (win64 debug) and runs the golden phase.
   - `games/hello/game.c`: camera fitted to the view (and used for pointer input), lint marker, template note on goldens; `games/hello/tests/bounce.script` (new), `bounce.60hz.bmfr`, `bounce.120hz.bmfr`, `golden/d3d11/bounce.{60,120}hz.{start,jump,end}.{png,shot}` (new goldens).
   - `tests/test_draw2d.c`, `tests/test_draw2d_text.c`: engine goldens; `tests/golden/d3d11/draw2d.{shapes,cameras,font}.png` (new goldens).
   - `tests/test_golden.c` (new: `golden.lint`, `golden.compare`, `golden.update_names`), `tests/tests.c`.
   - `tools/test/README.md`, `PLAN.md` (1A-41, and the 1A-20/1A-21 golden items).
2. Test results: unit tests 176/177, goldens 9/9 (8 hello goldens and the hello lint), host checks ok. The one failure, `gpu.d3d11_surface_present` ("a shown window presents its frames": 0/10), is environmental: the workstation is locked (LogonUI is running), so a shown window cannot present; it passed in every run before today's lock and nothing in this change touches the swapchain. Acceptance as in the PLAN note (bounce constant 0.85 to 0.80 fails both replays and four images with readable lines, restored passes).
3. Perf: no engine hot path touched. The golden phase takes about 0.6 s (plus building hello when it changed).
4. Golden files updated (all new, created with `--update-golden`): `tests/golden/d3d11/draw2d.shapes.png`, `draw2d.cameras.png`, `draw2d.font.png` (the WARP sheets moved here from 1A-20/1A-21, equal to the CPU references the tests already check); `games/hello/tests/bounce.60hz.bmfr`, `bounce.120hz.bmfr` and `golden/d3d11/bounce.{60,120}hz.{start,jump,end}.png/.shot` (the first hello goldens).
5. Open issues / proposals:
   - Re-run `build test` once the workstation is unlocked to see `gpu.d3d11_surface_present` pass again.
   - Golden PNGs are uncompressed (stored deflate): hello's six images are 1.4 MB. The full inflate (1B-30) allows compressed goldens; until then keep golden shots small.
   - SPEC §15 point 3 names `games/<g>/tests/golden/<backend>/*.png`; the engine's own goldens use the same layout under `tests/golden/d3d11/` (proposal: mention it in §15).

## 2026-11-22 — 1A-42 perf budget runner and benchmark scenes

1. What changed:
   - `tools/test/perf.c` (new): `test.exe --perf [filter]`: perf.budget parser (`replay=`, `size=`, `zone=<name> <stat><=<us>`), runs each replay (repeated up to 3 times while over budget) on the scene's release agent build with `--headless --no-gpu --replay F --profile`, checks the limits, prints the result line with the zone breakdown, appends to `out/bench/history.jsonl` (UTC time, HEAD commit from .git).
   - `tools/test/test_main.c`: `--perf` mode; includes perf.c.
   - `build.c`: `build win64 release <dir> --agent` (BMF_AGENT=1, `win64-release-agent`); `build test` builds and golden-checks `tests/bench/*` like games and runs the perf phase (builds every folder with a perf.budget as release agent first).
   - `src/core/core.{h,c}`: `--profile` flag (with `--replay`): prints `{"event":"profile",...}` with the whole run's report when the replay ends.
   - `tools/test/golden.c`: bench scenes (`tests/bench/*/tests`) are golden-checked and linted like games.
   - `tests/bench/sprites10k/game.c`, `tests/bench.script`, `tests/bench.{60,120}hz.bmfr`, `perf.budget` (new): the 10 000-sprite scene.
   - `games/hello/perf.budget` (new), `games/hello/game.c` (template note 8).
   - `tests/test_perf.c` (new: `perf.budget_parse`, `perf.check`), `tests/test_core.c` (`--profile` parsing), `tests/tests.c`.
   - `tools/test/README.md`, `src/core/README.md`, `src/debug/README.md` (also a garbled sentence in its header fixed), `src/draw2d/README.md` (bench numbers), `PLAN.md`.
2. Test results: `build test` unit 179/179, goldens 12/12 (hello 8, sprites10k replays 2, lint 2), perf 3/3, host checks ok. Acceptance as in the PLAN note (a spin planted in hello's draw fails both hello budgets with the breakdown and `draw p99_us 107.456245 > 25 (perf.budget line 9)`; restored passes). Planted bugs in perf.c caught by the unit tests: 3 of 3.
3. Perf: no hot path changed (`--profile` is read once after the frame loop). Measured for the budgets (release agent, null backend): sprites10k draw p99 78..81 µs, draw2d_flush p99 66..81 µs (SPEC target: < 500 µs together); hello tick p99 0.05..0.07 µs, draw 1.7 µs, draw2d_flush 3.3..3.6 µs.
4. Golden files updated: `tests/bench/sprites10k/tests/bench.60hz.bmfr` and `bench.120hz.bmfr` (new, `--update-golden sprites10k.bench`): the benchmark replay of the new scene.
5. Open issues / proposals:
   - Perf budgets run on the null GPU backend (CPU work only); the D3D11 ring upload is not budgeted until a headless hardware path or a GPU-timer zone exists. Proposal: state in SPEC §15 point 5 that budgets measure CPU zones on the null backend.
   - SPEC §15 point 5 shows only `zone=... p99_us<=N`; the budget files add `replay=` and `size=` lines and p50/mean/max limits (proposal: document them in §15).
   - circles-2k-pile and bullets-1k come with physics (M6).
   - Timing noise: one full `build test` right after the release builds saw sprites10k draw p99 648 µs (p50 normal). The runner now repeats a run over budget (at most 3 runs; the planted slowdown still fails all 3). If this proves too weak against loaded machines, a dedicated `build bench` outside `build test` is the alternative (owner's call).

## 2026-11-22 — 1A-43 `build api` (API.md generator)

1. What changed:
   - `build.c`: `build api` (`command_api`, `api_build`, `api_generate`: line parser over bmf.h's layout, sections and contents, prose for section introductions, signatures of static inline functions, token estimate bytes / 3.5, 30 000-token target); `api_check_contracts` takes a line prefix (shared by `build api` and the host check); the `api` host check also fails on a stale or missing API.md and on the token target.
   - `API.md` (new, generated): 246 functions, about 19 000 tokens.
   - `tools/test/README.md`, `PLAN.md` (1A-43, the 1A-24 acceptance note).
2. Test results: `build test` unit 179/179, goldens 12/12, perf 3/3, host checks ok (`api` with `api_md_tokens` 19004). Acceptance as in the PLAN note (missing comment, stale API.md, over-target estimate each fail; API.md not written on failure).
3. Perf: no runtime code changed. `build api` takes about 30 ms.
4. Golden files updated: none.
5. Open issues / proposals:
   - The token estimate is a byte ratio, not a real tokenizer count; the real count may differ by some 10 to 20 %, still well under 30 000.
   - SPEC §17 says API.md holds "signatures plus contract comments, nothing else"; it also holds the types, enums, constants and macros a game needs (proposal: say so in §17).

## 2026-11-22 — 1A-44 module READMEs and docs

1. What changed:
   - `src/asset/README.md`, `src/audio/README.md`, `src/job/README.md`, `src/physics2d/README.md` (new placeholders: status, owning tasks, invariants to keep, planned layout, targets).
   - `src/base`, `src/platform`, `src/input`, `src/gpu`, `src/draw2d`, `src/core`, `src/debug` READMEs: review fixes (sizes, outdated and wrong statements, missing names and tests), base gained a Data layout section, every test inventory moved to a Tests section, all under 60 lines.
   - `tools/test/README.md`: review fixes (lint scope, 120 Hz games, vtable compile failure, api host check errors).
   - `docs/setup.md`: optional MSVC headers, everyday commands, test environment notes; a broken `.\bootstrap.bat` fixed.
   - Code comments and one message: `src/debug/protocol.c` (`phys` arrives with 1B-09) with `tests/test_protocol.c`, `src/input/input.h`, `src/draw2d/draw2d.h`, `tools/test/perf.c`, `build.c` (usage header).
   - `PLAN.md`.
2. Test results: `build test` unit 179/179, goldens 12/12, perf 3/3, host checks ok. Review: three separate agents (base/platform/input, gpu/draw2d/core, debug/tools/test/placeholders) checked the READMEs against the code; every finding was fixed or is listed below for the owner.
3. Perf: no code path changed.
4. Golden files updated: none.
5. Open issues / proposals (owner):
   - SPEC §11.4 names `out/crash/<time>.bmfr`; the code writes `<exe dir>/crash/<UTC>-<game>.bmfr` (+ `.state`). Proposal: update §11.4.
   - SPEC §14.1 `BMF_PHYS_DECL(max_bodies, max_shapes, max_joints, max_contacts)` vs PLAN 1B-03 `BMF_PHYS_DECL(name, ...)`: decide before 1B-03.
   - `base_png_read_stored.c` is compiled into every runtime, release included; SPEC §14.3 keeps decoders out of the runtime. Proposal: compile it only into tool builds (`BMF_TOOLS_ENABLED`) and the test runner.

## 2026-11-22 — 1A-45 Phase 1a exit validation (Phase 1a complete)

1. What changed:
   - Exit run: a fresh agent restricted to AGENTS.md, API.md and a copy of games/hello added lives, game over and restart and verified them through the protocol; its game is kept in out/exit-validation/hello_lives (not in the repo).
   - `docs/friction.md`: the 15 friction points with what was done, and the open items.
   - `AGENTS.md`: "Quick reference" for game runs, the protocol, test files, filters and the lint.
   - `src/debug/protocol.c`: `help` command, a leading UTF-8 BOM is skipped; `tests/test_protocol.c` covers both.
   - `build.c`: `build test` says when a filter skips the golden or perf phase; `build api` estimate calibrated (bytes / 2.07) and API.md trimmed (preprocessor blocks, static asserts, "Engine side" declarations, alignment spaces and spec/task references left out). `tools/test/test_main.c`: warning when a filter matches no unit test.
   - `src/bmf.h`: comments only (build macros summary, `BMF_ASSERT(cond)`, `state_layout_hash`, engine-side declarations marked, `bmf_log` contract carries the format/ring details, shorter hash/math/PCG/fast-tier/fatal comments); `API_VERSION` unchanged (no API change). `API.md` regenerated: 61 064 bytes, about 29 520 tokens. `src/base/README.md`: the hash design.
   - `games/hello/game.c`: `HELLO_BUTTON_JUMP` (button bits vs action indices) and the lint note (no state change; goldens unchanged).
   - `PLAN.md`: 1A-45 and Phase 1a checked.
2. Test results: `build test` with the agent's game present: unit 179/179, goldens 31/31, perf 7/7, host checks ok; final run after moving it out: unit 179/179, goldens 12/12, perf 3/3, host checks ok (`api_md_tokens` 29520).
3. Perf: no hot path changed (the protocol BOM check runs once per request).
4. Golden files updated: none in the repo (the agent's re-recorded goldens live with its game outside the repo).
5. Open issues / proposals (owner): API.md token target vs reality (29 520 of 30 000, still two 25k-token reads: raise the target, split API.md, or trim bmf.h comments further); `expect PATH VALUE` in golden scripts; a `--help` flag; plus the earlier proposals (SPEC §11.4 crash path, `BMF_PHYS_DECL` signature, the PNG reader in release runtimes, SPEC §15 perf budget wording, SPEC §17 API.md contents).

## 2026-11-22 — 1B-01 Geometry and mass

1. What changed:
   - `src/physics2d/physics2d.h` (new): engine-side physics geometry: `bmf_phys_transform` helpers, shape structs (circle, capsule, polygon <= 8 vertices with normals, centroid and radius, segment, chain segment with ghosts, tagged `bmf_phys_geometry`), hull, polygon construction, mass data, AABBs; contract comments on every function.
   - `src/physics2d/phys_geom.c` (new): deterministic monotone-chain hull (weld, collinear removal, order independent), polygon builders, exact mass properties in f64 (capsule, rounded polygon via edge rectangles and vertex sectors), AABBs, chain segments.
   - `src/bmf.c`: includes the physics header and `phys_geom.c` (runtime and tests, not the game DLL).
   - `tests/physics/test_phys_geom.c` (new) + 8 entries in `tests/tests.c` (`physics.geom.*`).
   - `src/physics2d/README.md`: geometry section and status. `PLAN.md`: M5 group box checked (all children were done), 1B-01 done with evidence and a Note.
2. Test results: `build test`: unit 187/187 (8 new), goldens 13/13 (new: `lint.src/physics2d/phys_geom.c`), perf 3/3, host checks ok. Planted bugs caught 6/6.
3. Perf: no hot path touched (geometry runs at shape creation; broadphase/solver come later).
4. Golden files updated: none.
5. Open issues: 1B-03 makes physics public in `bmf.h`; API.md is at 29 520 of SPEC §17's 30 000 tokens, so the owner must decide the API.md budget (raise, split by module, or trim) before 1B-03. `BMF_PHYS_DECL` signature (SPEC vs PLAN) also still open.

## 2026-11-22 — 1B-02 Narrowphase manifolds

1. What changed:
   - `src/physics2d/physics2d.h`: segment distance, proxies, GJK distance, shape cast, manifold types and `bmf_phys_collide` (contracts, feature-id scheme, chain rules).
   - `src/physics2d/phys_distance.c` (new): segment-segment closest points, GJK (Voronoi-region simplex), conservative-advancement shape cast.
   - `src/physics2d/phys_manifold.c` (new): rounded-segment routine, SAT + clipping routine with vertex-vertex handling, one-sided chain filter with ghost vertices, dispatcher (A's frame, world output).
   - `src/bmf.c`: includes both files. `tests/physics/test_phys_manifold.c` (new) + 7 entries in `tests/tests.c`.
   - `src/physics2d/README.md`: narrowphase section. `PLAN.md`: 1B-02 done with evidence and a Note.
2. Test results: `build test`: unit 192/193; the one failure is `gpu.d3d11_surface_present` ("a shown window presents its frames"), which needs an unlocked desktop and failed because the workstation was locked (LogonUI.exe running; docs/setup.md); no GPU code changed. Goldens 15/15 (new: lint of `phys_distance.c` and `phys_manifold.c`), perf 3/3. Physics 14/14. Planted bugs caught 10/10. Stress run of 300 000 random pairs: no missed contact.
3. Perf: new code, not yet on a hot path; measured with circles-2k-pile in 1B-06.
4. Golden files updated: none.
5. Open issues: reference-face tie tolerance slop / 2 (not 0.1 slop) for id stability; API.md budget before 1B-03 (unchanged); `BMF_PHYS_DECL` signature (unchanged).

## 2026-11-23 — 1B-03 blocked; 1B-20 Mixer

1B-03 (world storage and API) is marked blocked in the tracker: making physics public in `bmf.h` pushes API.md past SPEC §17's 30 000-token target (29 520 today), which is the owner's decision (raise, split by module, or trim). 1B-04..1B-12 depend on it, so work moved to lane D (M7).

1. What changed:
   - `src/audio/mixer.h` (new): mixer types, constants and contracts (producer and consumer sides).
   - `src/audio/mixer.c` (new): SPSC command ring, voice start/stop/steal with fade ramps and tail slots, linear-interpolation resampler on 32.32 positions, buses with gain ramps, soft clipper, render.
   - `src/bmf.c`: includes the mixer. `tests/audio/test_mixer.c` (new) + 7 entries in `tests/tests.c`.
   - `src/audio/README.md`: rewritten for the implemented mixer. `PLAN.md`: 1B-03 blocked, 1B-20 done with evidence and a Note.
2. Test results: `build test`: unit 200/200, goldens 15/15, perf 3/3. Audio 7/7. Planted bugs caught 14/14 (the first run missed "no loop interpolation" because the loop table started at 0; the table is now a cosine).
3. Perf: new code. 64 resampled voices: 45.5 us per 10 ms render call in -O2 + LTO (one-off release build of the test runner), 477 us in the -O0 test build.
4. Golden files updated: none.
5. Open issues: 1B-03 blocked on the API.md budget (above); `BMF_PHYS_DECL`: D-30's form (capacities only) can work without a name (an anonymous struct field whose header stores array offsets), so the PLAN wording should follow D-30 unless the owner prefers the named form.

## 2026-11-23 — 1B-21 Procedural synth

1. What changed:
   - `src/audio/synth.h` (new): `bmf_sfx_desc` (physical units, per-field ranges), waves, preset ids, `bmf_sfx_preset`, `bmf_sfx_preset_name`, `bmf_sfx_frame_count`, `bmf_sfx_bake` (returns a `bmf_mixer_sound`).
   - `src/audio/synth.c` (new): 8 presets, field checks, ADSR envelope, bake (4x oversampled oscillators, pitched noise, resonant state-variable low-pass, one-pole high-pass, sweeps, jump, vibrato, repeat).
   - `src/bmf.c`: includes the synth. `tests/audio/test_synth.c` (new) + 5 entries in `tests/tests.c`.
   - `src/audio/README.md`: synth sections. `PLAN.md`: 1B-21 done with evidence and a Note.
2. Test results: `build test`: unit 205/205, goldens 15/15, perf 3/3. Synth 5/5. Planted bugs caught 15/15 (first pass: one plant did not compile and was re-planted; "phase reset at repeat" was missed, so the contract now promises a continuous phase and a test checks it).
3. Perf: load-time code, not per frame: about 3.3 ms per second of sound in -O2 + LTO, 10 ms in the -O0 test build (both including WAV writes).
4. Golden files updated: none.
5. Open issues: `bmf_sfx_desc` and the presets wait for the API.md budget decision before moving to `bmf.h`; the optional phaser is not implemented.

## 2026-11-23 — 1B-22 WASAPI backend (blocked on hardware for acceptance)

1. What changed:
   - `src/platform/platform.h`: audio device contract (`bmf_platform_audio_open/close/stats/reopen`, `bmf_audio_desc`, `bmf_audio_stats`, modes).
   - `src/platform/win32/win32_audio.c` (new): audio thread (COM, MMCSS "Pro Audio"), IAudioClient3 low latency, IAudioClient event-driven fallback with AUTOCONVERTPCM, channel mapping, underrun rule, null device, reopen on default-device change (static IMMNotificationClient), device errors and stalls.
   - `src/platform/win32/win32_api.h`: IAudioClient3, IMMNotificationClient, endpoint-notification slots, PROPERTYKEY, IIDs, HRESULTs. `tests/test_vtable_slots.c`: the new slots and struct.
   - `build.c`: links `ole32` and `avrt`; the perf phase no longer runs budgets on stale binaries after a failed release build.
   - `src/core/core.{h,c}`: `bmf_core_sound_set`, `bmf_core_audio_open/close/mixer`, `stats.sfx_silent`; events become mixer plays; `bmf_core_run` opens the stream. `src/bmf.c`: includes; audio headers before core.
   - `src/audio/mixer.c`: release-build fix (unused variable with asserts compiled out).
   - Tests: `tests/test_platform_audio.c` (new, 4 tests + `--audio-soak`), `core.sfx_to_mixer`, the core test game varies volume and pan; `tools/test/test_main.c` (`--audio-soak`).
   - READMEs: platform, audio, core, tools/test. `PLAN.md`: 1B-22 blocked, evidence and Note.
2. Test results: `build test` unit 210/210, goldens 15/15, perf 3/3 (exit 0). Planted bugs caught 15/15. The audio tests ran 25 times in a row without a failure after one flaky check was fixed (the null-device pace included the thread's start-up). The WASAPI stream path did not run: this machine has no audio output device.
3. Perf: tick and draw unchanged within run-to-run noise (hello tick p50 0.020 us before and after; sprites10k draw p50 66.8 vs 66.7 us; draw2d_flush p50 jumps between 2.5 and 4.7 us across runs before and after).
4. Golden files updated: none.
5. Open issues: acceptance on a machine with a device (owner); the underrun rule is unconfirmed on hardware; correction: the full-pass reports of 1B-20 and 1B-21 were wrong (release builds failed, perf ran stale binaries), fixed here.

## 2026-11-23 — 1B-30 Inflate, PNG and WAV decoding

1. What changed:
   - `src/base/base_inflate.{h,c}` (new, tools only): `bmf_inflate`, `bmf_zlib_inflate` (RFC 1951/1950).
   - `tools/bake/png.{h,c}` (new): `bmf_png_decode`, every color type at bit depth 8, PLTE, tRNS, Adam7, 5 filters, all checks.
   - `tools/bake/wav.{h,c}` (new): `bmf_wav_decode`, PCM16/float32, extensible, mono/stereo, windowed-sinc resampling to 48 kHz.
   - `tools/test/test_main.c`: includes the three decoders. `build.c`: `tools/bake` in the runner's inputs.
   - Tests: `tests/test_inflate.c`, `tests/test_png_decode.c`, `tests/test_wav.c` (18 tests), `tests/gen/deflate_ref.c` (test encoder), `tests/gen/inflate_vectors.h` (Python zlib vectors).
   - READMEs: `tools/bake/README.md` (new), `src/base/README.md`, `tools/test/README.md`. `PLAN.md`: 1B-30 done with evidence and a Note.
2. Test results: `build test` unit 225/225, goldens 15/15, perf 3/3 (exit 0). The 18 decoder tests also pass in an -O2 + LTO build. Planted bugs caught 31/31 (after closing 5 test gaps and re-planting 4 weak or equivalent plants; see the PLAN Note).
3. Perf (bake time, not run time; -O2 + LTO / -O0): inflate 535 / 108 MB/s; PNG 256x256 RGBA 1.65 / 8.7 ms; WAV 1 s 44.1 kHz stereo to 48 kHz 1.76 / 14.6 ms. `build test` unit phase 15.3 s to 23.2 s (the three 100k fuzz loops).
4. Golden files updated: none.
5. Open issues: 16-bit and sub-byte PNGs are unsupported by plan; the test runner does not compile with BMF_DEBUG=0 (`tests/test_base_builtins.c:114`, a variable used only by an assert), which matters only for one-off release measurements.

## 2026-11-23 — 1B-31 Baker, pak writer and `assets.h`

1. What changed:
   - `tools/bake/bake.{h,c}` (new): the baker (scan, names, collisions, decode, skyline atlas with extrusion and padding, pak, assets.h, incremental); `tools/bake/bake_main.c` (new): bake.exe.
   - `src/asset/pak.h` (new): the pak format. `src/asset/skyline.{h,c}` (new): the packer (runtime too, for 1B-33).
   - `src/platform/platform.h`, `win32/win32_core.c`: `bmf_platform_dir_list` (sorted). `src/bmf.c`: `BMF_BUILD_TOOL` mode, asset files.
   - `build.c`: bake.exe build, `build bake`, bake step and pak copy in `build win64`, assets.h include path and input, api host check bakes and runs the typo probe, `run_process` capture includes stderr.
   - `games/_assets/` (new): test game with 2 images and 2 sounds.
   - Tests: `tests/test_bake.c` (new, 5 tests). READMEs: `tools/bake`, `src/asset`, `src/platform`, `tools/test`. `PLAN.md`: 1B-31 done with evidence and a Note.
2. Test results: `build test` unit 230/230, goldens 15/15, perf 3/3 (exit 0); api host check `"asset_typo_checked":["_assets"]`. Planted bugs caught 22/22 (one test gap closed: a skyline tie between separate segments; one plant re-planted after a compile error).
3. Perf: no runtime hot path touched (bake time only): `games/_assets` bakes in 4 ms, an unchanged bake in 1 ms; 2000 skyline inserts 18 ms (-O0).
4. Golden files updated: none.
5. Open issues: AGENTS.md quick reference lines for assets (owner); the loader (1B-32) decides whether to check `content_hash`.

## 2026-11-23 — 1B-32 Runtime pak loader

1. What changed:
   - `src/asset/asset.{h,c}` (new): validate, open from file (mapped) or memory, page textures, sound binding, sprite and sound lookup, close.
   - `src/bmf.c`: includes the loader. `src/core/core.{h,c}`: `bmf_core_run` opens `game.pak` next to the exe (`pak_invalid` on damage), closes it after the audio; start line `"assets":N`.
   - `tests/test_asset.c` (new, 3 tests); `tests/test_protocol.c`: the pinned start line includes `"assets":0`.
   - READMEs: `src/asset`, `src/core`. `PLAN.md`: 1B-32 done with evidence and a Note.
2. Test results: `build test` unit 233/233, goldens 15/15, perf 3/3 (exit 0). Planted bugs caught 13/13. The unit phase took 38.7 s instead of about 24 s because the whole machine was slower (unchanged tests such as `inflate.fuzz` doubled too); perf budgets passed.
3. Perf: no per-frame cost (O(1) lookups); open = validation plus one hash over the pak plus page uploads (`games/_assets`: 32 KB, instant).
4. Golden files updated: none.
5. Open issues: sprites for games (bmf.h) wait on the API.md budget decision; no pak hot reload.

## 2026-11-23 — Owner decisions applied; 1B-03 World storage and API

Decisions (delegated by the owner in session, logged in docs/decisions.md): API.md target 40k tokens (split reconsidered at Phase 2), `BMF_PHYS_DECL` per D-30, SPEC §11.4/§15/§17 wording, the stored PNG reader out of runtimes, follow-up tasks 1B-60..1B-64 (M11), AGENTS.md assets and physics lines; 1B-03 unblocked.

1. What changed:
   - `src/bmf.h`: Physics 2D section (geometry types and builders moved from physics2d.h; `BMF_PHYS_DECL`, world, bodies, shapes, chains, joints); `BMF_T_PHYS` field type.
   - `src/physics2d/phys_world.c` (new): storage carving, pools, bodies, shapes, chains, joints, mass, AABBs, integrate-only step, reflection paths and NaN scan. `physics2d.h`: engine-only helpers, storage layout enum, hooks.
   - `src/debug/reflect.c`: physics paths for get/dump, read-only for set/watch, NaN scan, field checks.
   - `games/_physics/` (new test game). `tests/physics/test_phys_world.c` (new, 8 tests); `tests/test_reflect.c`, `tests/test_core.c`: the type tables include `BMF_T_PHYS`.
   - SPEC.md (§11.4, §15, §17), build.c (40k target), src/bmf.c (PNG reader only in tests/tools), tests/test_base_builtins.c (release build), AGENTS.md, PLAN.md (M11 tasks, 1B-03 done), docs/decisions.md, docs/friction.md, READMEs (physics2d).
2. Test results: `build test` unit 241/241, goldens 17/17, perf 3/3 (exit 0). Planted bugs caught 18/18 (4 test gaps closed: odd capacities for alignment, fixed rotation, velocity kept when the center moves, dense vs slot order in reflection). The relocation hash is identical at -O0 and -O2 + LTO.
3. Perf: the integrate-only step is O(bodies); no budgets yet (circles-2k-pile comes with the solver).
4. Golden files updated: none.
5. Open issues: API.md at 37 788 of 40 000 tokens: 1B-60/61 plus the rest of physics will not fit, so the per-module split is likely needed sooner than Phase 2.

## 2026-11-23 — 1B-04 Broadphase

1. What changed: `src/physics2d/phys_broad.c` (new): uniform grid, radix-sorted cell keys, large-shape path, filtered, sorted and deduplicated pairs; `physics2d.h`: `phys_broadphase`, `phys_shapes_may_collide`, `BMF_PHYS_SPECULATIVE_DISTANCE`; `bmf.h`: `bmf_phys_world_desc.cell_size`; `tests/physics/test_phys_broad.c` (new, 3 tests); physics2d README; PLAN.
2. Test results: `build test` unit 244/244, goldens 18/18, perf 3/3 (exit 0). Planted bugs caught 10/10 after giving the reference its own pair rule.
3. Perf: 2 000 circles 147 us (-O2 + LTO), 1.5 ms (-O0).
4. Golden files updated: none.
5. Open issues: none new.

## 2026-11-23 — 1B-05 Contact persistence and events

1. What changed: `src/physics2d/phys_contact.c` (new): sorted contact table merged with broadphase pairs, warm start by feature id, material mixing, events with overflow counters; `phys_world.c`: contact/event storage, step uses a scratch arena, shape destruction ends contacts, protocol paths; `bmf.h`: events API, `hit_speed`; tests `tests/physics/test_phys_contact.c` (new, 4 tests), physics tests initialize engine memory; physics2d README; PLAN.
2. Test results: `build test` unit 248/248, goldens 19/19, perf 3/3 (exit 0). Planted bugs caught 13/13.
3. Perf: contacts run once per step on the broadphase pairs; measured with the solver (1B-06) on circles-2k-pile.
4. Golden files updated: none.
5. Open issues: API.md 38 644 / 40 000 tokens.

## 2026-11-23 — 1B-06 Solver

1. What changed: `src/physics2d/phys_solver.c` (new): soft-step substepped solver (prepare, integrate velocities, warm start, solve with soft bias and speculative points, integrate positions, relax), Coulomb friction, restitution that bounces inside the substep closing the gap plus step-end restitution for touching points; `phys_world.c`: step = contacts + solve; `phys_contact.c`: speculative distance + dt x relative speed; `phys_broad.c`: fat AABBs swept by velocity x dt; `physics2d.h`: `phys_solve` and updated contracts; `bmf.h`: solver fields in `bmf_phys_world_desc`; `tests/physics/test_phys_solver.c` (new, 7 tests), `test_phys_world.c` (integrate test at 4 substeps), `test_phys_contact.c` (warm start through the contact update); `tests/bench/circles2k/` (new bench scene, perf.budget, bench.script, replays); `tests/test_platform_audio.c` (the real-time check prints its numbers); `games/_physics/game.c` (comment); READMEs (physics2d, tools/test), PLAN.md.
2. Test results: `build test` unit 253/255, goldens 23/23, perf 4/4. The 2 failures are the session, not the change: this run was an RDP session (`SESSIONNAME=RDP-Tcp#0`): `platform.audio.device` found the Remote Audio device consuming about 45 000 frames/s ("46278 rendered, 48196 expected in 1004092 us"), `gpu.d3d11_surface_present` saw 0/10 presents from a shown window. `build test physics` 36/36. Planted bugs caught 22/22 (2 test gaps closed: `push_out` for the push-out speed and the static stiffness, `restitution_touching` for the step-end restitution).
3. Perf: circles-2k-pile tick p50 1.35..1.40 ms, p99 1.67..1.78 ms (win64 -O2 LTO, budget 2 000 us); no earlier number (the step had no solver).
4. Golden files updated: `tests/bench/circles2k/tests/bench.60hz.bmfr` and `bench.120hz.bmfr` (new bench scene, recorded with `--update-golden circles2k.bench`).
5. Open issues: bench margin about 12 % (the full suite once needed the perf runner's third run); the two RDP-session failures need a console session to confirm; rolling resistance not implemented (optional).

## 2026-11-24 — 1B-07 Joints

1. What changed: `src/physics2d/phys_joint.c` (new): distance (rod, spring, limits/rope), revolute (spring, motor, limits), weld (rigid or soft) and mouse joints as soft constraints in the solver substeps; `phys_solver.c`: joints warm-started, solved and relaxed before the contacts; `phys_world.c`: joint state (reference angle and named impulses), creation stores the reference angle and checks the new limits; `physics2d.h`: `phys_joints_*`; `bmf.h`: `min_length`/`max_length` in `bmf_phys_joint_desc`, joint docs; `src/bmf.c`: includes phys_joint.c; `tests/physics/test_phys_joint.c` (new, 8 tests); `games/_physics/game.c` (a pendulum); API.md (regenerated); README (physics2d), PLAN.md.
2. Test results: `build test` unit 263/263, goldens 24/24, perf 4/4 (exit 0). Planted bugs caught 24/24 (5 test gaps closed: anchors off the center of mass, the angle wrap at +-pi, mouse spin damping, revolute and weld springs, the creation reference angle).
3. Perf: worlds without joints skip the joint passes (circles-2k-pile tick p99 1.74 ms, as before); no joint bench in the plan.
4. Golden files updated: none.
5. Open issues: joints have no protocol paths beyond `phys.joint_count` (bodies are readable); API.md at 39 156 of 40 000 tokens. The two RDP-session failures of 1B-06 did not recur (still an RDP session, but no redirected audio device now: the audio test took its null path; the shown window presented), so they came from the remote client state, not the code.

## 2026-11-24 — 1B-07 follow-ups (owner-delegated decisions)

Owner: "pick the best options for the issues ... yourself and then continue". Decided and logged (docs/decisions.md, SPEC §17 2026-11-24):
- Joint protocol paths: agent operability comes before the remaining zero-cost options, so joints became readable like bodies and shapes.
- API.md size: physics (9.4k of 39.2k tokens) moves to its own generated file now instead of at the Phase 2 review; 1B-08..11 and 1B-60/61 would have crossed 40k, and games without physics stop paying for it.

1. What changed: `build.c`: `build api` writes the Physics 2D section to `API-physics.md` (module table `api_modules`, target 20k tokens), API.md's contents names the file, the `api` host check compares both files and reports both estimates; `API.md`, `API-physics.md` (regenerated); `src/physics2d/phys_world.c`: reflection over three kinds (body, shape, joint), `phys.joint[i]` with handle, type, body_a, body_b, anchor_a, anchor_b, gap, angle, user_data, joints in the `phys` summary; `physics2d.h` (contract), `tests/physics/test_phys_world.c` (`physics.world.reflect`: joint paths and errors); SPEC.md §3 and §17, AGENTS.md, docs/decisions.md, docs/setup.md, tools/test/README.md, src/physics2d/README.md, PLAN.md (1B-07 note).
2. Test results: `build test` unit 263/263, goldens 24/24, perf 4/4 (exit 0); a stale `API-physics.md` fails the `api` host check ("API-physics.md differs from what src/bmf.h generates: run build api"). Protocol: `get phys.joint[0]` in `games/_physics` answers the pendulum's anchors with gap 0.0004 m.
3. Perf: no hot path touched (reflection only).
4. Golden files updated: none.
5. Open issues: none.

## 2026-11-24 — 1B-08 Continuous collision

1. What changed:
   - `src/physics2d/phys_toi.c` (new): continuous collision after the solver. Pass 1: every fast dynamic body against the static shapes its motion box reaches. Pass 2: bullets against non-bullet moving bodies from the contact table. Conservative advancement with rotation; centroid and bare-centroid retries when touching at the start; landing hits ignored; one-sided segment rules.
   - `src/physics2d/phys_solver.c`: separation from core points rotated with the bodies, velocity anchors fixed at the step start (fixes fast-spinning balls passing through walls); step-start poses saved; `phys_continuous` called; joints solved after the contacts.
   - `src/physics2d/phys_joint.c`: crossed limits removed at full mass; comments for the new order.
   - `src/physics2d/physics2d.h` (`phys_continuous`), `src/bmf.c` (include), `src/bmf.h` (bullet and joint comments), `API-physics.md`.
   - `tests/physics/test_phys_toi.c` (new, 3 tests); `tests/tests.c`.
   - `tests/bench/bullets1k/` (new bench: game.c, perf.budget, bench.script, replays); `tests/bench/circles2k/perf.budget` (new numbers).
   - READMEs (physics2d, tools/test), PLAN.md.
2. Test results: `build test` unit 266/266, goldens 28/28, perf 5/5 (exit 0). Planted bugs caught 16/16 (5 test gaps closed: the angular bound (a stick spinning in place), the bare-centroid retry (a disc squeezed into a wall), the landing rule (a plank landing while sliding), the chain side rule (exact pass-through height), filters).
3. Perf (win64 -O2 LTO): circles-2k-pile tick p50 1.37..1.40 -> 1.22..1.25 ms, mean 1.30 -> 1.165 ms, p99 1.67..1.78 -> 1.40..1.60 ms (fixed anchors save rotations; the continuous pass rejects slow bodies before any atan2). bullets-1k (new): p50 0.18 ms, p99 0.31..0.35 ms.
4. Golden files updated: `tests/bench/circles2k/tests/bench.60hz.bmfr` and `bench.120hz.bmfr` (the solver change alters every contact, so the recorded hashes changed); `tests/bench/bullets1k/tests/bench.60hz.bmfr` and `bench.120hz.bmfr` (new bench scene).
5. Open issues: continuous collision now covers all fast dynamic bodies (not only bullets as the plan text said; SPEC §14.1's MUST is met for all bodies); static candidates are brute-force box tests (fast shapes x static shapes); spinning thin sticks still tunnel in 8 of 10 000 extreme shots.

## 2026-11-24 — 1B-08 open issues decided (owner-delegated)

Kept CCD for all fast dynamic bodies (SPEC §14.1 updated), joints after contacts with full-mass crossed limits, brute-force static candidates (no measured need for a grid); spinning-stick residual (8 of 10 000) documented after two failed fixes (128 iterations: 8; fully conservative bound: 6). Logged in docs/decisions.md; physics2d README limits updated. No code change kept; `src/physics2d/phys_toi.c` restored to the tested version. Next task: 1B-09 Queries (not started).

## 2026-11-24 — 1B-09 Queries

1. What changed:
   - `src/physics2d/phys_query.c` (new): raycast (all, closest), shape cast, point and box overlaps; filters; deterministic order; analytic rays for every shape kind.
   - `src/bmf.h`: the queries section (hit struct, filter helper, five functions); `src/bmf.c` (include); API-physics.md regenerated.
   - `src/debug/protocol.c`: `phys query ray|point|aabb ... [FIELD]`.
   - `tests/physics/test_phys_query.c` (new, 3 tests); `tests/test_protocol.c` (help and error lists, phys query errors, new `protocol.phys_query` on a game with two worlds); `tests/tests.c`.
   - SPEC.md §11.2 row, AGENTS.md commands line, physics2d README, PLAN.md.
2. Test results: `build test` unit 270/270, goldens 29/29, perf 5/5 (exit 0). Planted bugs caught 20/20 plus one equivalent mutant (a disc's inside check before the root: the entering root is already negative from inside). Test gaps closed: segment hits without a reference counted as errors (only area shapes may graze), casts must not hit chains from behind, FIELD selection.
3. Perf: no existing hot path touched (bench numbers unchanged: circles-2k p99 within budget). A raycast through 2 003 shapes is below protocol timing noise (< 50 us, release).
4. Golden files updated: none.
5. Open issues: none.

## 2026-11-24 — 1B-10 Sleeping and islands

1. What changed:
   - `src/physics2d/phys_island.c` (new): per-step islands (union-find over touching contacts and joints), island wake (awake member or moving kinematic contact), sleep timers and island sleep.
   - `src/physics2d/phys_world.c`: asleep flag, `phys_body_active`, `phys_wake`, `phys_wake_touching`; setters, shapes, joints and gravity wake; `bmf_phys_body_is_awake/set_awake`, `bmf_phys_awake_body_count`; `time_to_sleep`; protocol paths `awake_count`, `body[i].awake`.
   - `phys_broad.c` (pairs need an active body), `phys_contact.c` (inactive pairs keep their contact; removed contacts wake), `phys_solver.c` (islands before and after; sleeping bodies skipped), `phys_joint.c`, `phys_toi.c` (awake only), `physics2d.h`, `src/bmf.c`.
   - `src/bmf.h`: `time_to_sleep` in the world desc and header, the sleep API; API-physics.md regenerated (11 356 tokens).
   - `tests/physics/test_phys_island.c` (new, 5 tests); `tests/tests.c`.
   - `tests/bench/circles2k/perf.budget` (comment), physics2d README, AGENTS.md physics line, PLAN.md.
2. Test results: `build test` unit 275/275, goldens 30/30, perf 5/5 (exit 0). One earlier full run in an RDP session failed `platform.audio.device` and `gpu.d3d11_surface_present` for the environment (as in 1B-06; passed again on the next run). Planted bugs caught 19/19 plus one equivalent mutant (integrating positions of sleeping bodies, whose velocities are zero). Test gaps closed: an island with a moving member, a woken body's timer, `set_awake(0)` dropping velocity.
3. Perf (win64 -O2 LTO, circles2k): awake steps unchanged (p50 1.24 ms, p99 1.35..1.37 ms before and after); asleep steps 0.165..0.17 ms (85 % less than the 1.17 ms awake mean). bullets1k unchanged (p99 0.33 ms; it never sleeps).
4. Golden files updated: `tests/bench/circles2k/tests/bench.60hz.bmfr`, `bench.120hz.bmfr` and `tests/bench/bullets1k/tests/bench.60hz.bmfr`, `bench.120hz.bmfr`: sleep timers and flags are now in the physics state, so the recorded hashes changed (circles2k also sleeps from about 5 s).
5. Open issues: none.

## 2026-11-24 — 1B-11 Physics debug draw and validation

1. What changed:
   - `src/physics2d/phys_debug.c` (new): `bmf_phys_debug_draw` (shapes by body state, boxes, contacts, normals, joints) through draw2d.
   - `src/bmf.h`: the debug draw section; `src/bmf.c` (include); API-physics.md regenerated (11 814 tokens).
   - `src/draw2d/draw2d.{h,c}`: `bmf_draw2d_layer_camera`.
   - `src/debug/protocol.{h,c}`: `phys draw on [FIELD]|off`, `bmf_protocol_after_draw`, help buffer 256; `src/core/core.c`: the draw hook.
   - `games/_physics/game.c`: three seed-selected scenes, `view`/`zoom` fields, draws with the debug draw; `games/_physics/tests/{falling,stack,joints}.script` and their recordings and golden images.
   - `tests/test_shot.c` (`protocol.phys_draw`), `tests/test_protocol.c` (usage strings), `tests/tests.c`.
   - SPEC.md §11.2 row, AGENTS.md, physics2d README, PLAN.md.
2. Test results: `build test` unit 274/276, goldens 61/61, perf 5/5. The 2 failing unit tests, `platform.audio.device` ("46278 rendered, 48105 expected") and `gpu.d3d11_surface_present` (0/10 presents), are the RDP-session environment (`query session`: rdp-tcp#0 active), as in 1B-06 and 1B-10; they passed in console runs. Planted bugs caught 14/15 (the miss: speculative points of a touching contact drawn, shown by no scene). Test gaps closed on the way: details too small for the golden tolerance (zoomed shots), the overlay's camera and line width, the mouse target (shot while the box moves).
3. Perf: no hot path touched (draw only; nothing in tick).
4. Golden files updated: new `games/_physics/tests/falling.{60,120}hz.bmfr`, `stack.*`, `joints.*` and `golden/d3d11/*.{png,shot}` (24 images: 12 shots per rate, 60 and 120 Hz: falling 5, stack 3, joints 4), the new physics scene goldens of this task.
5. Open issues: none.

## 2026-11-25 — 1B-12 Job system

1. What changed:
   - `src/job/job.h`, `src/job/job.c` (new): worker pool (min(cores - 1, 7)), bounded MPMC ring of 4 096 cells (Vyukov's algorithm from its published description), workers sleeping on the platform futex semaphore, `bmf_job_parallel_for` with fixed chunks and a participating caller, inline mode for 0 workers.
   - `src/bmf.c`: includes the job module.
   - `src/core/core.{h,c}`: option and flag `--jobs N` (0..7); `bmf_core_run` starts and stops the workers.
   - `src/physics2d/phys_contact.c`: narrowphase manifolds computed by pair index (in parallel from 512 pairs), then the sequential contact merge.
   - `tests/test_job.c` (new: `job.parallel_for`, `physics.jobs.deterministic`); `tests/tests.c`.
   - `src/job/README.md` (rewritten), physics2d README, AGENTS.md flags line, PLAN.md.
2. Test results: `build test` unit 278/278, goldens 61/61, perf 5/5. Determinism: identical hashes at 0, 1, 3 and 7 workers (10 000 ticks, 30 checkpoints), circles2k and bullets1k replays verify at every worker count (16 of 16). Planted bugs caught 6/7, run one at a time (the first background run was killed by the system for low memory): last chunk not clamped, full queue overwrites (hang, stopped by the runner's timeout), chunks counted once too few, inline runs one chunk, cell freed too early, manifold at the wrong index. Test gap closed: `cell freed too early` was missed at first (the ring stops reusing cells after one lap, so every chunk runs on the caller with correct results); `job.parallel_for` now checks that workers still run chunks after the ring wraps (8 of 8 repeated runs pass). Missed: a `static` local shared by all narrowphase jobs (a data race between a store and the next line's read; too narrow for a test to see reliably).
3. Perf (win64 -O2 LTO, 8 threads): circles-2k-pile awake tick p50 1.24..1.26 ms inline, 1.19..1.25 ms with 7 workers (3..5 % faster); bullets-1k unchanged (0.19 ms, too few pairs for the parallel path). Perf phase p99: circles2k 1 358 us (budget 2 000), bullets1k 329 us (budget 1 000).
4. Golden files updated: none.
5. Open issues: the gain is small because only the narrowphase is parallel; proposed follow-up task: parallel solver (graph colouring of contacts and joints with a fixed colour order) and parallel contact merge. Shared mutable state inside a job function (the missed plant) is found only by review; a lint for `static` locals in functions passed to `bmf_job_parallel_for` could catch it.

## 2026-11-25 — 1B-33 Procedural textures

1. What changed:
   - `src/asset/texgen.h`, `src/asset/texgen.c` (new): `bmf_tex_gen_image`; value and gradient noise (`bmf_tex_gen_noise_sample`, own lattice hash, quintic fade, optional periods) and fBm (`bmf_tex_gen_noise`, tileable); linear and radial gradients; anti-aliased SDF shapes (circle, rotated rounded rectangle, star, regular polygon; fill, outline, softness); straight-alpha "over" compositing; the runtime atlas (`bmf_tex_gen_atlas_begin/add/end/release`, `bmf_tex_gen_sprite`, page access) on the shared skyline packer with the baker's extrusion and padding.
   - `src/bmf.c`: includes texgen.
   - `tests/test_texgen.c` (new: `asset.texgen_noise`, `asset.texgen_shapes`, `asset.texgen_atlas`, `asset.texgen_d3d11`); `tests/tests.c`.
   - `tests/golden/d3d11/texgen.atlas.png`, `texgen.sprites.png` (new).
   - `src/asset/README.md`, PLAN.md (1B-33 done, 1B-61 now also publishes texgen), docs/decisions.md (texgen engine side until 1B-61, generated sprite ids).
2. Test results: `build test` unit 282/282, goldens 61/61, perf 5/5 (exit 0). Planted bugs (16, one at a time): 15 caught (missing extrusion, missing padding (a test crash reading outside the page), over ignoring source alpha, linear fade, periods ignored, gradient noise scaling, rect rotation reversed, octaves sharing a seed, uv height, uncut pages, star radii swapped, radial by squared length, outline covering the inside, shape pixel box 1 pixel short, period y from x); 1 equivalent mutant (the even-odd crossing test counting to the left instead of the right: same parity). Test gap closed: the short pixel box was missed by the area checks at first; 40 off-grid circles are now compared with the coverage formula at every pixel.
3. Perf: no per-frame path touched (load time only). The sample atlas (10 images, two 64 x 64 fBm noises of 5 and 6 octaves, gradients, 5 shapes) generates in about 5 ms in the debug test build. Bench budgets unchanged (perf phase p99: circles2k 1 392 us, bullets1k 323 us).
4. Golden files updated: new `tests/golden/d3d11/texgen.atlas.png` (the sample atlas page, CPU output) and `texgen.sprites.png` (its sprites drawn on WARP), the acceptance goldens of this task.
5. Open issues: none new. Games reach procedural textures with 1B-61 (public sprite API), whose scope now includes them.

## 2026-11-30 — 1B-40 wasm build target

1. What changed:
   - `build.c`: `build wasm debug|release <game_dir>` (D-09 plus `--target=wasm32 -msimd128 -mbulk-memory -mnontrapping-fptoint`; debug `-O0 -g`, release `-O2 -flto`; link `--no-entry --import-memory --stack-first -z stack-size=1 MiB --max-memory=2 GiB --allow-undefined-file`), the game always linked in, `wasm_check` (import section: only `env.memory` and the names in imports.txt), the page from the `index.html` template with the memory limits read from the module, `bmf_web.js` and game.pak copied, `out/gen/shaders_web.h` (shader ids), the `wasm` host check in `build test`, usage line.
   - `src/platform/web/web_platform.c`, `web_main.c`, `imports.txt`, `bmf_web.js`, `index.html` (new).
   - `src/bmf.c`: web platform, shader ids and entry includes. `src/core/core.{h,c}`: `bmf_core_run_begin` / `bmf_core_run_end`. `src/debug/replay.c`: the web's recorder state reserve. `src/audio/mixer.c`, `src/gpu/gpu.c`: wasm-only warnings.
   - `src/platform/README.md`, `src/core/README.md`, PLAN.md, docs/decisions.md (memory limits, the run split).
2. Test results: `build test` unit 282/282, goldens 61/61, perf 5/5, host checks api, wasm (hello debug and release) and vtable_slots pass (exit 0). Planted: an undeclared JS import used by the runtime fails the build with `wasm_imports` naming `env.bmf_js_undeclared`; a link without `--import-memory` fails with the env.memory message (a first plant whose function LTO dropped imported nothing, correctly). Node 24 runs both modules: start line, 300 frames, no trap.
3. Perf: no native hot path changed (the core loop is the same calls in the same order). Web numbers (Node, headless, null GPU, hello): release 0.026 ms per frame, debug 0.17 ms; module 85.7 KB release, 638 KB debug.
4. Golden files updated: none.
5. Open issues: none new. Browser runs (Edge headless through the dev server) come with 1B-41/1B-45; the determinism gate with 1B-46.

## 2026-11-30 — 1B-45 Dev server

1. What changed:
   - `tools/serve/serve_core.{h,c}` (new): SHA-1, base64, WebSocket accept key and frames, HTTP request heads, MIME table.
   - `tools/serve/serve_win32.h`, `serve_main.c` (new): the server (static files with COOP/COEP and no-store, WebSocket bridge, file-watch reload), the headless browser launch in a Job object, the stdin reader, control mode.
   - `tools/serve/README.md` (new).
   - `build.c`: the serve tool (`BIN_TOOL_SERVE`, `-lws2_32`), `build serve <game_dir> [flags]`, `run_process_input` (stdin from a file), the `serve` host check, 64 arguments.
   - `src/debug/protocol.{h,c}`: the reader split into `bmf_protocol_feed` / `_feed_end` / `_started`; no reader thread and no blocking poll on the web.
   - `src/platform/web/web_main.c`: `bmf_web_input_buffer`, `_capacity`, `bmf_web_input`, `bmf_web_input_end`. `src/platform/web/bmf_web.js`: the `/ws` bridge (output lines, input between frames, end of input, reload, exit code).
   - `tests/test_serve.c` (new: `serve.sha1_base64`, `serve.websocket_frames`, `serve.http`); `tests/tests.c`; `tools/test/test_main.c` (includes serve_core.c).
   - AGENTS.md (web builds line), `src/debug/README.md`, PLAN.md, docs/decisions.md.
2. Test results: `build test` unit 285/285, goldens 61/61, perf 5/5, host checks api, wasm, serve (Edge and Chrome, 288 lines identical to native) and vtable_slots pass (exit 0). Planted bugs caught 10/10: a SHA-1 round constant, the 126-byte frame boundary, backslash paths, unmasking without the offset, long request lines not flagged (protocol.process), the protocol queue's room off by one (a crash in the serve check), untaken web input dropped, output lines without their newline, the end of input never sent, the web stdout writer dropping a byte.
3. Perf: no runtime hot path changed (the protocol reader's queue logic moved into a function; same work per byte). A control-mode run of hello in headless Edge or Chrome takes about 2 s.
4. Golden files updated: none.
5. Open issues: none. 1B-41 (input, canvas, feature check) can now be verified in the browser.

## 2026-11-30 — 1B-41 Web platform (code done; owner check pending)

1. What changed:
   - `src/platform/web/web_platform.c`: the event ring (256 records) and pad records the page fills, drained by `bmf_platform_poll_events` into platform events (keys, text, mouse move, summed deltas, buttons, wheel, touch and pen slots, focus with held keys and buttons released first, visibility), Standard-mapping gamepads with XInput's dead zones, `bmf_web_key` (key names to numbers), a canvas token for `bmf_platform_window_native`, static asserts pinning the event numbers.
   - `src/platform/web/bmf_web.js` (rewritten, 410 lines): WebGPU feature check with the unsupported page, canvas sizing in physical pixels (ResizeObserver), keyboard by `code`, text, pointer events with capture, wheel, context menu, focus, visibility, gamepad polling, the hidden text field (`bmf.textInput`), `web` request lines (DOM input from the dev server).
   - `src/platform/web/web_main.c`: the protocol input buffer renamed (`web_requests`).
   - `tools/serve/serve_main.c`: `--scale F` (device pixel ratio). `build.c`: the `web_input` host check, release stripping of bmf_web.js.
   - `src/platform/README.md`, `tools/serve/README.md`, AGENTS.md, PLAN.md (1B-41 blocked on the owner's check), docs/decisions.md.
2. Test results: `build test` unit 285/285, goldens 61/61, perf 5/5, host checks api, wasm, serve, web_input (3 runs: Edge and Chrome at scale 1, Edge at scale 2) and vtable_slots pass (exit 0). Planted bugs caught 7/7: pointer coordinates without the device pixel ratio, focus loss releasing nothing, pointer x/y swapped, the canvas sized in CSS pixels, a `web` line sharing its frame with game requests, a held-key bit in the wrong word, a misspelled key name. A first form of the focus plant only failed to compile (an unused function); its `if (0)` form was caught by web_input.
3. Perf: no native path changed. Release bmf_web.js 16 KB (source 23 KB).
4. Golden files updated: none.
5. Open issues: the owner's manual check (hello in desktop Edge and Chrome and Android Chrome) waits for the WebGPU backend (1B-42), since the null GPU draws nothing. The WebGPU-missing page was not exercised by a test (every headless browser here has WebGPU).

## 2026-11-30 — 1B-42 WebGPU backend (goldens done; phone budget pending)

1. What changed:
   - `shaders/webgpu/draw2d.wgsl` (new): the draw2d shader ported from HLSL operation for operation.
   - `src/gpu/webgpu/gpu_webgpu.c` (new): the C half (direct imports for objects, flat descriptor arrays, a per-frame command stream submitted once, readback copies). `src/gpu/gpu.c`: WebGPU dispatch at every backend point. `build.c`: `out/gen/shaders_web.h` with ids and WGSL sources (same shader names required in both folders), `build wasm release --agent`, the `webgpu` host check (five scenes, native and web shots), the serve check's web run with `--no-gpu`.
   - `src/platform/web/bmf_web.js`: device acquisition before start, the GPU executor (objects by slot, WGSL-derived bind group layouts, passes and draws from the stream, async readback with 256-byte row padding and BGRA swizzle), device-lost and validation reporting, file writes to the server, uncaught-error reporting, the bridge handler installed before any await (a race that dropped early requests), setTimeout frames when headless, `web gpu`. `src/platform/web/web_platform.c`: file writes through the server. `imports.txt`: 12 new imports.
   - `src/core/core.{h,c}`: `bmf_core_capture_begin/_end`; the web chooses WebGPU; the start line names it. `src/debug/shot.{h,c}`: `bmf_shot_begin/_finish`. `src/debug/protocol.c`: deferred `shot` responses.
   - `tools/serve/serve_main.c`: `f` file messages, 1 GiB on-demand client buffers, SwiftShader without `--disable-gpu`.
   - `tools/test/golden.c`: `test_golden_image_backend`. `tests/test_webgpu.c` (new: `webgpu.goldens`), `tests/tests.c`. `tests/golden/webgpu/webgpu.{hello,physics_falling,physics_stack,physics_joints,sprites10k}.png` (new). `tests/bench/sprites10k/game.c`: a striped texture.
   - READMEs (gpu, platform, debug, core, serve), AGENTS.md, PLAN.md (1B-42 blocked on the phone measurement), docs/decisions.md.
2. Test results: `build test` unit 286/286, goldens 61/61, perf 5/5, host checks api, wasm, serve, web_input, webgpu (10 shots) and vtable_slots pass (exit 0). Web vs WARP: shapes, text and physics debug draw at most 3 per channel apart, sprites at most 10. Planted bugs caught 8/8: coverage offset, transposed sprite uv (after the bench texture lost its symmetry: first missed), no BGRA swizzle, premultiplied blend as straight, readback rows not unpadded (needs the 300-pixel-wide scene), clear color red/blue swapped, stroke and softness swapped, pipeline blend/cull words swapped.
3. Perf: native unchanged (sprites10k draw p99 103 us, flush 103 us; circles2k tick p99 1 292 us; bullets1k 326 us). Web (desktop Edge, release-agent wasm, SwiftShader): sprites-10k draw p50 0.145 ms, draw2d_flush p50 0.27..0.38 ms with the upload, about 0.5 ms; sprites10k release-agent module 188 KB.
4. Golden files updated: new `tests/golden/webgpu/webgpu.hello.png`, `webgpu.physics_falling.png`, `webgpu.physics_stack.png`, `webgpu.physics_joints.png`, `webgpu.sprites10k.png`: the per-backend goldens of this task (hello re-recorded once at 300x170 to exercise row padding, sprites10k once after its striped texture).
5. Open issues: the mobile-web budget needs the owner's phone (SPEC §12.3: < 2 ms on a mid-range 2023 Android phone). Hardware-adapter runs in headless Edge are not part of the tests.

## 2026-11-30 — 1B-43 Web audio (owner check pending) and 1B-62 Protocol `audio` command

1. What changed:
   - `src/platform/web/web_audio.c` (new): the web audio device: renders the mixer ~40 ms ahead of the AudioWorklet (every frame and from a 10 ms page timer), null mode while the context does not run; moved out of `web_platform.c`. `src/platform/web/web_main.c`: the pump after each frame, `bmf_web_audio_pump`. `imports.txt`: `bmf_js_audio_status`, `bmf_js_audio_push`. `src/platform/platform.h`: `BMF_AUDIO_MODE_WEB`.
   - `src/platform/web/bmf_web.js`: the AudioWorklet processor (inline Blob), AudioContext at 48 kHz, resume on the first gesture, the 10 ms audio timer, `web audio` (context state, frames sent and played, underruns, frame gaps).
   - `src/debug/protocol.c`: the `audio` command (stream, mixer and sfx counters; mixer counters zero while no stream is open). `tests/test_protocol.c`: `protocol.audio`; help and unknown-command texts list `audio`. `tests/tests.c`.
   - `tools/serve/serve_main.c`: `--autoplay-policy=no-user-gesture-required`. `build.c`: the `web_audio` host check.
   - `games/_assets/game.c`: plays its sound every 30 ticks.
   - SPEC §11.2 (`audio` row), AGENTS.md, platform and debug READMEs, PLAN.md, docs/decisions.md.
2. Test results: `build test` unit 287/287, goldens 61/61, perf 5/5, host checks api, wasm, serve, web_input, webgpu, web_audio (11 sounds, 0 underruns in 5 s) and vtable_slots pass (exit 0). Planted bugs caught 3/3 (never rendering ahead, the running flag inverted, audio mode names shifted). A first full run failed `protocol.audio` because an earlier test left mixer counters behind; `audio` now reports none while no stream is open.
3. Perf: a 5-minute session of `_assets` in headless Edge (release-agent): 605 sounds, 7 underrun quanta (about 19 ms of silence) during frame stalls of the headless browser (59 frame gaps over 40 ms, the longest 928 ms); without the 10 ms timer a one-minute run had 3 573 quanta, with it 3.
4. Golden files updated: none.
5. Open issues: the 1B-43 acceptance (no underruns over 5 minutes at a steady 60 fps) needs the owner's run in a normal browser. Incident: the disk filled up during this task (0 bytes free, not caused by this project: ours was about 240 MB) and truncated `tests/test_protocol.c` mid-write; it was rebuilt by replaying every recorded change since its last full write from the session transcript, checked against 176 lines captured earlier in the session, and its tests pass.

## 2026-11-30 — 1B-46 Cross-platform determinism gate

1. What changed:
   - `build.c`: `golden_wasm_gate` (after the native golden runner, not with `--update-golden`): builds every game and bench scene with replays as release wasm with the agent tools, copies `tests/*.bmfr` next to it and verifies each with `serve --test -- --replay tests/<file> --verify --headless`; lines `golden.<g>.<replay>.wasm` and a `wasm_goldens` summary.
   - `tools/serve/serve_main.c`: `--test` (browser and bridge without the protocol; stdin not read). `src/platform/web/bmf_web.js`: fetches the `--replay` file before start.
   - `games/_math/` (new): `game.c` (14 math functions over 1 000 inputs each per tick, folded into per-function hashes in the state), `tests/math.script`, `tests/math.60hz.bmfr`, `tests/math.120hz.bmfr`.
   - `tools/test/README.md`, `tools/serve/README.md`, AGENTS.md, PLAN.md, docs/decisions.md.
2. Test results: `build test` unit 287/287, goldens 64/64, wasm goldens 16/16 (about 62 s), perf 5/5, host checks api, wasm, serve, web_input, webgpu, web_audio and vtable_slots pass (exit 0). Planted: `bmf_fast_sinf` in hello's tick caught by the lint; an evaluation-order divergence re-recorded natively passes natively and fails both wasm verifications; a corrupted replay fails on wasm (exit 1, `replay_corrupt`); a raw float-to-int cast is trapped by UBSan in the native debug recording.
3. Perf: no runtime code changed. `_math` release wasm 194 KB.
4. Golden files updated: new `games/_math/tests/math.60hz.bmfr` and `math.120hz.bmfr`, the recordings of the new math scenario (restored byte for byte after the planted-divergence run, which re-recorded them temporarily).
5. Open issues: none.

## 2026-12-01 — 1B-64 `--help` flag

1. What changed:
   - `src/core/core.c`, `core.h`: one flag table (`CORE_FLAGS`: name, value placeholder, description) feeding `bmf_core_print_help` and the unknown-argument message (which now lists `--size WxH`, `--jobs N`, `--help` too and points to `--help`); `bmf_core_options.help`; `--help` anywhere wins over every other argument.
   - `src/platform/win32/win32_main.c`, `src/platform/web/web_main.c`: print the help and exit 0 before the game is resolved (native without game.dll too; web `?help`).
   - `build.c`: host check `help` (native `--help`, `--seed x --help`, `--bogus`, web `?help` through `serve --test`); `build` usage points to `game.exe --help`.
   - `tools/serve/serve_main.c`: the listening line says `"mode":"test"` in test mode.
   - `tests/test_core.c`: `--help` parse cases and the full unknown-argument message.
   - SPEC §11.1, AGENTS.md, `src/core/README.md`, `tools/serve/README.md`, PLAN.md, docs/decisions.md.
2. Test results: `build test` unit 287/287, goldens 64/64, wasm goldens 16/16, perf 5/5, host checks api, wasm, serve, help, web_input, webgpu, web_audio, vtable_slots pass (exit 0). Planted 4/4 caught: a flag dropped from the table, `--help` exiting 1, the web entry not printing, `--help` recognized only as the first argument.
3. Perf: startup only (argument parsing); no hot path touched.
4. Golden files updated: none.
5. Open issues: none.

## 2026-12-01 — 1B-63 Golden script `expect PATH VALUE`

1. What changed:
   - `src/debug/protocol.c`, `protocol.h`: `expect PATH VALUE` (the value text `get` prints must equal VALUE; error `expect_failed` with `PATH: expected E, actual A`; a match is recorded).
   - `src/debug/replay.c`, `replay.h`: record 0x04 (path, value text) between ticks, format version 2 (version 1 still read); the player checks it under `--verify` and stops with `{"event":"replay","verify":"expect_failed","tick":T,"path":P,"expected":E,"actual":A}`; `bmf_replay_note_expect`.
   - `tools/test/golden.c`: failing-script fixtures (`tests/fixtures/golden/<game>.<stem>.script` with `# fails: TEXT`, test `golden.fixture.<game>.<stem>`); header documents `expect`.
   - `tests/fixtures/golden/hello.expect_fail.script` (new), `games/hello/tests/bounce.script` (six `expect` lines), `tests/test_replay.c` (`replay.expect`), `tests/test_protocol.c` (help and command list), `tests/tests.c`.
   - SPEC §11.2 and §11.4, AGENTS.md, `src/debug/README.md`, `tools/test/README.md`, PLAN.md, docs/decisions.md.
2. Test results: `build test` unit 288/288, goldens 65/65 (with `golden.fixture.hello.expect_fail`), wasm goldens 16/16, perf 5/5, all 8 host checks pass (exit 0). Planted 4/4 caught: the player skipping expectations, `expect` never failing, expectations not recorded, a doctored hello replay (native and wasm verification fail with `expect_failed`).
3. Perf: replay recording and playing only (debug and agent builds); no runtime hot path.
4. Golden files updated: `games/hello/tests/bounce.60hz.bmfr` and `bounce.120hz.bmfr`, re-recorded because the script gained `expect` lines (the replays now carry them, version 2); the six hello images and sidecars were rewritten unchanged.
5. Open issues: none.

## 2026-12-01 — 1B-60 Public synth API

1. What changed:
   - `src/bmf.h`: `bmf_sfx_wave`, `bmf_sfx_desc`, `bmf_sfx_preset_id`, `bmf_sfx_preset`, `bmf_sfx_preset_name` (moved from synth.h, names unchanged), `BMF_SFX_MAX_SOUNDS`, `i32 bmf_sfx_bind(cx, sound, desc)`; `API.md` regenerated (32 042 tokens).
   - `src/audio/synth.h`: the engine side only (`bmf_sfx_bake`, `bmf_sfx_frame_count`).
   - `src/core/core.c`, `core.h`: `bmf_sfx_bind` (init only, bakes on `cx->level`, binds, marks the id), `bmf_core_sound_is_bound`; `BMF_CORE_MAX_SOUNDS` = `BMF_SFX_MAX_SOUNDS`.
   - `src/asset/asset.c`: a pak whose sound ids include a bound id is refused.
   - `games/_assets/game.c`: bakes a coin in init and plays it.
   - Tests: `core.sfx_bind`, `core.sfx_bind_asset_id` (expected crash), the clash in `asset.load`.
   - SPEC §14.2, AGENTS.md, `src/audio/README.md`, `src/core/README.md`, `src/asset/README.md`, PLAN.md, docs/decisions.md.
2. Test results: `build test` unit 290/290, goldens 65/65, wasm goldens 16/16, perf 5/5, all 8 host checks pass (exit 0; `web_audio` now counts 20 plays with the coin). Planted 4/4 caught: binding skipped, the pak check removed, baking onto the frame arena, the asset-id assert removed.
3. Perf: load time only (a bake is about 3.3 ms per second of sound, release); no per-frame cost.
4. Golden files updated: none.
5. Open issues: none.

## 2026-12-01 — 1B-61 Public sprite API

1. What changed:
   - `src/bmf.h`: `bmf_draw_sprite(layer, sprite, center, size, rotation, tint)`, `bmf_sprite_size`; the generated-texture API (`bmf_tex_image`, `bmf_tex_gen_image/_noise_sample/_noise/_gradient/_shape`, their descs and kinds, `bmf_tex_gen_atlas_add`, `BMF_TEX_GEN_ID_BASE`, `_MAX_TEXTURES`, `_MAX_SIZE`) moved from texgen.h; API.md 35 456 tokens.
   - `src/asset/asset.c`: the two public sprite calls (pak or generated lookup). `src/asset/texgen.{h,c}`: engine side only, plus `_upload`, `_unload`, `_open`; pages premultiplied.
   - `src/core/core.c`, `core.h`: a generated-texture batch around every init (own `texgen` arena), upload on display open, unload on close.
   - `src/draw2d/draw2d.{h,c}`: the textured quad renamed `bmf_draw_texture` (callers in tests and sprites10k).
   - `shaders/d3d11/draw2d.hlsl`, `shaders/webgpu/draw2d.wgsl`: sprite texels are premultiplied.
   - `tools/bake/bake.c`, `src/asset/pak.h`: premultiplied atlas pages, pak version 2.
   - `build.c`: the arena reserves 8 GiB and commits 64 MiB steps (a rebuild of everything needed 281 MiB, over the old 256 MiB).
   - `games/_assets/game.c` (draws its sprites and two generated textures), `games/_assets/tests/sprites.script` (new).
   - Tests: `tests/test_bake.c`, `test_texgen.c`, `test_asset.c` (premultiplied pages, pak version), `test_draw2d.c` (rename).
   - SPEC §14.3, AGENTS.md, `src/asset/README.md`, `asset.h`, `src/draw2d/README.md`, PLAN.md, docs/decisions.md.
2. Test results: `build test` unit 290/290, goldens 69/69, wasm goldens 18/18, perf 5/5, all 8 host checks pass (exit 0). WebGPU shot of `_assets` matches the WARP golden by eye. Planted 5/5 caught: no extrusion in the baker, straight-alpha generated pages, no upload after init, a wrong sprite lookup, double texel alpha in the shader.
3. Perf: draw2d hot path unchanged (one more branch in the sprite pixel path; sprites10k perf budget passes; WebGPU sprites10k host check passes). Load time: one premultiply per atlas texel.
4. Golden files updated: new `games/_assets/tests/sprites.{60,120}hz.bmfr` and `golden/d3d11/sprites.{60,120}hz.sprites.{png,shot}` (the 1B-61 acceptance image); `tests/golden/d3d11/texgen.atlas.png` (pages are now premultiplied bytes) and `texgen.sprites.png` (soft edges no longer darkened by straight-alpha filtering).
5. Open issues: none.

## 2026-12-01 — 1B-44 Web input polish (code done; owner checklist pending)

1. What changed:
   - `src/bmf.h`: `bmf_touch_button_state`, `bmf_touch_stick`, `bmf_touch_button`, `bmf_draw_touch_stick`, `bmf_draw_touch_button`, `bmf_request_fullscreen`; API.md 36 543 tokens.
   - `src/input/input.c` (the helpers), `src/draw2d/draw2d.c` (their drawing).
   - `src/platform/web/web_platform.c`, `imports.txt` (`bmf_js_fullscreen`), `bmf_web.js` (fullscreen with retry; `touchmove`, `dblclick`, `gesturestart` refused), `index.html` (no zoom, no overscroll, no selection or tap highlight); `src/platform/win32/win32_window.c` (fullscreen no-op).
   - `games/_touch/` (new): `game.c`, `tests/controls.script` and its replays and shots.
   - `tests/test_input.c` (`input.touch_controls`), `tests/tests.c`.
   - AGENTS.md, `src/input/README.md`, `src/platform/README.md`, PLAN.md (with the owner checklist), docs/decisions.md.
2. Test results: `build test` unit 291/291, goldens 76/76, wasm goldens 20/20, perf 5/5, all 8 host checks pass (exit 0). In headless Edge through `serve --control`, DOM touches at the controls' screen positions give stick (0.5, 0) and one press; a fullscreen tap without a gesture is refused quietly. Planted 2/2 caught: the stick not clamped (unit test), `pressed` from `down` (unit test after adding the held case; the 120 Hz golden and its wasm replay caught it first).
3. Perf: none (helpers are O(pointers), called by games).
4. Golden files updated: new `games/_touch/tests/controls.{60,120}hz.bmfr` and `golden/d3d11/controls.{60,120}hz.{stick,button}.{png,shot}` (the new touch test game).
5. Open issues: the acceptance is the owner's Android Chrome checklist (PLAN 1B-44 note). Pointer lock is left out (no relative mouse motion in `bmf_input`; proposed for Phase 2).

## 2026-12-01 — 1B-50 Port target selection (owner choice pending)

1. What changed: `docs/port/candidates.md` (new): LOC of 15 bounce-family games, the two smallest (Bounceback, FluidBall) with gameplay, parity checklists, tests and porting risks, the framework gaps they expose, and the recommendation (Bounceback). PLAN.md.
2. Test results: no code changed.
3. Perf: none.
4. Golden files updated: none.
5. Open issues: O-4 (the owner picks the game); then the TS baseline measurements and `docs/port/<game>.md`.

## 2026-12-01 — 1B-50 Port target selection (done: InfiniteBounce)

1. What changed: `docs/port/infinitebounce.md` (new: parity checklist, framework gaps, baseline), `docs/port/baseline.mjs` (new: the headless-Chrome measurement harness, Node and the DevTools protocol, not part of the build), `docs/port/candidates.md` (the decision), PLAN.md (O-4 and 1B-50 done), docs/decisions.md (O-4).
2. Test results: no framework code changed. Baseline: 3 runs each of the `?demo` autopilot run and the title screen, 30 s each; the TS sources type-check and build (`vite build` into a scratch folder; nothing written in the InfiniteBounce repo).
3. Perf (the TS original, headless Chrome, i9-14900K): CPU work per frame p50 0.6 to 0.8 ms, p99 1.5 to 1.6 ms; heap 2.8 to 5.1 MB; bundle 185.7 kB (61.6 kB gzip); first contentful paint 1.16 to 1.29 s.
4. Golden files updated: none.
5. Open issues: the gaps listed in `infinitebounce.md` (persistent save storage, additive blending, clipping, music sequencing, in-game UI, the UTC date input, f64 math, haptics) need decisions during 1B-51; phone baseline for the owner.

## 2026-12-01 — 1B-51 Port implementation, stage A (simulation)

1. What changed: `games/infinitebounce/` (new): `game.c` (run flow, fields, actions, debug view), `ib_world.c` (tuning, paces, content, state, Mulberry32, geometry, loadout), `ib_gen.c` (generator, every authored module, validateChunk, difficulty, biomes and forks), `ib_step.c` (fixed step, materials, contacts, enemies, hazards, pickups, choices, autopilot); 10 golden scripts; docs/friction.md, PLAN.md.
2. Test results: `build test` (agent's run) unit 291/291, goldens 97/97, perf 5/5, exit 0; re-checked: `golden.infinitebounce` 17/17 and its 10 wasm replays identical to win64. Parity with the original TS sim (bundled and run side by side): module sequences identical for 8 seeds over 30 s; seed 42's starting world identical; the dash's vx exact; autopilot seeds 1, 4, 12 within hundredths of a pixel after 35 s (all four past 180 m, 0 fallbacks); seed 9 dies on the same step; seed 1's first cards at the same tick. Longer runs drift (f32 against f64).
3. Perf: tick mean 1.6 us, p99 2.1 us (debug, autopilot, 2 400 ticks); the original's whole frame (sim + Canvas) was p99 1.5 ms in Chrome.
4. Golden files updated: new `games/infinitebounce/tests/{world,idle,dash,autopilot_1,autopilot_4,autopilot_12,autopilot_30,choice,death,play}.120hz.bmfr` and 7 shots (the port's tests).
5. Open issues: friction items logged (AXIS2 diagonal normalization, `-Wshadow` only in static builds, no reflection stride, f32 range); hitstop, ghosts, practice and daily seeds, pointer steering and touch buttons are for later stages.

## 2026-12-01 — 1B-51 stage B (playable input and camera)

1. What changed: `games/infinitebounce/` (`game.c` run kinds, pointer drag and zones steering in a 640x360 touch field, touch Brake and Dash buttons with pointer ownership, tappable cards, the original's camera (look-ahead, zoom, punch-in, shake, tilt), HUD scaling; `ib_gen.c` the practice yard; `ib_step.c` event bits and respawns; `ib_world.c` FNV-1a and practice texts); 5 new golden scripts; docs/friction.md.
2. Test results: `build test` (agent's run) unit 291/291, goldens 106/106, perf 5/5, exit 0; re-checked `golden.infinitebounce` 26/26 and 15 wasm replays identical. Web: headless shot matches native distance at step 240; DOM touch drag steers 0.962 at +50 CSS px; DOM touch on Brake owns the pointer and never steers. Daily (2026-12-01) run seed 1836208280 and its autopilot death step equal the original's.
3. Perf: not measured (stage G).
4. Golden files updated: new `drag`, `zones`, `touch`, `practice`, `daily` replays and shots; all 10 stage A replays and 7 shots re-recorded because the state block grew (camera, input, event fields: new hashes; every expect value unchanged) and the shots now show the new camera at 960x540.
5. Open issues: friction items (touch layout anchoring, button ownership, date input, pointer camera before the first step, presentation state hashed).

## 2026-12-01 — 1B-51 framework support: persistent save and the UTC date

1. What changed: `src/bmf.h` (`BMF_SAVE_MAX_SIZE`, `bmf_save_read` (init only), `bmf_save_write`, `bmf_utc_day` (init only)); `src/core/core.{h,c}` (the calls, `--save FILE`, `--utc-day YYYYMMDD`, `bmf_core_civil_day`; saves off in headless and replay runs unless `--save`, day 0 when headless unless `--utc-day`); `src/platform/platform.h`, `win32/win32_core.c` (`<exe folder>/save/<game>.sav`, atomic), `web/web_platform.c`, `imports.txt`, `bmf_web.js` (localStorage `bmf-save:<game>`, base64); `build.c` help check (14 flags); `tests/test_core.c` (`core.save`, two new flag errors); API.md (37 304 tokens).
2. Test results: `build test core`: 14/14 with host checks api, wasm, help (14 flags) passing; the full run comes with stage D.
3. Perf: none (load and event time only).
4. Golden files updated: none.
5. Open issues: web save persistence is verified with the port in stage D.

## 2026-12-01 — 1B-51 stage D (screens, meta progression, saves) and the -Wshadow fix

1. What changed: `games/infinitebounce/ib_meta.c` (new: meta record and versioned save, catalogs, ranks and rewards, challenges, contracts and streak, mastery, workshop, commitRun), `ib_ui.c` (new: every screen as rows built from the state, panel drawing), `game.c` (flow, menu input, save read and write, `bmf_utc_day`, settings applied); all scripts start from the title now; new `ranks`, `contracts`, `workshop`, `settings`, `screens` scripts. `build.c`: static builds ignore -Wshadow for the game include (a game local named like an engine global broke only wasm and release builds, twice). docs/friction.md.
2. Test results: `build test` (agent's run) unit 292/292, goldens 122/122, perf 5/5, exit 0; re-checked `golden.infinitebounce` 40/40, 20 wasm replays identical. Checked against the original's TS functions: seed 9's commitRun (24 echoes, 78 XP), the contract hands for two days, the loadout after Agile plus Emergency Brake Mk II. Saves: native `--save F` round trip (712 bytes); web localStorage written and read after a page reload. -Wshadow: hello with locals `core` and `input` builds for wasm release and win64 release.
3. Perf: not measured (stage G).
4. Golden files updated: new `ranks`, `contracts`, `workshop`, `settings`, `screens` replays and shots; every earlier infinitebounce replay and shot re-recorded (the game opens on the title, the state layout grew; stage A and B expect values unchanged); `death.120hz.fallen.*` replaced by `death.120hz.results.*`.
5. Open issues: scripts cannot pass flags; ghost, telemetry, in-run contract callouts, flash and audio volumes for later stages.

## 2026-12-01 — 1B-51 stage E (audio)

1. What changed: `games/infinitebounce/ib_audio.c` (new: every sound baked as a `bmf_sfx_desc` from the original's oscillators and sweeps, note banks for pitched voices, a 16-slot delayed-note queue, the 96 BPM eighth-note sequencer on ticks ceil(75k/2) with per-biome root and scale and intensity layers), `game.c` (event-to-sound mapping as Game.ts `feel`, UI sounds, audio counters reflected), event bits in `ib_step.c`, `ib_gen.c`, `ib_world.c`; `audio.script`; docs/friction.md.
2. Test results: `build test` unit 292/292, goldens 124/124, wasm goldens 41/41, perf 5/5, all 8 host checks pass (exit 0; my run, the agent's was killed for low memory in the perf phase). Native 30 s autopilot: 159 plays, 0 silent, 0 dropped, distance unchanged; web windowed: mode web, 48 kHz stereo, 0 underruns, 58 plays, 0 silent (after a key gesture).
3. Perf: debug startup bakes about 9 MB of note banks in 0.62 s (no pitch in `bmf_sfx_play`; being fixed next).
4. Golden files updated: new `audio.120hz.bmfr`; the 20 other infinitebounce replays re-recorded (the state grew: audio queue, counters, UI sound flags; every expect value unchanged; all 40 shots byte-identical).
5. Open issues: friction items (pitch, buses, delayed play, WAV export, ramps); no WAV listening files yet.

## 2026-12-01 — 1B-51 framework support: pitched plays, bus volumes, additive blend

1. What changed: `src/bmf.h`, `src/core/core.c`: `bmf_sfx_bus`, `bmf_sfx_play_ex(cx, sound, volume, pan, pitch 0.25..4, bus)`, `bmf_sfx_set_bus_volume(bus, volume)` (ramped, reaches playing sounds, reset per run, applied to a stream opened later). `src/bmf.h`, `src/draw2d/draw2d.{h,c}`: `bmf_draw_blend`, `bmf_draw_set_blend` (ADD like canvas "lighter"; the sort key's pipeline field: NORMAL before ADD within a layer; every frame starts NORMAL; one GPU pipeline per blend and format). Tests `core.sfx_play_ex`, `draw2d.blend_null`. API.md 38 039 tokens (target 40 000: 2k left). InfiniteBounce audio now plays one baked note per voice at a pitch, with music and sfx buses from its settings.
2. Test results: `build test core.sfx` 5/5, `build test draw2d` 19/19, `build test core` 15/15 (agent), `golden.infinitebounce` 41/41 (agent).
3. Perf: InfiniteBounce baked audio 6.9 MB to 0.5 MB, debug startup bake 0.62 s to 0.03 s.
4. Golden files updated: 18 InfiniteBounce replays re-recorded (the delayed-note queue stores volumes without the bus factor; every expect value unchanged; dash, touch, daily replays and all 40 shots byte-identical).
5. Open issues: no clipping or scissor in the GPU layer and no render-to-texture (the port approximates); API.md close to its token target.

## 2026-12-01 — 1B-51 stage F (visual parity) and stage G (measurements)

1. What changed: `games/infinitebounce/ib_draw.c` (new: all rendering: biome palettes, parallax layers, celestials, weather, crossfade; world look; ball effects; particles and screen effects; HUD), `ib_fx.c` (new: the effect state, advanced in tick with its own Mulberry32), `ib_look.c` (new: draw.ts LOOKS tables), `game.c` (generated textures in init, feel/advance mapping); new `biomes` and `effects` scripts and a `death.flash` shot. `docs/port/baseline.mjs` (wasm MIME, extra Chrome flags, F8, first game frame, wasm memory), `docs/port/infinitebounce.md` (port measurements, status). `src/bmf.h`, web and win32 platforms: `bmf_vibrate(ms)` (web navigator.vibrate; native no-op); API.md 38 177 tokens. docs/friction.md.
2. Test results: `build test` unit 294/294, goldens 142/142, wasm goldens 43/43, perf 5/5, all 8 host checks pass (exit 0; before `bmf_vibrate`, which builds for win64 and wasm). WebGPU and WARP shots of the same state match by eye.
3. Perf: headless Chrome, same harness and session: CPU work per frame port p50 0.3 ms, p99 1.0 to 1.2 ms against the original's p50 0.5 to 0.7 ms, p99 1.2 to 1.9 ms; main thread 0.7 ms against 1.2 to 1.7 ms per frame; first game frame 1.2 s against 1.4 s; download 146.4 kB gzip against 61.6 kB plus fonts; memory: wasm linear memory 198.5 MB (a regression: reservations below the highest commit become real memory on the web; proposal to the owner). Native release: game.exe 496.6 kB; null-backend draw p99 85 us, flush p99 32 us, tick p99 1.9 us.
4. Golden files updated: every infinitebounce shot and replay re-recorded in stage F (the effect state joined the state block; the whole view is new; expect values unchanged); new `biomes` (10 shots), `effects` (2 shots), `death.flash`.
5. Open issues: clipping and render-to-texture approximated; web memory; haptics and the personal-best ghost being finished.

## 2026-12-01 — 1B-51 Port implementation (done)

1. What changed: `games/infinitebounce/` haptics (`bmf_vibrate` where the original buzzes, with the haptics setting) and the personal-best ghost (recorded every 0.1 s, the best run's first 2 000 samples in the save (version 2, about 25.5 KB), drawn as the original's dashed path and ghost ball); `ghost.script`. `docs/port/infinitebounce.md` (status), PLAN.md (1B-51 done).
2. Test results: `build test` unit 294/294, goldens 144/144, wasm goldens 44/44, perf 5/5, all 8 host checks pass (exit 0).
3. Perf: as in stage G (docs/port/infinitebounce.md).
4. Golden files updated: new `ghost.120hz.bmfr` and `golden/d3d11/ghost.120hz.ghost.png`; all 24 infinitebounce replays re-recorded (the ghost samples joined the simulation state; expect values unchanged); `death.120hz.results.png` and `ranks.120hz.ranks.png` changed (the finished run is a new best on the same seed, so its ghost now shows behind the results, as in the original).
5. Open issues: web memory (198.5 MB of wasm linear memory) for the owner; Phase 1b completes when the owner's checks of 1B-22, 1B-41, 1B-42, 1B-43 and 1B-44 are in.

## 2026-12-01 — 1B-52 Phase 1 retrospective

1. What changed: `docs/retrospective-phase1.md` (new: friction triage into Phase 2 API changes, spec amendment proposals, LOC and time against the plan), docs/friction.md (statuses), AGENTS.md (four documentation fixes: pointer line after a `step` in scripts, `profile` in headless control mode, busy voices on the null audio device, saves and the date in headless runs), PLAN.md.
2. Test results: documentation only (the last full `build test` passed: unit 294/294, goldens 144/144, wasm goldens 44/44, perf 5/5, 8 host checks).
3. Perf: none.
4. Golden files updated: none.
5. Open issues: the spec amendment proposals in the retrospective (owner, R8); Phase 1b completes with the owner's checks of 1B-22, 1B-41, 1B-42, 1B-43, 1B-44.

## 2026-12-01 — Owner decisions on the 1B-52 proposals (delegated), web memory fix, API split, audio device test

1. What changed: decisions recorded in docs/decisions.md (D-39 amended; API-texgen.md split; accepted for Phase 2: presentation block outside the hash, per-layer scissor, recorded view size). `src/base/base_memory.c`, `src/bmf.h`, SPEC D-39: default arena budgets 8 / 16 / 12 / 4 + 4 MiB on every target (were 64 / 64 / 32 / 16 + 16); a budget panic names the arena and its use. `src/debug/shot.c`, `shot.h`, README: shots use their own arena (reserved on first use), not the game's permanent arena. `build.c`: module file `API-texgen.md` for the "Generated textures" section (new section header in bmf.h); AGENTS.md mentions it. `games/infinitebounce/game.c`: declared budget (permanent 1, level 4, frame 8, scratch 1 MiB). `tests/test_platform_audio.c`: `platform.audio.device` checks the rate between two snapshots after a 200 ms warm-up and the start latency separately (this machine now has a 44.1 kHz output device; the old check counted the device's 31 ms start latency as lost frames). docs/port/infinitebounce.md (memory).
2. Test results: `build test` unit 294/294 (platform.audio 4/4 with a real device, 3 of 3 repeated runs of `platform.audio.device` pass), goldens 144/144, wasm goldens 44/44, perf 5/5, all 8 host checks pass (exit 0).
3. Perf: InfiniteBounce web memory 198.5 MB to 21.6 MB (46.6 MB with the defaults alone); CPU per frame unchanged (p50 0.3 to 0.4 ms, p99 1.0 to 1.1 ms). API.md 35 474 tokens, API-texgen.md 3 092.
4. Golden files updated: none.
5. Open issues: the 1B-22 soak runs now on this machine's device; the device unplug or switch stays a manual step for the owner.

## 2026-12-01 — Phase 2 detailed plan

1. What changed: PLAN.md §6 "Phase 2" (13 tasks in milestones M12 to M18: engine follow-ups accepted from the retrospective (presentation block, scissor, recorded view size and touch ownership, script flags, smaller agent items), three agent-built games from API.md only, TTF and MSDF text, streaming music, GPU timestamps, AVX2 for measured kernels, API review and the v1 freeze) and the tracker.
2. Test results: documentation only.
3. Perf: none.
4. Golden files updated: none.
5. Open issues: none.

## 2026-12-01 — 1B-22 audio soak on a real device

1. What changed: PLAN.md (1B-22 evidence; only the physical unplug or switch remains for the owner).
2. Test results: `test.exe --audio-soak 600`: 600 s, 28 799 238 frames, 0 underruns, 1 open, period 480 frames, wake max 17.2 ms, render max 78 us, exit 0; `platform.audio` 4/4.
3. Perf: render max 78 us per 10 ms period.
4. Golden files updated: none.
5. Open issues: the physical device change (owner).

## 2026-12-01 — 2-01 Presentation block outside the hash (done)

1. What changed: `src/bmf.h` (`bmf_game_desc.present_size`, `present_fields`, `present_field_count`, `present` callback; `bmf_ctx.present`), `src/core/core.{h,c}` (the block in its own pages, zeroed at start and resets, kept on reload unless its layout changed, PRESENT phase after every tick, `cx->present` in draw only, no-access pages around tick in native debug builds, `bmf_core_reflect_present`, `bmf_core_reflect_for`, `bmf_core_present`), `src/platform` (`bmf_platform_protect`: VirtualProtect natively, nothing on the web), `src/debug/protocol.c` (get, set (not recorded), watch, expect, dump with a "present" object), `replay.c` (expectations), `snap.c` (snapshots carry the block); tests `protocol.present`, `protocol.present_read_in_tick`; `games/infinitebounce` (presentation state moved); AGENTS.md, core README, docs/friction.md, PLAN.md. Also PLAN 1B-22 corrected: the earlier audio device was the Remote Desktop session's redirected endpoint, not local hardware.
2. Test results: `build test` unit 295/296, goldens 144/144, wasm goldens 44/44, perf 5/5, all 8 host checks pass; the one failure is `gpu.d3d11_surface_present` (0 of 10 presents shown), caused by the machine now running in a Remote Desktop session (occluded presents), not by this change (it passed in every earlier run today on the console session).
3. Perf: InfiniteBounce state block 160 536 to 127 100 bytes (hashed and recorded every checkpoint); one extra callback per tick.
4. Golden files updated: all InfiniteBounce replays re-recorded (the state shrank, new layout hash); all 34 InfiniteBounce PNGs byte-identical.
5. Open issues: `present` is not called after init (friction); `gpu.d3d11_surface_present` needs a console session or a visible RDP window.

## 2026-12-01 — 2-02 Scissor rectangles (engine side; InfiniteBounce still to move over)

1. What changed: `src/gpu/gpu.h` (`bmf_gpu_scissor`, `bmf_gpu_draw_desc.scissor` with w = 0 off, `bmf_gpu_stats.scissor_changes`), `src/gpu/gpu.c` (validation inside the target, off resolved to the whole target, backend called only on change), `src/gpu/d3d11/gpu_d3d11.c` (scissor always enabled in the rasterizer state, whole target at begin_pass, `RSSetScissorRects` on change), `src/gpu/webgpu/gpu_webgpu.c` + `src/platform/web/bmf_web.js` (op 6, `setScissorRect`), `src/draw2d/draw2d.{h,c}` (stateful clips like the blend: a layer's following submits get the clip; each distinct pixel box of the frame has an index 1..255 in the sort key, now layer(8) | pipeline(4) | clip(8) | texture(12) | depth(16) | seq(16); runs split on pipeline, clip and texture; a 256th box fails, counted in `stats.clip_overflows`, and the layer's submits are dropped until its next set/clear), `src/bmf.h` (`bmf_draw_set_clip`, `bmf_draw_clear_clip`), `API.md`, `games/_clip` (new scene: five clips, three one after the other on one layer), `build.c` (webgpu scene `clip`), tests (`gpu.validation_scissor_outside`, `gpu.d3d11_scissor_pixels`, `draw2d.clip_null`, `draw2d.d3d11_clip`, `webgpu.goldens` scene `clip`), READMEs of src/gpu and src/draw2d, PLAN.md, docs/friction.md. A first version with one clip per layer per frame (assert when changed after the layer had shapes) was replaced the same day: InfiniteBounce needs a clip per platform, zone and hazard on one layer.
2. Test results: `build test` unit 298/300, goldens 145/145, wasm goldens 44/44, perf 5/5, all 8 host checks pass. Failures: `gpu.d3d11_surface_present` (known: Remote Desktop session, occluded presents) and `physics.island.pile_sleeps` (a timing check, 78 % less time asleep in the full run under load; alone it passed once (88 %) and failed once (75 %); physics is untouched here). The first version's full run was 301/301 with every phase passing. Planted bugs, each caught and restored: D3D11 ScissorEnable off (`gpu.d3d11_scissor_pixels`, `draw2d.d3d11_clip`, `webgpu.goldens` parity: clip max 240), WebGPU `setScissorRect` dropped (`webgpu.goldens` golden and parity), clip index ignored when splitting runs (`draw2d.clip_null` 3 batches instead of 7, `draw2d.d3d11_clip` 3 draws instead of 6).
3. Perf: sprites10k replay (release `BMF_AGENT=1`, null backend, 3 runs, no clips): `draw2d_flush` p50 64-66 µs / p99 77-78 µs (one run 137) before, p50 58-63 µs / p99 74-86 µs after; `draw` p50 67 µs both: within noise. API.md 36 426 tokens.
4. Golden files updated: `tests/golden/d3d11/draw2d.clip.png` (new: the WARP clip scene; unchanged by the stateful revision, which moved the scene's groups onto shared layers without overlap), `tests/golden/webgpu/webgpu.clip.png` (new, re-recorded once for the revision: `games/_clip` gained several clips per layer; max channel difference 2 from WARP).
5. Open issues: 2-02's second acceptance item (InfiniteBounce replaces its clip approximations); `physics.island.pile_sleeps` is timing-sensitive under machine load.

## 2026-12-01 — Sleeping bodies cost (almost) nothing (1B-10 follow-up, `physics.island.pile_sleeps` failing)

1. What changed: `src/physics2d/phys_broad.c` (no shape on an active body: return after one pass, no grid; inactive shapes outside the box around the active fat boxes get no keys; `active_count` in `phys_broad_result`), `src/physics2d/phys_contact.c` (merge in place: kept and updated contacts compacted forward, new ones built aside and merged in from the back, instead of building a whole new table and copying it back; skipped when no shape is active), `src/physics2d/phys_solver.c` (one pass after the wake lists the moving bodies; integration, start poses, transforms, boxes and force clearing walk it; islands built only with an active body, constraints prepared only with an awake one; every body's forces still cleared when a body off the list holds one), `src/physics2d/phys_island.c` (sleep timers over the moving list), `src/physics2d/phys_toi.c` (moving list; static shapes gathered only when a body is fast; the bullet pass only with an awake bullet), `src/physics2d/physics2d.h` (contracts), `src/physics2d/README.md` (broadphase, contacts, sleeping cost, measurements, hot paths).
2. Test results: `build test` unit 299/300, goldens 145/145, wasm goldens 44/44, perf 5/5, all 8 host checks pass; the one failure is `gpu.d3d11_surface_present` (known: Remote Desktop session, occluded presents). `physics.island.pile_sleeps` passes (99.2 % less in the full run). Every physics test note (state hashes, positions, counts, `physics.jobs.deterministic` final hash 51e918616c6e71be) is identical before and after; no golden or replay changed.
3. Perf: cause: an asleep step still built the broadphase grid of every shape (keys, radix sort, runs), copied the ~4 800-contact table twice, built and walked islands and looped over every body several times: ~2 us per sleeping body. Debug test build (`pile_sleeps`, i9-14900K): awake 15.5 ms, asleep 3.76 ms (75.7 % less, failing) before; asleep 0.1..0.27 ms (98.2..99.4 % less over 3 runs) after. Release `BMF_AGENT=1` circles2k: asleep ticks (400..600 via `profile 200`) p50 143 us -> 3.9 us; whole replay (5 interleaved runs each) mean tick 592..610 -> 523..533 us, p50 240..283 -> 229..283 us, p99 1 217..1 280 -> 1 225..1 285 us (noise); `build test perf`: circles2k p50 252 -> 245 us, p99 1 301 -> 1 287 us; bullets1k p50 180 -> 175 us, p99 312 -> 332 us (noise).
4. Golden files updated: none.
5. Open issues: a partly asleep world still pays O(bodies + contacts) for islands, the contact merge and the broadphase's per-shape pass while anything is awake (persistent islands would remove that; not needed for the budgets).

## 2026-12-01 — 2-02 Scissor rectangles (done)

1. What changed: stateful per-layer clips (agent's entry above has the engine details: `bmf_gpu_draw_desc.scissor`, D3D11 and WebGPU scissor, `bmf_draw_set_clip` / `bmf_draw_clear_clip`, key layout layer | pipeline | clip | texture | depth | seq, `games/_clip`); `games/infinitebounce/ib_draw.c` uses real clips for zones, crusher stripes and platforms; PLAN.md, docs/friction.md. Also `src/physics2d` (sleeping bodies cost almost nothing per step; entry above).
2. Test results: `build test` unit 299/300 (only `gpu.d3d11_surface_present`, failing because the machine runs in a minimized Remote Desktop session), goldens 145/145, wasm goldens 44/44, perf 5/5, all 8 host checks pass.
3. Perf: sprites10k draw2d_flush unchanged within noise with clips in the key; physics asleep step 3.9 ms to 0.1 to 0.3 ms (debug), circles2k asleep ticks 143 us to 3.9 us (release).
4. Golden files updated: `tests/golden/d3d11/draw2d.clip.png` and `tests/golden/webgpu/webgpu.clip.png` (new); 11 InfiniteBounce shots (biomes meadow, sky, machine, neon, cavern, inferno; world.road; play.steer, play.paused; drag.drag; choice.cards): platform overlaps now draw in object order as on canvas; InfiniteBounce replays re-recorded with unchanged state.
5. Open issues: a golden showing zones and crushers in InfiniteBounce.

## 2026-12-01 — 2-03 Recorded view size and touch ownership (done)

1. What changed: `src/bmf.h` (`bmf_input.view_width/height` u16 replacing `reserved`, 224 bytes kept; `bmf_touch_owners`, `bmf_touch_owners_update`, `bmf_touch_claim`, `bmf_touch_button_owned`, `bmf_touch_stick_owned`; D-37 rule 8 wording), `src/input/input.{h,c}` (view sampled every tick in logical pixels, saturated; the ownership helpers), `SPEC.md` (rule 8: the recorded view size is input; `bmf_ctx.view_size` draw-only), `AGENTS.md` (quick reference line), `games/_touch` (controls anchored to the window corners in logical pixels, screen pointer camera set in init and draw, ownership for stick, button and fullscreen button; new script), `tools/test/golden.c` (every replay also verified through the protocol with a 517x293 view: `golden.<g>.<replay>.resized`), tests (`input.view_size`, `input.touch_ownership`), `API.md`, READMEs of src/input and tools/test, PLAN.md, docs/friction.md (both touch items closed).
2. Test results: `build test` unit 301/302, goldens 189/189 (44 new `.resized` checks), wasm goldens 44/44, perf 5/5, all 8 host checks pass; the one failure is `gpu.d3d11_surface_present` (known: Remote Desktop session). A planted `cx->view_size` read in `_touch`'s tick fails `golden._touch.controls.{60,120}hz.resized` (and the plain verifies and wasm gates); restored.
3. Perf: no hot path touched (one rounding per sampled tick). The golden phase takes about 20 s longer (60.7 s, was about 41 s) for the 44 resized replays. API.md 37 634 tokens.
4. Golden files updated: `games/_touch/tests/controls.{60,120}hz.bmfr` and `golden/d3d11/controls.{60,120}hz.{both,slide}.{png,shot}` (new layout in window pixels, new state layout with the owners, new script: stick plus button held at once and the button finger sliding over the stick); the old `controls.*.{stick,button}` shots were deleted (their labels no longer exist). No other golden changed: older replays read a 0 x 0 view.
5. Open issues: none.

## 2026-12-01 — 2-04 Golden script flags and 2-05 Smaller debug and agent items (done)

1. What changed: `tools/test/golden.c` (`flags --utc-day/--save/--jobs` script lines, other flags refused; a relative save is copied from the game folder to out/test/golden first), `tests/fixtures/golden/hello.flags_bad.script` (new), `games/infinitebounce/tests` (`daily`, `ghost`, `screens` use `flags --utc-day 20261201`; new `saved.script` + `saved.sav`, a save the game wrote at the end of today's course), `src/debug/protocol.c` (`audio export ID PATH`: 16-bit WAV; `profile N` renders a frame per tick), `src/core/core.{h,c}` (`bmf_core_sound_get`, `bmf_core_step_frames` and `core_frame_finish`, `present` once after init, a reset and a loaded state, `memory.max_draw_instances` checked and passed to draw2d), `src/debug/profile.c` (`instances_max`), `src/debug/reflect.c` + `replay.c` (arrays of structs: `type + BMF_T_STRIDE * sizeof(element)`), `src/bmf.h` (`BMF_T_STRIDE`, `bmf_memory_desc.max_draw_instances`), `games/infinitebounce/game.c` (12 288 instances, frame 2 MiB, level 1 MiB), `build.c` (a golden/lint/perf filter skips the host checks), tests (`reflect.strided`, `protocol.audio` export, `protocol.present` now sees present after init, `log.echo` frames and draw calls, `test_base_memory` initializer), SPEC.md (§11.2 rows, D-39 note), AGENTS.md, READMEs (src/debug, src/core, tools/test), PLAN.md, docs/friction.md (7 items closed), API.md.
2. Test results: `build test` unit 302/303, goldens 194/194, wasm goldens 45/45, perf 5/5, all 8 host checks pass; the one failure is `gpu.d3d11_surface_present` (known: Remote Desktop session).
3. Perf: InfiniteBounce web memory (`node docs/port/baseline.mjs out/infinitebounce/wasm-release 20 '[...F8]' 2`) 21.6 MB before, 12.6 MB after (wasm memory; JS heap 1.5 MB both); frame interval p50 18 ms, raf work p50 0.3 ms / p99 0.9 ms unchanged. Peak draw2d instances over every InfiniteBounce golden replay: 6 447 (contracts screen). The golden phase: 61 s. API.md 37 962 tokens.
4. Golden files updated: every `games/infinitebounce/tests/*.120hz.bmfr` and every InfiniteBounce shot except `settings.120hz.reduced`. Reasons: the replays now carry the recorded view size (2-03) and the scripts `daily`, `ghost`, `screens` set the day by flag (start state from init); the shots change because `present` now runs once after init, so presentation animation (rain, background drift, title motion) is one presentation step further on every tick (17 shots exceeded the tolerance, the rest changed below it; the reduced-motion shot, which has no such animation, is byte-identical). New: `saved.120hz.bmfr`, `golden/d3d11/saved.120hz.{title,ghost}.{png,shot}`, `tests/saved.sav` (written by the game; the recording reads a copy and leaves it unchanged).
5. Open issues: none.


## 2026-12-01 — 2-10 Game 1: Marblewright (physics puzzle, built from the docs only)

1. What changed: `games/marblewright/` (new: game.c, perf.budget, 5 golden scripts with replays and 8 shots), docs/friction.md (17 items), PLAN.md.
2. Test results: `build test golden.marblewright`: goldens 28/28 (with the resized-view checks), wasm goldens 10/10; `build test perf.marblewright` 3/3; lint passes; web build renders (level select and level 6 shots checked).
3. Perf: p99 tick 0.9 to 2.6 us, draw 7 to 10 us, draw2d_flush 12 to 18 us (budgets 15 / 60 / 100 us).
4. Golden files updated: all new for this game.
5. Open issues: the friction triage (in progress); levels 4, 5 and 7 have no golden scripts (verified by protocol at both rates).

## 2026-12-01 — 2-10 friction triage (Marblewright)

1. What changed: `src/bmf.h` + API-physics.md (physics header: read-only functions allowed in draw and present, outcomes depend on dt; `bmf_phys_step`: only pairs with a dynamic body touch; rope recipe in the distance joint; `bmf_phys_cast_shape`: zero translation = exact overlap test; new `bmf_phys_shape_user_data`), `src/physics2d/phys_world.c` (the getter), `src/bmf.h` (`BMF_TEXT_ALIGN_MIDDLE`, the pointer camera default and init, `audio preset` pointer in `bmf_sfx_preset`), `src/draw2d/font_stroke.c` (MIDDLE), `src/debug/protocol.c` (`audio preset NAME`), `tools/test/golden.c` + `build.c` (`--update-golden <g>[.<scenario>]` builds and runs only that game), AGENTS.md (compile flags, both golden rates, the scoped update, `audio preset`), SPEC §11.2 row, READMEs (src/physics2d, tools/test), tests (`physics.query.overlap_cast`, `draw2d.text_submit` MIDDLE, `protocol.audio` preset), PLAN.md (new deferred item 2-06: rolling resistance, world-space joint anchors and picking, texgen masks, level tables), docs/friction.md (every 2-10 line resolved or deferred).
2. Test results: `build test` unit 303/304, goldens 223/223, wasm goldens 55/55, perf 8/8, all 8 host checks pass; the one failure is `gpu.d3d11_surface_present` (known: Remote Desktop session). `build test golden --update-golden _touch` ran 9 goldens (only `_touch`), no file changed.
3. Perf: no hot path touched. API.md 38 145 tokens, API-physics.md 12 133.
4. Golden files updated: none.
5. Open issues: PLAN 2-06 (deferred items).


## 2026-12-01 — 2-11 Game 2: Voltswarm (top-down action, built from the docs only)

1. What changed: `games/voltswarm/` (new: game.c, make_assets.py and assets/img/floor.png, perf.budget, 4 golden scripts with 8 replays and 16 shots), docs/friction.md (15 items), PLAN.md.
2. Test results: `build test golden.voltswarm`: goldens 32/32, wasm goldens 8/8; `build test perf.voltswarm` 2/2; lint passes; the web build renders (title and a wave-6 touch shot checked).
3. Perf: peak 964 live entities (60 Hz replay); release p99 tick 16.9 to 17.3 us, draw 16.6 to 18.0 us, draw2d_flush 25.5 to 29.8 us; budgets 50 / 50 / 80 us.
4. Golden files updated: all new for this game.
5. Open issues: the friction triage (in progress); the mouse pointer path cannot be scripted yet (being fixed).

## 2026-12-01 — 2-11 friction triage (Voltswarm)

1. What changed: `src/input/input.{h,c}` (`bmf_input_inject_mouse`), `src/debug/protocol.c` (`pointer ... [touch|mouse|mouse_right]`: pointer 0 as the real mouse, its buttons and bindings), `src/draw2d/draw2d.{h,c}` + `src/core/core.c` + `src/bmf.h` (`bmf_draw_set_clear_color`, per frame from draw; the frame and capture passes clear to it), `src/bmf.h` docs (pointer ids and mouse hover, touch section: y-down stick values with the screen camera, window-anchored controls plus world aim through `bmf_camera_screen_to_world` on `pointer.screen`, helpers see the mouse; shapes limit = `max_draw_instances`; engine arenas outside the memory budget; pitch-variation RNG), games/hello (layout-hash wording), AGENTS.md (pointer devices, `set` lines recorded, `.resized` checks, perf.budget `size=`), SPEC §11.2 pointer row, src/input/README.md, tests (`protocol.mouse`, `draw2d.clear_color`, help/usage strings), PLAN 2-06 (event channel, presentation RNG, texgen falloff), docs/friction.md (every 2-11 line resolved or deferred).
2. Test results: `build test` unit 305/306, goldens 256/256, wasm goldens 63/63, perf 10/10, all 8 host checks pass; the one failure is `gpu.d3d11_surface_present` (known: Remote Desktop session).
3. Perf: no hot path touched. API.md 38 636 tokens.
4. Golden files updated: none (the default clear value is unchanged).
5. Open issues: PLAN 2-06.


## 2026-12-01 — 2-12 Game 3: Emberdeck (menu-heavy card game, built from the docs only)

1. What changed: `games/emberdeck/` (new: game.c, perf.budget, 7 golden scripts with replays, the `roundtrip.sav` fixture and 26 shots), docs/friction.md (15 items), PLAN.md.
2. Test results: `build test golden.emberdeck`: goldens 54/54, wasm goldens 14/14; `build test perf.emberdeck` 4/4; lint passes; the agent's full `build test`: unit 305/306 (the Remote Desktop present test), goldens 311/311, wasm goldens 77/77, perf 14/14; the web build renders.
3. Perf: p99 tick 0.4 to 1.7 us, draw 9 to 15 us, draw2d_flush 14 to 26 us (budgets 10 / 60 / 100 us); peak 3 838 draw instances.
4. Golden files updated: all new for this game.
5. Open issues: friction triage in progress (mouse wheel, `bmf_save_write`'s result differing in replays, 121 MB of uncompressed golden PNGs, word wrap, an API.md module split).

## 2026-12-01 — 2-12 friction triage (Emberdeck)

1. What changed: `build.c` (module `API-audio.md`: the "Procedural sounds" section moved out of API.md), `src/bmf.h` (procedural sounds as their own section; `BMF_MOUSE_WHEEL_UP/DOWN/LEFT/RIGHT`; `bmf_save_write` returns void; `bmf_draw_text_box`, `bmf_text_measure_box`; docs: no-CRT memcpy/memset and varargs, bus volumes not restored by snapshots or replays, clipped content on its own layer), `src/input/input.c` (wheel notches as presses), `src/debug/protocol.c` (`wheel DX DY`), `src/core/core.{h,c}` + `src/debug/profile.c` (save outcomes counted and reported by `mem`, failures logged), `src/base/base_png_write.c` + `base_png.h` (compressing writer, `bmf_png_write_stored` kept), `tools/test/golden.c` + `test_main.c` (golden PNGs read with the full decoder; `--reencode-goldens`), `src/draw2d/font_stroke.c` (text boxes), games (`emberdeck`: wheel scrolling; `infinitebounce`: counts save requests), AGENTS.md (API-audio.md, `wheel`, script line kinds), SPEC §11.2 row, READMEs (base, input, debug, draw2d, tools/test), PLAN (2-06 `restart`, 2-60 UI helpers and hover info), docs/friction.md (every 2-12 line resolved, deferred or no change), tests (`png.compressed`, `draw2d.text_box`, wheel in `protocol.mouse`, `input.validation` cases, save counts in `core.save`, shot sizes in `shot.size_flag`, help strings).
2. Test results: `build test` unit 307/308, goldens 311/311, wasm goldens 77/77, perf 14/14, all 8 host checks pass; the one failure is `gpu.d3d11_surface_present` (known: Remote Desktop session).
3. Perf: golden PNGs 125 536 062 bytes (134 files) -> 11 244 685 after the lossless re-encode (11 305 210 now, with the re-recorded Emberdeck and InfiniteBounce shots) (`--reencode-goldens`: every file decoded, re-encoded and checked pixel-identical). A 1280x720 `shot`: debug about 16 ms stored -> 113 ms compressed, release about 7 ms -> 14 ms. The golden phase: 79.5 s. API.md 37 294 tokens, API-audio.md 2 489.
4. Golden files updated: every golden PNG re-encoded (lossless, same pixels; not an update). `games/emberdeck/tests/scroll_settings.{60,120}hz.bmfr` and its `battle_large_cb` shots (the script gained wheel steps, which shift the later ticks). Every `games/infinitebounce/tests/*.bmfr` and its shots (the state counts save requests now, not successful writes; the shots' pixels do not depend on it, their bytes changed with the encoder).
5. Open issues: PLAN 2-06, 2-60 notes.

## 2026-12-01 — 2-20 TTF reader and MSDF generator, 2-21 draw2d MSDF text

1. What changed: `tools/bake/ttf.{h,c}` (new: TrueType reader), `tools/bake/msdf.{h,c}` (new: MSDF generator), `tools/bake/bake.{h,c}` + `bake_main.c` (assets/font/*.ttf: glyph cells at 48 px/em, range 6, packed after the texture pages; font entries; `BMF_ASSET_FONT_<NAME>`; bake JSON fonts/glyphs/msdf_ms), `src/asset/pak.h` (version 3, `BMF_PAK_TYPE_FONT`, `bmf_pak_glyph`, `bmf_pak_kerning`), `src/asset/asset.{h,c}` (font validation, `bmf_asset_font`), `src/draw2d/draw2d.h` (`BMF_DRAW_KIND_MSDF`), `src/draw2d/font_msdf.c` (new: `bmf_draw_text_font`, `bmf_text_measure_font`, `_box` variants), `src/bmf.h` + `src/bmf.c`, `shaders/d3d11/draw2d.hlsl`, `shaders/webgpu/draw2d.wgsl`, `build.c` (webgpu scene "text"), `tools/test/test_main.c`, tests (new `test_ttf.c`, `test_msdf.c`, `test_font.c`; `tests.c`; `test_webgpu.c` scene list; `test_asset.c` "pak version 4" message for the version bump), `tests/fixtures/fonts/` (new: `make_fixture_font.py`, `bmftest.ttf`, `bmftest_min.ttf`), `games/_text/` (new sample: game.c, assets/font/bmftest.ttf, tests/sheet.script), API.md, SPEC §3/§12.2/§14.3, AGENTS.md assets line, READMEs (tools/bake, src/asset, src/draw2d), PLAN.md.
2. Test results: `build test` unit 316/317, goldens 318/318, wasm goldens 79/79, perf 14/14, all 8 host checks pass; the one failure is `gpu.d3d11_surface_present` (known: Remote Desktop session). New: `ttf.read`, `ttf.errors`, `ttf.fuzz` (100 000 fonts, 2.9 s -O0), `msdf.distance_error` (stored distances max 0.0117 px, regular-edge outline max 0.025 px, 0 texels corrected), `bake.font`, `asset.font`, `draw2d.text_font`, `draw2d.d3d11_text_font` (WARP vs CPU model: max 1 level), `draw2d.bench_text_font`, `golden._text.sheet.*`, webgpu scene `text` (max 13 from WARP). Planted bugs, each caught and reverted: cmap format 4 idRangeOffset +2 and format 12 groups -4 (`ttf.read`), contour winding reversed (`ttf.read`, `msdf.distance_error`, golden `draw2d.msdf`), median bug in draw2d.hlsl (`draw2d.d3d11_text_font`, `golden._text.sheet.*`) and in draw2d.wgsl (`webgpu.goldens`).
3. Perf (release `BMF_AGENT=1`, null backend, `games/_text` with a temporary 1000-character block): 1000 characters = 1000 instances, draw p50 7.9-8.0 us, draw2d_flush p50 7.8-8.6 us; the stroke font for the same text: 8 978 instances, 29 us and 56-63 us; 10 000 characters: 61-62 us and 64-67 us. Debug: `draw2d.bench_text_font` 1000 characters submit 100 us, with flush 142 us. Bake of the fixture font (107 glyphs): 242 ms in the -O0 + UBSan bake.exe (235 ms distance fields). Existing hot paths unchanged (one more kind branch in the shaders; shape instances untouched). API.md 38 364 tokens (was 37 294).
4. Golden files updated: new `tests/golden/d3d11/draw2d.msdf.png` (the WARP text sheet), `tests/golden/webgpu/webgpu.text.png` (the web scene), `games/_text/tests/sheet.{60,120}hz.bmfr` and `golden/d3d11/sheet.{60,120}hz.sheet.{png,shot}` (new game). No existing golden changed (pak version 3 rebakes every game; texture pages and ids are unchanged).
5. Open issues: no game-side glyph list or per-font atlas scale yet (fixed ASCII + Latin-1, 48 px/em); overlapping contours are not merged (the error correction keeps the inside right); features far below a texel (the fixture's 1.44 px corners) reconstruct with up to 0.2 px outline error, reported by `msdf.distance_error`; no GPOS kerning or shaping. No decision changes proposed.

## 2026-12-01 — 2-30 ADPCM-style music codec

1. What changed: `src/audio/adpcm.{h,c}` (new: format, step table, block decoder), `src/audio/mixer.{h,c}` (`bmf_mixer_sound.adpcm`, ADPCM voices decoded block by block into a shared 1 KB block buffer tagged (handle, block), `stats.adpcm_blocks`), `tools/bake/adpcm.{h,c}` (new: encoder, one frame of lookahead, start-index search 1), `tools/bake/bake.{h,c}` + `bake_main.c` (music baked as ADPCM, bake version v3, `adpcm_ms`), `src/asset/pak.h` (version 4: MUSIC blobs are ADPCM), `src/asset/asset.{h,c}` (music size rule, `bmf_asset_sound` sets `adpcm`), `src/core/core.{h,c}`, `src/audio/synth.c`, `src/bmf.c`, `src/debug/protocol.c` (`audio export` decodes music, adds `codec` and `pcm_hash`; `audio` adds `music_blocks`), `build.c` (host check `music_codec`), `tools/test/test_main.c` (`--music-track`, `--music-soak`), tests (new `tests/audio/test_adpcm.c`; `tests.c`; `test_asset.c` 2 music corruptions and "pak version 5" message; `test_bake.c` music = encoder output; `test_font.c` version 4; `test_protocol.c` export fields and an ADPCM export; positional `bmf_mixer_sound` initializers in `test_core.c`, `test_protocol.c`), `games/_assets/game.c` (comment), SPEC §11.2 rows, §14.2, §14.3, AGENTS.md (assets line, `audio` line), READMEs (src/audio, src/asset, src/debug, tools/bake, tools/test), docs/friction.md, PLAN.md.
2. Test results: `build test` unit 322/323, goldens 318/318, wasm goldens 79/79, perf 14/14, all 9 host checks pass (new `music_codec`: native and wasm f6134f874d353939); the one failure is `gpu.d3d11_surface_present` (known: Remote Desktop session). New: `audio.adpcm.tables`, `.format`, `.snr` (sweep 25.05 dB, noise 16.25 dB, track 33.97 dB; floors 24/15/32; pinned decoder and encoder hashes, the same in -O2), `.hostile`, `audio.mixer.adpcm` (bit-identical to PCM voices; one decode per block), `audio.mixer.music_cost`. Planted 5/5 caught and reverted: a wrong step entry, the header read one byte late, encoder nibble order swapped, the block buffer missing the next block's first frame, the nibble order swapped on wasm only (only `music_codec` catches it).
3. Perf: one stereo 48 kHz music voice per 10 ms render call, one-off -O2 + LTO test runner: PCM16 (before) 1.32-1.39 us, ADPCM (after) 2.27-2.47 us; -O0 test build 20.7 us and 30.6 us. 64 PCM voices: 47.0-47.4 us after (45.5 us recorded at 1B-20; one extra branch per voice per block on that path). Encoder: 237 ns a sample -O0 + UBSan, 79 ns -O2. A 3-minute stereo track: pak 8 910 144 vs 34 560 128 bytes as PCM16 (3.88x), bake 4.1 s vs 0.16 s (-O0 bake.exe), working set 55.5/55.9 MB vs 81.1/81.4 MB (start/end), every one of 33 750 blocks decoded exactly once, 0 underruns, but on the null device (no audio endpoint: disconnected Remote Desktop session).
4. Golden files updated: none (pak version 4 rebakes every game with assets; no replay hash or image changed).
5. Open issues: 2-30 stays blocked on the owner's device run of `out/test/test.exe --music-soak 180` (0 underruns needed). Proposals (no D-xx change made): per-entry pak hashes checked on first use (the whole-file hash at open makes the whole pak resident); an -O2 baker or per-blob bake caching (music re-encodes on every bake); a unit-only `build test` phase (host checks take minutes).

## 2026-12-01 — 2-40 GPU timestamp queries

1. What changed: `src/gpu/gpu.h` (`bmf_gpu_desc.timing`; the timing section: `bmf_gpu_timing_info`, `bmf_gpu_timing_frame`, `bmf_gpu_timing_get_info/_pop/_pending/_finish`, `BMF_GPU_TIMING_FRAMES` 64 / `_PASSES` 4, the backend read results, the tests-only fake clock `bmf_gpu_test_timing_fake`), `src/gpu/gpu.c` (the ring: slots, begin/end stamps around each of a frame's first 4 passes, poll at end_frame, in-order pop, drop rules, finish; the fake clock), `src/gpu/d3d11/gpu_d3d11.c` (disjoint + timestamp queries per slot, GetData reads), `src/gpu/webgpu/gpu_webgpu.c` (pass op word 12 = begin query, op 7 = resolve a slot, imports `bmf_wgpu_timing_init/_read`), `src/platform/web/bmf_web.js` (device requests `timestamp-query`, query set, resolve buffer, per-slot map buffers, `web gpu` reports `timestamp_query`/`timestamp_device`), `src/platform/web/imports.txt`, `src/platform/win32/win32_api.h` (`CreateQuery`, `Begin`, `End`, `GetData`, `ID3D11Query`, `D3D11_QUERY_DESC`, `D3D11_QUERY_DATA_TIMESTAMP_DISJOINT`, query constants), `tests/test_vtable_slots.c` (4 slots, 2 struct sizes), `src/debug/profile.{h,c}` (the GPU window, per-label stats, `bmf_profile_gpu_end_window/_pending`, `bmf_profile_write_gpu`), `src/debug/protocol.c` (`profile` writes the `"gpu"` object; deferred on the web until its frames are back), `src/core/core.c` (timing requested in debug/agent builds; `--replay --profile` adds `"gpu"`), `build.c` (host check `gpu_timing`), tests (`gpu.timing_ring`, `gpu.d3d11_timing`, `profile.gpu_report`), READMEs (src/gpu, src/debug, src/core, src/platform, tools/test, tools/serve), SPEC §11.3, AGENTS.md (`profile` line), PLAN.md, docs/friction.md.
2. Test results: `build test` unit 325/326, goldens 318/318, wasm goldens 79/79, perf 14/14, all 10 host checks pass (new `gpu_timing`: native WARP 30/30 frames, `--no-gpu` unavailable, headless Edge SwiftShader 30/30, the burst accounted for; 5 of 5 consecutive runs pass); the one failure is `gpu.d3d11_surface_present` (known: Remote Desktop session). New tests: `gpu.timing_ring`, `gpu.d3d11_timing` (WARP and the Intel UHD 770: a 4096x4096 clear 10.9 us, 16x16 4.9 us), `profile.gpu_report`. Planted 5/5 caught and reverted: the clock frequency ignored (`gpu.timing_ring`, `profile.gpu_report`), end stamps in the previous frame's slot (`gpu.timing_ring`, `gpu.d3d11_timing`, `profile.gpu_report`, host check), the disjoint result ignored (`gpu.timing_ring`, `profile.gpu_report`), unpopped results overwritten on slot reuse (`gpu.timing_ring`), the web end stamp index off by one (host check: `"invalid":30`). Two real bugs found on the way (web window frames lost by overwriting unpopped results, then by a two-ring give-up rule while SwiftShader lagged): see the PLAN note.
3. Perf (WARP headless, release `BMF_AGENT=1`, 1280x720, `profile 600` x3, timing on vs a temporary build with `gpu.timing = 0`): hello `gpu_end_frame` p50 8.4-8.7 us vs 6.3-6.6 us (+2 us: the poll's GetData calls), frame p50 0.385-0.397 ms vs 0.377-0.378 ms, `draw2d_flush` p50 370-381 us vs 365 us; sprites10k frame p50 7.06-7.09 ms vs 6.93-7.05 ms, `gpu_end_frame` p50 14.3-14.5 us vs 23-25 us (noise: WARP renders inside the flush's map). Perf budgets run on the null backend: no queries there. GPU pass times measured: WARP core.frame (hello 1280x720) p50 387 us; Intel UHD 770 D3D11 core.capture 41 us; Edge on the Intel GPU core.frame 40 us; SwiftShader 3.7 ms.
4. Golden files updated: none.
5. Open issues: the owner's confirmation in a visible window (`printf 'profile 600\nquit\n' | out/hello/win64-debug/game.exe --control` in a connected session: `"software":0` and core.frame timed every frame); a D3D11 device reporting Disjoint was not seen here (the frontend path is tested with the fake clock). Proposals (no D-xx change made): a flag for a hardware GPU in headless runs (`--headless` forces WARP; agents in a locked or disconnected session cannot profile the hardware GPU otherwise); on the web, run a `profile N` longer than 64 frames across animation frames, or grow the ring there, so a long burst keeps every frame.

## 2026-12-02 — 2-50 AVX2 runtime dispatch

1. What changed: `src/base/base_cpu.{h,c}` (new: `bmf_cpu`, `bmf_cpu_avx2_usable` (pure CPUID/XCR0 decision), `bmf_cpu_init` (CPUID asm; XGETBV only with OSXSAVE), `bmf_cpu_path_name`, `BMF_TARGET_AVX2` + clang's `<immintrin.h>` on x64); `src/bmf.c` (includes them); `src/physics2d/phys_broad.c` (the cell-run pair loop became `phys_broad_cell_pairs` plus its AVX2 twin `phys_broad_cell_pairs_avx2`, dispatched); `src/draw2d/draw2d.c` (`draw2d_gather` plus `draw2d_gather_avx2`, dispatched); `src/core/core.{h,c}` (`--simd baseline|auto`, `bmf_cpu_init` in `bmf_core_run_begin`); `src/debug/profile.c` (report key `"simd"`); `tools/test/test_main.c` (`bmf_cpu_init(0)`); `tools/test/golden.c` (the `.resized` verify runs with `--simd baseline`; lint bans FMA and rcp/rsqrt intrinsics); `build.c` (help host check lists `--simd MODE`; build.exe rebootstrapped); tests: `tests/test_base_simd.c` (`base.cpu.dispatch`), `tests/physics/test_phys_broad.c` (`physics.broad.avx2_twin`, `.avx2_simulation`), `tests/test_draw2d.c` (`draw2d.gather_avx2_twin`), `tests/test_core.c` (`--simd` parsing), `tests/test_profile.c` (`log.echo`: the `"simd"` key, `--simd baseline` in a process), `tests/test_golden.c` (lint cases), `tests/tests.c`; docs: PLAN.md (tracker, 2-50 evidence and note), SPEC.md (D-09 pointer to the implementation), AGENTS.md (flag, resized note), src/base, src/physics2d, src/draw2d, src/core, src/debug and tools/test READMEs, docs/friction.md.
2. Test results: `build test` unit 329/330 (failing: `gpu.d3d11_surface_present`, known Remote Desktop), goldens 318/318 (all 79 `.resized` verifies now on the baseline path, the recordings and plain verifies on AVX2), wasm goldens 79/79, perf 14/14, 10/10 host checks. Planted 8/8 caught and reverted (list in PLAN 2-50).
3. Perf (release `BMF_AGENT=1`, i9-14900K, null GPU, 5 runs per path, p50 ranges): broadphase cell-run pairs circles2k 56.8..57.3 -> 36.4..37.0 us, bullets1k 15.2..16.1 -> 14.8..15.5 (p99 36..37 -> 22..26); circles2k tick mean 547..570 -> 531..542 us. draw2d gather sprites10k 12.7..19.8 -> 8.6..8.9 us, InfiniteBounce 4.3..4.6 -> 1.65..1.68, voltswarm 1.85..2.80 -> 1.19..1.24; `draw2d_flush` sprites10k 56.6..65.1 -> 53.3..55.3, InfiniteBounce 24.2..25.4 -> 21.2..22.0 us. Dropped with numbers: the radix sort (no AVX2 gain), instance building (no vector loop). Details in PLAN 2-50.
4. Golden files updated: none.
5. Open issues / proposals (no D-xx change made): (a) a scalar improvement for the radix sort, outside this task: an OR pre-pass that histograms only the varying digits cut 10 000 draw2d keys from 42.8 to 30.6 us but slowed broadphase cell and pair keys by 13..20 %, so it needs a per-caller choice (e.g. draw2d only); (b) named engine sub-zones for the physics step and the flush (this task instrumented them by hand); (c) a batched submit API for instance building, if 2-60 wants it; (d) the gather could write straight into the mapped instance ring on real GPUs (saves the 480 KB copy at 10k sprites).

## 2026-12-02 — 2-06 tooling and performance follow-ups (API items remain)

1. What changed: `build.c` (`test_phases_for` + host check `test_filter`; `build test unit[.<text>]`; `--no-host-checks` passed to the runner; `FLAGS_WIN64_BAKE` (-O2 + UBSan) for bake.exe; `gpu_timing` requires a 100-frame web profile to time all 100; `--hardware-gpu` in the help check), `tools/test/test_main.c` (`--no-host-checks`: `webgpu.goldens` skipped and counted), `tools/test/golden.c` (recordings re-encode the shot with `bmf_png_write`; failure images fast), `src/base/base_png_write.c` + `base_png.h` (`bmf_png_write_fast`; code tables shared), `src/base/base_hash.c` (Adler-32 8 bytes a step), `src/base/base_sort.c` + `src/bmf.h` (`bmf_sort_u64_varying_digits`, engine side; engine sub-zone ids 5..15, `BMF_ZONE_ENGINE_COUNT` 16), `src/debug/profile.c` (sub-zone names), `src/physics2d/phys_world.c`, `phys_contact.c`, `phys_solver.c` and `src/draw2d/draw2d.c` (sub-zones; draw2d sorts with the pre-pass), `src/debug/shot.c` (fast writer), `src/debug/protocol.{h,c}` (web `profile N` in chunks, `bmf_protocol_profiling`), `src/core/core.{h,c}` (`--hardware-gpu`; no idle frames during a spread web profile), tests (`tests/test_png.c` both writers + pinned bytes, `tests/test_base_hash_rng_sort.c` `base.sort.varying_digits`, new `tests/test_profile_zones.c` `profile.engine_zones`, `tests/test_protocol.c` `protocol.hardware_gpu`, `tests/test_core.c` flag cases, `tests/tests.c`), API.md (regenerated: the zone comment and count), READMEs (src/base, src/debug, src/draw2d, src/physics2d, src/core, tools/bake, tools/test), AGENTS.md, PLAN.md (2-06 sub-items; 2-06 stays open for its API items), docs/decisions.md, docs/friction.md.
2. Test results: `build test` (7 min 23 s): unit 332/333 (failing: `gpu.d3d11_surface_present`, known Remote Desktop), 11/11 host checks (new `test_filter`), goldens 318/318, wasm goldens 79/79, perf 14/14. `build test unit`: 332/333 in 2 min 10 s, `webgpu.goldens` skipped.
3. Perf: debug shot encode (1280x720, four games) 91..248 -> 6.3..17.9 ms at -O0, 14..56 -> 1.2..5.3 ms at -O2; ten debug shots end to end 1.68 -> 0.45 s; golden phase 80.5 -> 74.8 s. Zones: +0.15 us per physics step (marblewright first_drop tick p50 0.44..0.46 -> 0.58..0.64 us), otherwise within noise; 29 ns per zone in debug. draw2d_sort p50 sprites10k 36.1..41.4 -> 31.4..33.9 us (flush 51.1..57.8 -> 45.5..48.7), emberdeck 6.5..7.9 -> 5.9..6.0, voltswarm 8.3..8.9 -> 7.5..8.1, marblewright 4.4..4.7 -> 3.8..3.9, InfiniteBounce within noise. Bake of a 3-minute track 4.08 -> 1.39 s. Web `profile 100` 46..64 -> 100 of 100 frames timed. Adler-32 on 3.7 MB 5.0 -> 1.5 ms (-O0), 0.68 -> 0.40 ms (-O2).
4. Golden files updated: none (games/hello was re-recorded once to prove PNG byte stability: its 6 PNGs were byte-identical; its 2 replays changed bytes because hello's game.c differs in the working tree from when they were recorded, so they were restored to the previous files, identical to HEAD, and verify).
5. Dropped: per-entry pak hashes (docs/decisions.md). Open issues / proposals (no D-xx change): (a) the baker's up-to-date check does not cover the baker's own code: out/gen/_assets/game.pak predates 2-30's final encoder and the `music_codec` host check pins its decode (f6134f874d353939) while a fresh bake gives ac20637de4300a6f, so a clean checkout would fail that check: bump `BAKE_VERSION` when an encoder's output changes and re-pin from a fresh bake (owner's call, R5); (b) `profile.engine_zones` cannot see two sub-zones overlapping (only that the parts fit in the step); (c) the first spread web profile after start dropped one frame until each chunk waited for an empty ring (results pop in frame order, so one late frame holds later slots): kept that rule.

## 2026-12-02 — 2-06 follow-up: stale paks after a baker change

1. What changed: `tools/bake/bake_main.c` (hashes its own bake.exe into `bmf_bake_options.tool_hash`), `tools/bake/bake.{h,c}` (`tool_hash` joins the input hash when nonzero; tests pass 0), `tests/test_bake.c` (initializer), `build.c` (`MUSIC_CHECK_HASH` re-pinned; build.exe rebootstrapped), tools/bake/README.md, docs/friction.md, PLAN.md (2-30 evidence note).
2. Test results: after the change the first bake of games/_assets printed `"bake":"ok"` (new content hash 8a98bc13c0d016e6, previously a6f3938142ce05be from the pre-final encoder) and the second `up_to_date`; `music_codec` then failed against the old pin with native and wasm both ac20637de4300a6f, and passes after the re-pin; `build test audio.adpcm` 4/4. Full `build test` results are in the next entry that runs it.
3. Perf: one read and hash of bake.exe per bake (under 1 ms in the bake line's `ms`).
4. Golden files updated: none. Pinned value updated: `music_codec` f6134f874d353939 -> ac20637de4300a6f, because the old value was the decode of a stale pak, not of the current encoder's output.
5. Open issues: none.

## 2026-12-02 — 2-06 API follow-ups (task closed; M12 done)

1. What changed:
   - `src/bmf.h`: `bmf_phys_shape_desc.rolling_resistance`; `bmf_phys_joint_world_anchors`, `bmf_phys_overlap_joints`; `bmf_tex_gradient_desc.falloff`, `bmf_tex_gen_clip`; the event-list and presentation-RNG pattern in "simulation-to-presentation events". API version kept at 0 (additive fields, docs/decisions.md). API.md, API-physics.md, API-texgen.md regenerated (API.md 38 738 tokens).
   - `src/physics2d/phys_solver.c` (rolling constraints in a dense list of their own), `phys_world.c` (material's fourth float, shape property `rolling_resistance`, `phys_joint_anchors` shared by the getter and reflection), `phys_query.c` (`bmf_phys_overlap_joints`), README.
   - `src/asset/texgen.c` (shape setup and distance shared by `bmf_tex_gen_shape` and `bmf_tex_gen_clip`; gradient falloff), README.
   - `src/core/core.{h,c}` (`bmf_core_restart`, `bmf_core_present_rebuild`, `stats.restarts`), README; `src/debug/replay.{h,c}` (record 0x05, version 3), `src/debug/protocol.c` (`restart`), README.
   - Tests: `physics.solver.rolling_resistance`, `physics.joint.world_anchors`, `asset.texgen_clip_falloff`, `replay.restart`; `protocol.commands`/`protocol.process` (help and unknown-command lists), `replay.errors` (version 1..3 message), positional gradient initializers in `tests/test_texgen.c`.
   - Games: `games/marblewright/game.c` (level tables as per-level arrays, texgen clip, joint anchors and picking, rolling resistance 0.03 instead of angular damping; `object_attach` removed); `games/voltswarm/game.c` (glow falloff 1.5 instead of the hand loop); `games/emberdeck/tests/save_roundtrip.script` (new) replacing `save_quit.script`, `resume.script` and `roundtrip.sav`.
   - Docs: AGENTS.md (`restart`, the round-trip and missing-save notes, designated initializers and level tables), SPEC §11.2 (`restart`), PLAN 2-06 (items with evidence; 2-06 and M12 checked), docs/decisions.md (7 entries), docs/friction.md (8 entries marked; new 2-06 section).
2. Test results: `build test`: unit 336/337 (failing: `gpu.d3d11_surface_present`, known Remote Desktop), 11/11 host checks (api: API.md 38 738 tokens), goldens 314/314 (was 318: Emberdeck has one save script instead of two), wasm goldens 77/77, perf 14/14. New tests and plants: 4 tests, 10 planted bugs, each caught (PLAN 2-06).
3. Perf: rolling resistance unused (every existing scene): A/B release agent, 6 alternating runs each, phys_solver mean circles2k 371.5..377.2 -> 372.3..384.7 us, bullets1k 53.0..56.7 -> 51.5..54.2 (noise; a first version that grew the contact constraint by 12 bytes measured 381..387). Marblewright tick mean 0.5 us before and after.
4. Golden files updated: `games/marblewright` (all 10 replays: the state layout changed (`object_attach` removed, joint user data) and the marble's rolling resistance; PNGs: the two `first_drop.*.win` shots changed because the marble rolls differently; the other 6 PNGs also changed bytes, but not because of this task: the pre-change game.c records the same new bytes, so the old files had drifted within the golden tolerance after earlier engine changes). `games/emberdeck`: new `save_roundtrip.{60,120}hz.bmfr` and `golden/d3d11/save_roundtrip.{60,120}hz.resumed.{png,shot}` (the PNGs byte-identical to the removed `resume.*.resumed.png`); removed the `save_quit` and `resume` replays, scripts and shots and `tests/roundtrip.sav`.
5. Dropped: a presentation-side RNG helper (bmf_rng in the presentation block does it). Documented patterns instead of API: level tables, the simulation-to-presentation event list. Open issues / proposals (no D-xx change): golden checks could report the largest channel difference of passing shots, so drift within tolerance is seen before a re-record hides it (docs/friction.md).


## 2026-12-02 — 2-60 API review and `BMF_API_VERSION 1` freeze (M18 done; Phase 2 exit waits for owner checks)

1. What changed:
   - `src/bmf.h`: `BMF_API_VERSION 1`; v1 compatibility rules in the conventions; renames `BMF_T_*` -> `BMF_FIELD_*` (`BMF_FIELD_TYPE_COUNT`, `BMF_FIELD_STRIDE`), `BMF_PHYS_BODY_STATIC/KINEMATIC/DYNAMIC`, `BMF_PAD_LEFT_STICK/RIGHT_STICK`, `bmf_phys_body_awake`; engine side: `bmf_crc32`, `bmf_adler32`, `bmf_insertion_sort_u32/_u64`, `bmf_f32_to_text`; contract fixes (stale `BMF_EVENT_TEXT`, "assets arrive in M8", "until the job system (1B-12)", `BMF_TEX_GEN_MAX_PAGES`; phase and cost rules in the physics and texgen introductions; costs for math, arena, parse, sort; a contract for the SIMD bit casts); the virtual-canvas pattern (cameras) and the hover pattern and slot 0 after the mouse leaves (pointer rules); `bmf_pointer.reserved` kept free; designated initializers in `bmf_phys_world_desc_default` / `bmf_phys_body_desc_default`; subsection titles without task references.
   - `build.c`: `api` host check: `positional_desc_initializer` (games and bench scenes, `bmf_*_desc` and `.memory`); SIMD to `API-simd.md`; reference filter drops `(task 2-xx)` and a second `§`; a heading is not a contract comment; engine-side functions not counted. build.exe rebootstrapped.
   - `tools/test/golden.c`: inexact passing shots report `max_channel_diff`, `pixels_over_tolerance`; summary `inexact`. `tests/test_golden.c` checks it.
   - Renames across `src/` (debug, input, physics2d), `tests/`, every game (862 occurrences); `games/marblewright/game.c` and `games/voltswarm/game.c`: one designated initializer each (same values); `tests/test_protocol.c` (`"bmf":1`), `tests/test_core.c` (version message).
   - API.md, API-physics.md, API-texgen.md, API-audio.md regenerated, API-simd.md new.
   - Docs: docs/api-review-v1.md (new), docs/migration-v0-to-v1.md (new), SPEC §16 (naming, struct rule, compatibility policy) and §17 (module list), AGENTS.md (R7, struct rule, API-simd.md, Emberdeck as the UI reference), docs/decisions.md (12 entries), docs/friction.md (deferred items closed; 2-60 section), PLAN (tracker, 2-60 steps and acceptance, §7 post-v1 backlog, Phase 3 tracker line), READMEs: src/base, src/debug, src/input, src/physics2d, tools/test.
2. Test results: full `build test` (about 8 min): unit 336/337 (failing: `gpu.d3d11_surface_present`, known Remote Desktop), 11/11 host checks (api: 349 functions, API.md 37 077 tokens, 25 sources scanned for the struct rule), goldens 314/314 (16 inexact, all Voltswarm), wasm goldens 77/77, perf 14/14. Baseline before the change: the same counts. Planted 6, each caught, then reverted: bmf.h edited without `build api` (`api_md_stale`), a contract comment deleted (`no_contract_comment`), `BMF_PHYS_STATIC` left in Marblewright (`game_needs_more_than_bmf_h`), positional initializers of Voltswarm's glow gradient and InfiniteBounce's `.memory` (`positional_desc_initializer` x2), the drift report written only on failure (`golden.compare`).
3. Perf: no hot path touched (renames only); perf 14/14 within budget.
4. Golden files updated: none. Every replay hash and image passed unchanged (pure renames). The new drift report shows 16 Voltswarm shots passing inexactly (max channel difference 1..7, `peak.60hz.peak` 24 pixels over the tolerance): drift from an earlier change, left as is (R5).
5. Decisions (owner delegated, docs/decisions.md 2026-12-02; no D-xx changed): v1 compatibility policy; the `*_desc` struct rule and its check; the renames; five functions out of the API; SIMD to its own module file; the stride encoding kept; UI helpers post-v1 with Emberdeck as the reference; hover as a documented pattern; naming rules (one `_ex` kept). Post-v1 backlog: PLAN §7. Phase 2 exit: met except streaming music (2-30 waits for the owner's 3-minute playback on an audio device); Phase 1b's owner checks 1B-22, 1B-41..44 and 2-40's windowed hardware confirmation are still open. Open issues: Voltswarm's drifted goldens (re-record or not: an explicit call); the `api` host check can only run inside a full `build test` with every browser check.

## 2026-12-02 — Voltswarm goldens re-recorded after the 2-60 drift report

1. What changed: `games/voltswarm/tests/` re-recorded with `build test golden --update-golden voltswarm` (16 PNGs and 8 replays).
2. Test results: before, `build test golden.voltswarm` passed 32/32 with 16 shots inexact (largest channel difference 1 to 7; `peak.60hz.peak` 24 pixels over the per-pixel tolerance, inside the image limit). After: 32/32 exact (`inexact` 0), wasm 8/8.
3. Perf: not affected.
4. Golden files updated: all 16 Voltswarm shot PNGs, because 2-06 replaced the game's hand-written glow loop with `bmf_tex_gradient_desc.falloff` (glow texels round differently; additive overlap amplifies it to 7 levels at the wave-10 peak), and the drift report from 2-60 showed the images no longer matched exactly. The 8 replays changed bytes only in their headers (`build_id`, replay format version 3 since 2-06): the old replays verified against the current build before the re-record, so their checkpoint hashes equal the new ones.
5. Open issues: none.

## 2026-12-05 — Phase 1 owner checks on the local console; `api` check in `build test lint`

1. What changed: `build.c` (`test_phases.api`: a `lint` filter also runs the static `api` host check; the `test_filter` table gained the column; build.exe rebootstrapped), AGENTS.md and tools/test/README.md (the rule), PLAN.md (tracker: 1B-43 done; 1B-41 desktop part done; 2-40 hardware confirmation recorded; M6, M8, M10, M11 boxes ticked since all their tasks were done; Phase 1b status line).
2. Test results: full `build test` on the local console (the machine is no longer used through Remote Desktop): unit 337/337 (the first fully green run: `gpu.d3d11_surface_present` passes with a real desktop: hidden 10/10, shown 10/10 presents, minimized 0/10 usable, restored 10/10), host checks 11/11, goldens 314/314 (0 inexact), wasm goldens 77/77, perf 14/14. `build test lint`: the `api` check runs (349 functions, API.md 37 077 tokens) in about 2 s. Planted bug: `p.api = p.host` (lint without the api check) failed `test_filter` (`"filter":"lint",...,"api":0`); reverted.
   Owner checks run here: 2-40 windowed hardware profile (hello debug, `profile 600`: Intel UHD Graphics 770, software 0, 600/600 frames, core.frame p50 178 us); 1B-41 desktop Edge and Chrome on the hardware adapter (hello renders; shots out/web_edge_hello.png, out/web_chrome_hello.png); 1B-43 5-minute web audio session in Edge on the hardware adapter (0 underruns, 1 202 plays, 59.9 fps).
3. Perf: not affected.
4. Golden files updated: none.
5. Open issues: still blocked on hardware the agent machine lacks. No audio output device is connected (the HD Audio endpoints are not present): 1B-22 (WASAPI soak on a physical device plus one unplug or device switch) and 2-30 (`out/test/test.exe --music-soak 180`). No Android phone: 1B-41 (hello in Chrome on Android), 1B-42 (sprites-10k under 2 ms on a mid-range 2023 phone), 1B-44 (the touch checklist in the 1B-44 note).

## 2026-12-05 — 3-20 Spike: CRT-free dynamic ELF (A-16 confirmed)

1. What changed:
   - `spikes/linux_elf/` (throwaway): `main.c` (own `_start`, raw syscalls, vDSO lookup, dlopen tests for Vulkan, X11 and Wayland, pthread/futex/MXCSR, signals, hot-reload path, fallback variant), `trap.c`, `game.c`, `min.c`, `probe.c`, `imports.txt` (the symbol list), `build.sh` (stubs and links: clang plus ld.lld on Windows), `checks.sh` (host-side ELF checks), `run.sh`, `signals.sh`, `startup.sh`, `vkexit.sh` (run in WSL).
   - `docs/spikes/linux-elf.md`: the report (exact flags, link lines, stub generation, numbers, answers to the nine questions).
   - PLAN.md: 3-20 done in the tracker, acceptance checked with evidence, a note with the A-16 wording proposal, an input line for 3-21, the A-16 tracker line and risk K-13 updated.
   - docs/decisions.md: the linux64 link recipe and the Linux exit rule.
2. Test results: no framework code changed, so `build test` was not run (the task forbids running it: another agent runs the suite at the same time). Spike results in WSL2 Ubuntu 24.04.3, glibc 2.39: all nine questions answered. Questions 1 to 8 pass with our own `_start`: lavapipe `vkCreateDevice` on the main thread and on a pthread, X11 Expose, a Wayland roundtrip with 21 globals, vDSO and syscall clocks, `exit_group` with live libraries (exit 0), a UBSan trap and a null write caught and a stack overflow caught on the alternate stack, `ud2` resumed through our restorer. The fallback (9) works but is not needed. Planted: a stray `strlen` call fails the link with `undefined symbol: strlen`.
3. Perf (spike, not a hot path): `clock_gettime` vDSO 12.6 to 12.7 ns vs syscall 82 to 99 ns per call. Process start (fork+exec+exit+wait, min of 1000): own `_start` 267 to 279 µs, `__libc_start_main` fallback 266 to 274 µs, `/bin/true` 239 to 247 µs, static no-interpreter exe 96 to 102 µs. `vkCreateInstance` 11 to 15 ms warm, `vkCreateDevice` 8 to 16 ms (lavapipe). Sizes: minimal dynamic exe 2 168 bytes, static 1 144 bytes.
4. Golden files updated: none.
5. Proposed decision changes or open issues:
   - Proposal (R8, D-03/A-16 wording): A-16 names "`pthread_create` with its attribute calls", but `bmf_platform_thread_join` needs `pthread_join`. Proposed wording: "`dlopen`, `dlsym`, `dlerror`, `pthread_create` and `pthread_join`, with the `pthread_attr_*` calls". The rest of A-16 holds as approved.
   - Open: older glibc (before 2.34) and bionic were not run. Driver shader-cache writes at `exit_group` were not observable, so they are handled by keeping the clean Vulkan teardown on `quit`.


## 2026-12-05 — 3-01 Shader language and front end (M19 starts)

1. What changed:
   - `tools/shader/` (new): `shader.h` (AST, module, diagnostics, API), `shader_lex.c` (lexer: on-demand tokens with 3 of lookahead, hashed word table, reserved HLSL/WGSL/C words with hints), `shader_parse.c` (recursive descent, C precedence climbing, bounded nesting), `shader_check.c` (resolution in declaration order, types, literal-int coercion and constant folding, loops with computed trip counts, the `?:` rule, entry-point interface, uniform layout, per-stage resource use, unused-resource check, the AST dump), `shader_main.c` (`shader.exe --check` / `--ast`, also called in-process by tests), `README.md`.
   - `shaders/README.md` (new): the language reference (lexical rules, types, declarations and slot table for HLSL/WGSL/SPIR-V/MSL, entry points, statements, expressions, intrinsics, the 17 error categories, an HLSL cheat sheet).
   - `shaders/draw2d.bsl`, `tests/shaders/color.bsl`, `tests/shaders/texture.bsl` (ports of the HLSL, operation for operation), `tests/shaders/coverage.bsl` (every construct and intrinsic, a precedence function), `tests/shaders/expected/*.ast` (hand-checked dumps).
   - `tests/test_shader.c` (new; `shader.parse`, `shader.errors`, `shader.fuzz`), `tests/tests.c`, `tools/test/test_main.c` (includes `shader_main.c`).
   - `build.c` (Lane F, own tables and functions only): `BIN_TOOL_SHADER`, `shader_tool` (out/tools/win64-debug/shader.exe with bake.exe's flags, rebuilt only when `src/` or `tools/shader/` changed), host check `shader`, the test runner's inputs include `tools/shader`. build.exe rebootstrapped.
   - `tools/test/README.md` (the `shader` host check), docs/friction.md, PLAN.md (3-01 done, acceptance with evidence).
2. Test results: full `build test` on the local console: host checks 12/12 (new `shader`: `{"shader":"ok","files":4}`), unit 340/340 (3 new: `shader.parse`, `shader.errors`, `shader.fuzz`; the fuzz loop 11.6 s inside the full run, 5.4 s alone), goldens 314/314 (0 inexact), wasm goldens 77/77, perf 14/14. Planted, caught, reverted: `<<` tighter than `+` (`shader.parse`, coverage.ast), swizzle components stored reversed (`shader.parse`, draw2d.ast), const assignable (`shader.errors` fixture 11), the integer-varying `flat` rule dropped (fixture 9), the lexer's `//` test without its bounds check (`shader.fuzz`: access violation on the guard page).
3. Perf: shader.exe (-O2 + UBSan traps) compiles draw2d.bsl in 80 us, coverage.bsl 49 us, color.bsl 20 us (file read included); `--check` of all four files 1 ms in process, 0.15 s wall time. The D3D11 and WebGPU shader builds are unchanged (the hand-written shaders are still what the backends compile until 3-03). In the -O0 test build a draw2d compile went 1.36 -> 0.40 ms (word table and punctuation switch in the lexer); the fuzz loop 51 -> 5.4 s.
4. Golden files updated: none.
5. Proposed decision changes or open issues:
   - No D-xx changed. Language decisions taken inside 3-01's brief, recorded in shaders/README.md (proposed for docs/decisions.md by the lead): integer literals adapt to int/uint/float and constant ones fold (WGSL abstract-int semantics); uniform members must be naturally aligned without implicit padding (identical layout on every target, no packoffset); locals without a value are zero; no shadowing; functions only call functions defined above (no recursion by construction); declared but unused resources are errors (D3D reflection drops them, and 3-02 cross-checks RDEF); the fragment output is a struct with `target(0)` (no function semantics); vertex_index is a member of the input struct; one error per compile.
   - For 3-02: `sign` is float in the language but int in HLSL (emit `float(sign(x))`); HLSL `sincos` and `f16tof32` become `sin`/`cos` and `unpack_half2`; back ends must rename identifiers that are target keywords (`sample`, `filter`, `target`, ...); vector-scalar arithmetic stays as written in the AST (SPIR-V splats).
   - Suggestion: `build shaders` builds and runs shader.exe (3-02), so the tool has a command of its own (friction).

## 2026-12-05 — 3-02 HLSL and WGSL back ends, side by side

1. What changed:
   - `tools/shader/shader_hlsl.c` (new): the HLSL back end plus the parts both back ends share (target words renamed `_<name>` through a 1024-slot hash table, float literals with `f`, the header); `tools/shader/shader_wgsl.c` (new): the WGSL back end; `shader.h` (`bmf_shader_hlsl`, `bmf_shader_wgsl`); `shader_main.c` (`--emit DIR FILE...`, file-name rule, no stale outputs); `tools/shader/wgsl_check.html` (new: the browser page of the `wgsl` host check).
   - `build.c` (Lane F tables and functions; build.exe rebootstrapped): `emit_shaders` (shader.exe on `shaders/*.bsl` and `tests/shaders/*.bsl` into `out/gen/shaders/` and `out/gen/test_shaders/`, stamp over the sources and shader.exe's bytes), the generated HLSL compiled next to the hand-written files as `<name>_gen` with the language's slots cross-checked against RDEF, the generated WGSL in `shaders_web.h`, `build shaders` builds and runs shader.exe and writes both headers, `build wasm` emits first, tools no longer take the generated shader headers as inputs, host check `wgsl`, the `webgpu` host check ran every scene also with `--shader-gen` and fails on a WebGPU validation event.
   - `src/gpu/d3d11/gpu_d3d11.c`: tools get an empty shader table (`BMF_BUILD_TOOL`), so shader.exe builds before any shader exists.
   - Temporary for the parity runs, removed again in 3-03: id `draw2d_gen`, `bmf_draw2d_set_shader`, the `--shader-gen` flag (core, `--help`, test_core), `draw2d.shader_parity`, `gpu.d3d11_shader_parity`, the `.gen` golden shots in tools/test/golden.c and the gen comparison in `webgpu.goldens`.
   - Tests: `shader.emit` (new), the back ends in `shader.fuzz`, `tests/shaders/names.bsl` (new fixture), `tests/shaders/flat.bsl` and `gpu.d3d11_flat_varying` (new), `tests/shaders/expected/*.hlsl` and `*.wgsl` (new, read against the sources).
2. Test results: full `build test` during 3-02 (old build.exe without the `wgsl` check): unit 343/343, host checks 12/12 (`webgpu` 28 shots), goldens 438/438 (314 plus 124 `.gen` parity shots, all 0 px), wasm goldens 77/77, perf 14/14; then the host checks with the `wgsl` check: 13/13 (`wgsl` 5/5). Parity: byte-identical everywhere (unit: 6 golden images and every readback of 7 draw2d tests and 4 GPU tests; 124 game shots; 7 scenes on WARP and on SwiftShader). Planted, caught, reverted: WGSL subtraction operands swapped (`webgpu.goldens`, 7 scenes), `lerp` reversed in HLSL (`draw2d.shader_parity`, `golden._assets.*.gen`), the `bmf_resources` line missing the vertex uniform (`build shaders`, RDEF cross-check), `sample` missing from the target words (`shader.emit`); `nointerpolation` dropped was not visible to any parity run (draw2d's flat varyings are equal at every vertex) and is now caught by `gpu.d3d11_flat_varying` (1 078/1 078 pixels) and `shader.emit`.
3. Perf: `build shaders` everything regenerated 136..152 ms (before: 86..193 ms for the hand-written draw2d alone), up to date 40 ms (53 ms); shader.exe rebuild about 6.5 s after a `src/` change; `shader.fuzz` 5.4 -> 5.6 s with both back ends on every compiled module (17.5 s with a linear target-word scan: replaced by the hash table). No runtime change (the default draw2d shader stayed the hand-written one).
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for D-xx. Implementation rules recorded in docs/decisions.md (2026-12-05 back-end rules). Suggestions in docs/friction.md: `build test host.<name>`; generated shader headers as inputs of the runtime exe and test runner only.

## 2026-12-05 — 3-03 D3D11 and WebGPU switched to generated shaders

1. What changed:
   - Deleted `shaders/d3d11/` (draw2d.hlsl), `shaders/webgpu/` (draw2d.wgsl) and `tests/shaders/d3d11/` (color.hlsl, texture.hlsl).
   - `build.c`: the D3D11 and web headers come only from shader.exe's output (shader ids = `.bsl` names), every shader's slots are the language's and RDEF must equal them, `.hlsl`/`.wgsl` under `shaders/` (or next to the test shaders) are refused, `SOURCE_EXTS` without `.hlsl`/`.wgsl`, `generate_shaders_web` without the hand-written pairing, the `webgpu` host check back to native and web runs. build.exe rebootstrapped.
   - Removed the 3-02 scaffolding (see the 3-02 entry); `tests/test_gpu_d3d11.c` and `tests/test_draw2d.c` comments; `shaders/draw2d.bsl`, `tests/shaders/{color,texture,names}.bsl` header comments.
   - Docs: tools/shader/README.md (back ends, parity, build, measurements, tests), shaders/README.md (status, files and the tool), src/gpu/README.md, src/draw2d/README.md, src/draw2d/draw2d.h comments, tools/test/README.md (`wgsl` host check, test shaders), AGENTS.md (one line: shaders are `.bsl`), SPEC §3 (layout), §4 (`build shaders`), §12.1 (D-27 text: the hand-written files are deleted, as approved in A-14), PLAN (tracker and acceptance), docs/decisions.md, docs/friction.md.
2. Test results: full `build test` on the local console: host checks 13/13 (`shader` 6 files, `wgsl` 6/6 valid, `webgpu` 14 shots, `help` 16 flags), unit 342/342, goldens 314/314 (0 inexact), wasm goldens 77/77, perf 14/14. Planted, caught, reverted: `shaders/d3d11/draw2d.hlsl` recreated (`build shaders` and `build win64` stop with "hand-written HLSL and WGSL are gone"), `tests/shaders/extra.wgsl` (`build test` stops the same way).
3. Perf: `build shaders` everything regenerated 87..108 ms (hand-written before 3-02: 86..193 ms), up to date 35 ms. Debug rebuild of hello after a shader change: before (hand-written HLSL) 1.13..1.19 s, after (a const added to draw2d.bsl) 1.26..1.49 s, wasm debug 0.64 s; a comment-only `.bsl` edit 0.08..0.14 s (same output, nothing rebuilt). Runtime: the same bytecode behavior (byte-identical images); the perf budgets 14/14.
4. Golden files updated: none (3-02 found no difference to explain).
5. Proposed decision changes or open issues: none. Open: Vulkan's SPIR-V (3-04) and MSL (3-05) back ends come next; the WGSL of the compile fixtures is validated in Edge only (Chrome is not used by the `wgsl` check).

## 2026-12-05 — build.c items from 3-02 (`build test host.<name>`, shader headers as inputs of the runtime and test runner only)

1. What changed:
   - `build.c`: `HOST_CHECKS` table (16 checks, run in order by `build test`; `host_check_find`); `test_phases_for` gains `unit` and `host_only` (`host.<name>`: that check only, no test runner build, no unit tests, goldens or perf; an unknown name fails with the list); `test_filter` covers 16 filter cases and the table's names. `binary_inputs` (the input list, out of `build_binary`) and `binary_shader_header`: generated shader headers are inputs of the runtime exe and the test runner only. New host check `build_inputs` (10 binaries: which headers each lists). build.exe rebootstrapped.
   - AGENTS.md (quick reference), tools/test/README.md (phases, `test_filter`, `build_inputs`), docs/setup.md (commands), docs/friction.md (both 3-02 entries resolved), docs/decisions.md.
2. Test results: in the full `build test` of the 3-21 entry below. Planted, caught, reverted: `host.<name>` still running the unit tests (`test_filter`: 3 cases fail); the shader header listed for the game DLL (`build_inputs`: `win64 game.dll lists shaders_d3d11.h`, `linux64 game.so lists shaders_ids.h`).
3. Perf: hello debug rebuild after a real draw2d.bsl change (a const added or removed, 6 runs each): before 1.16..1.21 s (runtime and game.dll rebuilt), after 1.03..1.06 s (game.dll up to date). `build test host.linux_elf` 2.1 s, `host.build_inputs` 0.06 s (a run of every host check: about 6 min).
4. Golden files updated: none.
5. Proposed decision changes or open issues: none.

## 2026-12-05 — 3-21 `build linux64` target

1. What changed:
   - `build.c` (Lane G tables and functions; build.exe rebootstrapped): `binary_desc.wasm` became `target` (`TARGET_WIN64`, `TARGET_WASM`, `TARGET_LINUX64`); flag tables `FLAGS_LINUX64` (+ debug, release), `LINK_LINUX64_*`; `linux_imports_read`, `linux_stubs` (per soname a C file and a version script, `clang -shared -Wl,-soname`, out/gen/linux64/stubs/, stamped), `linux_elf_read` (llvm-readobj, llvm-nm), `linux_elf_problems`, `linux_check` (after every linux64 build), `generate_shaders_ids` (out/gen/shaders_ids.h), `command_linux64` (`build linux64 debug|release <game> [--agent]`), `wsl_path`, `wsl_distro` (`BMF_WSL_DISTRO`, default Ubuntu), `wsl_filter`, `wsl_run`; host checks `linux_elf` and `linux_help`; usage and header comment.
   - `src/platform/linux/` (new): `linux_imports.txt` (the libc symbol list), `linux_syscall.h` (x86_64 raw calls), `linux_core.c` (the platform contract: start data, memory, stdio, exit, exe folder, crash line, time, futex and semaphore, dlopen/dlsym; stubs naming 3-22a/b, 3-24..3-28), `linux_main.c` (`_start`, `linux_start`).
   - `src/bmf.h`: `BMF_OS_LINUX` (additive; API.md regenerated: only that comment changed); `src/bmf.c`: the Linux includes; `src/base/base_builtins.c`: `_fltused` and `__chkstk` under `BMF_OS_WINDOWS`; `src/gpu/gpu.c`: `(void)info` in `bmf_gpu_texture_read_begin` (unused with no backend in a release linux64 build).
   - Docs: src/platform/README.md (Linux files), AGENTS.md (Linux builds and WSL runs), docs/setup.md (section 7, WSL2), tools/test/README.md (`linux_elf`, `linux_help`), docs/decisions.md (3-21 entries), docs/friction.md, PLAN.md (tracker, acceptance with evidence, a note for 3-22).
2. Test results: full `build test` on the local console: host checks 16/16 (new: `build_inputs` 10 binaries, `linux_elf` 5 fixtures, `linux_help` 6 WSL runs), unit 342/342, goldens 314/314 (0 inexact), wasm goldens 77/77, perf 14/14; exit 0. Acceptance: hello builds for linux64 debug (game + game.so) and release; `linux_elf`: PT_INTERP /lib64/ld-linux-x86-64.so.2, DT_NEEDED libpthread.so.0 libdl.so.2 libc.so.6, debug imports dlopen@GLIBC_2.2.5 and dlsym@GLIBC_2.2.5 only, 498 bmf_* exports, release no dynamic symbols, game.so imports 8 bmf_* and exports bmf_game and bmf_game_build_id, no TEXTREL; `--help` in WSL byte-identical to win64's (1 672 bytes, debug and release). Planted, caught, reverted: `strlen` in linux_core.c (`ld.lld: error: undefined symbol: strlen`, debug and release); memcpy exported from the debug exe (`linux_check`: "exports memcpy"); `strlen` in hello's game.so ("imports strlen (not exported by the debug exe)").
3. Perf (build, no runtime hot path touched): hello linux64 debug 1.1 s (exe and game.so), release 2.0 s (LTO), up to date 0.19 s; stubs 0.2 s when regenerated. Sizes: release exe 100 352 bytes (win64 release 217 088), debug exe 2 385 168, game.so 36 336. The release exe runs `--headless` in WSL (null GPU) already.
4. Golden files updated: none.
5. Proposed decision changes or open issues:
   - No D-xx changed. Implementation decisions in docs/decisions.md (3-21): default visibility for the debug exe only; game.so checked against the exe's exports after the build instead of linked against it (a DT_NEEDED on the exe would follow); `linux_core.c` created now (3-21's list named only linux_main.c), so 3-22 extends instead of moving code; Linux never unloads libraries (dlclose is not an A-16 call); `shaders_ids.h` for the null backend until 3-27.
   - Left to 3-22 (as the plan splits it): files, vDSO clock, threads, signal crash reports, and the debug game.so load (`bmf_core_dll_open` still names game.dll, so a debug run says `game_missing`). Files outside 3-21's list touched for the build to compile: base_builtins.c, gpu.c (both one-line guards).

## 2026-12-05 — 3-22a Linux platform core: memory, files, time, stdio

1. What changed:
   - `src/platform/linux/linux_syscall.h`: x86_64 and aarch64 numbers (only the `*at` calls, `renameat2`, `newfstatat`, which both have), `svc #0` wrappers for aarch64, `linux_syscall5`, the kernel `stat` offsets for both, `linux_sigaction`, `linux_stack`, `linux_failed`.
   - `src/platform/linux/linux_core.c`: files (`openat`/`read`/`fstat`, `MAP_PRIVATE` maps, atomic write via temp file + `renameat2`, `unlinkat`, `mkdirat`, `newfstatat` info and watch, sorted `getdents64` listing), saves in `<exe folder>/save/`, the vDSO clock (own ELF lookup from `AT_SYSINFO_EHDR`, DT_HASH or DT_GNU_HASH, version check; system-call fallback), `readlinkat` for the exe folder, `_start` moved here (calls the exe's `bmf_linux_entry`).
   - `src/platform/linux/linux_main.c`: `bmf_linux_entry`. `src/platform/platform.h`: Linux notes in the contracts (paths, time, file info units, crash codes). Docs: src/platform/README.md, docs/decisions.md (3-22 section).
2. Test results: verified by the linux64 test runner of 3-22b (`linux_unit` 310/310): `platform.file_roundtrip`, `atomic_write` (replace while mapped, 200 replaces, a folder in the destination's place), `file_watch`, `dir_list`, `stdio_line_buffering` (fd 1 moved onto a pipe), `time_and_sleep`, `linux_start`, `linux_clock`; saves (`core.save`) and replays/crash dumps write through these calls. Full `build test`: see 3-22b.
3. Perf: `bmf_platform_time_ns` vDSO 14.3 ns/call vs the system call 88.0 ns/call (WSL2, debug; win32 22 ns at 1A-11, 43 ns in today's loaded full run). Release `--help` start 0.41 ms from the Linux file system, 3.0 ms from /mnt/c.
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for 3-22a (implementation decisions in docs/decisions.md).

## 2026-12-05 — 3-22b Linux platform core: threads, crash, hot reload, unit tests in WSL

1. What changed:
   - `src/platform/linux/linux_core.c`: threads (`pthread_create` with explicit stack size, `pthread_join`; trampoline sets MXCSR 0x1F80, names the thread with `prctl`, installs a 64 KiB `mmap`ped alternate signal stack), CPU count from `sched_getaffinity`, a null audio stream (real-time render thread on a futex timeout) until 3-28.
   - `src/platform/linux/linux_crash.c` (new): `bmf_platform_fatal`, signal handlers for SIGSEGV/SIGBUS/SIGILL/SIGFPE/SIGTRAP with own restorer, alternate stacks, win32's detail texts, `"code":"SIG..."`, exit `128 + signal`. `src/bmf.c` includes it.
   - `src/core/core.c`: debug hot reload loads `game.so` from uniquely named copies `game_<n>.so` on Linux (previous copy file deleted).
   - `build.c` (Lane G functions only; build.exe rebootstrapped): host checks `linux_unit` (linux64 test runner in WSL) and `linux_reload`; the linux64 test runner exports nothing; `build_inputs` case for it; `test_filter` case `host.linux_unit`.
   - `tools/test/test_main.c`: Linux entry, `test_linux_spawn` (raw fork + execve) and `test_linux_split`, `run_child` for Linux. `tools/test/golden.c`: Linux `golden_spawn` and `golden_list`.
   - Tests: `tests/tests.c` (35 Windows-only entries gated, 3 Linux-only, new `crash.ubsan_trap`), `tests/test_platform.c` (Linux parts: start data, vDSO clock, signals, stdio, atomic-write failure, library load), `test_platform_window.c`, `test_platform_audio.c` (null device now on both), `test_gpu_d3d11.c` include, D3D11/pixel tests in `test_draw2d.c`, `test_draw2d_text.c`, `test_font.c`, `test_texgen.c`, `test_core.c`, `test_shot.c`, `test_protocol.c` (Linux `test_spawn_game`), `test_crash.c` (per-OS codes, UBSan mode), `test_replay.c`, `test_snap.c`, `test_profile.c` (process parts on Linux too), `tests/physics/test_phys_manifold.c` (draw order fixed).
   - Docs: AGENTS.md (Linux runs), src/platform/README.md, tools/test/README.md, docs/decisions.md, docs/friction.md, PLAN.md (acceptance with evidence, a note for 3-23).
2. Test results: full `build test` on the local console was stopped by the host for low memory during the wasm golden gate. Completed before that: host checks 18/18 ok (`linux_unit` 310/310 in 84 s, `linux_reload` ok, `build_inputs` 11 binaries), unit 343/343 (win64), goldens 314/314 (0 inexact), wasm gate 50/77 passed and 0 failed when stopped; perf not reached. Earlier the same day `build test unit` 342/342 (+1 skipped). Planted and caught, each reverted: MXCSR not set on workers, atomic write without the rename, no alternate signal stack, a vDSO lookup falling back silently, a wrong restorer, one name for every hot-reload copy (details in PLAN 3-22).
3. Perf: thread start about 60 us (Linux `threads_atomic_counter` 200 threads in 12 ms; win64 118 ms). Semaphore ping-pong 22 us per round trip on WSL2 vs 0.4 us on win64 (see open issues). Tick cost marblewright grand_machine 120 Hz headless release-agent: mean 0.50 us Linux vs 0.55 us win64. Debug start with game.so load and quit: 1.5 ms from the Linux file system, 15 ms from /mnt/c. `physics.jobs.deterministic` 11.4 s Linux vs 20.0 s win64 (both debug).
4. Golden files updated: none.
5. Proposed decision changes or open issues:
   - No D-xx changed; implementation decisions in docs/decisions.md (3-22).
   - Open (physics owner): with the random draws in Linux/wasm order (left to right), `physics.manifold.random_vs_gjk` fails at round 8025 (seed 0x1B02/9): polygon vs segment, GJK distance 0.017436, 1 manifold point at separation 0.017800, normal (0.6942, 0.7197) vs GJK (0.5352, 0.8448), dot 0.979 < 0.99. The test now draws in Windows' order on every target; the case looks like a speculative contact normal taken from a face instead of the closest features, worth a look.
   - Proposal: a lint rule against two `bmf_rng_*` calls in one argument list in tests and src (the wasm gate catches it only in game simulation).
   - Proposal (needs numbers on real Linux): a short spin before FUTEX_WAIT in `bmf_semaphore_wait`, as WaitOnAddress does, measured with the bench scenes.
   - 3-23 can run now (sample replays verify on Linux; note in PLAN 3-22). Not implemented here.

## 2026-12-05 — 3-22 closed: the full `build test` rerun

The 3-22 agent's closing run was stopped by the host for low memory during the wasm golden gate (other applications held most of the 32 GB). Rerun by the lead: exit 0; host checks 18/18 (new `linux_unit`: 310/310 passed, 1 skipped, 84 s in WSL; `linux_reload` ok), unit 343/343, goldens 314/314 (0 inexact), wasm goldens 77/77, perf 14/14. 3-22a and 3-22b ticked in the tracker. Golden files updated: none.

## 2026-12-05 — 3-23 Linux determinism gate, and the 3-22c follow-ups

1. What changed:
   - `build.c` (build.exe rebootstrapped): `golden_linux_gate` (the `.linux` gate: linux64 release `--agent` build per folder with replays, one generated `out/test/linux_golden/run.sh` run by one wsl.exe call, `@@` lines parsed into `golden.<g>.<replay>.linux` results and a `{"linux_goldens":...}` summary; skipped loudly without WSL), run in the golden phase before the wasm gate; `sh_quote`; `golden_wasm_name`/`_selected` became `golden_gate_name`/`_selected` (suffix argument); header and phase comments.
   - `tools/test/golden.c`: lint `lint.arg_order.<root>` (`golden_lint_draw_name`, `golden_lint_close`, `golden_lint_arg_order_source`, `golden_lint_arg_order`); header comment. `tests/test_golden.c` + `tests/tests.c`: unit test `golden.lint_arg_order`.
   - Tests rewritten in win64's draw order (lint findings): `tests/physics/test_phys_query.c` (5 calls), `tests/physics/test_phys_manifold.c` (`distance_gjk`: 2), `tests/test_ttf.c` (`ttf.fuzz`: 1). `physics.manifold.random_vs_gjk`: both draw orders on every target, and the normal checked against the tie rule's bound instead of dot > 0.99 (`phys_test_axis_gap`).
   - Docs: AGENTS.md (the `.linux` gate, the lint rule), tools/test/README.md, src/platform/README.md (semaphore numbers), docs/decisions.md, docs/friction.md, PLAN.md (3-23 and 3-22c ticked, acceptance with evidence, the 3-22c note).
2. Test results: full `build test` on the local console, 8 min 22 s, exit 0: host checks 18/18 (`linux_unit` 311/311 passed, 1 skipped, in WSL), unit 344/344 (win64), goldens 317/317 (0 inexact; 3 new `lint.arg_order.*`), `.linux` 77/77 (6.7 s), wasm goldens 77/77, perf 14/14. Acceptance: `.linux` 77/77 (every replay of 10 games and 3 bench scenes, the hashes the native recording and `.wasm` check). Planted and caught, each reverted: a rounding raw cast in `bmf_f32_to_i32` under `BMF_OS_LINUX` (`golden._math.*.linux` mismatch at tick 60, native 4/4 and `.wasm` 2/2 passing; the plan's plain raw cast is invisible to every replay: in range it equals the saturating conversion); two draws in one `bmf_v2_make` in games/hello (`lint.arg_order.games` names games/hello/game.c:91); a tie tolerance of 2 slop in phys_manifold.c (`random_vs_gjk` fails: axis gap -5.1 mm at dot > 0.99). Without the distro the gate prints `"skipped"` and passes.
3. Perf: golden phase (`build test golden`, wall): before 196.7 s (native 72.6 s, wasm 123.5 s); after 234.1 s on the first run (native 73.3 s, `.linux` 32.2 s of which about 29 s rebuilt 10 linux64 release builds whose input had changed, wasm 121.7 s); warm in the full `build test` the `.linux` gate takes 6.7 s (up-to-date checks of the 13 builds plus 3 s of verification), so the golden phase grows by about 7 s (3.5 %) when nothing is rebuilt. 9P vs the Linux file system for the 77 verifications in one script: 3.0..3.3 s vs 0.3..0.5 s copying + 2.3 s, so nothing is copied; one wsl.exe call instead of 77 (about 170 ms each). Physics code unchanged. Jobs on Linux (3-22c item 3): circles2k tick mean at `--jobs 0/1/3/7` 527/516/530/534 us Linux vs 587/541/530/536 win64; bullets1k 186/190/184/184 vs 204/190/190/189 (no spin added).
4. Golden files updated: none.
5. Proposed decision changes or open issues:
   - No D-xx changed; choices in docs/decisions.md (3-23 section).
   - The plan's 3-23 plant (a plain raw cast) cannot fail any replay; the gate only sees values the replays reach. A replay that exercises out-of-range float-to-int conversions (e.g. in games/_math) would make that class of divergence visible; proposal for the owner.
   - `bmf_phys_collide`'s tie rule lets a speculative normal tilt up to acos(1 - slop/(2d)) from the closest-feature normal (11.6 degrees seen); kept on purpose (stable faces and ids from speculative to touching). If tunneling or a visible kink ever shows at polygon corners against segment ends, the rejected alternative (contact against the incident face when apart; no golden changed) is described in the PLAN 3-22c note.

## 2026-12-05 — 3-04a SPIR-V module writer, checker and disassembler

1. What changed:
   - `tools/shader/shader_spirv.c` (new): the SPIR-V 1.0 writer (one module per stage, entry point `main` wrapping the source's entry function; interned types and constants; structured control flow; mapping in tools/shader/README.md "SPIR-V back end"), plus the opcode table and enums the checker and disassembler share.
   - `tools/shader/shader_spirv_check.c` (new): our own structural checker (header and tight bound, layout order, define-before-use, per-opcode types, unique types/constants, std140 Block layout, resource bindings, interface rules incl. Flat on integer fragment inputs, structured control flow, dominance of every use).
   - `tools/shader/shader_spirv_dis.c` (new): the disassembler; `tools/shader/shader_main.c`: `--emit` also writes `spirv/<name>.vert.spv` and `.frag.spv` after the checker accepts them (`spirv_invalid` otherwise), new `--dis FILE.spv|FILE.bsl`; `tools/shader/shader.h`: the three entry points.
   - `tests/shaders/expected/color.vert.spvasm`, `color.frag.spvasm` (hand-written, every instruction explained); `tests/test_shader.c`: `shader.spirv_module`, `shader.spirv_check` (19 planted binary defects, 20 000 mutated modules); `tests/tests.c` registrations.
   - Docs: tools/shader/README.md, docs/decisions.md (3-04 section), docs/friction.md, PLAN.md.
2. Test results: see the 3-04b entry (one full `build test` for both sub-tasks).
3. Perf: color.bsl modules 444 + 224 words; the checker about 90 us per module at -O0 (20 000 mutated modules in 1.8 s alone, 3.4 s inside the full run).
4. Golden files updated: none.
5. Proposed decision changes or open issues: see 3-04b.

## 2026-12-05 — 3-04b SPIR-V full language coverage, the Vulkan header

1. What changed:
   - `tools/shader/shader_spirv.c`: every construct and intrinsic of the language (all operators by signedness, shifts masked with 31 for non-constant amounts, vector selects with a splatted condition, loops, nested if/else-if, early returns, conversions, GLSL.std.450 intrinsics, sampling); one id-creating call per statement (argument order differs by ABI, found by `linux_unit`).
   - `build.c` (build.exe rebootstrapped): `emit_shaders` expects and cleans the `.spv` outputs (stamp "shader emit v2"); new `generate_shaders_vulkan` writes `out/gen/shaders_vulkan.h` (and `test_shaders_vulkan.h` for `build test`): u32 arrays, `gpu_vulkan_shader_codes[]` with per-stage uniform/texture/sampler masks cross-checked with the HLSL's `// bmf_resources`; `build shaders` reports `"vulkan"`; every generated shader header defines the id enum only once (`BMF_SHADER_ID_ENUM`, `BMF_TEST_SHADER_ID_ENUM`; D3D11 generator "v4"); the test runner takes the Vulkan headers as inputs; `build_inputs` host check covers them (6 headers).
   - `tests/shaders/expected/{coverage,texture}.{vert,frag}.spvasm` (new); `tests/test_shader.c`: `shader.spirv_coverage`, `shader.spirv_header` (win64), `shader.fuzz` emits, checks and disassembles both stages of every compiled module.
   - Docs: tools/shader/README.md, shaders/README.md (status, SPIR-V mapping, fragment `position.w`), src/gpu/README.md (the Vulkan header), tools/test/README.md, docs/decisions.md, docs/friction.md, PLAN.md (acceptance with evidence, tracker).
2. Test results: full `build test` on the local console, exit 0: host checks 18/18 (`linux_unit` 314/314 passed, 1 skipped; `shader` 6 files; `wgsl` 6/6; `build_inputs` 11 binaries), unit 348/348 (new: `shader.spirv_module`, `shader.spirv_coverage`, `shader.spirv_check`, `shader.spirv_header`), goldens 317/317 (0 inexact), `.linux` 77/77, wasm goldens 77/77, perf 14/14. A first full run the same day failed only `linux_unit` (`shader.spirv_module`, `shader.spirv_coverage`: other ids on Linux, the argument-order bug, fixed). Planted and caught (each reverted, file restored byte-identical): Flat dropped, uint `<` as OpFOrdLessThan, member 1's Offset + 4, nested ifs without OpSelectionMerge (all by the checker; the Offset also by the color disassembly), int `%` as OpSMod and unmasked shifts (coverage disassembly), vector `?:` without the splat, textures at binding N, Position/FragCoord swapped (checker); the Flat plant unguarded stops `build shaders` with `spirv_invalid`. Extra evidence (scratch Python ctypes script, not in the build): graphics pipelines for all six shaders created on the Intel UHD 770 driver, lavapipe (WSL) and SwiftShader's Vulkan ICD.
3. Perf: draw2d modules 1 791 + 2 018 words (7 164 + 8 072 bytes, names 9..13 %), both stages emitted in 115..121 us (-O0 test build); `--emit` of six sources 11..15 ms in process; `build shaders` regenerated 93..127 ms (before, 3-03: 87..108), up to date 37..41 ms (35..40); `shaders_vulkan.h` 49.6 KB; `shader.fuzz` 6.0..6.8 s alone (5.4 s before; 14.2 s inside the full run).
4. Golden files updated: none.
5. Proposed decision changes or open issues:
   - No D-xx changed; choices in docs/decisions.md (3-04 section).
   - Open (language): the fragment stage's `position.w` differs by target (D3D clip w, SPIR-V FragCoord 1/w; WGSL believed to follow Vulkan, not measured). No shader reads it. Proposal: the language defines only `.xy` (and `.z`) of the fragment position, or the checker refuses reading `.w` in the fragment stage.
   - Proposal (owner action): register a SPIR-V generator tool id with Khronos; 0x424D ("BM") is used unregistered.
   - Proposal: extend `lint.arg_order` to two arguments that each call a function taking the same non-const pointer (the 3-04 argument-order bug used a writer pointer, not a stream name).
   - The driver acceptance (pipelines on the Intel driver with zero validation-layer messages) is 3-13's and is not claimed here.

## 2026-12-05 — 3-05 MSL back end

1. What changed:
   - `tools/shader/shader_msl.c` (new): MSL 2.3 text (resources as entry point parameters passed on to the functions that use them, `_bmf_vertex_in` with `[[attribute(N)]]` as `[[stage_in]]` plus `[[vertex_id]]`, varyings `[[user(locnL)]]`/`[[flat]]`/`[[position]]`, `[[color(N)]]`, packed 3-vector uniform members, MSL word table); `tools/shader/shader.h`: `bmf_shader_msl`, `BMF_SHADER_MSL_VERTEX_BUFFER_BASE = 16`; `tools/shader/shader_main.c`: `--emit` also writes `msl/<name>.metal`.
   - `build.c` (rebootstrapped): `emit_shaders` expects and cleans `.metal` (stamp "shader emit v3"), refuses a hand-written `.metal`; new host check `msl_compile` (Apple's `metal.exe`, optional under A-18, skipped with a message).
   - `tests/shaders/expected/{draw2d,color,texture,coverage,names,flat}.metal` (new, read line by line); `tests/test_shader.c`: `shader.msl_text`, `shader.fuzz` emits MSL too; `tests/tests.c` registration.
   - Docs: tools/shader/README.md, shaders/README.md, docs/decisions.md, docs/friction.md, PLAN.md.
2. Test results: full `build test` on the local console, exit 0: host checks 19/19 (`linux_unit` 315/315 passed, 1 skipped; `shader` 6 files; `wgsl` 6/6; new `msl_compile`: ok, skipped loudly, no Metal Developer Tools), unit 349/349, goldens 322/322 (0 inexact), `.linux` 79/79, wasm goldens 79/79, perf 14/14. Planted and caught: `BMF_SHADER_MSL_VERTEX_BUFFER_BASE` = 0 (vertex buffers at `buffer(i)`): `shader.msl_text` 19 failures (golden text, the base above the uniform slots, `[[buffer(0)]]` meeting the vertex buffers); reverted byte-identical.
3. Perf (build time only): `--emit` of six sources with four targets 12..15 ms in process (11..15 before); `build shaders` with the emit regenerated 68..118 ms, up to date 37..43 ms (37..41); `shader.fuzz` 7.2 s alone with the MSL emit (6.0..6.8 s), 14.7 s inside the full run (14.2 s).
4. Golden files updated: none (the `.metal` files are new expected texts of a unit test, not `--update-golden` goldens).
5. Proposed decision changes or open issues:
   - No D-xx changed; choices in docs/decisions.md (3-05 section), among them the goldens in `tests/shaders/expected/` instead of the plan's `tests/golden/msl/`.
   - Open: the MSL has never been compiled (no Apple tools here); the owner can install the Metal Developer Tools for Windows (or set `BMF_METAL`) and run `build test host.msl_compile`. The **Owner hardware** box (Mac images at the parity tolerance) stays with 3-43, which must also build its libraries with fast math off.

## 2026-12-05 — follow-ups from 3-04: fragment `position.w`, `lint.arg_order` for shared pointers

1. What changed:
   - `tools/shader/shader_check.c`: `shader_check_position_reads`/`shader_check_position_stmt`: outside the vertex function a `position` member may be read only through a swizzle of x, y, z (`[interface]` for `.w`/`.a` and for the whole vector; writes fine, compound assignment reads). `tests/test_shader.c`: two error fixtures (44 now); two older fixtures read `input.position.xyz` instead of the whole position (their messages unchanged).
   - `tools/test/golden.c`: `lint.arg_order` also flags two arguments that each pass the same pointer to a non-const pointer parameter (signature table from a first walk over every scanned file, `golden_lint_signatures`); tools/ scanned too (`lint.arg_order.tools`). `tests/test_golden.c`: `golden.lint_arg_order` gets 11 pointer cases (2 flagged).
   - `tests/physics/test_phys_broad.c`: three violations (`broad_test_float(&rng, ...)` twice in one argument list) rewritten as locals in win64's order (no change on win64).
   - Docs: AGENTS.md (lint rule text), tools/test/README.md, shaders/README.md, tools/shader/README.md, docs/decisions.md, docs/friction.md.
2. Test results: the same full run. Planted and caught: `spirv_code(w, SPV_OP_SELECTION_MERGE, 2, spirv_new_id(w), spirv_new_id(w));` in shader_spirv.c (inside `#if 0`, so shader.exe's emit is unaffected): `lint.arg_order.tools` failed with "tools/shader/shader_spirv.c:938: spirv_code(...): 2 arguments pass 'w' to a non-const pointer parameter (spirv_new_id, spirv_new_id)"; reverted byte-identical.
3. Perf: `lint.arg_order` src 32 ms, tests 40, games 21, tools 16 (the signature walk included).
4. Golden files updated: none.
5. Proposed decision changes or open issues: none (the rule's heuristics: function-like macros and `a * f(*p);` as a statement are not seen as calls/declarations correctly; no current case).

## 2026-12-05 — 3-22d saturating conversions in a golden replay (games/_math)

1. What changed:
   - `games/_math/game.c`: action `convert` (BMF_KEY_C); while held, every sample folds `bmf_f32_to_i32` of x, x * 2^32, y * 2^31 and `bmf_color_from_v4(x, y, x * y, -y)`, and every tick the +-2^31 edges, the infinities and NaN, into hashes[13]; state layout unchanged.
   - `games/_math/tests/convert.script` (new), `convert.60hz.bmfr`, `convert.120hz.bmfr` (new, `build test golden._math --update-golden _math.convert`).
   - Docs: PLAN.md, docs/decisions.md, docs/friction.md.
2. Test results: the same full run (`golden._math.convert.{60,120}hz` native, `.resized`, `.linux`, `.wasm` all pass; math.* unchanged and passing). Planted and caught: `return (i32)x;` under `#if BMF_OS_LINUX` at the top of `bmf_f32_to_i32`: `golden._math.convert.60hz.linux` and `.120hz.linux` failed (mismatch at tick 60, the first checkpoint) while native, `.resized`, wasm and the old math.*.linux passed; reverted byte-identical (`build test golden._math` green again).
3. Perf: not a hot path; the replay runs 100 ticks in 61..165 ms natively.
4. Golden files updated: `games/_math/tests/convert.60hz.bmfr` and `convert.120hz.bmfr` (new, the 3-22d scenario); no existing file changed.
5. Proposed decision changes or open issues: none.

## 2026-12-05 — 3-10 Runtime backend selection (`--gpu`)

1. What changed:
   - `src/gpu/gpu.h`: `BMF_GPU_HAS_D3D11/_WEBGPU/_VULKAN` (Vulkan: Windows debug and BMF_AGENT builds, not tools), `BMF_GPU_BACKEND_VULKAN` and `_COUNT`, `bmf_gpu_backend_missing`, `bmf_gpu_backend_name`, `bmf_gpu_unavailable_reason`, `bmf_gpu_adapter_name`, `bmf_gpu_adapter_software`; contract comments for Vulkan.
   - `src/gpu/gpu.c`: every backend point is a `switch` on the backend with one case per compiled backend (no `#if BMF_OS_*` left); init reports why a backend cannot start; the device's adapter name and software flag live in the frontend (timing info reads them).
   - `src/core/core.h`, `core.c`: `bmf_core_gpu` and `bmf_core_options.gpu` (replaces `no_gpu`); `--gpu d3d11|vulkan|webgpu|null` in `CORE_FLAGS` (so `--help` and the unknown-flag list); an explicit backend that is not compiled in or cannot start ends the run with `gpu_backend_unavailable`; the start line names the backend with `bmf_gpu_backend_name` and adds `"software"`.
   - `src/debug/profile.c`: the backend name from `bmf_gpu_backend_name`.
   - `tests/test_core.c` (`core.parse_args`: every `--gpu` name, `--no-gpu`, last one wins, three errors, the flag list), `tests/test_protocol.c` (new `protocol.gpu_flag`; `protocol.process`'s start line with `"software":0`), `tests/test_profile.c`, `tests/tests.c`.
   - `build.c`: host check `gpu_backends` (with 3-11), `help` expects `--gpu NAME` (17 flags).
   - Docs: AGENTS.md (flags), src/gpu/README.md, src/core/README.md, tools/test/README.md, PLAN.md, docs/decisions.md, docs/friction.md.
2. Test results: Full `build test` (2026-12-05, after both tasks): host checks 21/21 (new `gpu_backends`; `vk_layout` skipped loudly; `linux_unit` 316/316, 1 skipped), unit 357/357, goldens 322/322 (0 inexact), linux goldens 79/79, wasm goldens 79/79, perf 14/14, exit 0.
3. Perf (release `--agent`, 5 runs each, interleaved with a build of the old code; medians before -> after): `bmf_gpu_draw` null 3.85 -> 4.03 ns (every run; 3.85 with Vulkan compiled out of the new build: code layout, not the switch), WARP 2.92 -> 2.88 us, UHD 770 82 -> 76 ns; sprites10k `draw2d_flush` p50 at 1280x720: null 46.3 -> 47.1 us, WARP 6.97 -> 7.04 ms, UHD 770 89 -> 95 us (noisy on both sides).
4. Golden files updated: none.
5. Proposed decision changes or open issues: none (choices in docs/decisions.md 2026-12-05, tasks 3-10 and 3-11).

## 2026-12-05 — 3-11 Vulkan instance, device, memory and an offscreen target

1. What changed:
   - `src/gpu/vulkan/vk_api.h` (new): hand-written Vulkan 1.1 declarations (types, constants, 48 structs and unions, entry point types) with the specification's names; sizes and key offsets pinned by static asserts.
   - `src/gpu/vulkan/gpu_vulkan.c` (new): loader (System32 vulkan-1.dll), instance (validation layer and debug utils when installed), device choice, queue, three fixed memory blocks (device-local 64 MiB, ring 16 MiB, staging 16 MiB) with a first-fit suballocator and budget panics, textures, render pass and framebuffer caches, clears, two command buffers and fences (one frame in flight), banded readback, device-lost and create-failure panics, one init log line; buffers, samplers, bind sets, pipelines and draws do nothing yet (one warning line).
   - `src/bmf.c`: includes the backend where `BMF_GPU_HAS_VULKAN`. `src/platform/win32/win32_api.h`: `SetEnvironmentVariableW`.
   - `tests/test_gpu_vulkan.c` (new): `gpu.vulkan_init`, `gpu.vulkan_memory_blocks`, `gpu.vulkan_clear` (UHD 770 and SwiftShader), `gpu.vulkan_result_text`, expected crashes `gpu.vulkan_budget_panics`, `gpu.vulkan_device_lost_panics`, `gpu.vulkan_create_failure_panics`.
   - `tests/test_vk_layout.c` (new) and build.c host check `vk_layout` (optional, A-18); build.c host check `gpu_backends`.
   - Docs: src/gpu/README.md, tools/test/README.md, PLAN.md, docs/decisions.md, docs/friction.md.
2. Test results: Full `build test` (2026-12-05, after both tasks): host checks 21/21 (new `gpu_backends`; `vk_layout` skipped loudly; `linux_unit` 316/316, 1 skipped), unit 357/357, goldens 322/322 (0 inexact), linux goldens 79/79, wasm goldens 79/79, perf 14/14, exit 0. Validation layer: not installed (Windows: no Vulkan SDK; WSL: none), so no layer messages were checked. `vk_layout`: skipped (no `vulkan_core.h`; WSL has no network for libvulkan-dev); against a stand-in header 594 values, 0 mismatches. Planted and caught, each reverted byte-identical: VkImageViewCreateInfo `viewType`/`format` swapped (`vk_layout` with the stand-in; `gpu.vulkan_clear` passes, positional initializers hide it), the ring required DEVICE_LOCAL only (the debug assert in `gpu_vulkan_block_create`), RGBA8_UNORM_SRGB mapped to UNORM (`gpu.vulkan_clear`, 4 failures on both devices), a frame slot reused without waiting for its fence (`gpu.vulkan_init`).
3. Perf: hello release `--agent`, headless, hardware, 7 runs (medians): instance 22.2 ms, device 7.2 ms, memory and command buffers 4.5 ms; process start to the start line 45.7 ms (D3D11 hardware 47.4, WARP 24.0, null 10.9): within SPEC §12.3's 100 ms. Memory: 96 MiB of blocks at init (types 0, 1, 2 on the UHD 770). Frame cost: one fence wait (two frames back), a command pool reset, one submit; draws are not implemented yet, so no frame comparison until 3-14.
4. Golden files updated: none.
5. Proposed decision changes or open issues: the owner's O-7 (`libvulkan-dev` in WSL, needs network) turns `vk_layout` on, and the Windows Vulkan SDK's validation layer turns on the messenger checks (A-18); 3-12 should upload initial texture data and must keep the "incomplete backend" warning only while calls remain no-ops.

## 2026-12-05 — 3-12 Vulkan resources and bind sets

1. What changed:
   - `src/gpu/vulkan/gpu_vulkan.c`: buffers (dynamic: two 256-aligned ring regions, DISCARD/NO_OVERWRITE by write period with a wait for the period before last; default: device-local `VkBuffer`s filled by uploads, zeros by `vkCmdFillBuffer`), an upload command buffer per frame slot submitted in front of the frame (barriers on both sides; staging in 4 MiB bands, freed when the slot's submit is done, flush-and-retry when full outside a render pass), texture uploads, SAMPLED textures resting in SHADER_READ_ONLY_OPTIMAL (after create, pass, readback), samplers, per-shader set and pipeline layouts from `out/gen/shaders_vulkan.h` (debug assert against the SPIR-V Binding decorations), descriptor sets from one pool of 256, init limits (256-byte uniform offsets, 64 KiB ranges), tests-only buffer readback, held GPU copy and object count; the "incomplete backend" warning now names only pipelines and draws.
   - `src/gpu/vulkan/vk_api.h`: samplers, descriptor sets and pools, pipeline layouts, events, memory barriers, buffer copies (structs, constants, entry points, static asserts). `tests/test_vk_layout.c`: list regenerated (729 values).
   - `src/gpu/gpu.c`: Vulkan cases for buffer, sampler and bind set create/destroy/write; the bind set slot assert for Vulkan.
   - `tests/test_gpu_vulkan.c`, `tests/tests.c`: `gpu.vulkan_buffers`, `gpu.vulkan_textures` (both on the UHD 770 and SwiftShader).
   - Docs: src/gpu/README.md, tools/test/README.md, PLAN.md, docs/decisions.md, docs/friction.md.
2. Test results: full `build test`: host checks 21/21 (`vk_layout` skipped loudly: no `vulkan_core.h`; with a stand-in header 729 values, 0 mismatches), unit 359/359, goldens 322/322 (0 inexact), linux goldens 79/79 (`linux_unit` 316/316, 1 skipped), wasm goldens 79/79, perf 14/14, exit 0. Planted and caught, each reverted byte-identical: the ring never changing region (`gpu.vulkan_buffers`, also by the held GPU copy alone), the texture binding base 0 instead of 8 (the Intel driver crashed without the validation layer; the new layout assert in `gpu.vulkan_textures` now names it), the end-of-pass and after-upload transitions to SHADER_READ_ONLY_OPTIMAL removed (`gpu.vulkan_textures`). Validation layer: not installed, not checked (A-18).
3. Perf: no D3D11 or null path changed beyond new `case` labels in gpu.c's switches; Vulkan `bmf_gpu_buffer_write` on a dynamic buffer is a memcpy into the mapped ring (plus, on a period's first write, a serial compare). The D3D11 `draw2d_flush` before/after numbers are measured once for 3-12 and 3-13 together (3-13's entry), since 3-13 adds the draw path. 1000 create/destroy cycles: 83 ms on the UHD 770, 18 ms on SwiftShader.
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for the D-xx. Open: the validation layer (A-18) and `vulkan_core.h` (O-7) are still missing here, so Vulkan usage is checked by two drivers and the backend's own asserts only.

## 2026-12-05 — 3-13 Vulkan pipelines, passes, draws, readback

1. What changed:
   - `src/gpu/vulkan/gpu_vulkan.c`: shader modules per shader id, graphics pipelines from the generated SPIR-V (gpu.h's blend, topology, cull and depth states; dynamic viewport and scissor; made against the cached render pass of the formats), the flipped viewport at every pass, draws that skip redundant pipeline, descriptor set (bind set slot + ring flip counter for dynamic offsets) and vertex buffer binds, scissor rectangles, a debug assert that sampled textures are in SHADER_READ_ONLY_OPTIMAL; the "incomplete backend" warning removed.
   - `src/gpu/vulkan/vk_api.h`: shader modules, pipeline state structs, viewport, the draw and bind entry points (static asserts). `tests/test_vk_layout.c`: list regenerated (923 values).
   - `src/gpu/gpu.c`: Vulkan cases for pipeline create/destroy and draw (scissor first).
   - `tests/test_gpu_vulkan.c`, `tests/tests.c`: `gpu.vulkan_triangle_pixels`, `_texture_sampling`, `_blend_depth`, `_scissor_pixels`, `_flat_varying`, `_readback_rows`, `_every_pipeline` (each on the UHD 770 and SwiftShader), expected crash `gpu.vulkan_draw_layout_check_panics`.
   - `tests/test_webgpu.c`: unit test `vulkan.goldens`; `build.c`: host check `vulkan` (after `webgpu`); `tools/test/test_main.c`: `vulkan.goldens` needs a host check (skipped by `build test unit`).
   - Docs: AGENTS.md (the `--gpu` Vulkan wording), src/gpu/README.md, tools/test/README.md, tools/shader/README.md, shaders/README.md, PLAN.md (3-13 and 3-04's driver acceptance box), docs/decisions.md.
2. Test results: full `build test`: host checks 22/22 (new `vulkan`: 7 shots; `vk_layout` skipped loudly, with a stand-in header 923 values, 0 mismatches; `linux_unit` 316/316, 2 skipped), unit 368/368, goldens 322/322 (0 inexact), linux goldens 79/79, wasm goldens 79/79, perf 14/14, exit 0. `vulkan.goldens` on the UHD 770 against WARP: max channel difference 1..3 per scene, nothing beyond 16. Planted and caught, each reverted byte-identical: the viewport not flipped (`gpu.vulkan_triangle_pixels`, all 7 `vulkan.goldens` scenes), PREMULTIPLIED's color factors swapped (`gpu.vulkan_blend_depth`), scissor y from the bottom (`gpu.vulkan_scissor_pixels`). Validation layer: not installed, not checked (A-18).
3. Perf (release `--agent`, sprites10k `--replay tests/bench.60hz.bmfr --profile --size 1280x720 --headless`, 5 interleaved runs against a copy of the tree with the pre-3-12 gpu.c and gpu_vulkan.c; medians): D3D11 on the UHD 770 `draw2d_flush` p50 100.7 -> 92.5 us (runs 81..261 vs 83..263: noise), frame p50 7.53 -> 7.52 ms, GPU `core.frame` p50 7.52 -> 7.51 ms; null backend `draw2d_flush` p50 47.6 -> 47.9 us. Vulkan on the same GPU (after): `draw2d_flush` p50 68.0 us (67.2..70.3, 0.74x D3D11's), `gpu_end_frame` p50 24 us (D3D11 7.3 ms: D3D11 blocks in its present/flush path, Vulkan waits on the fence at begin_frame), frame p50 7.27 ms (D3D11 7.52); GPU pass time on Vulkan comes with 3-15. Debug test runner, 10 000 draws: Vulkan 392 ns/draw identical state, 748 ns alternating pipelines (D3D11 1A-14: 360 / 670 ns).
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for the D-xx. Open: the validation layer (A-18) and `vulkan_core.h` (O-7) are not installed here; 3-14 (swapchain) and 3-15 (timing, game goldens on Vulkan, perf gate) are next.

## 2026-12-05 — 3-14 Vulkan swapchain on Win32

1. What changed:
   - `src/gpu/vulkan/gpu_vulkan.c`: with a window, VK_KHR_surface and VK_KHR_win32_surface, a surface on the HWND, a device whose graphics queue presents and has VK_KHR_swapchain, a B8G8R8A8_UNORM / SRGB_NONLINEAR swapchain (2 images, 3 with MAILBOX; FIFO with vsync, else MAILBOX, else IMMEDIATE), acquire in begin_frame after the fence wait (4 acquire semaphores, per-image render semaphores), the first submit for the image waits on its acquire, end_frame moves it to PRESENT_SRC and presents, a held image when a frame renders nothing to the window, skipped frames when minimized / out of date / the window's size not yet the surface's, re-creation before the next frame on OUT_OF_DATE, SUBOPTIMAL and resize; framebuffers keyed by view too; a debug assert that at most one frame is in flight when a frame begins; `gpu_vulkan_result` (tests-only one-shot forced results for acquire and present).
   - `src/gpu/vulkan/vk_api.h`: semaphores, surface, swapchain and Win32 surface declarations (static asserts); `tests/test_vk_layout.c`: 69 more values (992).
   - `src/gpu/gpu.c`: Vulkan present flag and surface resize. `src/gpu/gpu.h`: contract comments (surface format, begin_frame, resize on Vulkan).
   - `tests/test_gpu_vulkan.c`, `tests/tests.c`: `gpu.vulkan_surface_present`.
   - Docs: src/gpu/README.md, AGENTS.md (the `--gpu` Vulkan wording), PLAN.md, docs/decisions.md, docs/friction.md. `src/platform/win32`: no change needed (the HWND from `bmf_platform_window_native`, the module from `GetModuleHandleW(0)`, both already declared).
2. Test results: full `build test`: host checks 22/22 (`vk_layout` skipped loudly; with a stand-in of the new vk_api.h 992 values, 0 mismatches; `linux_unit` 316/316, 2 skipped), unit 369/369, goldens 322/322 (0 inexact), linux goldens 79/79, wasm goldens 79/79, perf 14/14, exit 0. Planted and caught: two frames in flight (`GPU_VULKAN_FRAMES` 3): the begin_frame assert stopped `gpu.vulkan_surface_present`; restored byte-identical.
3. Perf: windowed `profile 600`, release `--agent`, 3 alternating runs, medians, on a locked console session (see friction): hello D3D11 frame p50 255.6 / p99 559.1 ms vs Vulkan 31.9 / 34.0 ms; InfiniteBounce 256.2 / 753.4 vs 32.0 / 35.4 ms; `draw2d_flush` p50 13.4 vs 10.8 us and 72.9 vs 59.6 us. No D3D11 or null code changed beyond new `case` labels in gpu.c; headless Vulkan begin_frame adds one compare and the in-flight counter.
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for the D-xx (choices within the brief in docs/decisions.md). Open: rerun the windowed numbers and look at the presented window on an unlocked desktop; the validation layer (A-18) is still not installed, so the swapchain's synchronization was checked by results only; the Intel driver's first swapchain costs about 110 ms of windowed start-up.

## 2026-12-05 — 3-15 Vulkan GPU timing, hardware goldens, perf gate (M20 done)

1. What changed:
   - `src/gpu/vulkan/gpu_vulkan.c`: pass timing: a 512-query timestamp pool when the queue has timestampValidBits (else unavailable with the reason), a timed slot reset in its frame's commands, BOTTOM_OF_PIPE stamps before and after each timed pass, the frame's last submit serial per slot, results read once that submit's fence is signaled (polled; waited for by `bmf_gpu_timing_finish`), ticks masked and counted at round(1e9 / timestampPeriod) Hz; tests-only `gpu_vulkan_test_no_timestamps`.
   - `src/gpu/vulkan/vk_api.h`: query pool declarations, vkGetFenceStatus; `tests/test_vk_layout.c`: 16 more values (1008).
   - `src/gpu/gpu.c`: Vulkan cases in the timing stamp, read, frame begin and init switches. `src/gpu/gpu.h`: the timing contract comment. `src/debug/profile.c`: no change needed (it already names the backend).
   - `tests/test_gpu_vulkan.c`, `tests/tests.c`: `gpu.vulkan_timing`.
   - `tools/test/golden.c`: `.vulkan` checks for the non-test games (a Vulkan frame per replay tick, verified; shots at the parity tolerance against the d3d11 goldens; a loud skip without Vulkan); `golden_compare_image_within` takes the tolerance.
   - `build.c`: host check `gpu_timing` also runs hello on Vulkan (`--gpu vulkan --hardware-gpu`); `bootstrap.bat` rerun.
   - Docs: src/gpu/README.md, tools/test/README.md, AGENTS.md (the `--gpu` wording, the `.vulkan` golden checks), PLAN.md (3-15, M20), docs/decisions.md, docs/friction.md.
2. Test results: full `build test`: host checks 22/22 (`vk_layout` skipped loudly; stand-in 1008 values, 0 mismatches; `linux_unit` 316/316, 2 skipped), unit 370/370, goldens 471/471 (0 inexact; 149 `.vulkan`: 57 replays and 92 shots of hello, InfiniteBounce, Marblewright, Voltswarm and Emberdeck on the UHD 770, largest channel difference 1..3, no pixel beyond the parity tolerance), linux goldens 79/79, wasm goldens 79/79, perf 14/14, exit 0. Planted and caught (each restored byte-identical): timestampPeriod ignored (the heavy pass read 0.196 ms for 10.2 ms: the wall-clock bound failed on the UHD 770), the end stamp written to the previous slot (frames never came back, both devices).
3. Perf: the gate on the UHD 770 (release `--agent`, `--headless --hardware-gpu`, 1280x720, 5 alternating runs, medians): sprites10k `draw2d_flush` p50 Vulkan 68.2 us vs D3D11 94.9 us (0.72x, gate 1.10x), GPU `core.frame` p50 7.28 vs 7.53 ms (0.97x, gate 1.25x), `gpu_end_frame` p50/p99 21.4 / 49.8 us vs 7291 / 8826 us, frame p50/p99 7.25 / 8.77 vs 7.53 / 9.05 ms; InfiniteBounce autopilot_30: `draw2d_flush` 29.3 vs 37.8 us (0.77x), `core.frame` 1.533 vs 1.600 ms (0.96x), `gpu_end_frame` 17.2 / 33.5 vs 1524 / 1800 us, frame 1.57 / 2.47 vs 1.64 / 1.97 ms. D3D11 did not regress (3-13: sprites10k `draw2d_flush` 92.5 us, frame 7.52 ms); its code path gained only `case` labels. Vulkan timing cost per frame: one reset and two stamps per timed pass, one fence status poll.
4. Golden files updated: none (the `.vulkan` checks compare with the existing d3d11 goldens and store nothing, A-19).
5. Proposed decision changes or open issues: none for the D-xx. Open: the validation layer (A-18) and `vulkan_core.h` (O-7) are not installed, so the zero-message and real-header layout checks of M20 have not run anywhere; 3-14's windowed numbers and the presented image need a rerun on an unlocked desktop; the `.vulkan` golden checks add about 130 s to `build test` (the long InfiniteBounce replays render a debug-build frame per tick).

## 2026-12-05 — 3-24 X11 window and input

1. What changed:
   - `src/platform/linux/linux_window.c` (new): the window part of platform.h shared by X11 and Wayland: the evdev key table (`bmf_linux_key_from_evdev`), UTF-8 text (`bmf_linux_utf8_next`), held keys/buttons/touches with win32's repeat and release rules, focus loss releasing everything, touch slots 0..9, the summed raw motion, the dispatch, gamepad stub (3-26), `bmf_request_fullscreen`/`bmf_vibrate` (moved from linux_core.c).
   - `src/platform/linux/linux_x11.c` (new): libX11/libXi by dlopen, hand-written Xlib and XInput2 declarations with static asserts, the window (WM_DELETE_WINDOW, _NET_WM_PING, _NET_WM_NAME, WM_CLASS, left_ptr cursor), detectable auto-repeat, the input method and Xutf8LookupString, buttons 1..9 with the wheel, XI2 raw motion (focused, relative devices only) and XI2.2 touch, focus, ConfigureNotify, Unmap/Map, EWMH fullscreen, Xft.dpi, non-fatal X errors and `display_lost`.
   - `src/platform/linux/linux_core.c`: the window/event/gamepad stubs removed. `src/bmf.c`: includes the two files.
   - `src/platform/platform.h`: `bmf_platform_window_system`, `bmf_platform_window_failure`, `bmf_linux_native_window` (the native handle on Linux, for 3-27). `src/platform/win32/win32_window.c`, `src/platform/web/web_platform.c`: the two functions.
   - `src/core/core.c`: the window failure reason in `window_failed`, `"window":"<system>"` in windowed start lines, a 16 ms sleep per frame for a window on the null backend.
   - `tests/test_platform_window.c`, `tests/tests.c`: `platform.evdev_key_table`, `platform.window_x11` (Linux only).
   - Docs: src/platform/README.md, AGENTS.md (Linux bullet), PLAN.md (3-24), docs/decisions.md, docs/friction.md.
2. Test results: full `build test` (one run, exit 0): host checks 22/22 (`linux_unit` 318/318, 2 skipped; `linux_elf`, `linux_help`, `linux_reload` pass; `vk_layout` and `msl_compile` skipped loudly as before), unit 370/370, goldens 471/471 (0 inexact), linux goldens 79/79, wasm goldens 79/79, perf 14/14. `platform.window_x11` alone 8/8 consecutive runs (about 5.4 s each; the window manager's answers dominate). Planted and caught, each restored byte-identical: the keycode offset of 8 forgotten (`platform.window_x11`: "F5 down, not a repeat" + 6), focus loss without key-ups (`platform.window_x11`: "focus loss: 1 events, expected 3"; `platform.evdev_key_table`: touch event count 14 instead of 24).
3. Perf: the X11 event pump with nothing pending 290 to 307 ns per `bmf_platform_poll_events` (debug, WSL2; before: the stub, nothing). Windowed hello on the null GPU: 88 to 117 frames in a 2 s `run` (the 16 ms sleep plus the frame; before: no window). Release hello linux64 136 440 bytes. No hot path of the simulation or draw touched.
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for the D-xx (choices in docs/decisions.md). Open: the window shows nothing until Vulkan (3-27); X11's DPI is read once at open; no XI2 pens; tested only under WSLg's Xwayland and weston window manager (no desktop X server here); a lost X connection exits from inside Xlib's IO error handler.

## 2026-12-05 — 3-25 Wayland window and input

1. What changed:
   - `src/platform/linux/linux_wayland.c` (new): libwayland-client and libxkbcommon by dlopen; our own interface tables for 20 interfaces (wl_registry .. wl_output, xdg_wm_base, xdg_positioner, xdg_surface, xdg_toplevel, xdg_popup, zxdg_decoration_manager_v1, zxdg_toplevel_decoration_v1) and listener tables; requests through `wl_proxy_marshal_array_flags`; the toplevel with server-side decorations when offered; a black wl_shm placeholder buffer (memfd, never written) until a GPU presents (3-27); configure/ack with the windowed size kept across maximized/fullscreen/tiled; scale from preferred_buffer_scale or the outputs; pointer, wheel by frame, touch, keyboard with the xkb keymap, client-side repeat; ping/pong; errors as `display_lost`.
   - `src/platform/linux/linux_window.c`: Wayland in the dispatch (Wayland when asked or when WAYLAND_DISPLAY is set, X11 as the fallback and otherwise), touch positions kept for Wayland's touch up (`linux_input_touch_end`), `linux_env`. `src/platform/linux/linux_syscall.h`: memfd_create, ftruncate, ppoll (x86_64 and aarch64), `linux_pollfd`. `src/bmf.c`: includes linux_wayland.c.
   - `src/platform/platform.h`: `bmf_window_system` and `bmf_window_desc.system`. `src/core/core.h`, `src/core/core.c`: `--window auto|x11|wayland` (x11/wayland refused off Linux), passed to the window. `build.c`: host check `help` lists `--window NAME` (bootstrap.bat rerun).
   - Tests: `tests/test_platform_window.c` (`platform.wayland_events`, `platform.wayland_tables`, `platform.wayland_core_tables`, `platform.wayland_xml`, `platform.window_wayland`; the X11 test now asks for X11), `tests/tests.c`, `tests/test_core.c` (`--window` parsing, the unknown-flag list), `tests/test_gpu_d3d11.c` (the desc's new field).
   - Docs: src/platform/README.md, AGENTS.md (Linux bullet, flags), PLAN.md (3-25), docs/decisions.md, docs/friction.md.
2. Test results: full `build test` (one run, exit 0): host checks 22/22 (`linux_unit` 323/323, 2 skipped; `help` 18 flags; `linux_help` 1 931 bytes identical; `linux_elf`, `linux_reload` pass; `vk_layout`, `msl_compile` skipped loudly as before), unit 370/370, goldens 471/471 (0 inexact), linux goldens 79/79, wasm goldens 79/79, perf 14/14. `platform.window_wayland` 4 of 4 consecutive runs alone (about 2.4 s each, mostly weston answering the close). Planted and caught, each restored byte-identical: `XDG_TOPLEVEL_SET_TITLE` 2 -> 1 (weston: "invalid arguments for xdg_toplevel@13.set_parent"; `platform.window_wayland` failed at open, `platform.wayland_tables` "xdg_toplevel opcode 1 is set_title"); wl_pointer.set_cursor without its allow-null mark (`platform.wayland_core_tables`).
3. Perf: the Wayland event pump with nothing pending 150 to 396 ns per poll (debug, WSL2); X11 unchanged (311 ns). Windowed hello on Wayland: 114 ticks in a 2 s `run` (null GPU, 16 ms sleep per frame). Release hello linux64: 176 864 bytes (3-24: 136 440; the Wayland tables and code add 40 KB; SPEC §12.3's < 300 KB still holds). No simulation or draw hot path touched.
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for the D-xx (choices in docs/decisions.md). Open: O-7 (wayland-protocols and libwayland-dev in WSL) to run the XML comparison for real; no cursor image and no compose/dead keys on Wayland; no minimize notification on compositors before xdg_wm_base v6; real Wayland input (keys, pointer, touch) not exercised end to end (no injection under WSLg): owner check on a desktop Linux; 3-27 must stop attaching the placeholder buffer once Vulkan presents into the surface.

## 2026-12-05 — 3-26 evdev gamepads

1. What changed:
   - `src/platform/linux/linux_gamepad.c` (new): gamepads through evdev with raw system calls: `/dev/input/eventN` read-only and non-blocking, `EVIOCGBIT`/`EVIOCGKEY`/`EVIOCGABS`/`EVIOCGID` and the sysfs driver link; a gamepad = `BTN_SOUTH` + `ABS_X`/`ABS_Y`; the layout (sticks RX/RY else Z/RZ, triggers Z/RZ else BRAKE/GAS else digital TL2/TR2, hat and BTN_DPAD_*, gamepad.rst positions with xpad/Microsoft Xbox labels); values scaled in integers to XInput's raw ranges, then win32's dead zones and trigger threshold; frames at SYN_REPORT, SYN_DROPPED resync; inotify on /dev/input plus a rescan at most once a second; unplug on ENODEV/end of file; 4 slots; `bmf_platform_gamepad_get`.
   - `src/platform/linux/linux_window.c`: the stub removed; pads polled in `bmf_platform_poll_events` while a window is open, closed with the window. `src/platform/linux/linux_syscall.h`: ioctl, inotify_init1, inotify_add_watch (x86_64 and aarch64), EACCES, ENODEV, O_NONBLOCK, IN_*. `src/bmf.c`: includes the file.
   - `tests/test_platform_window.c`, `tests/tests.c`: `platform.evdev_gamepads` (Linux only).
   - Docs: src/platform/README.md, AGENTS.md (Linux bullet), PLAN.md (3-26), docs/decisions.md.
2. Test results: full `build test` (one run, exit 0): host checks 22/22 (`linux_unit` 324/324, 2 skipped; `vk_layout`, `msl_compile` skipped loudly as before), unit 370/370, goldens 471/471 (0 inexact), linux goldens 79/79, wasm goldens 79/79, perf 14/14. Planted and caught, restored byte-identical: ABS_HAT0Y's sign flipped (`platform.evdev_gamepads`: "hat up: expected 1157, got 2181", 2 failures).
3. Perf: per poll with a window open: one inotify read plus one read per pad (none here), a rescan only after a change and at most once a second (WSL: one failed open of /dev/input per second). Windowed hello on Wayland: 116 ticks in a 2 s `run` (3-25: 114). Release hello linux64: 184 488 bytes (3-25: 176 864; +7.6 KB). No simulation or draw hot path touched.
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for the D-xx (choices in docs/decisions.md). Open: no real pad has been read (WSL has no /dev/input and /dev/uinput is root-only): the owner check on a desktop Linux; the xpad/Microsoft label rule and the trigger-axis order are from the drivers' documented mappings, not from devices; no rumble; minimized-window and `BTN_TRIGGER_HAPPY` D-pads not handled.

## 2026-12-05 — 3-27 Vulkan on Linux, lavapipe goldens

1. What changed:
   - `src/gpu/vulkan/gpu_vulkan.c`: Linux: libvulkan.so.1 through `bmf_platform_library_load`; `VK_KHR_xlib_surface`/`VK_KHR_wayland_surface` by the native window's kind (`vkCreateXlibSurfaceKHR`, `vkCreateWaylandSurfaceKHR`); `gpu_vulkan_window_minimized` (IsIconic on win32, 0 on Linux); swapchain images with TRANSFER_SRC when the surface offers it (`surface_readable`); `bmf_linux_window_gpu_presents` at swapchain create and shutdown. `src/gpu/vulkan/vk_api.h`: the two create-info structs (static asserts), flags, sTypes, PFNs. `tests/test_vk_layout.c`: the two sTypes.
   - `src/gpu/gpu.h`, `src/gpu/gpu.c`: `BMF_GPU_HAS_VULKAN` in every Linux build; `bmf_gpu_surface_readable` (contract), the surface slot's COPY_SRC, reading the surface only inside a frame; the "not compiled in" text.
   - `src/core/core.c`, `src/core/core.h`: Vulkan as Linux's default backend; a windowed `shot` of the view's size renders into the surface and reads it before presenting when the surface is readable; `--gpu` help text.
   - `src/platform/platform.h`, `src/platform/linux/linux_window.c`, `linux_wayland.c`: `bmf_linux_window_gpu_presents`; no Wayland placeholder buffer while the GPU presents (a commit alone for configures), `placeholder_attaches` for the tests. `src/bmf.c`: the Linux GPU includes.
   - `build.c`: linux64 shader headers `shaders_vulkan.h` (+ `test_shaders_vulkan.h` for the runner) through `linux_shaders` (emit + `generate_shaders_vulkan`), `generate_shaders_ids` removed; `build_inputs` expectations; host check `linux_vulkan` (bootstrap.bat rerun).
   - Tests: `tests/test_gpu_vulkan.c` (Linux: the helpers, SwiftShader parts Windows-only, `gpu.vulkan_linux_surface`), `tests/tests.c` (Vulkan tests on Linux, `protocol.phys_draw` and `shot.capture` on Linux), `tests/test_webgpu.c` (`vulkan.goldens`: the stored lavapipe set, parity vs WARP, windowed vs headless, Windows Vulkan vs the stored set), `tests/test_protocol.c` (`protocol.gpu_flag` on Linux), `tests/test_shot.c`.
   - Goldens: `tests/golden/vulkan/vulkan.{hello,physics_falling,physics_stack,physics_joints,sprites10k,clip,text}.png` (new).
   - Docs: src/gpu/README.md, src/platform/README.md, tools/test/README.md, AGENTS.md (Linux bullet), PLAN.md (3-27), docs/decisions.md.
2. Test results: full `build test` (one run, exit 0): host checks 23/23 (new `linux_vulkan`: 7 lavapipe shots and 2 windowed; `linux_unit` 345/345, 2 skipped (from 324: the Vulkan tests, `gpu.vulkan_linux_surface`, `protocol.phys_draw`, `shot.capture` now run on Linux); `build_inputs` 11 binaries with linux64 on `shaders_vulkan.h`; `vk_layout` and `msl_compile` skipped loudly as before), unit 370/370 (`vulkan.goldens`: lavapipe vs WARP max 4, 0 px beyond 16; windowed vs headless max 0; Intel vs WARP max 3, vs the stored set max 4), goldens 471/471 (0 inexact), linux goldens 79/79, wasm goldens 79/79, perf 14/14. Planted and caught, restored byte-identical: an sRGB swapchain format (`vulkan.goldens`: both windowed frames 50 946 px beyond 16, max 75; `gpu.vulkan_linux_surface` 4 failures, surface 188/137/225 for 128/64/191).
3. Perf (release `--agent`, WSL2, lavapipe on the i9-14900K, `profile 120` at 1280x720): sprites10k GPU pass `core.frame` p50 13.4 ms (p99 15.7), draw2d_flush p50 77.7 us (null backend 47.9 us), frame mean 14.1 ms; hello GPU pass p50 1.47 ms, draw2d_flush p50 3.2 us (null 2.1 us). Debug unit tests on lavapipe: draw submit 287 ns/draw same state, 331 ns alternating pipelines (Intel on Windows: 397 / 654). Vulkan init in WSL: instance 4 to 150 ms (the first run after a WSL start scans ICDs), device 8 to 30 ms. Windowed: X11 2 485 frames in a 2 s `run` (Xwayland does not pace lavapipe's presents), Wayland 89 to 125 frames in 6 s at 1280x720 (weston under WSLg). Release hello linux64: 245 520 bytes (3-26: 184 488; the Vulkan backend adds 61 KB; < 300 KB, SPEC §12.3). No simulation hot path touched; the `.linux` gate still runs `--no-gpu`.
4. Golden files updated: the seven new `tests/golden/vulkan/vulkan.<scene>.png` (A-19: the stored Vulkan set is lavapipe's; recorded with `build test vulkan.goldens --update-golden vulkan` from the `linux_vulkan` host check's images; no existing golden changed).
5. Proposed decision changes or open issues: none for the D-xx (choices in docs/decisions.md). Open: no Linux GPU driver other than lavapipe exercised (WSL has no /dev/dri); no minimized-window detection on Linux; no Vulkan validation layer in WSL (A-18/O-7), so zero-message checks did not run; one windowed Wayland run of hello stalled at its first frame (tick 0 after 2 s) right after a series of debug runs and did not recur in 7 later runs: watch it on a desktop Linux (owner hardware, 3-29).

## 2026-12-05 — 3-28 PipeWire and ALSA audio

1. What changed:
   - `src/platform/linux/linux_audio.c` (new): the Linux audio device, win32_audio.c's twin. PipeWire first (libpipewire-0.3.so.0 by dlopen, hand-written LP64 declarations with static asserts, `pw_stream_new_simple` on a `pw_thread_loop`, AUTOCONNECT | MAP_BUFFERS | RT_PROCESS, node.latency 480/48000, our own SPA POD writer `linux_spa_audio_format`, the process callback with MXCSR set and restored), ALSA second (libasound.so.2 by dlopen, "default", non-blocking, FLOAT_LE 48 kHz stereo, period near 480, buffer near 3 periods, `snd_pcm_wait`/`_avail_update`/`_writei` from our thread, -EPIPE counted and recovered), then the null pace; reopen and stall rules; `BMF_AUDIO_BACKEND=pipewire|alsa`; one warning in the log when no library loads.
   - `src/platform/linux/linux_core.c`: the 3-22b null stream moved out (header comment). `src/platform/linux/linux_syscall.h`: EIO, EINVAL, EPIPE, EBADFD, ESTRPIPE. `src/bmf.c`: includes linux_audio.c.
   - `src/platform/platform.h`: `BMF_AUDIO_MODE_PIPEWIRE`, `BMF_AUDIO_MODE_ALSA` (internal), the audio comment for Linux. `src/debug/protocol.c`: `audio` prints "pipewire" and "alsa".
   - Tests: `tests/test_platform_audio.c` (Linux: `platform.audio.spa_format`, `.linux_underrun_rule`, `.alsa_stream`, `.pipewire_process`, `.linux_device`), `tests/tests.c`.
   - Docs: src/platform/README.md, src/audio/README.md, tools/test/README.md, AGENTS.md (Linux bullet, `audio` modes), docs/decisions.md (7 entries), docs/friction.md (3), PLAN.md (3-28).
2. Test results: full `build test` 2026-12-05 (one run, exit 0): host checks 23/23 (`linux_unit` 350/350, 2 skipped; from 345: the five new Linux audio tests), unit 370/370, goldens 471/471 (0 inexact), linux goldens 79/79, wasm goldens 79/79, perf 14/14. Planted and caught (restored byte-identical with `cmp`): rate and channels property ids swapped in the POD (`platform.audio.spa_format`: first difference at byte 88), and PipeWire's MXCSR not restored (`platform.audio.pipewire_process`). Not run here: a real PipeWire or ALSA stream (no library in WSL, O-7; no audio device, owner).
3. Perf: the null pace is the same code path as before (one futex wake per 10 ms plus the render, now with an uncontended render-lock CAS per chunk): the `bmf audio` thread of a headless release hello in WSL used 5.7, 6.1 and 6.4 ms CPU per 10 s (993 wakes) after, 5.6, 5.8 and 6.0 ms before (`/proc/<pid>/task/<tid>/schedstat`). A windowed run (the device path, an attempt every 200 ms without libraries) 6.0 ms per 5 s. Release hello linux64: 257 664 bytes (from 245 520: the PipeWire and ALSA paths; < 300 KB, SPEC §12.3). No simulation hot path touched.
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for the D-xx (choices in docs/decisions.md 2026-12-05). Open: both device paths are unproven against real libraries and devices (O-7: `libasound2t64`, `libasound2-plugins`; owner: the 10-minute soaks through each path and a device switch, postponed with 1B-22); the PipeWire declarations were written from the 0.3/1.x ABI and pinned by static asserts only.

## 2026-12-05 — 3-29 Linux acceptance (M21 done)

1. What changed:
   - `tools/test/golden.c`: `golden_check_shot` takes a kind (`GOLDEN_SHOT_D3D11`, `_VULKAN`, `_LINUX`: `--gpu vulkan`, parity, `.linux` names); `golden_linux_main` (`test --golden-linux [filter]`, the linux64 runner in WSL): every game's golden shots on lavapipe against the d3d11 set. `tools/test/test_main.c`: the `--golden-linux` mode.
   - `tools/test/perf.c`: on Linux the linux64 release `--agent` builds, `perf.<g>.<replay>.linux`, history `"target":"linux64"`, summary `linux_perf`.
   - `build.c`: `linux_test_runner` and `linux_runner_mode` (shared by `linux_unit`, the image step and Linux perf); the `.linux` gate also builds the games with selected shots and runs `--golden-linux` (summary gains `images`, `images_passed`); `linux_perf_gate` after the win64 budgets; host check `linux_protocol` with `json_shape` (bootstrap.bat rerun).
   - Docs: SPEC §9.3 (Linux specifics, as approved: A-15, A-16, A-18, A-19), AGENTS.md (Linux bullet: the new checks), src/platform/README.md (acceptance checks; WSLg weston's late round trips), tools/test/README.md (`linux_protocol`, Linux images, Linux perf), docs/decisions.md (5), docs/friction.md (3), PLAN.md (3-29, M21).
2. Test results: full `build test` 2026-12-05 (one run, exit 0): host checks 24/24 (new `linux_protocol`: 28 responses compared, 3 by shape; `linux_unit` 350/350, 2 skipped), unit 370/370, goldens 471/471 (0 inexact), linux goldens 79/79 plus 124/124 images (new `golden.<g>.<shot>.linux`), wasm goldens 79/79, perf 14/14, Linux perf 14/14 (new). Planted and caught (each restored byte-identical with `cmp`): a Linux-only clear-color offset in gpu_vulkan.c (6/6 hello `.linux` shots failed, 96 % of pixels, max 26); an extra key in Linux's `hash` response (`linux_protocol`: 5 differences); a Linux-only busy loop in hello's draw (`perf.hello.*.linux` failed 3 runs each, draw p99 93 and 102 us > 25; win64 passed).
3. Perf (no runtime hot path changed in 3-29; release hello linux64 257 664 bytes, < 300 KB). Budgeted zones p50/p99 in us, win64 | Linux (limit), full run 2026-12-05: bullets1k.bench.60hz tick 187.6/304.8 | 182.2/385.9 (1000); circles2k.bench.60hz tick 236.5/1277.1 | 289.8/1389.7 (2000); emberdeck.daily.60hz draw 8.7/14.8 | 6.0/11.1 (60); emberdeck.daily.60hz draw2d_flush 8.9/11.2 | 8.8/11.7 (100); emberdeck.daily.60hz tick 0.0/1.3 | 0.0/0.6 (10); emberdeck.run_won.60hz draw 8.5/13.0 | 7.2/9.9 (60); emberdeck.run_won.60hz draw2d_flush 8.5/10.6 | 8.5/11.2 (100); emberdeck.run_won.60hz tick 0.1/0.5 | 0.1/0.5 (10); emberdeck.screens.60hz draw 7.2/12.1 | 7.9/19.4 (60); emberdeck.screens.60hz draw2d_flush 9.0/18.5 | 9.0/18.3 (100); emberdeck.screens.60hz tick 0.0/1.6 | 0.0/0.3 (10); emberdeck.scroll_settings.60hz draw 10.1/12.6 | 11.8/18.4 (60); emberdeck.scroll_settings.60hz draw2d_flush 17.6/22.0 | 17.2/25.9 (100); emberdeck.scroll_settings.60hz tick 0.1/1.6 | 0.1/0.4 (10); hello.bounce.120hz draw 1.5/2.3 | 1.2/1.5 (25); hello.bounce.120hz draw2d_flush 2.0/2.8 | 2.0/2.5 (25); hello.bounce.120hz tick 0.0/0.1 | 0.0/0.1 (10); hello.bounce.60hz draw 1.7/2.4 | 1.5/1.7 (25); hello.bounce.60hz draw2d_flush 2.0/3.4 | 2.0/2.1 (25); hello.bounce.60hz tick 0.0/0.1 | 0.0/0.1 (10); marblewright.first_drop.60hz draw 3.2/7.2 | 2.7/7.4 (60); marblewright.first_drop.60hz draw2d_flush 5.1/11.7 | 5.1/11.2 (100); marblewright.first_drop.60hz tick 0.6/2.0 | 0.5/1.6 (15); marblewright.grand_machine.120hz draw 5.1/6.6 | 4.1/4.8 (60); marblewright.grand_machine.120hz draw2d_flush 7.4/9.0 | 7.5/9.4 (100); marblewright.grand_machine.120hz tick 0.2/2.9 | 0.2/2.9 (15); marblewright.pendulum.60hz draw 4.9/7.4 | 4.7/6.2 (60); marblewright.pendulum.60hz draw2d_flush 6.9/11.1 | 6.7/11.1 (100); marblewright.pendulum.60hz tick 0.5/1.7 | 0.4/1.4 (15); sprites10k.bench.60hz draw 67.3/79.6 | 154.3/197.6 (250); sprites10k.bench.60hz draw2d_flush 48.3/55.0 | 47.5/56.6 (250); sprites10k.bench.60hz tick 0.0/0.0 | 0.0/0.1 (10); voltswarm.peak.120hz draw 9.3/33.0 | 7.6/13.2 (50); voltswarm.peak.120hz draw2d_flush 12.0/31.3 | 11.6/19.7 (80); voltswarm.peak.120hz tick 5.0/16.3 | 4.5/9.6 (50); voltswarm.peak.60hz draw 8.1/17.6 | 5.4/11.4 (50); voltswarm.peak.60hz draw2d_flush 10.3/22.7 | 10.2/22.3 (80); voltswarm.peak.60hz tick 6.7/17.8 | 6.0/16.6 (50). sprites10k's draw is 2.2x slower on Linux (the same with `--simd baseline`; not per-frame decommits): proposal below.
4. Golden files updated: none (the Linux shots are compared with the d3d11 set and never stored, A-19).
5. Proposed decision changes or open issues: none for the D-xx (choices in docs/decisions.md 2026-12-05). Open: (a) task proposal: find why sprites10k's `draw` (10 000 `bmf_draw_sprite` calls) takes 154 us p50 on Linux against 67 us on win64 while every other zone is equal or faster (codegen of the System V build, `-fstack-clash-protection`, or WSL itself; within its 250 us budget); (b) the 3-27 Wayland "stall" is WSLg's weston answering round trips 1 to 3 s late (diagnosed, no code change); (c) owner and O-7 items as listed in M21's tracker line: desktop Wayland input, a real pad, the audio soaks (no audio device: postponed with 1B-22/2-30), InfiniteBounce on a desktop Linux, the Wayland XML and ALSA-to-PulseAudio checks (O-7); (d) PLAN §8 says a task whose only open boxes are owner checks gets "blocked: owner hardware", while 3-25..3-28 were marked done with the box open: 3-29 and M21 follow that precedent; the owner may prefer the "blocked" form.

## 2026-12-06 — 3-30 Packaging route and an NDK-free spike (route B)

1. What changed:
   - `tools/apk/apk.h`, `apk.c`, `README.md` (new): our own APK writer, signer and checker (SHA-256, big integers with Montgomery exponentiation and Miller-Rabin, RSA key generation and PKCS #1 v1.5 SHA-256 signatures, DER, self-signed X.509, PEM PKCS #8/#1, the binary XML manifest and its dumper, stored zip writer and reader, APK Signature Scheme v2 signer and verifier, `apk_build`). Kept for 3-31.
   - `tests/test_apk.c` (new; `apk.sha256`, `.bignum`, `.rsa_openssl`, `.rsa_generate`, `.key_certificate`, `.manifest`, `.zip`, `.sign_v2`), `tests/tests.c`, `tools/test/test_main.c` (includes apk.c), `build.c` (tools/apk as a test-runner input).
   - `spikes/android/` (throwaway): `imports.txt`, `main.c` (ANativeActivity_onCreate logging through liblog), `exe.c` (executable with our own aarch64 `_start`), `apk_spike.c` (CRT-free driver), `build.sh`.
   - `docs/spikes/android-apk.md` (new): the report. `docs/decisions.md` (6 entries), `PLAN.md` (3-30).
2. Test results: full `build test` 2026-12-06 (one run, exit 0): host checks 24/24 (`linux_unit` 358/358, 2 skipped), unit 378/378 (from 370: the 8 `apk.*`), goldens 471/471 (0 inexact), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, perf 14/14, linux perf 14/14. Note: during this run 3-31's first source edits (bmf.h `BMF_OS_ANDROID`, linux_core.c/linux_crash.c/linux_audio.c arm64 branches, gpu.h, gpu_vulkan.c's Android branch) were saved; all are inactive on x86_64, Linux and the web; 3-31's own full run covers them. Spike checks: llvm-readobj facts, Python `zipfile`, a Python v2 digest recomputation, OpenSSL (`rsa -check`, `dgst -verify`, `verify -check_ss_sig`) and GNU readelf in WSL all agree (report).
3. Perf: build time only. Key generation 2048 bits 1.2 s in the -O0 + UBSan runner; spike build.sh 1.8 s; spike APK 22 115 bytes, library 3 888, executable 2 960.
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for the D-xx (choices in docs/decisions.md 2026-12-06). Open: the **Owner hardware** box (install, start, logcat line; commands in the report) and the spike's six open risks (no resources.arsc, unversioned bionic references, our `_start` under linker64, the manifest as the package parser reads it, extractNativeLibs=false in place, targetSdk 34).

## 2026-12-06 — 3-31 `build android` target and APK

1. What changed:
   - `build.c`: the android-arm64 section: `FLAGS_ANDROID_ARM64` (+ debug/release, `LINK_ANDROID_COMMON`/`_EXE`/`_SO`), `BIN_ANDROID_ACTIVITY` and `TARGET_ANDROID_ARM64` in `build_binary` (static game, `BMF_ANDROID_ACTIVITY`, the version script), `android_stubs` (from android_imports.txt, unversioned, plus `libbmf.map`), `android_check` and `android_elf_problems` (16 KiB PT_LOADs, TEXTREL, DT_NEEDED, imports, exports, PT_INTERP), `android_apk_problems`, `android_key` (keys/android_debug.pem from RDSEED, or `BMF_ANDROID_KEY`), `command_android` (`build android debug|release <game> [--agent]`), host check `android_build` (6 fixtures) in `HOST_CHECKS`, two `build_inputs` cases, `import_list_read` shared with linux64, usage and header comment; includes tools/apk/apk.c.
   - `src/bmf.h`: `BMF_OS_ANDROID` (additive; `BMF_OS_LINUX` 0 on Android); API.md regenerated (the macro comment only). `src/bmf.c`: the Linux platform files on Android, `android_main.c` (APK) or `linux_main.c` (runner).
   - `src/platform/android/android_imports.txt`, `android_main.c` (new). `src/platform/linux/linux_core.c` (aarch64 `_start`, not in the APK; arm64 vDSO clock), `linux_crash.c` (arm64 context, no SA_RESTORER), `linux_audio.c` (MXCSR save x86_64 only). `src/gpu/gpu.h` (Vulkan compiled in on Android), `src/gpu/vulkan/gpu_vulkan.c` (`libvulkan.so` on Android).
   - `.gitignore` (`keys/`). Docs: AGENTS.md (Android builds), docs/setup.md (7a), src/platform/README.md, tools/test/README.md (`android_build`), tools/apk/README.md, docs/decisions.md (6 entries), docs/friction.md (3), PLAN.md (3-31 and a note for 3-32/3-33).
2. Test results: full `build test` 2026-12-06, run twice: the first (exit 1) failed only `profile.busy_loop` (a timing test: p99 3.7 ms of a 100 us busy loop under machine load; 3 of 3 runs alone passed), the rerun exit 0: host checks 25/25 (new `android_build`: 6 binaries, 3 APKs, 6 fixtures; `build_inputs` 13 binaries; `linux_unit` 358/358, 2 skipped), unit 378/378, goldens 471/471 (0 inexact), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, perf 14/14, linux perf 14/14. `build test lint` (api check, arg-order lint over tools/apk too) passed; API.md regenerated (macro comment only).
3. Perf/size (no runtime hot path changed): hello release `game` (arm64 runner) 234 960 bytes, libbmf.so 21 304, APK 39 227; debug APK 3 641 779 (libbmf.so 3 623 856, runner 3 625 152); _assets release APK 61 184. `build android` full debug 2.9 s, release 4.7 s, up to date 0.34 s; debug key generation 186 ms (build.exe -O1). `android_build` 1.5 s with everything up to date.
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for the D-xx. Open: the **Owner hardware** box of 3-31 (and 3-30's): install, launch, logcat line, `game --help` through adb shell (commands in PLAN 3-31). Unproven until a phone runs them: the aarch64 `_start` under linker64 without `__libc_init`, the arm64 signal-context offsets, `__kernel_clock_gettime@LINUX_2.6.39`, the APK without resources.arsc, unversioned bionic references. The release libbmf.so holds only what the 3-31 entry reaches (LTO); the debug one links the whole engine (no function sections), which is the link proof until 3-32a's entry starts the engine.

## 2026-12-06 — 3-32a Android entry, lifecycle, core services

1. What changed:
   - `src/platform/android/android_api.h` (new): our own declarations of ANativeActivity (80 bytes, 16 callbacks; static asserts), ANativeWindow, AInputQueue, ALooper, AAssetManager/AAsset, liblog and the JNI table indices (checked against OpenJDK 21's jni.h by hand).
   - `src/platform/android/android_input.c` (new, pure, in every test runner): the lifecycle rules (commands to SUSPENDED/RESUMED, RESIZED, FOCUS_*, CLOSE_REQUESTED). `android_main.c` (rewritten): window/events/gamepads of platform.h; the APK's `ANativeActivity_onCreate`, the callbacks, the futex-locked command queue with handshakes, the "bmf engine" thread running `bmf_core_run`, `bmf_android_pak` (AAssetManager, AASSET_MODE_BUFFER), internalDataPath, KEEP_SCREEN_ON, one log line per callback. `android_audio.c` (new): the null device until 3-34. `android_imports.txt`: libandroid's 17 calls.
   - `src/platform/platform.h`: FPCR in `bmf_fpu_setup`/`bmf_fpu_check` (`BMF_FPCR_REQUIRED` 0, `BMF_FPCR_CONTROL_MASK`), `bmf_android_pak`, the Android window handle. `src/platform/linux/linux_core.c`: the APK's per-engine `bmf_platform_init` (fixed argv, /proc/self/auxv, no signal handlers), stdout/stderr to logcat, exe folder = internalDataPath, the vDSO e_machine check, the shared `LINUX_O_DIRECTORY`. `linux_crash.c`: logcat crash lines in the APK, the runner's chain to debuggerd. `linux_syscall.h`: `LINUX_SYS_fcntl`, `LINUX_O_DIRECTORY` per architecture (fixes `bmf_platform_dir_list` on arm64). `linux_gamepad.c`: the shared constant.
   - `src/bmf.c`: Android compiles the Linux core only plus `src/platform/android/` (no X11, Wayland, evdev, PipeWire, ALSA). `src/core/core.c`: the APK's pak through `bmf_android_pak`. `src/gpu/vulkan/gpu_vulkan.c`: an Android window is refused until 3-33.
   - `build.c`: the FPCR rule in `android_check` (`android_fpcr_problems`, llvm-objdump of the thread trampoline and the main thread's start), `android_test_runner` (`out/test/android-arm64-debug/test`), host check `android_build` extended (FPCR re-check, 5 text fixtures, the test runner), `build_inputs` case; bootstrap.bat rerun.
   - Tests: `tests/test_android.c` (new: `platform.android_lifecycle`, `platform.android_lifecycle_ticks`), `tests/tests.c`; Android test-runner build fixes: `tools/test/test_main.c`, `golden.c`, `perf.c` (Linux core on Android), `tests/test_platform.c` (FPU test on arm64: FPCR; signals without the x86_64 restorer; libc.so; named ioctl/fcntl numbers; the stdio test without F_SETPIPE_SZ; the clock test per architecture), `test_protocol.c`, `test_crash.c`, `test_snap.c`, `test_gpu_vulkan.c`, `physics/test_phys_broad.c` (AVX2 twins x86_64 only).
   - Docs: src/platform/README.md (Android), tools/test/README.md (`android_build`), AGENTS.md (Android bullet), docs/setup.md (7a: unit tests and lifecycle on a phone, the emulator), docs/decisions.md (11 entries), docs/friction.md (6), PLAN.md (3-32a).
2. Test results: full `build test` 2026-12-06 (one run, exit 0): host checks 25/25 (`android_build`: 6 binaries, 6 FPCR checks, the Android test runner built (9 208 576 bytes), 3 APKs, 11 fixtures; `build_inputs` 14 binaries; `linux_unit` 360/360, 2 skipped), unit 380/380 (from 378: `platform.android_lifecycle`, `platform.android_lifecycle_ticks`), goldens 471/471 (0 inexact), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, perf 14/14, linux perf 14/14.
   Emulator evidence (Android SDK found installed here, throwaway AVD in the scratch folder; API 36 Google Play x86_64 image, arm64 through ndk_translation; not an Owner hardware tick): hello's debug APK (our writer and v2 signature) installs and starts; logcat shows the start line and one line per callback; home, back to the app, rotation (config_changed, window 1080x2400 to 2400x1080 and back), lock and unlock, the back key (destroy, quit line `{"event":"quit","tick":3307,"frames":946}`, "the engine thread ended"), a second start in the same process (pid kept: a new engine from tick 0) and `am kill` in the background with a cold restart (new pid) all behaved as the unit tests say; ticks stop while suspended. The Android unit-test runner per module (without `gpu.vulkan`, which panics without a Vulkan device there): 311 results passed, 16 failed; after the O_DIRECTORY fix and from the repo layout all but 4 environment failures pass (`platform.linux_clock`: the translator's vDSO has no `__kernel_clock_gettime`, so the system call clock; `protocol.process`/`protocol.gpu_flag`: `/proc/self/exe` children under binfmt translation; `profile.busy_loop`: timing). `platform.thread_fpu_state` passed (FPCR broken in the parent, 0 in the child), and `asset.texgen_atlas` matched win64's golden hash under translation.
   Planted and caught (restored byte-identical, `cmp`): PAUSE leaving `resumed` set (`platform.android_lifecycle`: "after pause: events "" (expected "suspended"), running 1"; `platform.android_lifecycle_ticks`: "step 4 (pause): ticks in 10 frames: expected 0, got 10"); `bmf_fpu_setup` not writing FPCR on arm64 (`build android release games/hello`: `android_elf` "FPCR: linux_thread_main does not write FPCR ...; FPCR: the main thread's start ... does not write FPCR").
3. Perf/size: no win64/Linux/web hot path changed. Android release hello: runner `game` 171 024 bytes (3-31: 234 960; X11/Wayland/evdev/PipeWire/ALSA left out), libbmf.so 178 664 (3-31: 21 304, the entry only; now the engine), APK 196 587; debug APK 3 348 531 (libbmf.so 3 330 608, runner 3 309 288); Android unit-test runner 9.2 MB. On the emulator (translated debug build) the engine ran about 3.5 ticks per frame of null GPU.
4. Golden files updated: none.
5. Proposed decision changes or open issues: (a) proposal (D-03, owner): allow libc `sigaction` in the APK only, so crash handlers are installed through ART's sigchain (our JSON line and dump for faults too, then ART/debuggerd); today the APK reports asserts and panics only, faults go to debuggerd's tombstone. (b) Unproven until a phone runs it (Owner hardware): FPCR's effect on real arm64 (proven here by disassembly and under translation), the vDSO clock lookup on a phone's vDSO, the window handshake timing, the debuggerd chain of the runner, the APK on Android 10..15 (the emulator was Android 16). (c) The test runner spawns children as `/proc/self/exe`, which fails under the emulator's binfmt translation (a phone is not affected).

## 2026-12-06 — 3-32b Android input and services

1. What changed:
   - `src/platform/android/android_input.c`: the input rules (pure): `bmf_android_motion_event` (touch and pen by pointer id, window pixels; joystick axes to pads), `bmf_android_key_event` (AKEYCODE table, back = Escape, gamepad buttons and a gamepad's D-pad to pads), `bmf_android_key_from_keycode`, release on focus loss; the state gains held keys, 10 touch slots and 4 pads.
   - `src/platform/android/android_main.c`: the input queue read field by field and translated (finished as handled or not); the density at onCreate and onConfigurationChanged; the UI thread's request pipe on its looper with the JNI calls (Vibrator.vibrate, View.setSystemUiVisibility immersive-sticky, re-applied at focus gain); the black placeholder frame through ANativeWindow_lock while no GPU presents (`bmf_android_window_gpu_presents`); debug-build logcat lines for discrete input; `bmf_vibrate`, `bmf_request_fullscreen`, `bmf_platform_window_set_fullscreen` on Android. `android_api.h`: the input, configuration, CPU-window and looper declarations. `android_imports.txt`: libandroid's 40 calls.
   - `src/platform/platform.h`: `bmf_android_window_gpu_presents`. `src/bmf.h`: the contract comments of `bmf_request_fullscreen` and `bmf_vibrate` name Android (no signature change); API.md regenerated (`build api`).
   - `tools/apk/apk.c`, `apk.h`: `<uses-permission android:name="android.permission.VIBRATE"/>` in every manifest; `tests/test_apk.c`: the manifest dump expectation gains that element (a content change of the manifest, not a weakened check). `build.c`: android_apk_problems requires the permission; import lines may hold 64 symbols; bootstrap.bat rerun.
   - Tests: `tests/test_android.c` (`platform.android_touch`, `platform.android_keys`, `platform.android_gamepad`), `tests/tests.c`.
   - Docs: src/platform/README.md (Android input and services), AGENTS.md (Android bullet), docs/decisions.md (8 entries), docs/friction.md (2), PLAN.md (3-32b).
2. Test results: full `build test` 2026-12-06 (one run, exit 0): host checks 25/25 (`android_build`: 6 binaries, 6 FPCR checks, the Android test runner (9 304 680 bytes), 3 APKs with the VIBRATE permission checked, 11 fixtures, library imports 48; `linux_unit` 363/363, 2 skipped), unit 383/383 (from 380: `platform.android_touch`, `_keys`, `_gamepad`), goldens 471/471 (0 inexact), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, perf 14/14, linux perf 14/14.
   Planted and caught (unit, restored byte-identical with `cmp`): pointer ids mapped by index instead of id (`platform.android_touch`: "action 2: "" (expected "move 1 (660,1200)")": after the first finger lifts, the second is at index 0 and was taken for a contact not down); positions divided by the dpi scale (the test runs at density 420: "action 0: "down 0 (38.095238,76.190475)" (expected "down 0 (100,200)")", 22 failures).
   Emulator evidence (as in 3-32a; not an Owner hardware tick): taps and a swipe arrive as pointer down/up at the window pixels given (540,1200; 100,300 to 900,300) once the placeholder frame is posted (before it: "Not sending touch gesture ... NO_INPUT_CHANNEL"); keys W and Space down/up, volume up left to the system, back is Escape down/up with the activity staying resumed; `input gamepad keyevent KEYCODE_BUTTON_A` connects pad 0, a gamepad's D-pad goes to the pad and a keyboard's to the Left key; the lifecycle lines show scale 2.625 (density 420); games/_touch's fullscreen button made Android show its ImmersiveModeConfirmation window; InfiniteBounce's bounces appear in `dumpsys vibrator_manager` as 6 ms and 12 ms effects of org.bmf.infinitebounce. The Android unit-test runner on the emulator, per module without `gpu.vulkan`, from the repo layout: 325 distinct tests passed, 4 failed, all environment (`platform.linux_clock`: the translator's vDSO; `protocol.process` and `protocol.gpu_flag`: `/proc/self/exe` children under binfmt translation; `profile.busy_loop`: timing).
3. Perf/size: no win64/Linux/web hot path changed. Android release hello: APK 207 163 bytes, libbmf.so 189 240, runner 171 024 (the input code is the APK's); debug APK 3 444 811 bytes. The input path per event: a handful of AMotionEvent_* calls per pointer and an O(10) slot search.
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for the D-xx (choices in docs/decisions.md 2026-12-06). Open: (a) 3-33 must call `bmf_android_window_gpu_presents(1)` before its swapchain connects to the window (a CPU-connected window takes no swapchain) and 0 when it shuts down; (b) no text input on Android (the NDK's key events carry no characters; a soft keyboard needs an InputConnection through JNI): a task proposal; (c) pads are never DISCONNECTED during a run (no NDK callback); (d) unproven until a phone: real touch screens (multi-touch indices under fast taps), a real gamepad's axis layout (Z/RZ for the right stick is Android's default mapping; some pads use RX/RY), the vibrator and immersive mode on Android 10..15, and 1B-44's touch checklist, whose visual parts need 3-33's GPU (with the null GPU only the debug logcat lines show the input).

## 2026-12-06 — 3-32c APK crash handlers through libc `sigaction`

1. What changed:
   - `src/platform/linux/linux_crash.c`: the APK (`BMF_ANDROID_ACTIVITY`) installs its handlers once per process through libc's `sigaction` (SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP and SIGABRT), keeps bionic's previous actions and chains by calling them (debuggerd's handler: tombstone, default, re-raise); the runner and Linux keep the raw `rt_sigaction` path; `linux_crash_finish` takes info and context; SIGABRT detail and name. `linux_core.c`: the APK's `bmf_platform_init` installs them (process-wide part). `linux_syscall.h`: `LINUX_SIGABRT`.
   - `src/platform/android/android_api.h`: bionic's LP64 `struct sigaction` (`android_sigaction`, static asserts) and `sigaction`. `android_imports.txt`: `apk:sigaction` on the libc.so line (the APK's only).
   - `build.c`: `apk:` symbols (one stub for both binaries; `android_symbol_for`), libbmf.so must import `sigaction` (`ANDROID_APK_REQUIRED_IMPORTS`), the runner must not; a release libbmf.so is disassembled whole and refused when it makes a raw rt_sigaction system call (`android_rt_sigaction_sites`); host check `android_build`: the scan on hello's release runner (positive control) and library, fixtures `no_sigaction`, `runner_sigaction` and four disassembly texts, keys `runner_rt_sigaction_sites`/`library_rt_sigaction_sites`; bootstrap.bat rerun.
   - Docs: src/platform/README.md, tools/test/README.md, AGENTS.md (Android bullet), docs/setup.md (7a: crash dumps from the APK), docs/decisions.md (5 entries), docs/friction.md (1), PLAN.md (3-32c section and tracker).
2. Test results: full `build test` 2026-12-06 (one run, exit 0): host checks 25/25 (`android_build`: 6 binaries, 6 FPCR checks, 3 APKs, library imports 49, runner imports 7, rt_sigaction sites runner 15 / library 0, 17 fixtures; `linux_unit` 363/363, 2 skipped), unit 383/383, goldens 471/471 (0 inexact), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, perf 14/14, linux perf 14/14.
   Planted and caught (restored byte-identical, `cmp`): the APK's install and SIG_DFL chain through the raw `rt_sigaction` (`android_elf`: "does not import sigaction ..."); an extra raw rt_sigaction next to the sigaction call (release: "makes the raw rt_sigaction system call (6 sites)"; debug builds rely on the import rule, decisions).
   Emulator evidence (throwaway AVD in the scratch folder, API 36 x86_64 with ndk_translation; not an Owner hardware tick): hello's debug APK with a planted null write at tick 240 logged `{"event":"crash","reason":"exception","detail":"access_violation accessing 0x0000000000000000",...,"code":"SIGSEGV",...,"tick":240,"phase":"tick","replay":"/data/user/0/org.bmf.hello/files/crash/...hello.bmfr",...}`, then debuggerd's `Fatal signal 11 ... (bmf engine)`, its backtrace through `linux_crash_finish`/`linux_crash_handler`/`hello_tick` and `Tombstone written to: tombstone_00`; the pulled dump replayed on win64 debug into the same crash at tick 240. A planted assert: one line ("reason":"assert") and a tombstone. bionic's `struct sigaction` layout read from the emulator's arm64 libc.so `sigaction` disassembly. Not shown there: SIGABRT (`kill -6` reaches the translated process's host main thread, friction).
3. Perf/size: no hot path changed. hello release libbmf.so 191 664 bytes, APK 209 587, runner 171 136; an up-to-date `build android release` 0.28 s with the whole-library scan.
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for the D-xx. Open: the Owner hardware box of 3-32c (commands in PLAN 3-32c: `kill -SEGV` and `kill -ABRT` through `run-as` on a phone, expecting the crash line, the dump and a tombstone); the SIGABRT and SIGTRAP paths are unproven until then; the release-only rt_sigaction scan leaves debug builds to the import rule.

## 2026-12-06 — 3-33 Vulkan on Android

1. What changed:
   - `src/gpu/vulkan/vk_api.h`: `VK_KHR_android_surface` by hand (`VkAndroidSurfaceCreateInfoKHR` with a static assert, `PFN_vkCreateAndroidSurfaceKHR`, its sType), `VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR`. `tests/test_vk_layout.c`: the two constants.
   - `src/gpu/vulkan/gpu_vulkan.c`: the Android surface; the surface format chosen per surface (B8G8R8A8_UNORM, else R8G8B8A8_UNORM: Android); `gpu_vulkan_window_claim` at surface creation (Android `bmf_android_window_gpu_presents(1, hook)`, Linux's claim moved there), `unclaimed_swapchains`; `gpu_vulkan_surface_create`, `_window_lost` (window destroyed or VK_ERROR_SURFACE_LOST_KHR at acquire, present, capabilities, swapchain create), `_surface_restore` (begin_frame, surface resize), `_acquire_settle`; identity pre-transform with expected SUBOPTIMAL; NATIVE_WINDOW_IN_USE panics naming the cause; end_frame presents only with a live image; log lines for loss/restore and a windowed shutdown summary; test hooks.
   - `src/gpu/gpu.c`: the frontend reports RGBA8_UNORM for an R8G8B8A8 swapchain; `gpu_frame_surface_lost` drops the frame's later surface passes. `src/gpu/gpu.h`: comments. `src/core/core.c`: Vulkan is Android's default backend; a WARN line when a default backend falls back to null; `--gpu` help text.
   - `src/platform/platform.h`, `src/platform/android/android_main.c`: `bmf_android_window_gpu_presents(presents, window_lost)`; WINDOW_DESTROYED calls the GPU's hook before the acknowledgement.
   - `tests/test_gpu_vulkan.c`, `tests/tests.c`: `gpu.vulkan_surface_lifecycle` (Windows). `tools/test/golden.c`: `--golden-linux` in the Android runner (`.android`, android agent runners, creates `out/test/golden/`).
   - Docs: src/gpu/README.md, src/platform/README.md, tools/test/README.md, AGENTS.md (Android bullet: GPU), docs/setup.md (7a), docs/decisions.md (10 entries), docs/friction.md (2), PLAN.md (3-33).
2. Test results: full `build test` 2026-12-06 (one run, exit 0): host checks 25/25 (`android_build` ok, 17 fixtures; `linux_unit` 363/363, 2 skipped), unit 384/384 (new `gpu.vulkan_surface_lifecycle`), goldens 471/471 (0 inexact), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, perf 14/14, linux perf 14/14.
   Planted and caught (restored byte-identical, `cmp`): the claim after vkCreateSwapchainKHR (`gpu.vulkan_surface_lifecycle`: "the window was claimed before every swapchain ..."); window_lost keeping the surface (6 failures, "window lost: swapchain and surface released at once ..."); the frontend keeping BGRA8 for an RGBA swapchain ("... reported as RGBA8_UNORM ..."); on the emulator, the platform not calling the hook at WINDOW_DESTROYED: black screen after home and back.
   Emulator evidence (throwaway AVD, API 36 x86_64, arm64 through ndk_translation; not an Owner hardware tick): `-gpu swiftshader_indirect` gives the translated code a device with maxUniformBufferRange below 64 KiB (refused; the APK falls back to the null GPU, touches work); `-gpu host` (gfxstream, host Intel UHD 770): hello and the four games render from their APKs, rotation (2264x1080 and back), home/back and lock/unlock release and remake the surface with the picture back; the Android runner's `gpu.vulkan_*` 18/18; `test --golden-linux` with the 13 arm64 agent runners 124/124 within the parity tolerance; `profile` reports GPU passes.
3. Perf/size: per-frame cost: two O(1) checks (no surface, a live image at present). `gpu.vulkan_surface_present`'s 1000 resizes 16.5 to 17.1 s before and after (window resizes dominate); 200 loss/restore cycles about 4.7 s on the UHD 770. Android release: hello APK 212 715 bytes (libbmf.so 194 792, runner 173 216); InfiniteBounce APK 522 043, Emberdeck 292 187, Marblewright 322 691, Voltswarm 294 720. Emulator (labelled: translated CPU, host GPU through gfxstream, release agent runners, 1280x720): hello `core.frame` GPU p50 41 us; sprites10k `core.frame` p50 5.95 ms, `draw2d_flush` p50 1.89 ms, `gpu_end_frame` p50 0.44 ms.
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for the D-xx. Open: the Owner hardware box of 3-33 (commands in PLAN 3-33); the compositor's cost of the identity pre-transform for a landscape game on a portrait-native phone (measure; rotate in the vertex stage only if frames suffer); a device with maxUniformBufferRange below 64 KiB (Vulkan's minimum is 16 KiB) falls back to the null GPU: a gpu.h limit to revisit only if a real phone reports it; no `quit` reaches an APK until 3-35, so the shutdown summary line needs a finish (onDestroy) on the phone.

## 2026-12-06 — 3-34 AAudio backend
Status: agent work done; blocked on owner hardware (the 10-minute soak and the headphone reopen, postponed: no audio device (owner, see 1B-22/2-30)).
1. What changed:
   - `src/platform/android/android_audio.c`: rewritten from the null device to AAudio: libaaudio.so by dlopen (hand-written `android_aaudio_api`, setUsage optional), float stereo 48 kHz low-latency shared stream with a buffer of two bursts; the data callback saves the calling thread's FPCR (MXCSR on hosts), sets bmf's, renders in chunks of at most 1024 frames (through scratch for 16-bit or non-stereo streams) and restores it; the error callback only records the error; our audio thread (`android_audio_step`, time as an argument) opens, hands the mixer over at the first callback, reopens after an error, a stall or a reopen request, retries failures every 200 ms with the null pace meanwhile, counts underruns from getXRunCount per stream, closes the stream while the activity does not run. The rules compile into every test runner; the thread, dlopen and platform.h functions are Android's.
   - `src/platform/android/android_main.c`: the lifecycle tells audio whether the activity runs (paused at every engine start until RESUMED). `src/bmf.c`: android_audio.c in the test runners too. `src/platform/platform.h`: `BMF_AUDIO_MODE_AAUDIO`, comments. `src/debug/protocol.c`: `audio` mode "aaudio".
   - `tests/test_android.c`, `tests/tests.c`: `platform.android_audio_callback`, `platform.android_audio_reopen` (fake AAudio, fake clock), `platform.android_audio_callback_cost` (prints the callback's own cost).
   - Docs: src/platform/README.md (android_audio.c, Android audio limits), src/audio/README.md, AGENTS.md (Android bullet: audio; `audio` modes), docs/decisions.md (6 entries), docs/friction.md (2), PLAN.md (3-34).
2. Test results: full `build test` 2026-12-06 (one run, exit 0): host checks 25/25 (`linux_unit` 366/366, 2 skipped; `android_build` ok), unit 387/387, goldens 471/471 (0 inexact), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, perf 14/14, linux perf 14/14. The Android runner on the emulator: `platform.android` 8/8.
   Planted and caught (restored byte-identical, `cmp`): the new stream's xrun base not read at open (`platform.android_audio_reopen`: "expected 5, got 12"); the caller's FPU control not restored (`platform.android_audio_callback`); the error callback's disconnect ignored by the thread (`platform.android_audio_reopen`, 14 failures).
   Emulator evidence (throwaway AVD, API 36 x86_64, arm64 through ndk_translation; not an Owner hardware tick): hello's debug APK opened an AAudio stream on the virtual device (AudioFlinger: float, 48000 Hz, usage game, 1 track active); home closed it (requestStop, close) and back opened a new one at once; just after the install audioserver refused the first two opens (`uid not found`) and the 200 ms retry opened the third.
3. Perf/size: the data callback's own cost without the mixer (`platform.android_audio_callback_cost`, 192-frame calls): 83 ns per call in the win64 -O0 test runner, 66 ns in the linux64 one, 98 us under the emulator's binary translation (system-call clock fallback, translated FPCR writes; not a phone figure). The mixer's cost is unchanged (`audio.mixer.cost`). No win64, Linux or web path changed.
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for the D-xx. Open: the Owner hardware box (PLAN 3-34 has the commands; they use 3-35's bridge); the audio thread's log lines reach only the log ring (the `log` request), not logcat.

## 2026-12-06 — 3-35 Device control bridge
Status: agent work done; blocked on owner hardware (an agent session through the bridge on a phone: step, get, hash and a shot pulled to the PC).
1. What changed:
   - `src/platform/linux/linux_control.c` (new, Linux and Android): `--control socket`: listens on the abstract Unix socket `@bmf.<game>`, one connection accepted on the protocol's reader thread, early stdout waiting in a 64 KiB buffer (also written to the normal stdout: logcat in the APK), then stdout to the socket only; the client's end of input or an EOT byte ends the run; shut down after the quit line; MSG_NOSIGNAL writes.
   - `src/platform/linux/linux_core.c`: stdin and stdout go through linux_control.c in socket mode; in the APK relative file paths resolve under internalDataPath and the arguments come from the intent at every engine start. `src/platform/linux/linux_syscall.h`: socket, bind, listen, accept4, connect, sendto, shutdown (x86_64 and aarch64). `src/bmf.c`: includes linux_control.c.
   - `src/platform/platform.h`: `bmf_platform_control_socket_open/close`; `src/platform/win32/win32_core.c`, `src/platform/web/web_platform.c`: refuse it with the reason. `src/core/core.c`, `src/core/core.h`: `--control socket` (`control_socket`), the socket opened right after the game starts (`control_socket_failed` on an error), closed after the quit line; help text.
   - `src/platform/android/android_main.c`: the intent extra `bmf_args` read with JNI in onCreate (`android_intent_args`, `android_args`); `android_input.c`: `bmf_android_split_args`; `android_api.h`: GetStringUTFChars/ReleaseStringUTFChars indices (169, 170, from OpenJDK 21's jni.h).
   - `src/platform/android/android_audio.c` (3-34 fix): the data callback stores its time before rendering.
   - `build.c`: `build android-control <game_dir> [--runner | --wsl] [--agent] [--serial S] [-- <game flags>]` (APK through adb install, am start with `bmf_args`, adb forward and a TCP connection; the runner through `adb shell -T`; the WSL test transport), shot paths rewritten and the files copied to the PC and deleted on the device, the build's and bridge's lines on stderr, helpers with stdin from NUL, Winsock loaded at run time, `BMF_BRIDGE_CHUNK`; host check `linux_control_socket`; `--agent` APKs debuggable; usage and header. bootstrap.bat rerun.
   - `tools/test/test_main.c`: `test --control-client NAME` (Linux, Android). `tests/test_android.c`, `tests/tests.c`: `platform.android_args`, the callback-time check in `platform.android_audio_callback`. `tests/test_core.c`: `--control socket` in `core.parse_args` (the flag list expectation now shows `--control [socket]`).
   - Docs: AGENTS.md (the bridge bullet; `--control socket` in the flags), src/platform/README.md (linux_control.c), tools/test/README.md (`linux_control_socket`), docs/setup.md (7a), docs/decisions.md (10 entries), docs/friction.md (4), PLAN.md (3-35; 3-34's note).
2. Test results: full `build test` 2026-12-06, the third run (the second was also green, before the .bss fix in 3 below; the first failed only `core.parse_args` (and the same test in `linux_unit`), whose expected flag list did not yet show `--control [socket]`; the expectation was updated and a `--control socket` case added) exit 0: host checks 26/26 (new `linux_control_socket` ok, 181 lines, 2 shots; `linux_unit` 367/367, 2 skipped; `android_build` ok), unit 388/388, goldens 471/471 (0 inexact), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, perf 14/14, linux perf 14/14.
   Planted and caught (restored byte-identical, `cmp`): the socket address without the abstract namespace's zero byte (`linux_control_socket`: the client finds nothing at @bmf.hello, "the bridge exits 2 ... line counts 181 (stdin) and 0 (bridge)"); the bridge losing a line split across two reads (caught once the check cut reads to 7 bytes: "line 1 differs"); the bridge holding a response back behind the next line ("line 6 differs"); the 3-34 callback time stored after rendering (`platform.android_audio_callback`).
   Emulator evidence (throwaway AVD in the scratch folder, deleted afterwards; API 36 x86_64, arm64 through ndk_translation, `-gpu host`; not an Owner hardware tick): `printf 'step 60\nget tick\nhash\nshot out/test/bridge_emu/a.png\naudio\nlog\nquit\n' | build android-control games/hello`: exit 0, the start line, every response in order, the hash 099fb6b1cb9149cb (the same as win64 debug), a 1080x2400 shot copied to the PC and deleted on the device, `audio` in mode aaudio, `quit` finished the activity, no adb forward left; `--runner`: the same hash, a 1280x720 shot, the end of stdin ended the run; `--agent` with games/_assets: a debuggable release APK with its pak, the shot copied. The first APK session lost every line after the start line: adb forward drops the connection at a half-close (now EOT); the `log` request showed the 3-34 stall bug (fixed).
3. Perf/size: bridge round trip of `get tick`, 100 requests each waiting for its answer: through WSL's socket p50 0.28 ms (p90 6 ms); on the emulator (binary translation, adb over the emulator's pipe) APK p50 112 ms (p90 169), runner p50 109 ms (p90 138); a bridge session start (build up to date, install, am start, connect) about 10 to 13 s on the emulator. Runtime: one atomic load per stdout flush and per stdin read when no socket is used; no hot path changed. Android release hello: APK 221 019 bytes, libbmf.so 203 096, runner 180 616 (after 3-34: 219 483, 201 560, 179 704; the socket code and the intent arguments). The first full run showed libbmf.so at 268 648: the 64 KiB waiting buffer sat in an initialized struct (.data); moved to its own zero-initialized array (.bss) and the full run repeated.
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for the D-xx. Open: the Owner hardware boxes of 3-35 and 3-34 (commands in PLAN); the socket name uses the game folder's name on the bridge side and bmf_game_desc.name on the run's side (equal for every game here; a bridge flag would be needed if they ever differ); the run's stderr (log events) does not travel through the bridge (logcat or the `log` request).

## 2026-12-06 — 3-29a sprites10k draw 2.2x slower on Linux (fixed: the scene's own float selects)

1. What changed:
   - `tests/bench/sprites10k/game.c`: `sprites_bounce` folds x and y together as a lanewise `bmf_f32x4_min(phase, 2 - phase)` (bit-identical to `phase <= 1 ? phase : 2 - phase` on [0, 2]), with the reason in its comment.
   - Docs: src/draw2d/README.md (Linux vs win64 measurement and cause), docs/decisions.md (1: fixed in the scene, no flag change), docs/friction.md (1), PLAN.md (3-29a done).
2. Test results: full `build test` 2026-12-06 (one run, exit 0, run alone): host checks 26/26 (`linux_unit` 367/367, 2 skipped), unit 388/388, goldens 471/471 (0 inexact), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, perf 14/14, linux perf 14/14 (sprites10k `draw` p99 77.2 us win64, 83.7 us Linux; 3-29's run: 79.6 and 197.6). Before it: `build test golden.sprites10k` 4/4 + 2/2 linux + 2/2 wasm, host checks webgpu, vulkan and linux_vulkan (the images are compared by the full run's `webgpu.goldens`/`vulkan.goldens`: passed).
   Investigation (release `--agent`, null GPU, `--replay tests/bench.60hz.bmfr --profile --size 320x180`): the flush's sub-zones match on both targets (p50 win64 | Linux: sort 34.2 | 31.9..32.1, gather 9.3 | 8.8..9.1, upload 0.01 | 0.01, batch 5.1 | 4.7..4.8 us); both profilers read rdtsc at 3.187 GHz (`counter_hz`), so no timer difference; `/usr/bin/time` counts 556 minor faults for a whole 600-frame run (no per-frame first touch); WSL has no hardware PMU (dmesg: "no PMU driver, software events only"), so no branch-miss counters. Codegen: same clang 23, `-O2 -flto -march=x86-64-v2`, same AVX2 dispatch; `llvm-objdump --disassemble-symbols=sprites_draw` of the Linux exe and the win64 loop (found by the constant 0x9E3779B1; the release exe has no symbols) show the engine's inlined `bmf_draw_texture` alike, but the scene's two bounces SLP-vectorized into one 2-lane compare followed by `movmskpd; testb; jne` twice on Linux, against one `blendvps` on win64. `-mllvm -print-before=finalize-isel` on the unity root shows two `CMOV_FR32` pseudos (the x86 back end expands a scalar float select whose condition is an extracted vector lane into a branch); `-disable-select-optimize` and `-disable-cgp-select2branch` do not remove them, so it is instruction selection, not a select-to-branch pass; without LTO both targets branch. On random per-sprite data those branches mispredict about half the time (about 80 us per 10 000 sprites).
3. Perf before -> after (5 interleaved runs each, `draw` p50): Linux 150.3..153.6 -> 57.1..57.2 us (p99 184..197 -> 67..95), win64 67.4..67.5 -> 66.1..66.2 us (p99 79..93 -> 77..84); the same with `--simd baseline` (Linux 57.1, win64 66.2). Linux is now faster than win64 by about 9 us (the win64 loop shuffles registers around its callee-saved xmm6..15).
4. Golden files updated: none (the replays and every image unchanged: the new expression gives the same bits).
5. Proposed decision changes or open issues: none for the D-xx. Note for game code: a float `?:` in a hot loop over random data is branchless or not depending on the vectorizer's choices in each LTO link; a lanewise `bmf_f32x4_select`/`_min` is branchless by construction (recorded in src/draw2d/README.md).

## 2026-12-06 — 3-36 arm64 determinism pre-gate under emulation (qemu transport skipped: O-7; emulator transport added)

1. What changed:
   - `build.c`: `build linux-arm64 debug|release <g> [--agent]` (TARGET_LINUX_ARM64, FLAGS_LINUX_ARM64, LINUX_ARM64_INTERPRETER; `command_linux` for both Linux targets, `command_linux64` a wrapper; `linux_stubs`/`linux_check`/`linux_elf_problems` take `arm64`; `linux_import_version` maps GLIBC_2.2.5 to GLIBC_2.17; build_binary, binary_inputs, the shader header and the source id know the target); the golden phase's `.arm64_emu` gate (`golden_arm64_emu_gate`: WSL probe for qemu-aarch64 and an aarch64 glibc, skipped before building when missing; BMF_QEMU_AARCH64, BMF_AARCH64_SYSROOT) and the on-request `.arm64_android_emu` gate (`golden_arm64_android_gate`: adb device, arm64-v8a, staged push, one adb shell script); `gate_report` (the `@@` parser, shared with the `.linux` gate); `golden_gate_selected` knows the filter `golden.arm64`; host check `linux_elf` builds hello for linux-arm64 and checks that the x86_64 exe fails the arm64 rules; `build_inputs` 2 more cases; usage and header comment. bootstrap.bat rerun.
   - `src/platform/linux/linux_core.c`: the architecture guard admits arm64 glibc Linux. `src/platform/linux/linux_imports.txt`: comment on the arm64 version mapping.
   - Docs: AGENTS.md (Linux bullet: `build linux-arm64`; golden paragraph and filters: the arm64 gates), tools/test/README.md (arm64 gates), src/platform/README.md (linux-arm64, stubs), docs/setup.md (7: O-7 packages; 7a: the emulator gate step by step), docs/decisions.md (5, incl. the lead's delegation decision), docs/friction.md (3), PLAN.md (3-36 boxes, As built note, tracker, O-7 list).
2. Test results: full `build test` 2026-12-06 (one run, alone, exit 0): host checks 26/26 (`linux_elf` with hello's linux-arm64 release exe: PT_INTERP /lib/ld-linux-aarch64.so.1, 8 imports @GLIBC_2.17; `build_inputs` 16 binaries; `linux_unit` 367/367, 2 skipped), unit 388/388, goldens 471/471 (0 inexact), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, `{"arm64_emu_goldens":"skipped","reason":"no executable qemu-aarch64 in WSL (O-7: ...)","replays":79}`, `{"arm64_android_goldens":"skipped","reason":"on request only: ..."}`, perf 14/14, linux perf 14/14.
   Emulator (throwaway AVD in the scratch folder, API 36 Google Play x86_64 image, Android 16, `ro.dalvik.vm.native.bridge` libndk_translation.so, `-gpu swiftshader_indirect`, deleted afterwards; evidence, not an Owner hardware tick): `build test golden.arm64` gave `{"arm64_android_goldens":79,"passed":79,"failed":0,"device":"emulator",...}` (replays 0.3 to 15 s each, circles2k 120 Hz the longest; 151 s of verification, 162 s with the 20 Android release --agent builds up to date), three times: before the plant, after its revert, and after fixing the device script's timing (mksh's 32-bit arithmetic had printed wrong milliseconds; results unaffected). The `.arm64_emu` gate printed `{"arm64_emu_goldens":"skipped","reason":"no executable qemu-aarch64 in WSL (O-7: sudo apt install qemu-user libc6-arm64-cross)","replays":79}` (no qemu-aarch64 in /usr/bin, no network for apt); with a stand-in qemu (a script that runs the linux64 build of the same game, so a plumbing check only) it built all 20 scenes for linux-arm64 and reported 79/79, and 6 stand-in failures with exit code and output.
   Planted and caught (restored byte-identical, `cmp`): `#pragma clang fp contract(fast)` under `#if BMF_ARCH_ARM64` at the top of src/physics2d/phys_solver.c (FMA contraction in one simulation file in the arm64 builds only; the flag form is refused by build.c's banned list and the unity build has one compile command): the _physics Android runner went from 0 to 64 fused multiply-add instructions; `.arm64_android_emu` failed 20 replays (all of marblewright, _physics, bullets1k, circles2k; first mismatch at tick 60 or 120..420, e.g. marblewright glass_floor 60 Hz at tick 60, `ball_previous_angle`) and passed the other 59; native, `.linux` and `.wasm` passed for _physics (36, 6, 6), marblewright (46, 10, 10) and circles2k (4, 2, 2) with the plant in. Conclusion: ndk_translation executes FMADD fused, so the emulator transport is a valid pre-gate for FMA contraction (and for arm64-only codegen generally), while non-default FPCR modes, NEON corner cases and memory ordering stay unproven by translation. Also planted and caught: LINUX_ARM64_INTERPRETER set to a wrong path in build.c: `build linux-arm64 release games/hello` failed with `linux_elf` (the PT_INTERP rule).
3. Perf: no runtime hot path changed (the architecture guard only). A plain golden phase now costs one more wsl.exe probe (about 0.2 s) for `.arm64_emu`; nothing for the Android gate.
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for the D-xx. Open: (a) O-7: `qemu-user` and `libc6-arm64-cross` in WSL would run the plan's `.arm64_emu` transport (it is ready and its plumbing tested); (b) the unit tests' pinned hashes under qemu are not wired (no linux-arm64 test runner; the Android unit-test runner covers them on the emulator, 3-32a); (c) linux-arm64 windowed, GPU and audio paths compile but never ran (PipeWire's callback does not save/restore FPCR on arm64); (d) proposal: a lint against `#pragma clang fp contract` / `#pragma STDC FP_CONTRACT` in simulation code (R2), which would stop the plant's pattern before any gate; (e) emulator results remain evidence only; 3-37 (a phone) is the D-18 gate.

## 2026-12-06 — 3-36a follow-ups from 3-36 (FP-mode lint; FPCR around PipeWire's callback)

1. What changed:
   - `tools/test/golden.c`: `golden_lint_fp_pragma`, `golden_lint_fp_mode_source` (pragmas at line start, `_Pragma("...")` read from the raw text, `optnone`/`optimize`/`target("...fma...")` attributes; one finding per pragma line) and the walker `golden_lint_fp_mode` (results `lint.fp_mode.src`, `.tests`, `.games`), called from `golden_main` with the other lints; header comment.
   - `src/platform/platform.h`: `bmf_fpu_save` / `bmf_fpu_restore` (MXCSR on x86_64, FPCR on arm64) with their contract.
   - `src/platform/linux/linux_audio.c`: `linux_pw_on_process` saves, sets and restores the FPU state through the pair on every architecture (before: MXCSR on x86_64 only; arm64 set FPCR and never restored it); header comment.
   - `src/platform/android/android_audio.c`: its private `android_audio_fpu_save/_restore` removed, the data callback uses the pair; header comment.
   - Tests: `tests/test_golden.c` `golden.lint_fp_mode` (17 lines: 10 findings, comments, strings, `#pragma once`/`pack`, `target("avx2")`, a `clang loop` `_Pragma` and look-alike identifiers clean); `tests/test_platform.c` `platform.fpu_save_restore` (save, a foreign FTZ/FZ mode, the callback shape, a denormal product flushed only in the foreign mode) and the file's own FPU read/write helpers replaced by the pair; `tests/test_platform_audio.c` `platform.audio.pipewire_process` architecture-neutral (MXCSR 0x9FC0 or FPCR FZ|DN|RZ through the pair); `tests/test_android.c` uses the pair; `tests/tests.c` two rows.
   - Docs: AGENTS.md (the FP-mode lint in the `build test` bullet), tools/test/README.md (lint), src/platform/README.md (FPU state, PipeWire), docs/decisions.md (2 entries), PLAN.md (3-36a tracker line).
2. Test results: full `build test` 2026-12-06 (one run, alone, exit 0): host checks 26/26 (`linux_unit` 369/369, 2 skipped; `android_build` 6 binaries FPCR-checked), unit 390/390, goldens 474/474 (0 inexact; the 3 new `lint.fp_mode.*` among them), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, arm64_emu skipped (O-7), arm64_android on request only, perf 14/14, linux perf 14/14.
   Planted and caught (each restored byte-identical, `cmp`): `#if BMF_ARCH_ARM64` / `#pragma clang fp contract(fast)` at the top of src/physics2d/phys_solver.c and `_Pragma("clang fp reassociate(on)")` at the top of src/audio/mixer.c failed `lint.fp_mode.src` ("src/physics2d/phys_solver.c:2: #pragma clang fp changes the FP mode the build sets (D-09, D-37 rule 9)", "src/audio/mixer.c:1: ..."); `#pragma STDC FP_CONTRACT ON` at the top of games/_clip/game.c failed `lint.fp_mode.games`. `bmf_fpu_restore(saved_fpu)` removed from `linux_pw_on_process` failed `platform.audio.pipewire_process` in `host.linux_unit` (368/369: "bmf's FPU mode while rendering, PipeWire's ... restored after").
   arm64 evidence (no arm64 test runner for Linux; the Android runner is the emulator's): `build linux-arm64 release games/hello --agent` and llvm-objdump of `linux_pw_on_process`: `mrs x21, FPCR`, `msr FPCR, x9`, `msr FPCR, x21`; the APK library's `android_audio_on_data` the same three; `host.android_build` passed (6 binaries, 3 APKs, 17 fixtures).
3. Perf: the callbacks gain one register read (they already wrote the register); `android_audio_callback` bench 87 ns per call on win64 (unchanged scale), 67..99 ns in WSL across runs. No hot path of the simulation changed.
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for the D-xx. Note: the FP-mode lint is wider than the simulation lint by design (unity build); a future legitimate pragma (e.g. `#pragma clang loop`) is not affected, an FP or optimize pragma would need an owner decision.

## 2026-12-06 — 3-40 Mach-O builds from Windows

1. What changed:
   - `build.c`: tables `FLAGS_MACOS_ARM64`, `FLAGS_MACOS_X64`, `FLAGS_IOS_ARM64`, `FLAGS_APPLE_DEBUG/RELEASE`, `LINK_APPLE_EXE`; targets `TARGET_MACOS_ARM64/X64`, `TARGET_IOS_ARM64` in `binary_inputs` (apple_imports.txt, `shaders_ids.h`), `binary_includes_game` (always), `build_binary` (flags, `.tbd` stubs, the output path with '/' so the signature identifier is `game`); the macOS and iOS section: `apple_imports_read`, `apple_stubs` (TAPI v4 `.tbd` per library and platform), `apple_link_stubs`, `apple_shader_ids`, `write_if_changed`, the Mach-O reader `apple_macho_problems` and `apple_signature_problems` (CodeDirectory SHA-256 page hashes recomputed with tools/apk's SHA-256), `apple_fat_write`, `apple_fat_problems`, `apple_bundle_id`, `apple_info_plist`, `apple_check`, `command_apple` (`build macos|ios debug|release <g> [--agent]`); host check `apple_build` (with 7 fixtures); `build_inputs` 3 more cases; usage and dispatch. bootstrap.bat rerun.
   - `src/bmf.h`: `BMF_OS_MACOS`, `BMF_OS_IOS` (additive; API.md regenerated: the build-macro comment). `src/bmf.c`: the Apple includes (`apple_core.c`, `apple_main.c`, `out/gen/shaders_ids.h`).
   - `src/platform/apple/` (new): `apple_imports.txt`, `apple_core.c` (skeleton), `apple_main.c`. `src/base/base_builtins.c`: `__bzero` and `bzero` on Apple.
   - Docs: AGENTS.md (Apple builds bullet), src/platform/README.md (Apple files), tools/test/README.md (`apple_build`), docs/setup.md (7b: owner commands on a Mac), docs/decisions.md (6), docs/friction.md (3), PLAN.md (3-40 boxes, the optional owner box, As built, tracker).
2. Test results: full `build test` 2026-12-06 (one run, alone, exit 0): host checks 27/27 (new `apple_build`: 4 bundles, 7 slices, 7 objdump-checked, 516 signed pages recomputed, 7 fixtures; `build_inputs` 19 binaries; `linux_unit` 369/369, 2 skipped), unit 390/390, goldens 474/474 (0 inexact), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, arm64_emu skipped (O-7), perf 14/14, linux perf 14/14. After the run, one constant in apple_macho_problems was corrected (LC_LAZY_LOAD_DYLIB is 0x20, not 0x80000020; a branch no binary reaches) and a comment; build.exe rebootstrapped and `host.apple_build` passed again with the same numbers.
   Planted and caught (restored byte-identical, `cmp`): `_mmap` removed from apple_imports.txt (every Apple link: `ld64.lld: error: undefined symbol: mmap`; `apple_build` failed on all 4 builds); apple_fat_write aligning slices to 4 KiB (`{"error":"apple_fat","detail":"fat header: a slice offset is not page-aligned (16 KiB); ..."}`). Also caught during development by the check itself: the code-signature identifier carrying the full Windows build path (ld64.lld cuts at '/' only).
   Independent checks by hand: llvm-objdump `--macho --private-headers` / `--universal-headers` and `llvm-nm -m` (also inside `apple_build`); a separate Python reader in WSL (struct + hashlib) over hello's macOS release, debug and iOS release executables: all load commands, minos 11.0.0 / 14.0.0, the dylib lists, fat offsets 16384 and 131072 at 2^14, every code-signature page hash equal, identifier `game`, execSeg ok: "ALL OK". All four games build for macOS release and marblewright for iOS release.
   Not proven (nothing here runs a Mach-O; O-9): that dyld starts these files (LC_MAIN at `bmf_apple_main`, the libSystem calls through the stubs), that macOS accepts the linker signature, especially inside an .app whose resources are not sealed, that iOS 14's dyld accepts ld64.lld's chained fixups (the iOS slice uses them, macOS the classic bind opcodes), the skeleton's runtime behaviour (`--help`, a headless control session). Commands in docs/setup.md 7b and the optional owner box of 3-40.
3. Perf / size: hello release: universal 266 432 bytes (x86_64 106 432, arm64 135 360), iOS 135 344; debug universal 1 544 640. `build macos release games/hello` 4.1 to 5.6 s from scratch (two LTO links), iOS 2.0 to 3.3 s; `apple_build` 21.6 s cold, 0.8 s up to date. No runtime hot path changed (Apple only).
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for the D-xx. Open: (a) upstream clang emits no stack probes for Darwin (no `___chkstk_darwin`, `-fstack-clash-protection` ignored): 3-42 must give threads guard pages larger than the largest frame, or a proposal for our own probe; (b) the bundle signature does not seal resources (no `_CodeSignature/CodeResources`, no Info.plist hash slot): if macOS refuses the ad-hoc bundle, a bundle signer of our own (CodeResources plist + special slots) becomes a task, or the owner's codesign does it (O-5); (c) LC_BUILD_VERSION's sdk equals the minimum (no SDK); App Store submission would need a real SDK version and DT* keys (O-5, later).

## 2026-12-06 — 3-41 Objective-C bridge from C (blocked: owner hardware, the window with 3-42)

1. What changed:
   - `src/platform/apple/apple_objc.h` (new): libobjc declarations; type kinds with sizes and encodings (`apple_bool`: `signed char`/`c` on x86_64, `bool`/`B` on arm64); `apple_objc_encode`; the ABI rule `apple_objc_send_for`; the call-shape table `APPLE_OBJC_SHAPES` (23 rows) and one exact-type `static inline` wrapper per row (`apple_msg_*`; the two CGRect returns read their row and go through `objc_msgSend_stret` on x86_64); selector (52) and class (17) tables with `apple_objc_init`; our runtime classes (`APPLE_OBJC_OWN_CLASSES`, 5) and their methods (`APPLE_OBJC_METHODS`, 38, `+layerClass` on the metaclass) with `apple_objc_class_make`; autorelease pool push/pop.
   - `src/bmf.c`: includes apple_objc.h on Apple and in every test runner. `src/platform/apple/apple_imports.txt`: the libobjc symbols (`_objc_msgSend_stret@x86_64`).
   - `tests/test_apple.c` (new): `apple.objc_shapes`, `apple.objc_encodings`; `tests/tests.c` two rows. `tests/apple/objc_probe.c` (new): the probe built by `apple_build` (one `probe_shape_<row>` per shape; a runtime class with CGRect, CGPoint, CGSize and BOOL methods; Foundation calls; runnable on a Mac).
   - `build.c`: includes apple_objc.h; `apple_shape_problems` (disassembly against `--indirect-symbols` stub addresses and the ABI rule), `apple_objc_probe_build`; `apple_build` builds and checks the probe (3 slices, imports, 69 shape paths, 2 more fixtures). bootstrap.bat rerun.
   - Docs: AGENTS.md (Apple bullet: the bridge rule), src/platform/README.md (apple_objc.h), tools/test/README.md (`apple_build`'s probe part), docs/setup.md (7b: the probe on a Mac), docs/decisions.md (4), docs/friction.md (2), PLAN.md (3-41 boxes, tracker).
2. Test results: full `build test` 2026-12-06 (one run, alone, exit 0): host checks 27/27 (`apple_build`: 4 bundles, 7 slices, 516 signed pages, 3 probe slices, 69 shapes, 9 fixtures; `linux_unit` 371/371, 2 skipped; `android_build` with the Android test runner rebuilt including test_apple.c), unit 392/392 (`apple.objc_shapes` 49 checks, `apple.objc_encodings` 172), goldens 474/474 (0 inexact), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, arm64_emu skipped (O-7), perf 14/14, linux perf 14/14.
   Planted and caught (restored byte-identical, `cmp`): the `rect` row's x86_64 entry set to plain (a CGRect return through plain objc_msgSend on x86_64): `apple.objc_shapes` failed (2 checks: hand-checked value and ABI rule) and `apple_build` failed (`probe_shape_rect: a struct over 16 bytes on x86_64 must go through objc_msgSend_stret only`); the wrapper bypassing its row (`if (0 && ...)`): the unit test passed, `apple_build` failed the same way.
   Independent checks by hand: llvm-nm (x86_64 imports `_objc_msgSend_stret`, arm64 not), the Python reader in WSL on the probe's universal and iOS files (signatures valid, identifier `objc_probe`).
   Not proven (O-9): that the wrappers behave on a real Objective-C runtime (the probe's run on a Mac and under Rosetta), the window (3-42).
3. Perf / size: no runtime hot path (nothing in the runtime calls the bridge before 3-42). Probe: universal 100 960 bytes, iOS 51 792; `apple_build` 14.4 s with the probe's three LTO links.
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for the D-xx. Open: the owner box (a window with 3-42); a new call shape needs three edits kept in step (the table row, the hand-checked row in tests/test_apple.c, the `probe_shape_` function), enforced by the count checks and `apple_build`'s "not in the disassembly" rule.

## 2026-12-06 — 3-42 macOS platform layer (blocked: owner hardware, the Mac runs)

1. What changed:
   - `src/platform/apple/apple_core.c`: the complete core: files (open declared variadic, fstat/stat with 64-bit inodes, rename-based atomic writes, getattrlistbulk listings), A-20's data folder (`~/Library/Application Support/<X>/` in a bundle, iOS Documents, else the exe folder) for saves and crash dumps, `bmf_apple_resource_dir` for game.pak, threads on bmf-mapped stacks with a 48 KiB PROT_NONE guard and the FPU mode first, the futex (os_sync_wait_on_address, weak; a 64-bucket condition-variable fallback), the semaphore, the CPU count (NSProcessInfo), signals with the crash line and dump (SIGSEGV, SIGBUS, SIGILL, SIGTRAP, SIGFPE, SIGABRT), the main-stack guard from getrlimit; no library loading.
   - `src/platform/apple/macos_window.c` (new): AppKit window with a CAMetalLayer-backed view, own event pump, keys, mouse, scrolling, focus, resize, minimize, fullscreen, Command+Q, GameController pads. `src/platform/apple/macos_input.c` (new): the pure rules (every test runner).
   - `src/platform/apple/apple_objc.h`: shapes `f32`, `bool_id`; APPLE_T_F32; 38 selectors; method rows (minus `setFrameSize:`, plus miniaturize, right/other mouse). `src/platform/apple/apple_imports.txt`: the 3-42 libSystem calls and the test-runner-only line. `src/platform/apple/apple_main.c`: comment.
   - `src/platform/platform.h`: the Apple-only folder, exe-path, stack-guard and futex-mode functions; `bmf_apple_native_window`. `src/core/core.c`: game.pak from `bmf_apple_resource_dir` on Apple. `src/bmf.c`: the new includes.
   - `build.c`: `-Wframe-larger-than=32768` in the three Apple flag tables, `-fatal_warnings` at the Apple link; `apple_test_runner` (out/test/macos-debug/test); `apple_fpu_problems`, APPLE_RUNNER_ONLY and `apple_nm_has`; apple_build: the test runner, the FPU check on every slice, the runner-only imports, 5 more fixtures; `build apple-check` (`command_apple_check`, out/test/apple_check/run.sh); usage. bootstrap.bat rerun.
   - Tests: `tools/test/test_main.c` (macOS entry, fork/execve child processes `test_apple_spawn`, run_child), `tools/test/golden.c` (macOS spawn and listing), `tests/test_apple.c` (`apple.macos_keys`, `apple.macos_input`, the new shape and method rows), `tests/test_platform.c` (macOS atomic-write, stdio and library branches; Mac-only `platform.apple_stack_guards`, `platform.apple_futex_fallback`; a static buffer), `tests/test_crash.c` (the crash tests on macOS with Darwin's signals; a static buffer), `tests/test_protocol.c` (macOS spawn and `--gpu` cases), `tests/test_base_builtins.c` (the 256 KiB-frame test off on Apple), `tests/apple/objc_probe.c` (two probe shapes), `tests/tests.c` (rows).
   - Docs: AGENTS.md (Apple bullet), src/platform/README.md, docs/setup.md (7b: the Mac commands), docs/decisions.md (11), docs/friction.md (5), PLAN.md (3-42 boxes, As built, tracker).
2. Test results: full `build test` 2026-12-06 (one run, alone): host checks 27/27 (`apple_build`: 4 bundles, 7 slices, 585 signed pages, the macOS test runner 8 733 184 bytes, 7 FPU-checked slices, 3 probe slices with 75 shape paths, 14 fixtures; `android_build` with the Android runner rebuilt including macos_input.c; `linux_unit` 373/373, 2 skipped), unit 394/394, goldens 474/474 (0 inexact), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, arm64_emu skipped (O-7), perf 14/14, linux perf 14/14. During the run's golden phase the first 3-43 bridge rows (apple_objc.h, tests/test_apple.c, the probe) were already in the tree (Apple-only tables; the 3-43 run covers them again).
   Planted and caught (restored byte-identical, `cmp`): the FPU setup removed from `apple_thread_main` (apple_build: every slice); a 40 000-byte frame in games/hello (debug compile and release LTO link refuse it); a `fork()` call in the runtime (apple_build: every slice imports the test-runner-only `_fork`).
   Not proven (O-9; nothing here runs a Mach-O): every runtime path of the new code (AppKit, GameController, signal context offsets, getattrlistbulk records, os_sync, the xnu main-stack guard); `sh out/test/apple_check/run.sh` on a Mac runs the unit tests and every replay natively and under Rosetta.
3. Perf / size: no win64, Linux or wasm hot path changed. hello release universal 320 256 bytes (x86_64 144 016, arm64 156 416; 3-40: 266 432), iOS 154 352; the macOS test runner 8 733 184 (universal debug). `build apple-check` builds 13 bundles (about 2 minutes cold).
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for the D-xx. Open: (a) the main thread's guard depends on the soft RLIMIT_STACK staying below the hard one (documented); (b) AppKit's live-resize loop stalls ticks while an edge is dragged; (c) the ISO keyboard's 0x0A/0x32 swap is not undone (no layout query); (d) the bundle seal of 3-40 is still unproven (`codesign --force --sign -` if macOS refuses it); (e) apple_objc_probe_build reports failure whenever an earlier apple_build problem exists (friction entry).

## 2026-12-06 — 3-43 Metal backend (blocked: owner hardware, images and timings on a Mac)

1. What changed:
   - `src/gpu/metal/gpu_metal.c` (new): the Metal backend (device, queue, CAMetalLayer drawables with one frame in flight, MSL libraries compiled at startup, pipelines, shared buffers with dynamic regions and staged writes, textures, samplers, index binding, scissor, readback by blit, pass timing from command-buffer GPU times). `src/gpu/metal/gpu_metal_options.h` (new): the MTLCompileOptions table (fast math off, MSL 2.3).
   - `src/gpu/gpu.h` (BMF_GPU_HAS_METAL, BMF_GPU_BACKEND_METAL), `src/gpu/gpu.c` (Metal at every backend point, name "metal", the bind-set check), `src/core/core.h`/`core.c` (`--gpu metal`, the default on macOS and iOS, help text), `src/bmf.c` (includes; shaders_ids.h gone).
   - `src/platform/apple/apple_objc.h`: Metal's struct kinds and C types, 13 call shapes (row capacity 10 arguments), 82 selectors, 7 classes. `src/platform/apple/apple_imports.txt`: `_MTLCreateSystemDefaultDevice`.
   - `build.c`: `generate_shaders_metal` and `apple_shaders` (out/gen/shaders_metal.h from shader.exe's MSL, masks from `bmf_resources`) replace `apple_shader_ids`; the Apple shader header and the `build_inputs` cases; `build apple-check`'s run.sh renders the golden shots on Metal. bootstrap.bat rerun.
   - Tests: `tests/test_gpu.c` (`gpu.metal_compile_options`, Mac-only `gpu.metal_clear_readback`), `tests/test_apple.c` (Metal shape rows, struct sizes and encodings), `tests/apple/objc_probe.c` (13 probe shapes), `tests/test_core.c` (`--gpu metal`), `tests/test_protocol.c` (macOS `--gpu metal`), `tools/test/golden.c` and `test_main.c` (`--golden-macos`: `.macos` shots on Metal), `tests/tests.c`.
   - Docs: SPEC.md (D-14 as amended), docs/decisions.md (the D-14 amendment and 7 entries), src/gpu/README.md (Metal), src/platform/README.md, AGENTS.md (`--gpu`, Apple bullet), docs/setup.md (7b: Metal on the Mac), docs/friction.md (3), PLAN.md (3-43 boxes, the open question's decision, As built, tracker).
2. Test results: full `build test` 2026-12-06 (one run, alone): host checks 27/27 (`apple_build`: 4 bundles, 7 slices, 646 signed pages, the macOS test runner 8 884 480 bytes, 7 FPU-checked slices, 3 probe slices with 114 shape paths, 14 fixtures; `build_inputs` 19 binaries with shaders_metal.h for the Apple ones; `msl_compile` skipped loudly (A-18); `linux_unit` 374/374, 2 skipped), unit 395/395, goldens 474/474 (0 inexact), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, arm64_emu skipped (O-7), perf 14/14, linux perf 14/14.
   Planted and caught (restored byte-identical, `cmp`): fast math left on in the compile options (`gpu.metal_compile_options`: "fastMathEnabled = NO, set where mathMode is not available"); mathMode Fast ("mathMode = MTLMathModeSafe (0) where the OS has it").
   Not proven (O-9): every Metal call at run time, the winding, the storage modes, the timing, the startup compile cost; the owner's `sh out/test/apple_check/run.sh` renders the 124 golden shots on Metal at the parity tolerance and runs `gpu.metal_clear_readback`.
3. Perf / size: no win64, Linux or wasm hot path changed. hello release universal 370 080 bytes (3-42: 320 256), iOS 171 408; the macOS test runner 8 884 480. On the Mac (owner): sprites10k `draw2d_flush`, `core.frame`, the MSL compile at startup.
4. Golden files updated: none.
5. Proposed decision changes or open issues: the D-14 amendment (approved by the lead under the owner's delegation, logged and applied to SPEC). Open: (a) a precompiled metallib once Apple's Metal tools for Windows are installed (A-18); (b) MTLCounterSampleBuffer timing if command-buffer times are too coarse; (c) a direct Metal-vs-lavapipe image comparison if the owner's parity run shows a near miss; (d) iOS still has no window (3-45), so Metal runs headless there.

## 2026-12-06 — 3-44 CoreAudio backend (blocked: owner hardware, the soak: postponed, no audio device; a Mac, O-9)

1. What changed:
   - `src/platform/apple/apple_audio.c` (new): the audio device on macOS and iOS: one output AudioUnit (default output / RemoteIO) through AudioToolbox's C functions, referenced weak behind the `apple_audio_api` table; f32 interleaved stereo 48 kHz on the unit's input scope; the render callback `apple_audio_on_render` (FPU saved, set, restored; chunks of at most 1024 frames; silence flagged during the hand-over; non-interleaved buffers); our `bmf audio` thread owning the unit, the null pace until the first callback, reopen after the macOS default-output-device listener, `bmf_platform_audio_reopen` or a stall, retries; underruns from the callback's sample times (`apple_audio_is_underrun`); iOS: AVAudioSession Ambient and activation before each open, pause while inactive or interrupted (`apple_audio_set_paused`, `apple_audio_set_interrupted`, wired by 3-45).
   - `src/platform/apple/apple_core.c`: `apple_futex_wait_timeout` (`os_sync_wait_on_address_with_timeout`, else `pthread_cond_timedwait_relative_np`); the native futex path needs all four os_sync functions; the 3-40 audio stubs removed. `src/platform/apple/apple_imports.txt`: the AudioToolbox functions (macOS and iOS), CoreAudio's property-listener pair (macOS), AVFoundation (iOS, for its class), the two timed-wait calls. `src/platform/apple/apple_objc.h`: shapes `bool_id_ptr` and `bool_bool_ptr` (40 shapes), 3 selectors, the AVAudioSession class.
   - `src/platform/platform.h` (BMF_AUDIO_MODE_COREAUDIO, the contract comment), `src/debug/protocol.c` ("coreaudio"), `src/bmf.c` (the include for Apple and every test runner).
   - `build.c`: the Mach-O reader allows a listed LC_LOAD_WEAK_DYLIB whose imports are all N_WEAK_REF (`weak_imports` counted); `apple_fpu_callback_problems` and its use in `apple_build` (every runtime slice, release and debug) with two fixtures; `host_check_line` and apple_build's result line size their buffers from the detail. bootstrap.bat rerun.
   - Tests: `tests/test_apple.c` (`apple.audio_callback`, `apple.audio_rules`, `apple.audio_reopen`, `apple.audio_ios`, `apple.audio_callback_cost`; the two shape rows), `tests/apple/objc_probe.c` (two probe shapes), `tests/tests.c`.
   - Docs: docs/decisions.md (10 entries, "task 3-44"), src/platform/README.md (apple_audio.c, limits), docs/setup.md (7b: the CoreAudio soak on a Mac), docs/friction.md (3), AGENTS.md (Apple bullet), PLAN.md (3-44 boxes, As built, tracker).
2. Test results: full `build test` 2026-12-06 (one run, alone): host checks 27/27 (`apple_build`: 4 bundles, 7 slices, 679 signed pages, 7 FPU-checked slices and 7 callback-FPU-checked slices, 3 probe slices with 120 shape paths, 16 fixtures; `linux_unit` 379/379, 2 skipped), unit 400/400, goldens 474/474 (0 inexact), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, arm64_emu skipped (O-7), perf 14/14, linux perf 14/14.
   Planted and caught (restored byte-identical, `cmp`): the FPU restore removed from `apple_audio_on_render` (`apple.audio_callback` failed "the FPU control is bmf's while rendering and the caller's again after the callback"; `apple_build` failed in all 7 slices "returns without restoring the caller's FPCR (mrs, msr FPCR) / MXCSR (stmxcsr, ldmxcsr) after its last call"); the device change not reopened (`changed` dropped from the close condition: `apple.audio_reopen` failed 10 checks from "device change: stopped, uninitialized, disposed, a new unit started at once").
   Not proven (O-9): every CoreAudio call at run time, which framework exports the AudioUnit functions (weak references make a wrong guess cost sound, not the launch), the timestamp underrun rule, the default-device listener, AVAudioSession from our thread; the soak (postponed: no audio device, owner, see 1B-22/2-30).
3. Perf / size: no win64, Linux or wasm hot path changed. The callback's own cost (empty render, `apple.audio_callback_cost`): 102 ns per call (win64 -O0), 81 ns (WSL). hello release universal 404 656 bytes (3-43: 370 080), arm64 191 664, x86_64 187 584, iOS 189 376; the macOS test runner 8 986 832.
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for D-xx. Open: (a) the reader's weak-dylib rule is narrower than 3-40's blanket refusal (decision logged); (b) an underrun counter from the HAL (kAudioDeviceProcessorOverload listener on macOS) if the timestamp rule misses gaps on the Mac; (c) iOS's lifecycle pause and route changes are wired by 3-45.

## 2026-12-06 — 3-45 iOS: UIKit, bundle, signing (blocked: owner hardware, a signing identity, a profile, a Mac and an iPhone)

1. What changed:
   - `src/platform/apple/ios_main.c` (new): iOS's UIKit part: the entry (platform init, arguments with relative `--replay`/`--save` resolved against the bundle and Documents, our classes BmfAppDelegate / BmfView (+layerClass CAMetalLayer) / BmfViewController, UIApplicationMain), didFinishLaunching (UIWindow, controller, view, AVAudioSession interruption and route-change observers, `bmfRun:` scheduled), `bmfRun:` (bmf_core_run on the main thread, exit with its code), the window part of platform.h (always full screen, "uikit"), `bmf_platform_poll_events` pumping the run loop with CFRunLoopRunInMode, touches, layouts and the safe area (logged), the audio pause with the lifecycle, `bmf_vibrate` through UIImpactFeedbackGenerator.
   - `src/platform/apple/ios_input.c` (new): the pure rules (lifecycle, touches by UITouch identity, pixels and the safe area, vibration style, route-change reasons, argument paths), compiled into every test runner.
   - `src/platform/apple/apple_core.c` (NSLog for every output line on iOS; the 3-40 iOS window stubs removed), `apple_main.c` (macOS only), `apple_audio.c` (the pause functions compiled for iOS), `apple_objc.h` (UIEdgeInsets kind; shapes insets, point_id, void_sel_id_f64, void_id_sel_id_id: 44; 23 selectors; NSNotificationCenter; BmfViewController; 9 method rows), `apple_imports.txt` (UIApplicationMain, NSLog, CFRunLoopRunInMode for iOS), `src/bmf.c` (includes), `src/bmf.h` (bmf_vibrate's contract names iOS; API.md regenerated).
   - `build.c`: the iOS Info.plist (orientations, indirect input events), apple_build's iOS import and Info.plist rules, `build ios-check` (every scene's iOS release `--agent` bundle with its replays inside, out/test/ios_check/run.sh: sign with the owner's identity and profile, install and verify each replay with `xcrun devicectl`), APPLE_MAX_LIBRARIES 24, usage. bootstrap.bat rerun.
   - Tests: `tests/test_apple.c` (`apple.ios_lifecycle`, `apple.ios_touches`, `apple.ios_rules`; 4 shape rows, 9 encodings, UIEdgeInsets), `tests/apple/objc_probe.c` (4 probe shapes), `tests/tests.c`.
   - Docs: docs/decisions.md (12 entries, "task 3-45"), src/platform/README.md (ios_input.c, ios_main.c, limits), tools/test/README.md (apple_build since 3-44/3-45, `build ios-check`), docs/setup.md (7b: signing, installing, the four games, `build ios-check`), docs/friction.md (3), AGENTS.md (Apple bullet), PLAN.md (3-45 boxes, As built, tracker).
2. Test results: full `build test` 2026-12-06 (one run, alone): host checks 27/27 (`apple_build`: 4 bundles, 7 slices, 684 signed pages, 7 FPU and 7 callback-FPU slices, 3 probe slices with 132 shape paths, 16 fixtures; `linux_unit` 382/382, 2 skipped), unit 403/403, goldens 474/474 (0 inexact), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, arm64_emu skipped (O-7), perf 14/14, linux perf 14/14. `build ios-check`: 13 scenes, 79 replays, 0 build failures.
   Planted and caught (restored byte-identical, `cmp`): touch slots by index instead of identity (`apple.ios_touches`, 4 failures); resign active and the background leaving the app active, ticks running (`apple.ios_lifecycle`, 7 failures from "step 2 (resign_active): ticks in 10 frames: expected 0, got 10"); the iOS entry without UIApplicationMain (`apple_build`: "the iOS runtime does not import UIApplicationMain, CFRunLoopRunInMode and NSLog (ios_main.c)").
   Not proven (O-9, O-5): every UIKit call, the run-loop pump inside a performSelector callback, touches, rotation, the safe area, NSLog's reach, AVAudioSession's notifications, signing, installing and devicectl's arguments and `--console`.
3. Perf / size: no win64, Linux or wasm hot path changed. hello iOS release 207 600 bytes (3-44: 189 376); macOS unchanged (404 656 universal); the macOS test runner 9 053 472.
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for D-xx. Proposals (new tasks, not done here): (a) an additive bmf.h query for the safe area (`bmf_view_safe_area`, pixels inside the view) when a game needs it; (b) iOS gamepads (share macos_window.c's GameController reader) and hardware keyboards; (c) a stdin-free control channel on iOS (the protocol over a socket, as Android's 3-35 bridge) for agent sessions on a phone; (d) the UIScene lifecycle if a later SDK version requires it.

## 2026-12-06 — 3-45a iOS control socket and bridge, gamepads, hardware keyboards (blocked: owner hardware, a session and a pad on an iPhone)

1. What changed:
   - `src/platform/control_socket.c` (new): `--control socket`'s transport-independent rules moved out of linux_control.c (one connection, early output in 64 KiB sent first with a warning for the rest, EOT or the client's end as the end of input, the shutdown after the quit line, the descriptor hand-over between reader and stop) behind a five-call table; `bmf_control_tcp_port` (47000 + bmf_hash("bmf.<game>") % 1000; hello 47827) and `bmf_control_loopback_address` (Darwin's sockaddr_in for 127.0.0.1). Compiled for Linux, Android, Apple and every test runner.
   - `src/platform/linux/linux_control.c`: the abstract socket and five raw system calls over the shared rules (behaviour unchanged).
   - `src/platform/apple/apple_control.c` (new): `--control socket` on macOS and iOS on 127.0.0.1 (SO_REUSEADDR, SO_NOSIGPIPE); `apple_core.c`: stdout and stdin through it, its 3-40 stub removed, relative file paths under Documents/ on iOS.
   - `src/debug/protocol.c`: on iOS a headless paused session waits for a request in 1 ms steps for at most 16 ms, so the main thread keeps pumping UIKit.
   - `src/platform/apple/apple_gamepad.c` (new): macos_window.c's GameController reader, now used by macOS and iOS; `macos_input.c`: `bmf_apple_pads_changes`, `bmf_apple_text_kept` (shared rules); `macos_window.c` calls the shared reader.
   - `src/platform/apple/ios_input.c`: hardware keyboards (UIKeyboardHIDUsage to positional keys, 118 usages; text from typing keys without Command or Control; release of held keys before FOCUS_LOST and at terminate); `ios_main.c`: pads every poll while the window is open, presses on BmfViewController (first responder), `bmf_platform_gamepad_get`; `apple_objc.h`: selectors `key`, `becomeFirstResponder`, 4 controller methods; `apple_imports.txt`: socket, setsockopt, bind, listen, accept, send, shutdown (runtime), connect and poll (test runner only).
   - `tools/test/ios_bridge.c` (new), `tools/test/test_main.c`: the macOS runner's `--ios-bridge GAME [--device UDID] [--bundle-id ID] [--local]` (usbmuxd `ListDevices`/`Connect`, relay, EOT, shots copied back with `xcrun devicectl device copy from`); its pure parts in every runner.
   - `build.c`: the iOS Info.plist declares GCSupportsControllerUserInteraction and GCSupportedGameControllers (ExtendedGamepad) and apple_build requires the profile; `APPLE_RUNNER_ONLY` gains connect and poll; `build ios-check` also builds the macOS runner and writes out/test/ios_check/control.sh (`DEVICE=<udid> sh out/test/ios_check/control.sh <g> [flags]`, `LOCAL=1` for the macOS bundle). bootstrap.bat rerun.
   - `src/core/core.c` (`--help` names the Apple socket), `core.h`, `src/bmf.c` (includes).
   - Tests: `platform.control_socket_rules` (tests/test_platform.c), `apple.ios_keys`, `apple.ios_bridge`, 4 encodings rows (tests/test_apple.c), tests/tests.c.
   - Docs: docs/decisions.md (7 entries, "task 3-45a"), src/platform/README.md, src/core/README.md, src/debug/README.md, tools/test/README.md, docs/setup.md 7b (the control session, LOCAL mode, ssh from the PC), docs/friction.md (4), PLAN.md (3-45a section, tracker).
2. Test results: `build test` 2026-12-06, alone. The first full run was stopped by the host for low memory during the golden phase after host checks 27/27 (`linux_unit` 385/385, 2 skipped; `apple_build` ok; `linux_control_socket` ok) and unit 406/406 had passed; the remaining phases were then run one by one in the foreground: goldens 433/433 plus lint 41/41 (474/474, 0 inexact), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, arm64_emu skipped (O-7), perf 14/14, linux perf 14/14. `build ios-check`: 13 scenes, 79 replays, 0 build failures, control.sh written (`sh -n` passes in WSL). `android_build` ok (6 binaries).
   Planted and caught (restored byte-identical, `cmp`): the shared rules not sending the early output (`platform.control_socket_rules` and `linux_control_socket`: "line 1 differs ... line counts 181 (stdin) and 180 (bridge)"); the loopback port in host byte order (`platform.control_socket_rules`: byte 2 expected 186, got 211); the bridge's PortNumber in host byte order (`apple.ios_bridge`); keys taken while inactive (`apple.ios_keys`, 3 failures).
   Not proven (O-9): usbmuxd's replies on a real Mac, devicectl's `copy from` paths, SO_NOSIGPIPE, presses reaching the controller, GameController on iOS, the 16 ms wait under UIKit.
3. Perf / size: no win64, Linux or wasm hot path changed (the control rules run only with `--control socket`). hello iOS release 207 808 bytes (3-45: 207 600), macOS release universal 404 736 (404 656); the macOS test runner 9 188 960. `linux_control_socket`'s bridge session 977 ms (3-35: 1242 ms).
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for D-xx. Open: usbmuxd's protocol is not documented by Apple (the bridge reads XML replies and names a binary one); the owner box of 3-45a.

## 2026-12-06 — 3-90 Phase 3 exit validation and retrospective, agent parts (blocked: owner hardware, the owner-pending cells)

1. What changed:
   - `docs/retrospective-phase3.md` (new): §1 the per-platform table (Linux, Android, macOS, iOS x platform layer, GPU, audio, input, the D-18 gate on hardware, golden images, the protocol, the four games), each cell done with its evidence or owner-pending with the task and owner item; §2 every Phase 3 task's perf and size numbers; §3 the 120 Phase 3 friction entries triaged (fixed 54, owner 19, task proposed 8 entries / 6 tasks, won't fix 39); §4 lessons; §5 the consolidated owner actions with commands; §6 the SPEC and AGENTS.md changes; §7 open issues.
   - `SPEC.md`: §3 layout, §4 Phase 3 build commands, §9 stdio contract and new §9.4 Android and §9.5 macOS/iOS, §12.1 D-26 as built, §15 item 4, §18 Phase 3 exit, all from approved, logged decisions; §1 had nothing outstanding.
   - `AGENTS.md`: "How to verify" as one quick reference for every target (win64, wasm, linux64, linux-arm64, android, macOS, iOS) plus short notes (WSL, argument order, Android, Apple, `--control socket`, web); the file-tools rule; 34 400 -> 27 155 bytes.
   - `PLAN.md`: 3-90's two agent boxes with evidence, its tracker line, M24, Phase 3, M22, M23, 3-37 and 3-46 in the §8 blocked form; 3-05's Mac box noted as carried by 3-43's.
   - `docs/decisions.md` (4 entries, "task 3-90"), `docs/friction.md` (1).
2. Test results: full `build test` 2026-12-06, alone: host checks 27/27 (`linux_unit` 385/385, 2 skipped), unit 406/406, goldens 472/474 with 2 transient failures (`golden.emberdeck.daily.60hz.battle` and `.120hz.battle.vulkan`: "cannot write out/emberdeck/win64-debug/game_0.dll (another game.exe running?)", no game.exe left; `build test golden.emberdeck` right after: 88/88; friction entry), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, arm64_emu skipped (O-7), perf 14/14, linux perf 14/14. Docs-only task: no planted bug.
3. Perf / size: none changed (docs only).
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for D-xx. Proposals: SPEC §12.3's 300 KB target per architecture slice for universal macOS binaries (hello 404 736 bytes universal, about 190 KB per slice); the six tasks of the retrospective §3 (build.exe staleness, a filtered Linux runner, 3-14's windowed rerun on an unlocked desktop, `%a` in `bmf_fmt_buf`, one more `lint.arg_order` shape, Android text input on demand); a retry or fresh name for the debug loader's game_<n>.dll copy if the transient lock recurs.

## 2026-12-06 — 3-91 tooling follow-ups from the Phase 3 friction triage

1. What changed:
   - `build.c`: build.exe staleness (`build_exe_newer_input`, `depfile_inputs`, `build_exe_check_fresh`): every run compares build.c and its includes (from `build.d`) with build.exe and re-bootstraps itself (bootstrap.bat into build.exe.new under a named mutex, rename swap, re-run of the command); `build test host.linux_unit.<text>` and `--build-only`; `test_phases.host_filter`; host checks `build_stale` and `dll_copy`; usage and header text.
   - `bootstrap.bat`: `-MMD -MF build.d`; `BMF_BOOTSTRAP_OUT` (another output file). `.gitignore`: `build.d`, `build.exe.*`.
   - `src/base/base_string.c`, `src/bmf.h` (+ `API.md` regenerated): `%a` (f32) and `%la` (f64) hex floats, glibc's text; additive (R7).
   - `src/core/core.c`, `src/core/core.h`: the win64 debug loader falls back to the copy's spare names (game_2.dll, game_4.dll, ... / game_3.dll, ...; 8 each) when a copy name cannot be written; the error names the range.
   - `src/platform/win32/win32_api.h`: `CreateMutexW`, `ReleaseMutex`, `SetFileTime` (build.c only).
   - `tools/test/golden.c`: lint.arg_order's third shape (an argument reading a variable whose address another passes to a non-const pointer parameter); rule text.
   - `tests/test_base_string.c` (`base.string.fmt_hex_float`), `tests/test_golden.c` (17 more lint lines), `tests/tests.c`.
   - Docs: AGENTS.md (self re-bootstrap, `host.linux_unit.<text>`/`--build-only`, the lint shape), docs/setup.md 5, tools/test/README.md, src/base, src/core and src/platform READMEs, PLAN (3-91 section and tracker), docs/decisions.md (5 entries), docs/friction.md (5 RESOLVED, 2 notes).
2. Test results: full `build test` 2026-12-06, alone, exit 0: host checks 29/29 (`linux_unit` 386/386, 2 skipped; new `build_stale`, `dll_copy`), unit 407/407, goldens 474/474, linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, arm64_emu skipped (O-7), perf 14/14, linux perf 14/14. Planted bugs, each caught and restored byte-identical (cmp): newer build inputs ignored (`build_stale` 3 of 6 cases), the `host.linux_unit.<text>` filter dropped (`test_filter`), `%a` exponent bias 1022 (`base.string.fmt_hex_float`, 18 checks), `f((f32)count, (f32)hello_take(&count))` in games/hello (`lint.arg_order.games`), no spare-name fallback (`dll_copy`: 3-90's exact `game_missing`). Also by hand: a compile error in build.c gives `bootstrap_failed` with build.exe byte-identical; 3 concurrent runs after a touch bootstrap once, all exit 0.
3. Perf / size: up-to-date `build win64 debug games/hello` 85.0 ms before, 83.9 ms after (mean of 10, min 74.9 / 74.7): the staleness check is in the noise; a re-bootstrap costs about 2.7 s once. One Linux unit-test iteration: 90 to 100 s (whole suite) -> 3.5 s (`host.linux_unit.base.string.fmt`). No runtime hot path touched (the loader change runs once per DLL load, debug only).
4. Golden files updated: none (the new lint shape found nothing to change).
5. Proposed decision changes or open issues: none for D-xx. The game_0.dll cause is evidence, not proof: Kaspersky Endpoint Security is the active on-access scanner (Defender off), the 63 ms rename retry was outlasted under load, and 210 isolated runs did not reproduce it; the spare names make it harmless either way. Leftover `build.exe.<pid>.old` files are deleted by the next re-bootstrap. retrospective §3 tasks 3 (3-14's windowed rerun, owner) and 6 (Android text input) stay unopened.

## 2026-12-06 — B-09 Large worlds: document origin rebasing (post-v1 backlog batch A, item 9)

1. What changed:
   - `src/bmf.h`: a "Large worlds" paragraph in the deterministic math section (comment only; `API.md` regenerated, 38 057 tokens of 40 000).
   - `AGENTS.md`: one quick-reference line pointing there.
   - `PLAN.md`: the "Post-v1 additive API backlog" tracker group (B-09, B-08, B-07, B-04) and the §6 section "Post-v1 backlog, batch A" with B-09's evidence and acceptance; the Phase 3 backlog line points to it.
   - `docs/decisions.md` (1 entry), `docs/friction.md` (the 1B-51 f32 NOTE marked resolved).
   - Evidence of need: docs/friction.md 1B-51 NOTE (about 0.06 px at 10^6 px after about an hour of InfiniteBounce), docs/port/infinitebounce.md gap 8, docs/retrospective-phase1.md §1 item 12. No game migrated (docs-only item).
2. Test results: full `build test` 2026-12-06, alone, exit 0: host checks 29/29 (`linux_unit` 386/386, 2 skipped), unit 407/407, goldens 474/474 (0 inexact), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, perf 14/14, linux perf 14/14. Docs-only item: no planted bug.
3. Perf: none changed (comment only).
4. Golden files updated: none.
5. Proposed decision changes or open issues: none for D-xx. Open: InfiniteBounce itself does not rebase (a game change that would re-record its replays); left for when a long-run bug shows up.

## 2026-12-06 — B-08 AXIS2 actions without normalization (post-v1 backlog batch A, item 8)

1. What changed:
   - `src/bmf.h` (+ `API.md` regenerated, 38 272 tokens): `BMF_ACTION_AXIS2_SQUARE = 3` before `BMF_ACTION_TYPE_COUNT` (additive, R7) with its contract; the axis-slot comments name both kinds.
   - `src/input/input.c`, `src/input/input.h`: the new type takes AXIS2's bindings, slots (one count of 8), injection; the sum is clamped per component (`bmf_clampf`) instead of to length 1; the error text keeps "more than 8 AXIS2 actions" and adds "(AXIS2_SQUARE included)".
   - `src/debug/protocol.c`: `axis` drives both kinds.
   - `tests/test_input.c` (`input.axis_square`), `tests/tests.c`; `src/input/README.md`.
   - games/infinitebounce: `steer` + `lift` became one `move` action of type AXIS2_SQUARE (`game.c`); `axis steer`/`axis lift` became `axis move` in dash, effects, play, practice and zones; `dash.120hz.bmfr` re-recorded.
   - Docs: PLAN (B-08 section, tracker), docs/decisions.md (1 entry), docs/friction.md (1B-51 AXIS2 entry resolved). AGENTS.md: nothing to remove (no version of it in git carried the AXIS2 note; it lived in the retrospective only).
   - Evidence of need: docs/friction.md 1B-51 MEDIUM (A + W gave x = 0.707), InfiniteBounce's two-action workaround.
2. Test results: full `build test` 2026-12-06, alone, exit 0: host checks 29/29 (`linux_unit` 387/387, 2 skipped), unit 408/408, goldens 474/474 (0 inexact), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, perf 14/14, linux perf 14/14. Before the re-record, `build test golden.infinitebounce` failed exactly the dash replay on every target (tick 124, the W tick on the removed axis) and nothing else. Planted: the square clamp skipped -> `input.axis_square` 5 failures; restored byte-identical (cmp).
3. Perf: no hot path (one compare per axis per tick).
4. Golden files updated: `games/infinitebounce/tests/dash.120hz.bmfr` (its W/Up tick was recorded on the second axis action `lift`, which no longer exists; re-recorded from the same script with `axis move 0 1 1`; its images unchanged). The other four scripts' replays still verify as they were (their inputs are identical; a re-record only changed 8 header bytes, so the committed files were kept).
5. Proposed decision changes or open issues: none for D-xx. InfiniteBounce gamepads: the stick's y now lifts like W/Up (the original reads only axis 0); no golden covers pads (the protocol has none).

## 2026-12-06 — B-07 A pointer hover/moved flag in `bmf_pointer` (post-v1 backlog batch A, item 7)

1. What changed:
   - `src/bmf.h` (+ `API.md`, 38 557 tokens): `bmf_pointer.reserved` -> `u8 flags` with `bmf_pointer_flag` (`BMF_POINTER_FLAG_MOVED`, `BMF_POINTER_FLAG_HOVER`); the pointer rules say what slot 0 holds after a leave and how to hover-to-focus. Same layout (bmf_input 224 bytes).
   - `src/input/input.c`, `input.h`: per slot the last sampled id and screen (MOVED), `mouse_inside` set by MOUSE_MOVE and cleared by MOUSE_LEAVE (HOVER, also requiring the position within the view); `BMF_INPUT_POINTER_LEAVE` for `bmf_input_inject_mouse`.
   - `src/platform/platform.h`: `BMF_EVENT_MOUSE_LEAVE`. win32 (`win32_window.c`, `win32_api.h`: TrackMouseEvent, TRACKMOUSEEVENT, WM_MOUSELEAVE), X11 (`linux_x11.c`: XCrossingEvent, Enter/LeaveWindowMask; NotifyNormal only; EnterNotify is a move), Wayland (`linux_wayland.c`: wl_pointer.leave on our surface), web (`bmf_web.js` pointerleave of a mouse, `web pointer leave` in serve's web lines; `web_platform.c` pins 20), macOS (`macos_input.c`, `macos_window.c`: outside the view with no button held is one MOUSE_LEAVE).
   - `src/debug/protocol.c`: `pointer 0 X Y leave mouse` (usage text updated).
   - games/emberdeck: `mouse_last` removed from the state; hover-to-focus reads MOVED and HOVER; `state_layout_hash` 0xe9f8391c6a2a8d73.
   - Tests: `input.pointer_flags` (new), `protocol.mouse` (leave), `platform.window_messages` (WM_MOUSELEAVE; spontaneous leaves filtered from the ordered list), `platform.window_x11` (crossings), `platform.wayland_events` (leave), `apple.macos_input` (drag outside, leave, back); tests/tests.c.
   - Docs: READMEs (input, platform, tools/serve), AGENTS.md (the `pointer` command and the flags), PLAN (B-07 section, tracker), docs/decisions.md (1 entry), docs/friction.md (2-12 entry resolved).
   - Evidence of need: docs/friction.md 2-12 MINOR (hover-to-focus kept the last position in the state, the mouse leaving could not be seen); Emberdeck's `mouse_last`; docs/api-review-v1.md kept the byte for it.
2. Test results: full `build test` 2026-12-06, alone, exit 0: host checks 29/29 (`linux_unit` 388/388, 2 skipped; `apple_build` ok), unit 409/409, goldens 474/474 (0 inexact), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, perf 14/14, linux perf 14/14. Planted: HOVER without the leave state -> `input.pointer_flags` "left: id and position kept, no flags"; restored byte-identical (cmp). Not proven by a test: a real mouse leaving a window on each desktop (the platform tests post or send the leave messages), the web `pointerleave` path end to end, anything on a Mac (O-9).
3. Perf: per tick 4 slots get two compares and a bounds check; perf budgets unchanged in kind (hello bounce p99 within budget, 14/14 both targets).
4. Golden files updated: games/emberdeck/tests/*.bmfr, all 12 (daily, run_lost, run_won, save_roundtrip, screens, scroll_settings at 60 and 120 Hz): the state lost `mouse_last` (8 bytes), so the state size and layout hash changed and old replays are refused. Every image is unchanged in pixels: the re-record rewrote screens.{60,120}hz.pause.png with identical pixels (0 differing, checked) and those two files were restored from git.
5. Proposed decision changes or open issues: none for D-xx. macOS relies on the key window receiving moves outside its frame (no NSTrackingArea): to check on a Mac (O-9). Android and iOS send no leave (touch never hovers; Android's hover events are not handled, src/platform/README.md).

## 2026-12-06 — B-04 Texgen multi-stop gradients; draw2d ellipse and arc strokes (post-v1 backlog batch A, item 4)

1. What changed:
   - `src/bmf.h` (+ `API.md` 39 021 tokens of 40 000, `API-texgen.md` 3 945): `bmf_draw_ellipse`, `bmf_draw_ellipse_ring`, `bmf_draw_arc`; `bmf_tex_gradient_stop`, `bmf_tex_gradient_desc.stops/stop_count` (appended), `BMF_TEX_GRADIENT_MAX_STOPS`.
   - `src/draw2d/draw2d.c`, `draw2d.h`: kinds ELLIPSE (7) and ARC (8) of the same 48-byte instance and pipeline; `shaders/draw2d.bsl`: the ARC branch in the vertex function, `distance_ellipse` (first order) and `distance_arc` (exact, round caps).
   - `src/asset/texgen.c`: the stop segment per pixel; two stops at 0 and 1 give the old bytes.
   - `build.c`: an `infinitebounce` scene in WEBGPU_SCENES (rendered by the webgpu, vulkan and linux_vulkan host checks); `tests/test_webgpu.c`.
   - Tests: `draw2d.d3d11_curves`, `asset.texgen_gradient_stops` (new); tests/tests.c; five positional `bmf_tex_gradient_desc` initializers in tests/test_texgen.c made designated (same values).
   - games/infinitebounce/ib_draw.c: textures as texgen stop gradients (glow, vertical and horizontal ramps, vignette, fog, lava, 10 skies), `ib_ellipse` -> `bmf_draw_ellipse`, `ib_ellipse_stroke` -> `bmf_draw_ellipse_ring` (full turns) or `bmf_draw_arc`; `ib_px` and the fan and capsule loops removed.
   - Docs: READMEs (draw2d, asset), AGENTS.md (texgen stops), PLAN (B-04 section, tracker, §7 list), docs/decisions.md (2 entries), docs/friction.md (1B-51 entry resolved).
   - Evidence of need: docs/friction.md 1B-51 MINOR; InfiniteBounce's hand-written gradients, 24-gon fans and capsule polylines (beads where translucent capsules overlap).
2. Test results: full `build test` 2026-12-06, alone, exit 0: host checks 29/29 (`linux_unit` 389/389, 2 skipped; `webgpu` 16 shots), unit 411/411, goldens 474/474 (0 inexact), linux goldens 79/79 plus 124/124 images, wasm goldens 79/79, perf 14/14, linux perf 14/14. The first full run failed `shader.parse`, `shader.emit`, `shader.msl_text` (the compiler's expected texts for draw2d.bsl): regenerated with shader.exe and read line by line. Parity of the new scene: web (SwiftShader) max 3, Windows Vulkan max 1, lavapipe max 2 levels against WARP. Planted, each caught and restored byte-identical (cmp): sin and cos swapped in `distance_arc` (`draw2d.d3d11_curves`: 1074 bad channels vs the CPU twin), the arc's middle angle sign in draw2d.c (golden and spot checks), the stop segment's end color (`asset.texgen_gradient_stops`, 2 failures).
3. Perf: the fragment shader gains two branches for the new kinds. sprites10k at 1280 x 720 on the Intel UHD 770 (`profile 600 --hardware-gpu`, core.frame GPU mean, 3 runs each): before 7154, 7143, 7138 us; after 7148, 7152, 7151 us (noise). CPU perf budgets 14/14 unchanged.
4. Golden files updated:
   - New: `tests/golden/d3d11/draw2d.curves.png` (the new unit test's image), `tests/golden/webgpu/webgpu.infinitebounce.png`, `tests/golden/vulkan/vulkan.infinitebounce.png` (the new parity scene).
   - `games/infinitebounce/tests/golden/d3d11/`, 36 of 72 images: biomes (cavern, cosmic, industrial, inferno, infinite, machine, meadow, neon, sky, void), death.flash, effects (dash, perfect), play (later, steer), world.road: ellipse and arc edges, and translucent strokes without the beads (beyond the tolerance); choice.cards, contracts, death.results, drag, ghost, idle.opening, play.paused, practice.yard, ranks, saved (ghost, title), screens (paths, pause, progress, title), settings (reduced, settings), touch.brake, workshop, zones: within the tolerance but not exact (texture bytes 1 level off: the stops' alpha bytes), re-recorded so the set stays exact. Replays unchanged (their re-recorded copies differed only in 9 header bytes and were restored from git).
   - `tests/shaders/expected/draw2d.{ast,hlsl,wgsl,metal}`: the compiler's expected outputs for the new draw2d.bsl, read line by line.
5. Proposed decision changes or open issues: none for D-xx. API.md is at 39 021 of SPEC §17's 40 000 tokens: the next additions should go to module files (as API-texgen.md) or trim. The ellipse distance is first order (decided over an exact cubic solve for backend parity); thick rings on very flat ellipses get a slightly uneven band. MSL compiles only on a Mac (O-9).

## 2026-12-06 — B-01 Render-to-texture: a render target usable as a sprite (post-v1 backlog batch B, item 1)

1. What changed:
   - `src/bmf.h` (+ `API.md` 39 673 tokens of 40 000): `bmf_draw_target`, `BMF_DRAW_TARGET_ID_BASE`, `BMF_DRAW_MAX_TARGETS` (4), `BMF_DRAW_TARGET_MAX_SIZE` (4096); `bmf_draw_sprite` and `bmf_sprite_size` contracts name the target ids.
   - `src/draw2d/draw2d.c`, `draw2d.h`: per-layer target routing (`layer_target`), cameras and clips placed for the target's view, the frame sorted once (`draw2d_prepare`), `bmf_draw2d_flush_targets` (one `draw2d.target` pass per target, its sorted range by two binary searches, uniform block t), the flush drawing the ranges around the targets', target textures kept per size (replaced ones destroyed at the next begin_frame), `bmf_draw2d_target_sprite`/`_target_size`; uniform buffer 8 blocks (targets 0..3, flushes 4..7); bind set cache per uniform block.
   - `src/asset/asset.c`: `bmf_draw_sprite`/`bmf_sprite_size` hand target ids to draw2d. `src/core/core.c`: the targets' passes before the frame's pass (`core_frame_finish`, inside the `draw2d_flush` zone) and before a capture's.
   - `build.c`: scene `target` in WEBGPU_SCENES; `tests/test_webgpu.c`.
   - `games/_target` (new): a minimal example and test scene (a whole-scene crossfade, a map target turned and tinted) with `tests/scene.script`.
   - games/infinitebounce/ib_draw.c: the biome crossfade through `IB_TARGET_BG` (layers 8..15 into the target, drawn on layer 16 with the smoothstep alpha); `ib_bg_frame.alpha` and its multiplications removed. `tests/crossfade.script` (new).
   - Tests: `draw2d.target_null`, `draw2d.d3d11_target`, expected crashes `draw2d.target_unset_sprite`, `_overlap`, `_late` (tests/test_draw2d.c, tests/tests.c).
   - Docs: READMEs (draw2d, core, gpu), AGENTS.md (render targets in the assets line), PLAN (batch B, B-01 section, tracker, §7), docs/decisions.md (1 entry), docs/friction.md (1B-51 entry resolved), docs/port/infinitebounce.md.
   - Evidence of need: docs/friction.md 1B-51 MEDIUM (no render-to-texture; the crossfade approximated element by element); InfiniteBounce's `ib_bg_frame.alpha`. Cached backgrounds: no user, not built (recorded in PLAN).
2. Test results: full `build test` 2026-12-06, alone, exit 0: host checks 29/29 (`linux_unit` 393/393, 2 skipped; `webgpu` 18 shots, `vulkan` 9, `linux_vulkan` 9 + 2 windowed; `apple_build`, `android_build` ok), unit 416/416, goldens 486/486 (0 inexact), linux goldens 82/82 plus 127/127 images, wasm goldens 82/82, perf 14/14, linux perf 14/14. Planted (each restored byte-identical, cmp): the view's pass drawing the targets' layers, the targets' layers placed for the view, the target pass on the view's uniform block; each failed `draw2d.target_null` and/or `draw2d.d3d11_target`.
3. Perf (release `--agent`, null backend, 5 runs before / after): sprites10k `draw2d_flush` p50 47.2..47.9 / 47.1..48.1 us, `draw` p50 66.1..66.2 / 64.3..64.4 us; InfiniteBounce autopilot_30 (1280 x 720) flush p50 19.8..20.1 / 19.3..21.0 us. New: the crossfade replay flush p50 28.7..28.9 us; GPU on the UHD 770 at 1280 x 720: `draw2d.target` 1.48 ms p50 (the background's layers moved out of `core.frame`).
4. Golden files updated (all new, `--update-golden`): `tests/golden/d3d11/draw2d.target.png` (the new unit test), `tests/golden/webgpu/webgpu.target.png`, `tests/golden/vulkan/vulkan.target.png` (the new parity scene), `games/_target/tests/scene.{60,120}hz.bmfr` and `golden/d3d11/scene.{60,120}hz.scene.{png,shot}` (the new test scene), `games/infinitebounce/tests/crossfade.120hz.bmfr`, `golden/d3d11/crossfade.120hz.crossfade.{png,shot}` (a shot mid-crossfade: no earlier golden shows one). No existing replay or image changed (removing the background alpha multiplied by exactly 1).
5. Proposed decision changes or open issues: none for D-xx. API.md is at 39 673 of 40 000 tokens. Open: no cached pictures across frames (would need a content key: when a game needs it); with 4 or more targets in a frame `core.frame` falls outside the 4 timed passes.

## 2026-12-06 — B-03 Gamepad rumble behind `bmf_vibrate` natively: skipped (post-v1 backlog batch B, item 3)

1. What changed: no code. PLAN (B-03 section with the evidence looked for and a platform survey for a later task; tracker line; §7 item 3), docs/decisions.md (1 entry).
2. Test results: no change since B-01's full run (same tree for code).
3. Perf: none.
4. Golden files updated: none.
5. Proposed decision changes or open issues: the batch rule (an item only when a game needs it) found no need: no friction entry asks for pad rumble; no game works around its absence; `bmf_vibrate`'s only user, InfiniteBounce, ports the original's phone-only `navigator.vibrate` and is at parity (phones vibrate on Android, iPhone and Android Chrome); the retrospective and API review list rumble as a proposal without a game behind it. Open for the owner: approve B-03 anyway (the survey in PLAN gives the per-platform calls; pads are owner hardware here), or keep it waiting for a game.

## 2026-12-06 — B-05 Audio: envelope curves, a band-pass filter, a per-play delay (post-v1 backlog batch B, item 5)

1. What changed:
   - `src/bmf.h` (+ `API.md` 39 842 tokens of 40 000, `API-audio.md` 2 920): `bmf_sfx_desc.attack_curve/decay_curve/release_curve` and `bandpass/bandpass_sweep/bandpass_q` (appended, zero = the old bytes); `bmf_sfx_play_delayed`; the synth chain comment.
   - `src/audio/synth.c`, `synth.h`: `synth_curve` per envelope stage (curve 0 = the straight formula), a second Chamberlin filter as the band-pass (unity peak), field checks. `src/audio/mixer.c`, `mixer.h`: `bmf_mixer_play_desc.delay_frames` (0..96 000) and the voice's countdown (silent, holding its slot; a stop or steal before the start frees it). `src/core/core.c`: the delay in the sfx event, carried to the mixer play. `src/debug/protocol.c`: `audio preset` prints the six new fields.
   - Tests: `audio.synth.curves`, `audio.synth.bandpass`, `audio.mixer.delay`, `core.sfx_play_delayed` (new); tests/tests.c.
   - games/infinitebounce: `ib_audio.c` (exponential release for tones, band-passed white noise for noise hits, `bmf_sfx_play_delayed` for the few-ms offsets; the queue of ticks removed from the state), `game.c` (field `audio.pending` removed, `state_layout_hash` 0x0ce8780515df2f3d), `tests/audio.script` (`expect audio.pending 0` removed).
   - Docs: READMEs (audio, core), AGENTS.md (delayed plays, curves and band-pass in the sounds line), PLAN (B-05 section, tracker, §7), docs/decisions.md (1 entry), docs/friction.md (two 1B-51 entries resolved), docs/port/infinitebounce.md.
   - Evidence of need: docs/friction.md 1B-51 MINOR x2; InfiniteBounce's two-segment linear ramps, low-pass plus high-pass noise and tick queue in the state.
2. Test results: full `build test` 2026-12-06, alone, exit 0: host checks 29/29 (`linux_unit` 397/397, 2 skipped), unit 420/420, goldens 486/486 (0 inexact), linux goldens 82/82 plus 127/127 images, wasm goldens 82/82, perf 14/14, linux perf 14/14. Zero = old bytes: the 62 bound sounds of Voltswarm, Marblewright, Emberdeck and InfiniteBounce exported (`audio export`) before and after the engine change, byte-identical WAV files. Planted (restored byte-identical, cmp): a curve's end not exactly 1, the band output without the damping, the delayed start one frame early; each failed its test.
3. Perf (the mixer's render loop gains one compare per voice per 256-frame block): `audio.mixer.cost` (64 voices, 10 ms calls, -O0 test build, 5 runs) 473.1..487.4 us before, 471.3..490.8 us after. The bake (load time) adds an exp2 per curved frame and the filter steps only for descs that use them.
4. Golden files updated: `games/infinitebounce/tests/*.120hz.bmfr`, all 26 (`--update-golden infinitebounce`): the state lost the delayed-note queue (`audio.pending_*`, 196 bytes), so the state size and layout hash changed; every image is byte-identical (no PNG or shot sidecar rewritten), and the audio script's expectations (plays 159, counts) hold unchanged.
5. Proposed decision changes or open issues: none for D-xx. API.md is at 39 842 of 40 000 tokens: the next public additions need a module file or a trim. A delayed play counts audio frames, so it plays on time while the game is paused (the old tick queue waited); the 2 s limit is the mixer's `BMF_MIXER_MAX_DELAY_FRAMES`.

## 2026-12-07 — B-20 Game 4: Gyrewatch, a menu-heavy game with mouse-look (post-v1 backlog batch C)

Design: you keep a watchtower in a drifting field; the whole world view turns with the tower (camera rotation = heading), so the lance always points up the screen. Motes, darts, hulks, splitters and finally the Maw close in from every side over 8 waves; scrap from kills buys an 18-node upgrade tree in the workshop between waves (lance, hull and pulse branches). Built from AGENTS.md, API.md, the module files, games/hello and games/emberdeck only.

1. What changed:
   - `games/gyrewatch/game.c` (new, 2 942 lines): the game, its UI (title, workshop, settings, controls with key capture, play HUD with a render-target radar, results; pause, confirm and capture overlays), mouse-look (look and steer modes), touch controls, synth sounds, generated textures, saves.
   - `games/gyrewatch/tests/` (new): `screens`, `look`, `workshop`, `combat`, `finale`, `save_roundtrip` scripts, their 60/120 Hz replays and 34 d3d11 golden images (17 labels, 4.9 MB).
   - `games/gyrewatch/perf.budget` (new): 4 replays, tick/sim/draw/draw2d_flush limits.
   - docs/friction.md (the B-20 section, 9 items), PLAN.md (B-20 tracker line and evidence), this entry.
2. Test results: full `build test` 2026-12-07, alone, exit 0: host checks 29/29 (`linux_unit` 397/397, 2 skipped), unit 420/420, goldens 603/603 (0 inexact), linux goldens 94/94 plus 167/167 images, wasm goldens 94/94, perf 18/18, linux perf 18/18 (Gyrewatch adds 116 goldens, 12 linux replays and 40 images, 12 wasm replays, 4 + 4 perf replays). `golden.arm64` was not requested and not run.
3. Perf: new game, no engine hot path touched. Gate p99 (win64 / linux64, 1280x720): tick 0.1-0.6 / 0.1-0.5 us, draw 9-24 / 6-18 us, draw2d_flush 13-40 / 13-33 us. Moving the 150 stars' layout into the presentation block (a triangle-wave twinkle instead of a sin per star and frame) halved draw p50 (30 -> 15 us in manual runs).
4. Golden files updated: all new (`--update-golden gyrewatch`): `games/gyrewatch/tests/*.bmfr` and `tests/golden/d3d11/*` for the six scripts. No other game's goldens changed.
5. Proposed decision changes or open issues: none for D-xx. For B-21: (a) relative mouse motion, capture/pointer lock, cursor hiding and a recorded focus bit (the MAJOR friction item, with what replays would record); (b) a binding-capture path in `bmf_input` (the game spends 48 of 64 button bits on hidden probe actions) and `bmf_binding_name`; (c) the UI module: about 450 lines copied from Emberdeck again plus about 180 new generic lines (table-driven slider/option rows, wrap-around navigation, overlay stack, key capture); the adjust-row/horizontal-navigation trap and per-column wrap belong in its design.

## 2026-12-07 — B-21a Input: relative mouse, capture, focus, rebinding capture (post-v1 backlog batch C)

B-21 was split (docs/decisions.md "B-21 direction"): B-21a the input items, B-21b the UI module (not started). Built as decided: additive, no `BMF_API_VERSION` bump; `bmf_input` keeps its 224 bytes.

1. What changed:
   - `src/bmf.h` (+ `API.md`, new `API-input.md`): the module section "Mouse capture, focus and rebinding": `bmf_mouse_delta`, `bmf_mouse_captured`, `bmf_input_focused`, `bmf_input_pressed_binding` (read the second record of the `in` tick got), `bmf_mouse_capture`, `bmf_mouse_show_cursor` (presentation-only requests), `bmf_binding_name`; `build.c` lists the module file.
   - `src/input/input.h`, `input.c`: `bmf_input_aux` (16 bytes) and `bmf_input_sample_aux`; motion in 1/256 counts, focus, capture flag and request, the pressed-binding queue (16), display names; `README.md`.
   - `src/core/core.c`: the tick's input and aux kept in `core`, the reading functions, `bmf_mouse_capture` (replay-ignored, granted at once without a window), `bmf_mouse_show_cursor`, the pump releasing a capture the input dropped; `README.md`.
   - `src/debug/replay.c`, `replay.h`: version 4, record 0x06 (aux XOR previous, RLE, only on change), the player's aux (zero at every play_begin); `README.md`.
   - `src/debug/protocol.c`, `protocol.h`: `motion DX DY`, `focus on|off`, `capture [on|off]` (state with the waiting motion); key names in any case (`src/platform/platform_common.c`, `platform.h`).
   - `src/platform/platform.h`: `BMF_EVENT_MOUSE_CAPTURED/_RELEASED`, `bmf_platform_mouse_capture`, `bmf_platform_mouse_show_cursor`; `README.md`.
   - `src/platform/win32/win32_window.c`, `win32_api.h`: ClipCursor to the middle pixel, WM_SETCURSOR, release at WM_KILLFOCUS, restore on release.
   - `src/platform/linux/linux_window.c`, `linux_x11.c`, `linux_wayland.c`: X11 grab with an empty cursor; Wayland relative pointer, one-shot pointer lock, arrow cursor surface (hand-written tables for relative-pointer-unstable-v1 and pointer-constraints-unstable-v1).
   - `src/platform/web/bmf_web.js`, `web_platform.c`, `imports.txt`: Pointer Lock (unadjustedMovement), retried at the next gesture, canvas cursor; `web motion`, `web capture`.
   - `src/platform/apple/macos_window.c`, `apple_objc.h`, `apple_imports.txt`: CGAssociateMouseAndMouseCursorPosition, NSCursor hide/unhide (compile-checked); `ios_main.c`, `android/android_main.c`: requests refused.
   - tests: `test_input.c` (`input.aux`, `input.pressed_binding`, `input.binding_names`), `test_replay.c` (`replay.aux`), `test_core.c` (`core.mouse_capture`), `test_platform_window.c` (`platform.window_capture`, X11 and Wayland capture parts, table checks), `tests.c`; build.c's `web_input` host check (motion).
   - `games/gyrewatch/game.c`, `tests/capture.script` (new), all its replays and 26 of its images: migrated.
   - Docs: AGENTS.md, SPEC §3 §10 §11.4 §17, tools/serve/README.md, tools/test/README.md, docs/decisions.md, docs/friction.md, PLAN.md.
2. Test results: full `build test` 2026-12-07, alone, exit 0 (the first attempt was killed by the host for low memory and rerun; before the rerun two protocol tests were fixed for the new commands: the `help` and unknown-command lists, and `protocol.process`'s unknown command `bogus`, now 2 edits from `focus`, became `bogosity`): host checks 29/29 (`linux_unit` 401/401, 2 skipped), unit 426/426, goldens 621/621 (0 inexact), linux goldens 96/96 + 173/173 images, wasm goldens 96/96, perf 18/18, linux perf 18/18. `golden.arm64` not requested. New tests: `input.aux`, `input.pressed_binding`, `input.binding_names`, `replay.aux`, `core.mouse_capture`, `platform.window_capture`; capture parts in `platform.window_x11`, `platform.window_wayland`; `web_input` sends `web motion`. Planted bugs (each failed its test, each restored byte-identical by cmp): motion kept at focus loss, capture flag kept at focus loss, the player's aux not reset, the recorder writing no aux records, win32 not releasing at WM_KILLFOCUS, the core pump not releasing, Linux keeping the capture at focus loss.
3. Perf: per tick the engine now samples a 16-byte record (a few compares and a queue shift) and, in debug and agent builds, compares it with the previous one before recording; the tick zone does not include sampling. Gate p99 after (win64 / linux64): Gyrewatch tick 0.1-1.0 / 0.1-0.6 us, draw 6.7-16.3 / 6.1-19.1 us, flush 11.5-32.0 / 12.4-33.4 us (before, B-20: tick 0.1-0.6 / 0.1-0.5, draw 9-24 / 6-18, flush 13-40 / 13-33); every other budget passed on its first run. No separate before/after bench: the input path has no measured hot loop (README: "Hot paths: none").
4. Golden files updated (`--update-golden gyrewatch`, then `gyrewatch.capture` twice while adjusting the new script): all 12 Gyrewatch replays (state layout changed: `look.captured`, `look.capture`, `look.capture_degrees`; layout hash 0xcd7d71e9401b5504) and the new `capture.60hz/120hz.bmfr`; 20 of its 40 existing images changed (checked by recording the old game.c with the new engine in a temporary copy, deleted afterwards): the look-mode reticle and capture hint (combat, finale maw, look and edge, screens play/pause/confirm, workshop wave2), the capture overlay's new text (screens capture), the Controls mode hint (screens controls); the other 20 were rewritten byte-identical; 6 new images (`capture.*.uncaptured/captured/rebound`). No other game's golden changed; their version-3 replays verify as before.
5. Proposed decision changes or open issues: none for D-xx (the B-21a design is logged in docs/decisions.md under the lead's B-21 direction). Open: (a) B-21b, the UI module. (b) Proposal for the owner: a function-level sim-lint marker (or a `// bmf-lint: draw` file marker) so draw-only code in a sim file may use `bmf_fast_*`; lint semantics unchanged, AGENTS.md documents the per-file option. (c) A real Pointer Lock grant, a Wayland lock under a real pointer and the macOS capture need a person or a Mac (headless Edge never grants a lock to synthetic events; O-9). (d) `--update-golden` rewrites every PNG; reporting which images changed in pixels would save the temporary-copy comparison (friction NOTE). (e) `platform.window_x11`'s server auto-repeat check failed in several runs right after the host's low-memory event (WSL had just restarted) and passed in every later run, also with this task's code; recorded in friction.

## 2026-12-07 — B-21b UI helpers: the optional module `API-ui.md` (agent work done; a clean full `build test` still to be had)

1. What changed:
   - `src/bmf.h`: new section "UI helpers" (canvas fit/point/camera; `bmf_ui_widget`, `bmf_ui_layout` over the caller's array with one scroll list, `bmf_ui_add`, `bmf_ui_set_list`, `bmf_ui_list_row_top`, `bmf_ui_find`, `bmf_ui_hit`; `bmf_ui_state` with focus, the saved focus, scroll, hold-to-repeat and the press; `bmf_ui_set_focus/_focused/_fix_focus/_cancel_press/_overlay_open/_overlay_close`; `bmf_ui_nav_read`, `bmf_ui_navigate` (per-column wrap, the left/right rule); `bmf_ui_pointer` events; `bmf_ui_scroll_max/_to/_page/_wheel/_thumb`; `bmf_ui_slider_value`, `bmf_ui_option_value`, `bmf_ui_present_rect/_scroll`, `bmf_ui_text_fit`); the cameras' letterbox note now points to it. API.md (contents line; 39 801 tokens), new API-ui.md (7 321).
   - `src/ui/ui.c` (new, 388 lines, linted as simulation code), `src/ui/README.md` (new), `src/bmf.c` (includes it), `build.c` (module list), `tools/test/golden.c` (sim lint scans src/ui), `tools/test/README.md`.
   - `tests/test_ui.c` (new, 11 tests, 131 checks), `tests/tests.c`.
   - `games/emberdeck/game.c`: migrated, 2 356 -> 2 112 lines (419 removed, 175 added); same state bytes and layout hash.
   - `games/gyrewatch/game.c`: migrated, 2 935 -> 2 737 lines (372 removed, 174 added); Controls in two columns with AT_MIN/AT_MAX; new `tests/controls_nav.script`.
   - Docs: AGENTS.md, SPEC §3 §17, PLAN (tracker, B-21b section, §7 item 6), docs/decisions.md, docs/friction.md.
2. Test results: `build test unit.ui.` 11/11; `build test lint` green (API-ui.md 7 321, API.md 39 801 tokens); `golden.emberdeck` 88/88, linux 12/12 + 26/26 images, wasm 12/12; `golden.gyrewatch` 140/140, linux 16/16 + 46/46, wasm 16/16. Full `build test`, alone, four attempts: runs 1 and 4 stopped by the host for low memory; run 2 exit 1 (host 29/29 with `linux_unit` 412/412, unit 436/437: `profile.busy_loop` wall-clock flake, 3/3 alone; goldens 628/628, linux 98/98 + 173/173, wasm 98/98, perf 18/18 + linux 18/18); run 3 exit 1 (unit 437/437, goldens 628/628, linux 98/98 + 173/173, wasm 98/98, perf 18/18 + 18/18, host 28/29: `linux_unit` 411/412, `platform.window_x11` under WSLg, 412/412 alone). Planted (each caught, restored byte-identical): left/right row trapping, focus not restored after an overlay, drag scroll not clamped, repeat counted at 60 Hz, wrap over every column; the trap also fails Gyrewatch's controls_nav replays.
3. Perf: not a hot path. Emberdeck A/B against its old game.c (median of 7, p99 us old/new): tick 0.48/0.59, 1.73/1.75, 1.85/0.68, 1.71/1.72; draw 11.3/12.1, 13.9/13.8, 14.1/14.0, 11.2/12.6 (noise). Gyrewatch gate p99 before/after (win64): tick 0.16-0.90 / 0.12-1.07, draw 7.9-17.9 / 7.5-19.6. Size: games/hello release identical with and without the module (win64 233 472, Linux 284 408 and wasm 131 336 byte-identical).
4. Golden files updated: Gyrewatch only (`--update-golden gyrewatch`): all 14 replays (state layout: `shop_selected` after the `bmf_ui_state`; layout hash 0xa12aa3438ec81a63), all 46 images rewritten byte-identical; new `controls_nav.60hz/120hz.bmfr` (no images). Emberdeck: none.
5. Proposed decision changes or open issues: none for D-xx (decisions.md "B-21b as built"). Open: a clean exit-0 full `build test` (the host's memory stopped two runs; the two flakes are outside this task). Batch C stays open until then.


## 2026-12-07 lead: B-21b closed
Full `build test` rerun alone by the lead after the B-21b agent's runs were stopped for low memory or hit known flakes: exit 0, host 29/29 (linux_unit 412/412, 2 skipped), unit 437/437, goldens 628/628 (0 inexact), linux 98/98 + 173/173 images, wasm 98/98, perf 18/18 + linux 18/18. B-21b, B-21 and Batch C ticked in PLAN.md.
