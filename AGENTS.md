# AGENTS.md: rules for agents working on bmf (bazimazi framework)

Read this file fully at the start of every session. Architecture and decisions are in `SPEC.md` (cite them as `D-xx`). The public API is in `src/bmf.h` and the generated `API.md` (plus `API-physics.md` for games that use physics).

Work status lives in the `PLAN.md` §0 progress tracker. Start every session there: resume a claimed, unfinished task at its first unchecked step, or else pick the next available task. Follow the lifecycle in `PLAN.md` §8.

Priority when rules conflict: runtime performance > agent operability > zero dependencies > portability > iteration speed.

## Hard rules (never break)

- R1. No third-party code in the runtime or tools: no vendoring, no pasted snippets. No libc/CRT in the runtime. Allowed: clang toolchain, compiler freestanding/intrinsic headers, OS/GPU/browser system APIs (SPEC §1).
- R2. Simulation code (anything reachable from `tick`) is deterministic: no wall-clock time, no `bmf_fast_*` math, no FMA or approximate reciprocals, no raw float-to-int casts, no NaN/Inf in state, RNG only from state, no address-dependent ordering, no uninitialized reads, no hardcoded tick rate. Results MUST be bit-identical on every target (SPEC §6).
- R3. All simulation state lives in the single game state block, with **no pointers** inside it. Use indices and handles (D-21).
- R4. No heap allocation in the runtime. Use arenas and pools with fixed capacities (D-16).
- R5. Never weaken a test, budget or golden file to make it pass. Golden updates only via `--update-golden`, and you MUST state each one and its reason in your summary.
- R6. Work is not done until `build test` and all game golden tests pass. Run them yourself and report actual results.
- R7. Do not add a new public API without a contract comment (SPEC §16). Breaking `bmf.h` changes bump `BMF_API_VERSION`.
- R8. Do not change a `D-xx` decision on your own. Propose it in your summary; the owner decides and the change is logged in `docs/decisions.md`.

## How to write code here

- Explicit over clever. Duplication is acceptable. Abstraction needs a measured reason (perf or fewer bugs), not elegance.
- Locality: everything needed to understand a function should be in that function or directly above it. Prefer long linear functions over chains of tiny helpers.
- One canonical way per task. If a way already exists, use it; do not add a second one.
- Data layout first: struct-of-arrays for hot data, 64-byte alignment for hot arrays, dense iteration, no per-element indirection.
- No function-like macros except those listed in SPEC §16. Use `static inline` functions.
- Counts and indices are `i32`. Handles, bits and hashes are `u32`/`u64` (D-15).
- Name things fully (`contact_count`, not `cc`). Tokenizers make abbreviations save nothing.
- Hot-path changes need numbers: run `profile` or the bench scenes before and after, and put both in your summary.
- Every module keeps its `README.md` header (invariants, data layout, hot paths, limits) current. Update it in the same change.

## How to verify (you have no eyes, so use these)

- `build win64 debug games/<g>` and then `out/<g>/win64-debug/game.exe --headless --control`.
- Drive the game with the protocol: `step`, `press`, `get`, `dump`, `hash`, `shot`, `profile`, `snap` (SPEC §11.2).
- View screenshots from `shot` when visual correctness matters.
- Reproduce crashes from the `.bmfr` replay printed in the crash JSON line: `game.exe --replay <file>`.
- Web builds: `build wasm debug|release games/<g>` (out/<g>/wasm-<config>/). Drive one exactly like a native run through the dev server: `printf 'step 60\nhash\n' | build serve games/<g> --control -- --headless` (headless Edge or Chrome; stdout and the exit code are the game's; game flags go after `--`). `build serve games/<g>` alone serves the folder on http://127.0.0.1:8080/ and reloads pages after a rebuild. Web builds render with WebGPU (headless Edge uses SwiftShader); `shot` works there too (the file is written by the dev server, relative to its working directory). In control mode, lines starting with `web ` are DOM input run by the page (windowed runs: no `--headless`): `web key Space down`, `web pointer down 100 50 [mouse|touch|pen]`, `web resize 320 180`, `web size`; see tools/serve/README.md.

## Quick reference: game runs, protocol, test files (enough to build a game from API.md alone, plus API-physics.md for physics)

- Flags: `--headless` (no window, WARP), `--control` (protocol on stdin/stdout, starts paused), `--no-gpu`, `--seed N`, `--tick-rate N` (30..240), `--size WxH`, `--replay FILE [--verify | --profile]`, `--scale X`, `--jobs N` (0..7 worker threads; results never depend on it). Touch screens: `bmf_touch_stick(in, center, radius)` and `bmf_touch_button(in, center, radius)` in tick (positions in the pointer camera's space, laid out in a field that does not depend on the window size), `bmf_draw_touch_stick/_button` in draw, `bmf_request_fullscreen()` from a tap (web; games/_touch shows all three). `--help` describes every flag; a wrong flag prints the list.
- Protocol: one request per line, one JSON response line per request (`{"ok":1,...}` or `{"ok":0,"error":CODE,"detail":...}`; a bad argument count answers with the usage). `help` lists every command with its usage. Pipe requests from Git Bash (`printf 'step 10\nquit\n' | game.exe ...`); end of stdin quits. A leading UTF-8 BOM is ignored.
- Commands: `step N` (run N ticks now), `run`/`pause` (real time), `press ACTION [TICKS]` (held for TICKS ticks, default 1), `axis ACTION X Y [TICKS]`, `pointer I X Y down|up|move [world|screen]` (default world meters), `key NAME down|up`, `get PATH`, `set PATH VALUE...`, `expect PATH VALUE` (fails with `expect_failed` unless `get PATH` prints exactly VALUE; recorded into replays), `dump [PREFIX]`, `watch PATH`/`unwatch PATH` (prints `{"event":"watch","path":...,"tick":T,"value":...}` when it changes during a step), `hash`, `snap save|load NAME`, `shot PATH.png [W H]`, `record start PATH`/`record stop`, `replay PATH`, `profile N`, `mem`, `audio` (stream mode null/web/shared/low_latency, frames rendered, underruns, plays, silent sfx: check sound without hearing it), `log [LEVEL]`, `phys query ray X Y DX DY | point X Y | aabb MINX MINY MAXX MAXY [FIELD]` (hits sorted by fraction), `phys draw on [FIELD]|off` (physics overlay in shots), `reload` (debug: hot reload the game DLL), `quit`.
- Paths are field names from the game's field table: `name`, `name[i]`, `name[*]`; `tick` is built in. `tick` in every response and event = ticks completed (the state after them), the same value `bmf_ctx.tick` has in draw. `hash` covers the tick and the whole state block, so it changes every tick even when the game's own fields do not.
- `state_layout_hash`: after changing the state struct or the field table, run the debug build once; it refuses to start and prints the value to declare.
- Replays (`.bmfr`) are valid only for the same game name, state size, layout hash, field count and tick rate; renaming the game (`bmf_game_desc.name`) invalidates them, and a newer build of the same game only warns.
- Golden tests live in `games/<g>/tests/`: `<scenario>.script` holds protocol lines plus `seed N`, `size WxH` (default 320x180) and `golden LABEL` (a WARP shot); tick counts (`step`, `press`, `axis`) are in the game's own ticks and are scaled for the 120 Hz recording. `build test --update-golden <g>.<scenario>` (`<g>` = the folder name) records `<scenario>.<rate>hz.bmfr` at the game's rate and at 120 Hz plus `golden/d3d11/<scenario>.<rate>hz.<LABEL>.png`; `build test` then checks that the replays still match their hashes and the shots their images, and verifies every replay on wasm in headless Edge too (`golden.<g>.<replay>.wasm`: the hashes must be identical across targets; game code that diverges, e.g. two side-effecting calls in one argument list, fails there). A script asserts field values with `expect PATH VALUE` (VALUE exactly as `get` prints it, e.g. `expect jumps 2`, `expect position[0] [1.5,2]`): the recording fails with the field, expected and actual value, and the replay keeps the expectation, so `--replay --verify` (native and wasm) checks it too. Expect only values that are the same at 120 Hz (counts, flags; not positions).
- Physics: put `BMF_PHYS_DECL(max_bodies, max_shapes, max_joints, max_contacts) phys;` in the state struct, call `bmf_phys_init(&s->phys.world, sizeof s->phys, &desc)` in init (same capacities in the desc) and `bmf_phys_step(&s->phys.world, cx->dt)` in tick; declare a field `{ "phys", BMF_T_PHYS, offsetof(state, phys.world), 1, 0 }` and the protocol reads `get phys.body_count`, `get phys.body[i].position` (i = i-th live body; also `angle`, `velocity`, ...), `get phys.shape[i]`, `get phys.joint[i]` (`anchor_a`, `anchor_b`, `gap`, `angle`, ...), `get phys.awake_count` (bodies at rest for 0.5 s sleep; `phys.body[i].awake`), `dump phys` (read-only). Draw it with `bmf_phys_debug_draw(world, layer, BMF_PHYS_DRAW_ALL, 1.5f / pixels_per_meter)`. The physics API is in `API-physics.md`. `games/_physics` is a minimal example.
- Assets: put files in `games/<g>/assets/img/**.png`, `assets/sfx/**.wav`, `assets/music/**.wav`; `build win64` bakes them (`build bake games/<g>` alone) into `game.pak` next to `game.exe` and `out/gen/<g>/assets.h`. `#include "assets.h"` gives `BMF_ASSET_TEX_<NAME>`, `BMF_ASSET_SFX_<NAME>`, `BMF_ASSET_MUSIC_<NAME>` (<NAME> = the path below the type folder, uppercased, other characters `_`: `img/ui/button.png` is `BMF_ASSET_TEX_UI_BUTTON`); a misspelled id does not compile. Sound ids go to `bmf_sfx_play`; texture ids to `bmf_draw_sprite(layer, BMF_ASSET_TEX_X, center, size, rotation, 0xFFFFFFFFu)` (`bmf_sprite_size(id)` gives the image's pixels). Textures can also be generated in init (`bmf_tex_gen_image` on `cx->frame`, then `bmf_tex_gen_noise/_gradient/_shape`, then `bmf_tex_gen_atlas_add(BMF_TEX_GEN_ID_BASE + n, &image)`) and drawn by that id. Procedural sounds need no files: in init, `bmf_sfx_desc d = bmf_sfx_preset(BMF_SFX_PRESET_COIN); bmf_sfx_bind(cx, MY_SOUND, &d);` with `MY_SOUND` from `BMF_ASSET_COUNT` up (any id >= 1 without assets), then `bmf_sfx_play(cx, MY_SOUND, 1.0f, 0.0f)` in tick; `audio` counts plays and silent ids. The start line reports `"assets":N`; a damaged pak stops the run with `pak_invalid`.
- `games/<g>/perf.budget`: `replay=tests/<file>.bmfr` lines (listed by hand: a new replay is not perf-checked until added) and `zone=<tick|draw|draw2d_flush|...> p99_us<=N` limits, checked on a release `BMF_AGENT=1` build.
- `build test [filter]`: a filter selects unit tests by substring and runs the golden phase only if it starts with `golden`/`lint`, the perf phase only if it starts with `perf`; skipped phases say so. A game file with the line `// bmf-lint: sim` is linted as simulation code (the whole file, draw included: no `bmf_fast_*`, no raw float-to-int casts; int-to-float casts are fine).

## Summary format at the end of a task

1. What changed (files, one line each).
2. Test results (pass/fail counts, exact failing names).
3. Perf before/after for touched hot paths.
4. Golden files updated (name plus reason), or "none".
5. Proposed decision changes or open issues, or "none".
