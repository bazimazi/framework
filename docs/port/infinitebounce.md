# Port: InfiniteBounce (tasks 1B-50, 1B-51)

This file holds the feature parity checklist and the baseline of the TypeScript original. The owner chose this game on 2026-12-01 (O-4; the other candidates are in `candidates.md`).

**Source:** `c:/dev/github/bazimazi/InfiniteBounce` at commit `9262bbe`.
- 7 841 non-blank lines of TypeScript.
- 870 lines of CSS.
- 275 lines of tests (Vitest).
- No runtime dependencies and no asset files.
- The only external resource is Google Fonts: Fraunces and Outfit.

**Port:** `games/infinitebounce/` (1B-51).

## Baseline of the original

Measured 2026-12-01 on an i9-14900K under Windows 11, in headless Chrome at 1280x720 with device scale 1. The build is a production build: `vite build` with the repo's own config. The harness is `docs/port/baseline.mjs` (Node 24 and the Chrome DevTools protocol):

```
node docs/port/baseline.mjs <dist> <seconds> '[]' <runs> '?demo'
```

It does the following:
- serves the build from a local HTTP server and opens it in a fresh profile;
- picks the first card every 1.5 s, because upgrade and fork cards stop a run until one is picked;
- times every `requestAnimationFrame` callback of the page over a 30 s window.

| Metric | Value | Notes |
|---|---|---|
| Bundle | 185.7 kB raw, 61.6 kB gzip | JS 161.0 kB (54.7 kB gzip), CSS 23.9 kB (6.4), HTML 0.8 kB (0.5). Google Fonts are extra, fetched from the network. |
| Load: DOMContentLoaded | 0.48 to 0.56 s | Local server; the fonts' CSS from Google blocks rendering. |
| Load: first contentful paint | 1.16 to 1.29 s | Includes the web font fetch. |
| Frame time: CPU work per frame | p50 0.6 to 0.8 ms, p99 1.5 to 1.6 ms, max 6 to 33 ms | The game's rAF callback: simulation at 120 Hz plus all Canvas 2D calls and DOM HUD updates. GPU raster is not included. The maxima are single spikes such as death and results transitions. |
| Main-thread busy per frame | 1.2 to 1.6 ms | Chrome's TaskDuration per frame: script, style, layout and paint. |
| Frame interval | p50 16.7 ms, p99 16.9 ms | Headless Chrome runs at 60 Hz vsync, so no frames were missed. |
| JS heap | 2.8 to 5.1 MB used of 7 to 8 MB | `JSHeapUsedSize` / `JSHeapTotalSize` at the end of the window. |
| Title screen (attract run behind it) | work p50 0.6 to 0.7 ms, p99 1.2 to 1.8 ms; heap 4.8 to 5.2 MB | |

The `?demo` runs use a random seed (`crypto.getRandomValues`), so runs differ. One run of three was still playing after 30 s (ball x about 14 770 px). The other two died (x about 3 260 and 10 770 px) and ended on the results screen.

Phone numbers (a mid-range 2023 Android phone in Chrome) are for the owner to take with the same page, as for 1B-42.

## Parity checklist

Each item is checked off when the port has it, with the golden replay or test that shows it. File references are into the original.

### Simulation (`src/sim`, 2 266 lines): port it literally

- [ ] Fixed step of 1/120 s. At most 8 steps per frame, leftover time above one step dropped, frame dt capped at 0.05 s. Hitstop (up to 0.045 s) is drained by the real frame time, so it belongs to the presentation layer (Game.ts:124, 181-202).
- [ ] Tuning constants `TUNE` and the 5 paces `MODE` (tune.ts:7-57); loadout stats computed and clamped (loadout.ts:215-316).
- [ ] Ball: a circle of radius 16 with semi-implicit integration, exponential drag and a stuck rescue (step.ts:530-564).
- [ ] Circle-versus-AABB collision with a swept floor test. The deepest floor, wall and ceiling contacts are resolved separately (geom.ts:73-176, step.ts:299-321).
- [ ] Floor response:
  - [ ] bounce speed clamped between the minimum and maximum bounce;
  - [ ] platform velocity, conveyor, bumper angle and steering kick added;
  - [ ] per-material rules (step.ts:25-44, 192-262).
- [ ] Wall response: restitution, plus a skilled kick when steering into a wall above 220 px/s. Ceiling response: vy × -0.28 (step.ts:264-291).
- [ ] Platforms: moving (sine on x or y), collapsing, one-way cloud, walls of height 240, magnetic.
- [ ] Enemies:
  - [ ] hopper and wisp can be bounced on;
  - [ ] shard is lethal (step.ts:323-363).
- [ ] Hazards: spikes, laser (sine on-window), crusher (duty cycle), lava, and a sweep wall that arms on entry (geom.ts:22-44, step.ts:365-414).
- [ ] Zones: wind, updraft, low gravity, flipped gravity, glide.
- [ ] Gravity pulse: 3.1 s of flipped gravity, 7.4 s cooldown.
- [ ] Dash with charges.
- [ ] Shields: up to 3 absorb hazard hits.
- [ ] Brake.
- [ ] Death:
  - [ ] falls (y > floor + 580 or < floor - 980) and lethal hits (step.ts:571-575);
  - [ ] practice respawns;
  - [ ] results appear 720 ms after death.
- [ ] Scoring:
  - [ ] distance: 10 points per metre × multiplier;
  - [ ] events: perfect 28, enemy 20, near miss 32 × `mods.near`, gem its value, heavy landing 36;
  - [ ] multiplier `min(3, 1 + chain × 0.05) × mods.score`;
  - [ ] the flow chain (step.ts:46-48, 578-584).
- [ ] Upgrade offers every 680 m from 560 m. The run waits until a card is picked (choices.ts).
- [ ] The autopilot (autopilot.ts), used by the attract mode, `?demo` and F8.
- [ ] Numbers: JS uses doubles. Keep f64 where the safe-route validator and the tests depend on exact values; decide per quantity in 1B-51 and test it.

### Generation (`generator.ts`, 806 lines)

- [ ] RNG: Mulberry32 with u32 wrapping (rng.ts:1-34). `worldRng` is seeded with the seed, `runRng` with `seed ^ 0x9e3779b9` (create.ts:574-575).
- [ ] Seeds:
  - [ ] normal runs: random (the port's `--seed` or the clock, outside the simulation);
  - [ ] practice: 7;
  - [ ] daily: `fnv1a("infinite-bounce:" + YYYY-MM-DD UTC)` (save.ts:190-196).
- [ ] Hand-authored chunk modules from per-biome pools (generator.ts:7-18), placed on a safe route. `validateChunk` falls back to `straight`. Chunks are built 2 400 px ahead and culled 900 px behind (generator.ts:817-830).
- [ ] Difficulty: `min(1, m/4600) × 0.72` plus a sine wave of 0.38, × the pace. Every 6th chunk is eased (× 0.34). Difficulty is capped at 0.4 while only Meadow is unlocked (generator.ts:643-653).
- [ ] 10 biomes (world.ts:16-29). Every 820 m segment brings a biome change or a 3-way fork (generator.ts:685-763).

### Input (`input.ts`)

- [ ] Keys:
  - [ ] steer: A/D and the left/right arrows;
  - [ ] W/Up: a dash pops upward;
  - [ ] brake: S/Down or L;
  - [ ] dash: Space or K, edge-triggered;
  - [ ] gravity: F or Shift;
  - [ ] pause: Esc or P;
  - [ ] cards: 1 to 3;
  - [ ] debug: F3 chunk labels, F8 autopilot.
- [ ] Pointer:
  - [ ] "drag" mode steers by (x - origin) / 88, clamped to ±1, like a floating stick;
  - [ ] "zones" mode: the left 42% of the screen steers left, the right part steers right.
- [ ] Touch: a hold-Brake and a tap-Dash button, shown in play when touch is on, or on auto with a coarse pointer.
- [ ] Gamepad 0:
  - [ ] axis 0 steers (deadzone 0.18);
  - [ ] buttons: 1 and 6 brake, 0 and 7 dash, 2 gravity.
- [ ] Haptics (`navigator.vibrate`): no framework equivalent yet (gap).

### Screens and HUD (DOM today: `shell.ts` 726 lines + 870 lines of CSS; drawn in game in the port)

- [ ] Title: the attract run plays behind it, with Play, Today's course and Practice.
- [ ] In-run screens: pause (Resume, Restart, Settings, End run), choice cards (upgrades, biome forks), results with count-up.
- [ ] Meta screens: Workshop, Progress (challenges), Paths (map), Settings. Esc goes back.
- [ ] HUD:
  - [ ] biome pill, distance, "m to best" bar;
  - [ ] rolling score with pop;
  - [ ] flow ring with chain, "hot" from chain 8;
  - [ ] speed number with a 12-segment meter;
  - [ ] dash pips, shield pips, practice tag;
  - [ ] banners (lesson, biome, flow, death).
- [ ] Settings:
  - [ ] audio: music, sfx;
  - [ ] effects: shake, flash, reduced motion, colorblind;
  - [ ] display: UI scale, ghost;
  - [ ] other: haptics, telemetry;
  - [ ] input: touch (auto/on/off), pointer mode.

### Meta progression (`save.ts`, `progress.ts`, `progression.ts`, `catalog.ts`)

- [ ] Echo currency: cores, modules (Mk II/III tuning), trails, slots, gravity pulse (save.ts:436-478).
- [ ] XP and pilot rank with milestone rewards (progression.ts:26-36).
- [ ] Challenges: tiered challenges, 3 daily contracts with a streak (`fnv1a("contracts:" + day)`), core mastery.
- [ ] Unlocks:
  - [ ] 5 paces with unlock gates;
  - [ ] 4 mutators (from 2 500 m or 12 runs);
  - [ ] biomes unlocked by achievements.
- [ ] Records: lore fragments, the personal-best ghost (up to 2 000 samples), the daily best, the last 8 runs.
- [ ] Save data: JSON `Meta` version 2 with v1 migration, key `infinite-bounce-v1` (save.ts:26-107, 198-246). The framework has no persistent storage yet (gap).

### Rendering (`draw.ts` 2 019 lines, `view.ts` 265; Canvas 2D)

- [ ] Background:
  - [ ] parallax layers per biome (fbm ridges, city, factory, clouds, caves, islands) with decorations;
  - [ ] celestials (sun, synth sun, planet, eclipse, shafts);
  - [ ] 10 weather types.
- [ ] Biome crossfade over 1.6 s (an offscreen canvas in the original).
- [ ] Platforms, hazards, zones and enemies in each biome's look. The original uses gradients, dashed lines, ellipses and Béziers, and clips to shapes.
- [ ] Ball: squash, jelly wobble, spin band, contact shadow, 26-point trail ribbon, dash afterimages, ghost path.
- [ ] Particles: a 640-particle pool (dot, spark, shard, puff, star), plus rings and floating text with an outline.
- [ ] Glow and light effects, additive in the original: glow sprites, sparks, trail, lasers, flow aura, celestials.
- [ ] Screen effects: speed lines, vignette, death tint, white flash, fall warning.
- [ ] Camera: look-ahead, zoom 1.12 to 1.48 plus punch-in, trauma² shake, tilt (Game.ts:392-425).
- [ ] Options: reduced motion and colorblind palettes.

### Audio (`audio.ts`, WebAudio synthesis)

- [ ] Sounds:
  - [ ] bounce (with a rising scale note per chain on perfects);
  - [ ] chord, wall, dash (saw 220 → 880), near miss, pickup, death (saw 240 → 50), UI blip.
- [ ] Music: a 96 BPM step sequencer in eighths, with root and scale per biome, and layers (bass, kick, hat, square arp) by intensity.
- [ ] Buses: music and sfx gains under a master with a compressor.

### Tests to carry over (as golden replays and unit tests)

- [ ] The same seed builds the same world.
- [ ] Safe routes pass `validateChunk` without fallbacks: 5 paces × 5 seeds, 8 s of autopilot.
- [ ] An idle ball survives 4 s of the tutorial opening.
- [ ] A dash changes vx on the same step.
- [ ] Autopilot runs are deterministic, survive 35 s on 4 seeds and travel more than 180 m.
- [ ] Progress (progress.test.ts):
  - [ ] rank from XP; rank rewards paid once;
  - [ ] pace XP multiplier;
  - [ ] challenge tiers; run best versus cumulative progress;
  - [ ] contracts dealt per day, paid once, with streaks and month edges;
  - [ ] `commitRun` payouts;
  - [ ] v1 migration;
  - [ ] tuning gates.
- [ ] Cross-target: every golden replay verifies on wasm (1B-46).

## Framework gaps this port exposes

Each needs a decision before or during 1B-51. They will be logged in `docs/friction.md` as they come up.

1. **Persistent save storage.** A file next to the exe natively, localStorage on the web.
   - The whole meta layer depends on it.
   - Until then the port keeps progress in memory only.
2. **Additive blending.** About 6 visual systems use `'lighter'`; draw2d has one premultiplied "over" blend.
   - Option: a second blend preset in the sort key's reserved pipeline field.
3. **Clipping.** Platforms, zones, hazards and the ball's band clip to shapes.
   - Options: scissor rectangles or stencil, or redraw without clipping.
4. **Gradients and glows.** Prebaked glow and gradient sprites can cover much of this (`bmf_tex_gen_gradient` with `BMF_TEX_GRADIENT_RADIAL`).
   - The biome crossfade needs either render-to-texture or a layer alpha fade. (2026-12-06, B-01: render-to-texture, `bmf_draw_target`.)
5. **Music.** A reactive sequencer built from baked one-shots timed in presentation code.
   - Exponential ramps, band-passed noise, saw sweeps and a compressor have to be baked or added to the mixer. (2026-12-06, B-05: exponential envelope curves and a band-pass in `bmf_sfx_desc`, `bmf_sfx_play_delayed`.)
6. **In-game UI.** Seven DOM sheets, with selects, sliders, checkboxes, scrolling lists and animations, become in-game screens drawn with the stroke font.
7. **Wall-clock date.** The daily seed and contracts need the UTC date as input, from outside the simulation.
8. **Doubles.** The original's math is f64. The framework's deterministic math is f32 (`bmf_sinf` and the others), so the port needs its own f64 rules or exact-match tests per quantity.
9. **Haptics:** no API.

## Port measurements (1B-51)

Measured 2026-12-01 with the same harness, machine and Chrome. The page is the web release build `out/infinitebounce/wasm-release/` (WebGPU), run with `node docs/port/baseline.mjs out/infinitebounce/wasm-release 30 '[{"wait":500},{"key":"Space"},{"wait":300},{"key":"F8"}]' 3`. It plays a run with the autopilot on (F8), against the original's `?demo` autopilot run. Both rows below are from the same session: 3 runs of 30 s each.

| Metric | Original (TS, Canvas 2D) | Port (C, wasm + WebGPU) |
|---|---|---|
| Download | 185.7 kB raw, 61.6 kB gzip, plus Google Fonts | 435.1 kB raw (game.wasm 401.4 kB, bmf_web.js 32.9 kB, index.html 0.8 kB), 146.4 kB gzip; no fonts |
| First game frame after navigation | 1.38 to 1.41 s (fonts) | 1.20 to 1.21 s (WebGPU device, wasm compile, textures and sounds made in init) |
| CPU work per frame (rAF callback) | p50 0.5 to 0.7 ms, p99 1.2 to 1.9 ms, max 4 to 30 ms | p50 0.3 ms, p99 1.0 to 1.2 ms, max 3.3 to 3.7 ms |
| Main-thread busy per frame | 1.2 to 1.7 ms | 0.67 to 0.71 ms |
| Memory | JS heap 3.1 to 4.2 MB | JS heap 1.2 to 1.6 MB plus wasm linear memory 21.6 MB (198.5 MB before the D-39 amendment, see below) |

**Native** (win64 release, i9-14900K): `game.exe` is 496.6 kB with no other files.
- Release-agent profile of a 35 s autopilot replay at 1280x720 with the null GPU backend:
  - tick p50 0.6 us, p99 1.9 us;
  - draw p50 59 us, p99 85 us;
  - draw2d_flush p50 20.5 us, p99 32 us.
- That is about 2 260 instances in 15 draw calls per frame.

**Findings:**
- The port does less CPU work per frame than the original: p50 about 2x lower, p99 slightly lower. It has no long spikes (max 3.7 ms against up to 30 ms).
- It reaches its first frame sooner and needs no web fonts.
- The download is 2.4x larger (gzip). The engine ships in the wasm: renderer, synth, stroke font, physics code and so on.
- **Memory on the web was 198.5 MB of wasm linear memory, now 21.6 MB** (fixed 2026-12-01).
  - **Cause:** wasm memory has no holes, so every reservation below the highest commit was real memory. The defaults were 64 + 64 + 32 + 16 + 16 MiB, the generated-texture arena came after them, and every frame commits in the frame arena.
  - **Fix:**
    - The default budgets are now 8 / 16 / 12 / 4 + 4 MiB on every target (D-39, amended), which alone gave 46.6 MB.
    - The port declares what it uses (permanent 1, level 4, frame 8, scratch 1 MiB).
    - Shots use their own arena instead of the game's.
  - **What is left:** most of it is draw2d's fixed 3.7 MB per frame and the generated-texture pages.

## Port status (2026-12-01)

Done, with golden replays and shots in `games/infinitebounce/tests/` (all 23 replays verify on wasm with the native hashes):
- Simulation: everything in the checklist.
- Generation: everything.
- Input: everything, haptics included (`bmf_vibrate`).
- Screens and HUD: everything.
- Meta progression: everything except telemetry (local-only analytics in the original), including the personal-best ghost (2 000 samples kept in the save).
- Audio: everything, with no compressor (exponential ramps, band-passed noise and the few-ms note offsets since B-05, 2026-12-06).
- Rendering: everything, with clipping approximated (render-to-texture since B-01, 2026-12-06: the biome crossfade through `bmf_draw_target`).

Not done: telemetry (local-only analytics, by choice).

Deviations are listed in docs/progress.md (1B-51 stages A to F), and framework friction is in docs/friction.md.
