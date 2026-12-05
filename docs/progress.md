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
