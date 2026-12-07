# src/ui

The UI helpers (task B-21b): the optional module of menu screens, public in bmf.h's section "UI helpers" (generated into `API-ui.md`; API.md lists it in its contents). **Done: B-21b** (`ui.c`). Built from the parts games/emberdeck and games/gyrewatch shared, and nothing else: the letterbox canvas, a widget list rebuilt from the state, focus by (id, arg), spatial navigation with per-column wrap and the left/right rule, hold-to-repeat, pointer hover/tap/drag, the one scroll list per layout, slider and option values, focus-cursor and scroll animation, a fitted text size. Both games use it on every screen.

## Invariants (to keep)
- Pure functions: no engine state, no allocation, no callbacks (SPEC §16). The game's `bmf_ui_state` (in its state block, 76 bytes, plain integers, zero = start) and a `bmf_ui_layout` over the caller's widget array (a local, never stored) are all the data. Every function reached from tick is deterministic (D-37): integer state, f32 math with `bmf_f32_to_i32` for each float-to-int step, no `bmf_fast_*`; the whole file is linted as simulation code (`lint.src/ui/ui.c`).
- The formulas are Emberdeck's from before the module, so its replays verify unchanged (its field table names `ui.focus_id` etc. at the old offsets: same layout hash). `bmf_ui_state` has a fixed layout (bmf.h): a later field needs a second struct, as `bmf_input` got `bmf_input_aux`.
- Functions report what happened (`bmf_ui_nav`, `bmf_ui_pointer_event`); the game acts (activates, steps a value, plays a sound) and builds its layout again after a change.
- Navigation: nearest enabled widget by along + 2 x across (centers, more than 1 unit along); wrap (layout flag) only up/down and only inside the focused widget's column; left/right on an ADJUST widget step it, except a fresh press (nav_hold_ticks 0) at AT_MIN/AT_MAX with a widget of another column that way, which moves there (no trapped arrows). Nothing while a pointer press is active. A move onto a list row scrolls it into view.
- Hold-to-repeat in whole ticks of the game's rate: delay `f32_to_i32(0.30 x rate)`, period `max(1, f32_to_i32(0.09 x rate))`: 18/5 ticks at 60 Hz, 36/10 at 120 Hz, the same times.
- Pointer: one press at a time (the first contact down, followed by its id); hover-to-focus needs id 1 with MOVED and HOVER; a drag starts past `BMF_UI_DRAG_DISTANCE` (6 canvas units) and never taps; a drag begun in the list view scrolls it, clamped every tick.
- Scroll: content = row_height x rows + 2 x pad; max = ceil(content - view.h); scroll_to(row) shows [row x h, (row + 1) x h + 2 x pad]; a page = rows shown - 1, focus and view move together; a wheel notch = 3 rows.

## Data layout
- `bmf_ui_widget` 32 bytes (rect, id, arg, flags, column); `bmf_ui_layout` points to the caller's array (capacity chosen by the game, `dropped` counts refused adds) plus the list (id, rows, view, row height, pad), `wrap` and the current `column`.
- `bmf_ui_state`: focus (id, arg), the focus saved under an overlay (one level), the list scroll, nav_dir and nav_hold_ticks, the press (active, id, arg, was_focused, in_list, scroll at press, dragging, pointer id, press and drag positions).

## Hot paths
- None: a menu tick builds a layout of tens of widgets two to four times; each call is O(widgets). Emberdeck and Gyrewatch tick p99 stay under 3 us (perf gate).

## Where it lives (measured, docs/decisions.md 2026-12-07)
- Compiled into the runtime (bmf.c includes `ui/ui.c`); LTO drops it from games that do not call it: games/hello's release builds with and without the module are the same size (win64 233 472 bytes, one PE stamp byte differs) and byte-identical on Linux (284 408) and wasm (131 336). Debug runtimes export it to the game DLL like every bmf_* function.

## Tests
- `ui.canvas`, `ui.layout`, `ui.fix_focus`, `ui.overlay_focus`, `ui.navigate` (scoring, per-column wrap, the left/right rule), `ui.nav_repeat` (60 and 120 Hz), `ui.pointer`, `ui.scroll` (clamping, paging, the wheel, drags at 60 and 120 Hz, the thumb), `ui.values`, `ui.present`, `ui.text_fit`; the games' goldens (games/gyrewatch/tests/controls_nav.script drives the left/right rule, wrap and repeat through the game).

## Limits
- One scroll list per layout, rows of one height; one saved focus (overlays one level deep, a second only moves the focus); one pointer press at a time; left = decrease for ADJUST widgets. No text input, no widget drawing (styles are the game's).
