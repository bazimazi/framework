# Phase 1 retrospective (task 1B-52, 2026-12-01)

Phase 1 ran from 2026-11-18 (Phase 0 spikes) to 2026-12-01 (the InfiniteBounce port). Phase 1b completes once the owner checks still pending are in: 1B-22 (audio device), 1B-41 (browsers), 1B-42 (phone sprite budget), 1B-43 (5-minute audio session) and 1B-44 (Android touch checklist).

## 1. Friction triaged into Phase 2 API changes

The sources are `docs/friction.md` (1A-45: a fresh agent building a game; 1B-51: an agent porting InfiniteBounce) and the notes in PLAN. Items are grouped by what fixes them, in priority order within each group.

### Fixed in Phase 1 (no further action)

- **Script and CLI:** script assertions (`expect PATH VALUE`, 1B-63), `--help` (1B-64), the protocol `help`.
- **Audio:**
  - pitched plays and bus volumes (`bmf_sfx_play_ex`, `bmf_sfx_set_bus_volume`): the port's note banks fell from 6.9 MB to 0.5 MB, and its debug startup bake from 0.62 s to 0.03 s;
  - public synth (1B-60).
- **Rendering and assets:** additive blending (`bmf_draw_set_blend`); public sprites and generated textures (1B-61); premultiplied atlas pages (no dark sprite edges).
- **Platform:** persistent saves and the UTC date (`bmf_save_*`, `bmf_utc_day`); vibration (`bmf_vibrate`); touch helpers and fullscreen (1B-44).
- **Build:** a game local named like an engine global no longer breaks static builds (`-Wshadow`).
- **Docs:** API.md's token estimate was recalibrated.

### Documentation fixes (done with this task, AGENTS.md)

- The pointer camera is set from draw, so a golden script needs a `step` before its first `pointer` line.
- `profile N` in headless control mode renders no frames; draw zones come from `--replay FILE --profile`.
- An AXIS2 action normalizes diagonals: keep axes that must reach ±1 on their own (separate actions).
- On the headless null audio device, `audio` shows busy voices: few frames are rendered, so this is normal.

### Phase 2 API changes (proposed, by priority)

1. **A presentation block outside the state hash.**
   - Deterministic shots force camera, particle and trail state into the hashed state block (about 40 KB in the port).
   - Proposal: a second game-declared block, advanced in tick from the state, reflected and snapshotted but not hashed or replayed.
   - The tick must never read it. The lint and a debug check (perturb it, compare hashes) can enforce that.
2. **Clipping.**
   - A per-layer scissor rectangle in draw2d, with GPU scissor support in D3D11 and WebGPU.
   - Shape clipping (stencil) only if a game needs more than rectangles.
3. **Web memory** (a measured regression: 198.5 MB of wasm linear memory against the original's 3 to 4 MB of JS heap).
   - On the web, everything below the highest commit becomes real memory.
   - Proposal: web reservations sized to the game's declared budgets, rarely used arenas placed first, and the generated-texture arena reserved on first use.
4. **Touch layout and ownership.**
   - A deterministic view-size input (the view size recorded in `bmf_input`, so the tick may lay out edge-anchored controls).
   - A pointer-ownership helper next to `bmf_touch_button`, so a button press never also steers.
5. **Golden script flags:** a `flags --utc-day 20261201 --save tests/x.sav` line, so scripts can cover the date and saves.
6. **Render-to-texture:** a render target usable as a sprite, for crossfades and cached backgrounds.
7. **Reflection stride:** small arrays of structs as fields (struct-of-arrays stays the rule for hot data).
8. **Texgen and draw2d helpers:** multi-stop gradients; ellipse and arc strokes.
9. **Audio:**
   - `audio export ID PATH` to write a bound sound as WAV for listening checks;
   - envelope curves (exponential stages) and a band-pass filter in `bmf_sfx_desc`;
   - an optional per-play delay.
10. **Relative mouse motion** in `bmf_input`, which pointer lock needs (left out of 1B-44).
11. **Gamepad rumble** behind `bmf_vibrate` natively.
12. **Large worlds:** f32 positions lose precision far out (about 0.06 px at 10^6 px). Document origin rebasing for games; f64 is not planned.

## 2. Spec amendment proposals to the owner (R8)

| Proposal | Affects | Why |
|---|---|---|
| A presentation block outside the hash (item 1 above) | SPEC §8 (state block), D-21 | Presentation state in the hashed block grows the hash and replay cost, and hides which state the simulation depends on. |
| Web memory layout and per-target budgets (item 3) | D-39, SPEC §9 | 198.5 MB on the web for a game that uses a few MB. |
| API.md token target | SPEC §17 | API.md is at 38 177 of 40 000 tokens. Phase 2 additions (items 1, 2, 4, 6) will pass it. Options: raise it to 50 000, or split rendering helpers out as physics was (`API-physics.md`). Recommended: split `API-draw.md` (sprites, texgen, touch, blend). |
| Scissor and render targets in the public draw API | SPEC §12 | Needed for UI panels with scrolling lists, clipped effects and crossfades. |
| A recorded view size in `bmf_input` | SPEC §10, D-37 rule 8 | Touch controls anchored to window edges stay deterministic. |

## 3. Size and time against the plan

### LOC (non-blank lines, comments included, 2026-12-01)

| Milestone | Planned | Actual (main parts) |
|---|---|---|
| M1 build, base, test runner | ~6k | build.c 2 795 + src/base 2 319 + tools/test 1 380 = 6.5k |
| M2 win32, GPU API, D3D11 | ~6k | win32 3 167 + gpu core and D3D11 1 830 = 5.0k |
| M3 core, input, draw2d, font, bmf.h | ~5k | core 1 433 + input 606 + draw2d 849 + bmf.h 1 980 = 4.9k |
| M4 debug and agent interface | ~5k | src/debug 3 359 |
| M5 hello, goldens, perf, API.md | ~3k | (in tools/test, build.c and games/hello) |
| M6 physics2d and jobs | ~10k | physics2d 3 798 + job 164 = 4.0k |
| M7 audio | ~3k | src/audio 720 (+ the WASAPI and web audio devices) |
| M8 assets | ~4k | src/asset 883 + tools/bake 1 003 + inflate/PNG 477 = 2.4k |
| M9 web | ~7k | web platform 1 487 + WebGPU 155 + serve 964 + shaders 321 = 2.9k |
| M10 port | 3–6k | games/infinitebounce 7 375 (the TS original: 7 841 + 870 CSS) |
| Tests | (not estimated) | tests 17 428 (physics 3 107, audio 714) |

- **Total:** about 52k lines, close to K-07's ~45k-LOC estimate. The tests are a third of it.
- **Below estimate:** physics (4.0k against 10k), audio, assets and web. The engine code turned out denser than planned, and the WebGPU backend is mostly in `bmf_web.js`.
- **Above estimate:** the port, because the original's DOM UI (870 lines of CSS plus templates) had to be redrawn in game. M1 is slightly over.

### Time

- **Plan:** "S about 1 session, M 1 to 3, L split".
- **Actual:** 77 progress entries over 10 working days:
  - Phase 0 and 1a: 2026-11-18 to 11-22 (5 days);
  - Phase 1b engine (physics, audio, assets, jobs): 11-22 to 11-25;
  - web and determinism gate: 11-30;
  - follow-ups and the port: 12-01.
- **The port:** one agent built it in six stages within a day, from AGENTS.md, API.md and the original's source. The framework gained the APIs it was missing along the way (§1).

### Lessons

- **Cross-target checks paid off.** Native-recorded replays verified on wasm, plus planted bugs for every task, caught real problems: argument evaluation order, the shader alpha convention, an arena overflow in the build tool.
- **Owner checks are the bottleneck.** Five tasks wait only on hardware the agent machine lacks (an audio device, phones, real browsers).
- **Long API surfaces are a cost.** API.md is near its target after one game. Phase 2 needs the split (§2) before more APIs land.
