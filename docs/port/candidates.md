# Port candidates (task 1B-50, owner decision O-4)

**Decision (2026-12-01):** the owner chose InfiniteBounce (7 840 LOC, not one of the two proposed below). Its checklist and baseline are in `infinitebounce.md`.

Measured 2026-12-01. LOC means non-blank lines of `.ts`, `.tsx`, `.js` and `.mjs` under each game. The count leaves out `node_modules`, `dist`, `build`, `out`, `coverage`, config files, `.d.ts` files and tests.

## Bounce family by size

| Game | LOC | Files |
|---|---|---|
| Bounceback | 4 486 | 11 |
| FluidBall | 4 802 | 26 |
| MagnetBall | 5 880 | 22 |
| AlchemyBall | 6 368 | 36 |
| Gravityball | 6 889 | 17 |
| GhostBounce | 7 804 | 33 |
| InfiniteBounce | 7 840 | 23 |
| BounceLogic | 8 270 | 20 |
| PlanetBounce | 8 337 | 40 |
| BounceArchitect | 8 471 | 29 |
| BounceArena | 9 247 | 22 |
| Ballborn | 11 910 | 30 |
| BounceBound | 25 596 | 73 |
| BounceDefense | 26 226 | 73 |
| bBall | 64 470 | 262 |

The two smallest are **Bounceback** and **FluidBall**. What they have in common:

- **No runtime dependencies.** Vite, TypeScript and the test runners are dev dependencies only.
- **No asset files.** All art is drawn with Canvas 2D and all sound is synthesized with WebAudio.
- **Deterministic simulation.** Each runs a fixed-step ball controller of its own, not a rigid-body engine.

## Bounceback

**Gameplay.** A puzzle game in 16 single-screen chambers (1280x720). The ball bounces by itself and the player steers it left and right. "Echo" turns the current run into a ghost that replays the path, and ghosts hold pressure plates that open doors. A run reaches the goal aperture or dies on a hazard. Each chamber has an echo time limit and three medals: clear, lean (ghost count) and swift (time).

**Parity checklist:**
- **Simulation** (port `sim.ts` directly, about 450 lines: these are custom rules, not the physics2d engine):
  - one circle against axis-aligned boxes, axes resolved separately, 2 substeps at 60 Hz;
  - surfaces: stone, ice, spring with cooldown, bumper, door, one-way grates;
  - moving platforms gated by plates;
  - solid ghosts in some levels;
  - plate modes: hold, latch, pulse, delay, with any / ghost / present filters;
  - door logic: or, and, and-latch;
  - ghost recordings of positions.
- **Input:**
  - keys: steer, drop, echo, retry, restart, erase echoes, speed, hints, pause;
  - touch: left or right half of the screen steers, plus an on-screen Drop button;
  - pause on focus loss;
  - a sensitivity setting.
- **Content:** 16 level tables in 9 chapters, unlocked in order, with 5 progressive hints per level.
- **Save:** medals, best time and best ghost count per level, seen flags and settings (localStorage).
- **UI** (DOM today, about 600 lines of templates plus 576 of CSS), to be redrawn in game:
  - screens: title, facility map, settings, confirm, chapter intro, pause, results;
  - HUD: echo clock, ghost timeline, hint panel, toasts.
- **Rendering:**
  - glow sprites with additive blending, light shafts, gradients;
  - particles and energy-ribbon trails, squash and stretch, screen shake, iris transition;
  - 9 chapter palettes;
  - high-contrast and reduced-motion modes.
- **Audio:**
  - synthesized one-shots: bounce, plate, door, spring, echo, die, win, medal, UI;
  - a drone chord, one voice per ghost, with an LFO swell and ducking on pause.
- **Tests:**
  - `npm test` solves all 16 chambers with scripted policies through the pure simulation. These become golden replays one to one.
  - Playwright covers flows, layouts and rendering of every chamber.

## FluidBall

**Gameplay.** A side-scrolling physics platformer. The ball takes on one of 8 materials by touching material zones: normal, water, oil, ice, lava, zero-G, mud, wind. Each material changes gravity, grip, bounce, swimming and gliding. There are 8 teaching levels with checkpoints, fragments and a goal. The game also has a Material Lab sandbox and a Compare mode that runs all 8 materials side by side.

**Parity checklist:**
- **Simulation** (port `ball.ts`, `world.ts` and the data files; a custom controller):
  - one circle against static segments, 1 to 12 adaptive substeps at 120 Hz;
  - jump feel: coyote time, jump buffer, variable jump;
  - adhesion and wall climb, aimed air impulses, glide, gravity-relative "up";
  - 8 materials of about 20 parameters each;
  - surfaces: ice, mud, metal, bouncer, spikes, breakable crates, frost;
  - zones with force fields (wind, current, thermal, gravity well, gust, turbulence), buoyant fluids and hazards;
  - material interactions: steam, ignite, melt, freeze.
- **Input:**
  - keyboard;
  - touch: a floating analog stick on one half of the screen and jump on the other, with a left-handed option.
- **Content:** 8 large scrolling levels, the lab course and 4 compare scenarios.
- **Save:** versioned save with a backup copy: per-level results, discovered materials and settings.
- **UI** (DOM today, about 370 lines plus 624 of CSS):
  - screens: menu, level select, pause, settings, compare, completion card;
  - HUD and toasts.
- **Rendering:**
  - parallax scenery and strata;
  - fluid volumes with ripples, clipped to their zone;
  - a glass-orb ball with glow and a ribbon trail;
  - trajectory preview;
  - a camera with look-ahead, zoom and shake.
- **Audio:** a continuous filtered-noise bed that follows speed and material, plus per-material one-shots.
- **Tests (Vitest):**
  - physics feel;
  - material identities and interactions;
  - a scripted completion of every level;
  - save round trip.

## Gaps in the framework (both games)

- **Persistent save data:** the framework has no storage API yet (localStorage on the web, a file natively).
- **Additive blending, gradients and glows:**
  - draw2d has one premultiplied "over" blend;
  - glows can be prebaked with `bmf_tex_gen_gradient`, but additive light needs a blend preset.
- **Sustained, modulated sound:**
  - the synth bakes one-shots;
  - drones and noise beds need looping voices with gain and filter changes at run time.
- **In-game UI** to replace the DOM screens, drawn with the stroke font: menus, sliders, toasts.
- **Clipping** (FluidBall's fluid volumes) and a floating analog touch stick. 1B-44's `bmf_touch_stick` is fixed-center; a floating stick is a small game-side extension.

## Recommendation

**Bounceback.** It is the smallest game, and its simulation is the smaller of the two (about 450 lines against about 1 100). Its 16 scripted chamber solutions map directly onto golden replays, so parity can be checked automatically. It runs at 60 Hz with fixed substeps.

FluidBall needs more simulation work and more framework features: clipping, a continuous noise bed, an analog stick and 120 Hz.

The baseline measurements (load time, bundle size, frame-time p99 in Chrome, memory) and the full checklist go into `docs/port/<game>.md` once the owner picks the game (O-4).
