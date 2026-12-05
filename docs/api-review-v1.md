# API review for v1 (task 2-60, 2026-12-02)

The review of every public name, type and contract in `src/bmf.h` before `BMF_API_VERSION 1`
(SPEC §16, §18 Phase 2 exit). Inputs: bmf.h; API.md and its module files; docs/friction.md (1A-45,
the InfiniteBounce port 1B-51, Marblewright 2-10, Voltswarm 2-11, Emberdeck 2-12, 2-06);
docs/retrospective-phase1.md §1; docs/decisions.md. Usage was counted over the four games
(games/infinitebounce, marblewright, voltswarm, emberdeck), the underscore test games, games/hello,
the bench scenes, the engine and the tests (a script over every `bmf_*`/`BMF_*` name in bmf.h).

The owner delegated the API decisions of this review (2026-12-02); each is logged in
docs/decisions.md. What a v0 game must change is in docs/migration-v0-to-v1.md.

## 1. Rules for v1 and after

### Compatibility policy (SPEC §16, AGENTS.md R7)
- The API is what API.md and its module files show. Declarations in bmf.h marked "Engine side"
  are not API: they exist for the engine (the base layer is shared) and may change at any time.
- **Breaking change** (a removed or renamed name, a changed signature, meaning or struct layout,
  except the additive cases below): needs an owner decision (docs/decisions.md), a
  `BMF_API_VERSION` bump and a migration note `docs/migration-v<N>-to-v<N+1>.md`, in the same change.
- **Additive change** (no bump): a new function, type, constant or enum value (enum values are
  added before the `_COUNT` entry, so a `_COUNT` may grow); a new field appended to the end of a
  `*_desc` struct whose zero value keeps the previous behavior.
- The runtime refuses a game built against another version (`bmf_game_desc.api_version`, checked
  at startup), as before. Games are built from source with the engine, so there is no minor version.

### Struct initialization (the positional-initializer problem)
Games compile with `-Wextra` (`-Wmissing-field-initializers`), so adding a field to a struct breaks
every positional initializer of it (2-06 hit this with `bmf_phys_shape_desc` and
`bmf_tex_gradient_desc`). Rules for v1:
- **Extensible structs** are exactly the public structs named `*_desc` (`bmf_game_desc`,
  `bmf_memory_desc`, `bmf_phys_world_desc`, `bmf_phys_body_desc`, `bmf_phys_shape_desc`,
  `bmf_phys_joint_desc`, `bmf_tex_noise_desc`, `bmf_tex_gradient_desc`, `bmf_tex_shape_desc`,
  `bmf_sfx_desc`). Fields may be appended; zero keeps the earlier behavior. Games fill them with a
  `bmf_*_desc_default()` (where one exists) plus assignments, a preset (`bmf_sfx_preset`), or
  designated initializers (`{ .kind = ..., .radius = 4 }`, `{ 0 }`); never positionally.
  Designated initializers that leave fields out compile without warnings (clang 23).
- The `api` host check enforces it: a positional initializer of a `bmf_*_desc` (or of
  `bmf_game_desc.memory`) in any game or bench scene fails with `positional_desc_initializer`
  (file, line, type). Two game sites were converted (Marblewright's cloud noise, Voltswarm's glow
  gradient; same values, so the same pixels).
- **Closed structs** are everything else: value types (`bmf_v2`, `bmf_rect`, `bmf_camera`,
  `bmf_color`, `bmf_phys_filter`, `bmf_phys_transform`, ...), the per-tick records (`bmf_input`,
  `bmf_pointer`), results (`bmf_phys_query_hit`, `bmf_phys_event`, `bmf_touch_button_state`) and the
  table rows (`bmf_field`, `bmf_action`). Their layout is frozen in v1 and positional initializers
  are fine (table rows are written positionally in every game). Changing one is a breaking change.
- `bmf_pointer.reserved` stays reserved (games never name it), so a later pointer flag (a hover or
  moved bit, §3) can use that byte without a layout change.
- The header's own constructors use designated initializers (`bmf_phys_world_desc_default`,
  `bmf_phys_body_desc_default`), so an appended field needs no change there either.

### Naming rules (as practiced; SPEC §16 text updated)
- `bmf_<module>_<verb>[_<noun>]` for module families (`bmf_draw_circle`, `bmf_phys_body_create`);
  getters are the bare noun (`bmf_phys_body_position`), setters `_set_<noun>`, predicates an
  adjective without `is_` (`bmf_phys_body_valid`, `bmf_phys_body_awake`).
- Single platform services and the C-math mirrors take no module word: `bmf_log`, `bmf_hash`,
  `bmf_panic`, `bmf_vibrate`, `bmf_request_fullscreen`, `bmf_utc_day`, `bmf_sinf`.
- `_of` where the bare name is a type (`bmf_phys_body_type_of`, `bmf_pool_handle_of`).
- `_ex`: one function only, `bmf_sfx_play_ex`, the full form of `bmf_sfx_play`; no new `_ex`
  names (a new form is named for what it adds, as `bmf_draw_text_box` is).
- Enum values carry their type's words: `BMF_PHYS_BODY_DYNAMIC` (was `BMF_PHYS_DYNAMIC`),
  `BMF_FIELD_I32` (was `BMF_T_I32`). No abbreviations: `BMF_PAD_LEFT_STICK` (was `BMF_PAD_LSTICK`).

## 2. Per area

Legend: **kept**, **renamed**, **removed** (from the API: now engine side), **added**, **changed**
(contract text), **deferred** (post-v1, §4).

### Types, platform macros, asserts
- Kept: the integer and float typedefs, `bmf_err` (closed enum), `BMF_STATIC_ASSERT`, the target
  macros, `BMF_ASSERT`, `bmf_panic`.
- Changed: the conventions at the top of bmf.h state the v1 compatibility rules (extensible
  `*_desc` structs, engine-side declarations are not API); `bmf_panic` and `bmf_assert_fail` say O(1).

### Memory
- Kept: arenas, scratch arenas, pools, `bmf_memory_desc` (extensible: zero = default).
- Changed: the scratch limit said "main thread only until the job system (1B-12) gives workers
  their own pair"; the job system exists and workers have no scratch (src/job/README.md): now
  "main thread only". `bmf_arena_push` and `bmf_arena_reset` state their cost.

### Deterministic math
- Kept: scalars, vectors (v2, v3, v4), rotations, 3x2 transforms, rectangles, colors, the fast tier.
  Many v3/v4/m3x2 helpers have no game user, but they are closed, tested, cost no runtime and
  Phase 4 (3D) needs them; removing and re-adding them would only churn.
- Changed: the section says every function is O(1) (it said "allowed in tick" only).

### SIMD
- Kept, **moved** to its own module file `API-simd.md`: no game uses it (only the engine's tests);
  it is optional like physics. API.md lists it in its contents.

### Hashing, random numbers, sorting
- Kept: `bmf_hash`, the streaming `bmf_hasher_*`, the RNG, `bmf_sort_u32`, `bmf_sort_u64`.
- Removed (engine side): `bmf_crc32`, `bmf_adler32` (PNG and zlib internals; games hash with
  `bmf_hash`, one way per task) and `bmf_insertion_sort_u32/_u64` (the radix sorts already use
  insertion sort below 33 keys; the test reference stays engine side). No game used any of them.

### Strings and formatting
- Kept: `bmf_str` and its functions, UTF-8, `bmf_fmt_buf`/`_va`/`_arena`, parsing.
- Removed (engine side): `bmf_f32_to_text` (a second way to print a float: `bmf_fmt_buf("%f")` is
  the same text). No game used it.
- Changed: the parse functions state O(n).

### Keys and input
- Renamed: `BMF_PAD_LSTICK`, `BMF_PAD_RSTICK` -> `BMF_PAD_LEFT_STICK`, `BMF_PAD_RIGHT_STICK` (the
  other pad names were already spelled out: `BMF_PAD_LEFT_SHOULDER`).
- Changed: the keys introduction named `BMF_EVENT_TEXT`, an engine-internal event; it now names
  `bmf_input.text`. The pointer slot rules say what slot 0 holds after the mouse leaves the window
  (id 1 and its last position: there is no leave event) and give the hover pattern (§3).
- Kept: actions, bindings, `bmf_input` (closed, 224 bytes, replays compare its bytes), the touch
  helpers and ownership, `bmf_request_fullscreen`, `bmf_vibrate`, rebinding.

### Drawing and text
- Kept: cameras, shapes, blend, clear color, clip, the stroke font, font text, the `_box` forms.
- Added (documentation): the virtual-canvas pattern next to the cameras (one fit function for tick
  and draw, a SCREEN camera with `pixels_per_unit` = scale and `position` = -offset / scale; 2-12).
- Changed: subsection titles lost their spec and task references, which leaked into API.md.

### Profiling and logging
- Kept: zones, `bmf_log`, the levels. The engine sub-zones stay engine side.
- Changed: the section title's "(SPEC §11.3, §11.5)" leaked into API.md (the reference filter does
  not drop a second "§"); removed from the title.

### Physics 2D (API-physics.md)
- Renamed: `BMF_PHYS_STATIC/KINEMATIC/DYNAMIC` -> `BMF_PHYS_BODY_STATIC/KINEMATIC/DYNAMIC` (the
  other physics enums already name their type: `BMF_PHYS_SHAPE_CIRCLE`, `BMF_PHYS_JOINT_WELD`);
  `bmf_phys_body_is_awake` -> `bmf_phys_body_awake` (the only `is_` predicate; pairs with
  `bmf_phys_body_set_awake` and the protocol path `phys.body[i].awake`).
- Changed: the phase rule (init and tick; the const-world functions also in draw and present) moved
  from the world-storage subsection to the section introduction, so it covers every subsection;
  the transform, geometry and shape getters state O(1).
- Kept: everything else, including `bmf_phys_geometry_polygon` taking a 150-byte polygon by value
  (an inline builder fed by a `bmf_phys_polygon_make*` temporary; the copy is elided), and
  `bmf_phys_body_type_of` (`bmf_phys_body_type` is the enum).
- Deferred: shape overlap by geometry is the zero-translation cast (documented); nothing new.

### The game model
- Renamed: `BMF_T_*` -> `BMF_FIELD_*` (`BMF_T_COUNT` -> `BMF_FIELD_TYPE_COUNT`, `BMF_T_STRIDE` ->
  `BMF_FIELD_STRIDE`): the type is `bmf_field_type`, the old prefix was the API's only abbreviation.
  Values are unchanged, so every `state_layout_hash` and replay stays valid.
- Kept: the stride encoding `type + BMF_FIELD_STRIDE * sizeof(element)` (deferred to this review by
  2-05). A `stride` member in `bmf_field` would break every positional field table in every game
  (the rows are closed, see §1); the encoding needs no layout change and is checked at startup.
- Kept: `bmf_ctx`, `bmf_game_desc` (extensible: the presentation block was appended in 2-01),
  saves, `bmf_utc_day`, the simulation-to-presentation event pattern, `bmf_sfx_play`, `bmf_sfx_play_ex`
  (21 call sites in the four games), bus volumes, sprites.
- Changed: `bmf_sfx_play` no longer says "assets arrive in M8; until then sounds are counted".

### Procedural sounds (API-audio.md), generated textures (API-texgen.md)
- Kept: all names. `bmf_sfx_desc` and the texgen descs are extensible (zero = off or the default).
- Changed: the texgen phase rule (init only for the image operations and `bmf_tex_gen_atlas_add`)
  moved to the section introduction; `bmf_tex_gen_atlas_add` named `BMF_TEX_GEN_MAX_PAGES`, which
  is not public: now "every atlas page is full".

## 3. Items deferred to this review

| Item | Source | Decision |
|---|---|---|
| UI helpers (widget layout and hit tests shared by tick and draw, focus by id, spatial navigation with hold-to-repeat, scroll views, sliders, modal focus) | 2-12 (about 700 lines of Emberdeck) | Not in v1: one game, and the shape of a good helper set is not known from one. games/emberdeck is named in AGENTS.md as the reference for menu UI (layout shared by tick and draw, focus, navigation, scrolling, word wrap). Post-v1: an optional module (`API-ui.md`) once a second menu-heavy game confirms the parts. |
| Pointer moved / hover information | 2-12 | Not in v1: the pattern (keep the last `pointer.screen` in the state, compare) is one line and replays like any state. Documented in the pointer rules, with what slot 0 holds after the mouse leaves. `bmf_pointer.reserved` is kept free for a later flag. |
| Virtual-resolution (letterboxed canvas) pattern | 2-12 | Documented next to the cameras (bmf.h); no API. |
| Reflection stride encoding | 2-05 | Kept (§2, the game model). |
| API.md token budget | SPEC §17, 1B-52 | Target kept at 40 000; SIMD moved to `API-simd.md`. See §5 for the numbers. |
| Positional struct initializers | 2-06 | The v1 rule and its check (§1). |
| Golden drift visibility | 2-06 friction | Done (tooling): a passing golden shot that is not exact reports `max_channel_diff` and `pixels_over_tolerance` on its line, and the golden summary counts them (`inexact`). |

## 4. Post-v1 backlog (additive; each only when a game needs it)

From docs/retrospective-phase1.md §1 (not done in Phase 2) and the Phase 2 friction logs. Listed in
PLAN §7 (Phase 3 outline). None of these needs a breaking change.
1. Render-to-texture: a render target usable as a sprite (crossfades, cached backgrounds; 1B-51).
2. Relative mouse motion in `bmf_input` and pointer lock (needs new fields in a closed struct: a
   version bump, or a second per-tick record; decide with the first game that needs it).
3. Gamepad rumble behind `bmf_vibrate` natively.
4. Texgen multi-stop gradients; draw2d ellipse and arc strokes.
5. Audio: envelope curves (exponential stages) and a band-pass filter as new `bmf_sfx_desc` fields;
   a per-play delay (a new play form).
6. UI helpers (§3), as an optional module.
7. A pointer hover/moved flag in `bmf_pointer.reserved` (§3).
8. A per-action "no normalization" option for AXIS2 actions (1B-51; documented in AGENTS.md today).
9. Large worlds: document origin rebasing (f32 precision far from the origin; 1B-51).

## 5. Numbers

- Public functions (API.md's count, engine-side groups no longer counted): 360 counted before
  (including 6 engine-side ones), 349 after (5 more moved to the engine side).
- API.md: 38 738 -> 37 077 tokens (target 40 000); module files: API-physics.md 12 797,
  API-texgen.md 3 609, API-audio.md 2 478, API-simd.md (new) 2 084 (targets 20 000 each).
- Renamed occurrences: 862 across the engine, tests, games, AGENTS.md and SPEC.md (history files
  such as docs/progress.md keep the old names).
- Every golden replay hash and image is unchanged by the renames and the two initializer
  conversions: `build test` 314/314 goldens and 77/77 wasm replays without a re-record.
- The new drift report found 16 Voltswarm shots that pass inexactly (largest channel difference 1
  to 7; `peak.60hz.peak` has 24 pixels over the tolerance, within the 0.1 % limit): drift from an
  earlier change (most likely 2-06's glow falloff, whose goldens "passed without a re-record"),
  not from this review (Voltswarm's game code compiles to the same values). Left as they are (R5);
  re-recording them is a separate, explicit decision.
