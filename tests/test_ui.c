// Tests for src/ui (task B-21b): the UI helpers' pure logic. Inputs are built by hand (no engine
// state): the canvas, the layout and hit tests, focus repair and restore after overlays, spatial
// navigation with per-column wrap and the left/right rule, hold-to-repeat at 60 and 120 Hz, pointer
// hover, taps and drags, the scroll list (clamping, paging, the wheel, the thumb), values, animation.

enum { UI_TEST_UP = 0, UI_TEST_DOWN = 1, UI_TEST_LEFT = 2, UI_TEST_RIGHT = 3 };   // button bits
static const bmf_ui_nav_actions UI_TEST_NAV = { UI_TEST_UP, UI_TEST_DOWN, UI_TEST_LEFT, UI_TEST_RIGHT, 0 };

static bmf_input ui_test_input(void) {
    bmf_input in;
    bmf_memset(&in, 0, sizeof in);
    in.view_width = 640;
    in.view_height = 360;
    return in;
}

// Holds button `bit` for a tick after `previous` (pressed when it was up before).
static bmf_input ui_test_hold(const bmf_input* previous, i32 bit) {
    bmf_input in = ui_test_input();
    in.down = 1ull << bit;
    in.pressed = in.down & ~previous->down;
    return in;
}

// Slot 0 as the mouse (id 1) or slot 1 as a touch (id 2) at canvas = screen point (x, y).
static void ui_test_pointer(bmf_input* in, b32 mouse, f32 x, f32 y, b32 down, b32 pressed, b32 released, u8 flags) {
    bmf_pointer* p = &in->pointer[mouse ? 0 : 1];
    p->id = mouse ? 1u : 2u;
    p->screen = bmf_v2_make(x, y);
    p->world = p->screen;
    p->down = (u8)(down ? 1 : 0);
    p->pressed = (u8)(pressed ? 1 : 0);
    p->released = (u8)(released ? 1 : 0);
    p->flags = flags;
}

static void test_ui_canvas(bmf_test* t) {
    bmf_v2 size = bmf_v2_make(640.0f, 360.0f);
    bmf_ui_canvas c = bmf_ui_canvas_fit(size, bmf_v2_make(1280.0f, 720.0f));
    bmf_check(t, c.scale == 2.0f && c.offset.x == 0.0f && c.offset.y == 0.0f, __FILE__, __LINE__, "1280 x 720: scale 2, no bars");
    c = bmf_ui_canvas_fit(size, bmf_v2_make(517.0f, 293.0f));
    f32 scale = bmf_fminf(517.0f / 640.0f, 293.0f / 360.0f);
    bmf_check(t, c.scale == scale && c.offset.x == (517.0f - 640.0f * scale) * 0.5f && c.offset.y == (293.0f - 360.0f * scale) * 0.5f && c.offset.y > 1.0f, __FILE__, __LINE__, "517 x 293: bars above and below");
    c = bmf_ui_canvas_fit(size, bmf_v2_make(1000.0f, 360.0f));
    bmf_check(t, c.scale == 1.0f && c.offset.x == 180.0f && c.offset.y == 0.0f, __FILE__, __LINE__, "wide view: bars left and right");
    bmf_v2 p = bmf_ui_canvas_point(c, bmf_v2_make(500.0f, 100.0f));
    bmf_check(t, p.x == 320.0f && p.y == 100.0f, __FILE__, __LINE__, "screen to canvas");
    bmf_camera camera = bmf_ui_canvas_camera(c);
    bmf_v2 back = bmf_camera_world_to_screen(&camera, bmf_v2_make(1000.0f, 360.0f), p);
    bmf_check(t, camera.space == BMF_CAMERA_SCREEN && bmf_fabsf(back.x - 500.0f) < 1e-3f && bmf_fabsf(back.y - 100.0f) < 1e-3f, __FILE__, __LINE__, "the camera draws canvas points where pointers hit them");
    c = bmf_ui_canvas_fit(size, bmf_v2_make(0.0f, 0.0f));
    bmf_check(t, c.scale == 1.0f && c.offset.x == 0.0f && c.offset.y == 0.0f, __FILE__, __LINE__, "no view: scale 1");
}

static void test_ui_layout(bmf_test* t) {
    bmf_ui_widget storage[4];
    bmf_ui_layout L;
    bmf_ui_layout_begin(&L, storage, 4);
    bmf_check(t, L.count == 0 && L.list_id == 0 && L.wrap == 0 && L.column == 0, __FILE__, __LINE__, "begin: empty");
    bmf_check_eq_i64(t, bmf_ui_add(&L, bmf_rect_make(0, 0, 100, 100), 1, 0, 0), 0, __FILE__, __LINE__, "first index");
    L.column = 2;
    bmf_check_eq_i64(t, bmf_ui_add(&L, bmf_rect_make(50, 50, 100, 100), 2, 7, BMF_UI_WIDGET_DISABLED), 1, __FILE__, __LINE__, "second index");
    bmf_check_eq_i64(t, storage[1].column, 2, __FILE__, __LINE__, "the layout's column");
    bmf_ui_set_list(&L, 5, bmf_rect_make(200, 0, 100, 50), 20.0f, 2.0f, 10);
    bmf_ui_add(&L, bmf_rect_make(204, bmf_ui_list_row_top(&L, 3, 30.0f), 80, 16), 5, 3, 0);
    bmf_check(t, storage[2].rect.y == 0.0f + 2.0f + 60.0f - 30.0f, __FILE__, __LINE__, "row top: view.y + pad + height * row - scroll");
    bmf_ui_add(&L, bmf_rect_make(204, 60, 80, 16), 5, 4, 0);   // row 4, below the view
    bmf_check_eq_i64(t, bmf_ui_add(&L, bmf_rect_make(0, 0, 1, 1), 9, 0, 0), -1, __FILE__, __LINE__, "full: refused");
    bmf_check_eq_i64(t, L.dropped, 1, __FILE__, __LINE__, "dropped counted");
    bmf_check_eq_i64(t, bmf_ui_find(&L, 2, 7), 1, __FILE__, __LINE__, "find (id, arg)");
    bmf_check_eq_i64(t, bmf_ui_find(&L, 2, 8), -1, __FILE__, __LINE__, "find: another arg is not it");
    bmf_check_eq_i64(t, bmf_ui_hit(&L, bmf_v2_make(75, 75)), 1, __FILE__, __LINE__, "hit: the later widget is on top (disabled too)");
    bmf_check_eq_i64(t, bmf_ui_hit(&L, bmf_v2_make(10, 10)), 0, __FILE__, __LINE__, "hit: the one below");
    bmf_check_eq_i64(t, bmf_ui_hit(&L, bmf_v2_make(220, 40)), 2, __FILE__, __LINE__, "hit: a row inside the view");
    bmf_check_eq_i64(t, bmf_ui_hit(&L, bmf_v2_make(220, 65)), -1, __FILE__, __LINE__, "hit: a row outside the view is not hit");
    bmf_check_eq_i64(t, bmf_ui_hit(&L, bmf_v2_make(500, 500)), -1, __FILE__, __LINE__, "hit: nothing");
}

static void test_ui_fix_focus(bmf_test* t) {
    bmf_ui_widget storage[8];
    bmf_ui_layout L;
    bmf_ui_layout_begin(&L, storage, 8);
    bmf_ui_state ui;
    bmf_memset(&ui, 0, sizeof ui);
    bmf_check(t, !bmf_ui_fix_focus(&ui, &L) && ui.focus_id == 0, __FILE__, __LINE__, "no widgets: the focus stays");
    bmf_ui_add(&L, bmf_rect_make(0, 0, 10, 10), 1, 0, BMF_UI_WIDGET_DISABLED);
    bmf_ui_add(&L, bmf_rect_make(0, 20, 10, 10), 2, 0, 0);
    bmf_ui_add(&L, bmf_rect_make(0, 40, 10, 10), 3, 1, 0);
    bmf_ui_add(&L, bmf_rect_make(0, 60, 10, 10), 3, 3, 0);
    bmf_ui_add(&L, bmf_rect_make(0, 80, 10, 10), 3, 6, BMF_UI_WIDGET_DISABLED);
    bmf_ui_add(&L, bmf_rect_make(0, 90, 10, 10), 4, 0, BMF_UI_WIDGET_DEFAULT);
    bmf_check(t, bmf_ui_fix_focus(&ui, &L) && ui.focus_id == 4, __FILE__, __LINE__, "none focused: the DEFAULT widget");
    bmf_ui_set_focus(&ui, 3, 3);
    bmf_check(t, !bmf_ui_fix_focus(&ui, &L) && ui.focus_arg == 3, __FILE__, __LINE__, "focused and enabled: kept");
    bmf_ui_set_focus(&ui, 3, 2);
    bmf_check(t, bmf_ui_fix_focus(&ui, &L) && ui.focus_id == 3 && ui.focus_arg == 1, __FILE__, __LINE__, "gone: the nearest arg, the first on a tie");
    bmf_ui_set_focus(&ui, 3, 6);
    bmf_check(t, bmf_ui_fix_focus(&ui, &L) && ui.focus_arg == 3, __FILE__, __LINE__, "disabled: the nearest enabled arg");
    bmf_ui_set_focus(&ui, 1, 0);
    bmf_check(t, bmf_ui_fix_focus(&ui, &L) && ui.focus_id == 4, __FILE__, __LINE__, "disabled, no sibling: the DEFAULT widget");
    storage[5].flags = 0;
    bmf_ui_set_focus(&ui, 9, 0);
    bmf_check(t, bmf_ui_fix_focus(&ui, &L) && ui.focus_id == 2, __FILE__, __LINE__, "no DEFAULT: the first enabled widget");
    for (i32 i = 0; i < L.count; i++) storage[i].flags = BMF_UI_WIDGET_DISABLED;
    bmf_ui_set_focus(&ui, 9, 0);
    bmf_check(t, !bmf_ui_fix_focus(&ui, &L) && ui.focus_id == 9, __FILE__, __LINE__, "everything disabled: the focus stays");
}

static void test_ui_overlay_focus(bmf_test* t) {
    bmf_ui_state ui;
    bmf_memset(&ui, 0, sizeof ui);
    bmf_ui_set_focus(&ui, 30, 4);   // a card on the screen
    ui.press_active = 1;
    ui.dragging = 1;
    bmf_ui_overlay_open(&ui, 40, 0);   // the pause menu
    bmf_check(t, ui.focus_id == 40 && ui.saved_focus_id == 30 && ui.saved_focus_arg == 4, __FILE__, __LINE__, "open: the overlay's focus, the screen's saved");
    bmf_check(t, !ui.press_active && !ui.dragging, __FILE__, __LINE__, "open: the press ended");
    bmf_ui_set_focus(&ui, 43, 0);
    bmf_ui_set_focus(&ui, 51, 0);   // a confirmation over the pause menu: focus only
    bmf_ui_overlay_close(&ui);
    bmf_check(t, ui.focus_id == 30 && ui.focus_arg == 4, __FILE__, __LINE__, "close: the screen's focus is back");
    bmf_ui_overlay_open(&ui, 40, 0);
    bmf_ui_overlay_close(&ui);
    bmf_check(t, ui.focus_id == 30 && ui.focus_arg == 4, __FILE__, __LINE__, "open and close again: the same focus");
}

// Two columns: A (column 1) at x 0 with three rows (centers y 15, 55, 95); B (column 2) at x 200
// with three ADJUST rows (centers y 5, 45, 85).
static void ui_test_columns(bmf_ui_layout* L, bmf_ui_widget* storage) {
    bmf_ui_layout_begin(L, storage, 16);
    L->column = 1;
    for (i32 i = 0; i < 3; i++) bmf_ui_add(L, bmf_rect_make(0, 40.0f * (f32)i, 100, 30), 1, i, 0);
    L->column = 2;
    for (i32 i = 0; i < 3; i++) bmf_ui_add(L, bmf_rect_make(200, -10.0f + 40.0f * (f32)i, 100, 30), 2, i, BMF_UI_WIDGET_ADJUST);
}

static void test_ui_navigate(bmf_test* t) {
    bmf_ui_widget storage[16];
    bmf_ui_layout L;
    bmf_ui_state ui;
    bmf_memset(&ui, 0, sizeof ui);
    ui_test_columns(&L, storage);

    // Scoring: along + 2 x across.
    bmf_ui_set_focus(&ui, 1, 0);
    bmf_ui_nav nav = bmf_ui_navigate(&ui, &L, BMF_UI_DIRECTION_DOWN);
    bmf_check(t, nav.kind == BMF_UI_NAV_MOVED && ui.focus_id == 1 && ui.focus_arg == 1 && nav.index == 1, __FILE__, __LINE__, "down: the row below, not the nearer column across");
    nav = bmf_ui_navigate(&ui, &L, BMF_UI_DIRECTION_RIGHT);
    bmf_check(t, nav.kind == BMF_UI_NAV_MOVED && ui.focus_id == 2 && ui.focus_arg == 1, __FILE__, __LINE__, "right: the slider at the same height");
    bmf_ui_set_focus(&ui, 1, 2);
    nav = bmf_ui_navigate(&ui, &L, BMF_UI_DIRECTION_DOWN);
    bmf_check(t, nav.kind == BMF_UI_NAV_NONE && ui.focus_arg == 2, __FILE__, __LINE__, "down from the bottom without wrap: nothing");

    // Wrap stays in the focused widget's column.
    L.wrap = 1;
    nav = bmf_ui_navigate(&ui, &L, BMF_UI_DIRECTION_DOWN);
    bmf_check(t, nav.kind == BMF_UI_NAV_MOVED && ui.focus_id == 1 && ui.focus_arg == 0, __FILE__, __LINE__, "wrap: down from column A's bottom to its top");
    nav = bmf_ui_navigate(&ui, &L, BMF_UI_DIRECTION_UP);
    bmf_check(t, nav.kind == BMF_UI_NAV_MOVED && ui.focus_id == 2 && ui.focus_arg == 0, __FILE__, __LINE__, "up from column A's top: a widget up that way first (column B's top), no wrap");
    bmf_ui_set_focus(&ui, 2, 0);
    nav = bmf_ui_navigate(&ui, &L, BMF_UI_DIRECTION_UP);
    bmf_check(t, nav.kind == BMF_UI_NAV_MOVED && ui.focus_id == 2 && ui.focus_arg == 2, __FILE__, __LINE__, "wrap: up from column B's top to its bottom, not into column A");
    // Column 1 at (50, 15) and (50, 115), column 2 straight below at (50, 415): up from the top of
    // column 1 wraps to its bottom; a wrap over every column would pick the furthest, column 2's.
    bmf_ui_widget stack_storage[4];
    bmf_ui_layout stack;
    bmf_ui_layout_begin(&stack, stack_storage, 4);
    stack.wrap = 1;
    stack.column = 1;
    bmf_ui_add(&stack, bmf_rect_make(0, 0, 100, 30), 1, 0, 0);
    bmf_ui_add(&stack, bmf_rect_make(0, 100, 100, 30), 1, 1, 0);
    stack.column = 2;
    bmf_ui_add(&stack, bmf_rect_make(0, 400, 100, 30), 2, 0, 0);
    bmf_ui_set_focus(&ui, 1, 0);
    nav = bmf_ui_navigate(&ui, &stack, BMF_UI_DIRECTION_UP);
    bmf_check(t, nav.kind == BMF_UI_NAV_MOVED && ui.focus_id == 1 && ui.focus_arg == 1, __FILE__, __LINE__, "wrap: per column, not over every column");
    bmf_ui_set_focus(&ui, 2, 0);
    nav = bmf_ui_navigate(&ui, &stack, BMF_UI_DIRECTION_DOWN);
    bmf_check(t, nav.kind == BMF_UI_NAV_NONE, __FILE__, __LINE__, "wrap: a column of one widget stays");
    L.wrap = 0;

    // The left/right rule: an ADJUST widget steps; at its limit a fresh press leaves the column.
    bmf_ui_set_focus(&ui, 2, 1);
    ui.nav_hold_ticks = 0;
    nav = bmf_ui_navigate(&ui, &L, BMF_UI_DIRECTION_LEFT);
    bmf_check(t, nav.kind == BMF_UI_NAV_ADJUST && nav.step == -1 && nav.index == 4 && ui.focus_id == 2, __FILE__, __LINE__, "left on a slider: a step down");
    nav = bmf_ui_navigate(&ui, &L, BMF_UI_DIRECTION_RIGHT);
    bmf_check(t, nav.kind == BMF_UI_NAV_ADJUST && nav.step == 1, __FILE__, __LINE__, "right on a slider: a step up");
    storage[4].flags |= BMF_UI_WIDGET_AT_MIN;
    nav = bmf_ui_navigate(&ui, &L, BMF_UI_DIRECTION_LEFT);
    bmf_check(t, nav.kind == BMF_UI_NAV_MOVED && ui.focus_id == 1 && ui.focus_arg == 1, __FILE__, __LINE__, "left at the minimum, fresh press: into column A (not trapped)");
    bmf_ui_set_focus(&ui, 2, 1);
    ui.nav_hold_ticks = 18;   // a held repeat
    nav = bmf_ui_navigate(&ui, &L, BMF_UI_DIRECTION_LEFT);
    bmf_check(t, nav.kind == BMF_UI_NAV_ADJUST && ui.focus_id == 2, __FILE__, __LINE__, "left at the minimum, a repeat: stays (holding stops at the limit)");
    ui.nav_hold_ticks = 0;
    nav = bmf_ui_navigate(&ui, &L, BMF_UI_DIRECTION_RIGHT);
    bmf_check(t, nav.kind == BMF_UI_NAV_ADJUST && nav.step == 1, __FILE__, __LINE__, "right at the minimum: a step up");
    storage[4].flags |= BMF_UI_WIDGET_AT_MAX;
    nav = bmf_ui_navigate(&ui, &L, BMF_UI_DIRECTION_RIGHT);
    bmf_check(t, nav.kind == BMF_UI_NAV_ADJUST && ui.focus_id == 2, __FILE__, __LINE__, "right at the maximum with no column that way: stays an adjust");
    for (i32 i = 0; i < L.count; i++) storage[i].column = 0;
    nav = bmf_ui_navigate(&ui, &L, BMF_UI_DIRECTION_LEFT);
    bmf_check(t, nav.kind == BMF_UI_NAV_ADJUST, __FILE__, __LINE__, "one column only: left at the minimum stays an adjust");
    ui_test_columns(&L, storage);

    // Disabled widgets are skipped; nothing moves while a pointer press is active.
    storage[1].flags = BMF_UI_WIDGET_DISABLED;
    bmf_ui_set_focus(&ui, 1, 0);
    nav = bmf_ui_navigate(&ui, &L, BMF_UI_DIRECTION_DOWN);
    bmf_check(t, nav.kind == BMF_UI_NAV_MOVED && ui.focus_arg == 2, __FILE__, __LINE__, "a disabled row is skipped");
    ui.press_active = 1;
    nav = bmf_ui_navigate(&ui, &L, BMF_UI_DIRECTION_UP);
    bmf_check(t, nav.kind == BMF_UI_NAV_NONE && ui.focus_arg == 2, __FILE__, __LINE__, "a press is active: nothing");
    ui.press_active = 0;
    bmf_ui_set_focus(&ui, 7, 7);
    nav = bmf_ui_navigate(&ui, &L, BMF_UI_DIRECTION_UP);
    bmf_check(t, nav.kind == BMF_UI_NAV_NONE, __FILE__, __LINE__, "the focus is not in the layout: nothing");

    // Moving onto a list row scrolls it into view.
    bmf_ui_layout_begin(&L, storage, 16);
    bmf_ui_set_list(&L, 5, bmf_rect_make(0, 0, 100, 100), 24.0f, 2.0f, 10);   // content 244, max 144
    bmf_memset(&ui, 0, sizeof ui);
    for (i32 r = 0; r < 10; r++) bmf_ui_add(&L, bmf_rect_make(4, bmf_ui_list_row_top(&L, r, (f32)ui.scroll), 80, 20), 5, r, 0);
    bmf_ui_set_focus(&ui, 5, 3);
    nav = bmf_ui_navigate(&ui, &L, BMF_UI_DIRECTION_DOWN);
    bmf_check(t, nav.kind == BMF_UI_NAV_MOVED && ui.focus_arg == 4 && ui.scroll == 24 * 5 + 4 - 100, __FILE__, __LINE__, "down onto row 4: scrolled so row 4 is in view");
}

// Holds `bit` for `ticks` ticks at `rate`; writes on which hold ticks a direction came.
static i32 ui_test_repeats(i32 rate, i32 ticks, i32* at, i32 capacity) {
    bmf_ui_state ui;
    bmf_memset(&ui, 0, sizeof ui);
    bmf_input previous = ui_test_input();
    i32 count = 0;
    for (i32 tick = 0; tick < ticks; tick++) {
        bmf_input in = ui_test_hold(&previous, UI_TEST_DOWN);
        if (bmf_ui_nav_read(&ui, &in, &UI_TEST_NAV, rate) == BMF_UI_DIRECTION_DOWN && count < capacity) at[count++] = tick;
        previous = in;
    }
    return count;
}

static void test_ui_nav_repeat(bmf_test* t) {
    i32 at60[16], at120[16];
    i32 n60 = ui_test_repeats(60, 61, at60, 16);     // one second at 60 Hz
    i32 n120 = ui_test_repeats(120, 121, at120, 16); // one second at 120 Hz
    bmf_check_eq_i64(t, n60, 10, __FILE__, __LINE__, "60 Hz: the press and 9 repeats in a second");
    bmf_check(t, at60[0] == 0 && at60[1] == 18 && at60[2] == 23 && at60[9] == 58, __FILE__, __LINE__, "60 Hz: at once, after 0.30 s (18 ticks), then every 5 ticks");
    bmf_check_eq_i64(t, n120, 10, __FILE__, __LINE__, "120 Hz: the same count as 60 Hz");
    bmf_check(t, at120[0] == 0 && at120[1] == 36 && at120[2] == 46 && at120[9] == 116, __FILE__, __LINE__, "120 Hz: after 36 ticks, then every 10");
    for (i32 i = 0; i < 10; i++)
        bmf_check(t, at120[i] == 2 * at60[i], __FILE__, __LINE__, "120 Hz repeats at the same times as 60 Hz");

    // Edges: a new press restarts the count; another direction is fresh; the stick; nothing held.
    bmf_ui_state ui;
    bmf_memset(&ui, 0, sizeof ui);
    bmf_input none = ui_test_input();
    bmf_input in = ui_test_hold(&none, UI_TEST_UP);
    bmf_check(t, bmf_ui_nav_read(&ui, &in, &UI_TEST_NAV, 60) == BMF_UI_DIRECTION_UP && ui.nav_hold_ticks == 0, __FILE__, __LINE__, "pressed: up at once");
    bmf_input held = ui_test_hold(&in, UI_TEST_UP);
    bmf_check(t, bmf_ui_nav_read(&ui, &held, &UI_TEST_NAV, 60) == BMF_UI_DIRECTION_NONE && ui.nav_hold_ticks == 1, __FILE__, __LINE__, "held: waits");
    in = held;
    in.down |= 1ull << UI_TEST_LEFT;
    in.pressed = 1ull << UI_TEST_LEFT;
    bmf_check(t, bmf_ui_nav_read(&ui, &in, &UI_TEST_NAV, 60) == BMF_UI_DIRECTION_UP && ui.nav_hold_ticks == 0, __FILE__, __LINE__, "another arrow pressed: fresh (up still wins)");
    bmf_check(t, bmf_ui_nav_read(&ui, &none, &UI_TEST_NAV, 60) == BMF_UI_DIRECTION_NONE && ui.nav_dir == 0 && ui.nav_hold_ticks == 0, __FILE__, __LINE__, "released: reset");
    bmf_input stick = ui_test_input();
    stick.axis[0] = bmf_v2_make(0.8f, -0.3f);
    bmf_check(t, bmf_ui_nav_read(&ui, &stick, &UI_TEST_NAV, 60) == BMF_UI_DIRECTION_RIGHT, __FILE__, __LINE__, "stick: its larger component");
    stick.axis[0] = bmf_v2_make(0.1f, -0.9f);
    bmf_check(t, bmf_ui_nav_read(&ui, &stick, &UI_TEST_NAV, 60) == BMF_UI_DIRECTION_DOWN && ui.nav_hold_ticks == 0, __FILE__, __LINE__, "stick turned: a new direction (+y up)");
    stick.axis[0] = bmf_v2_make(0.3f, 0.3f);
    bmf_check(t, bmf_ui_nav_read(&ui, &stick, &UI_TEST_NAV, 60) == BMF_UI_DIRECTION_NONE, __FILE__, __LINE__, "stick under half way: nothing");
    bmf_ui_nav_actions no_stick = UI_TEST_NAV;
    no_stick.stick = -1;
    stick.axis[0] = bmf_v2_make(1.0f, 0.0f);
    bmf_check(t, bmf_ui_nav_read(&ui, &stick, &no_stick, 60) == BMF_UI_DIRECTION_NONE, __FILE__, __LINE__, "no stick action: the axis is ignored");
}

// A screen with two buttons and a list of 10 rows (24 apart, pad 2) in a 100-high view at y 100.
static void ui_test_screen(bmf_ui_layout* L, bmf_ui_widget* storage, const bmf_ui_state* ui) {
    bmf_ui_layout_begin(L, storage, 16);
    bmf_ui_add(L, bmf_rect_make(0, 0, 100, 40), 1, 0, 0);
    bmf_ui_add(L, bmf_rect_make(200, 0, 100, 40), 2, 0, BMF_UI_WIDGET_DISABLED);
    bmf_ui_set_list(L, 5, bmf_rect_make(0, 100, 200, 100), 24.0f, 2.0f, 10);
    for (i32 r = 0; r < 10; r++) bmf_ui_add(L, bmf_rect_make(4, bmf_ui_list_row_top(L, r, (f32)ui->scroll), 180, 20), 5, r, 0);
}

// Drags a touch in the list from y 190 up by `distance` in `steps` ticks, then releases it.
static bmf_ui_pointer_event ui_test_drag(bmf_ui_state* ui, f32 distance, i32 steps) {
    bmf_ui_widget storage[16];
    bmf_ui_layout L;
    bmf_ui_canvas canvas = { 1.0f, { 0.0f, 0.0f } };
    bmf_ui_pointer_event event;
    for (i32 i = 0; i <= steps + 1; i++) {
        ui_test_screen(&L, storage, ui);
        bmf_input in = ui_test_input();
        f32 y = 190.0f - distance * (f32)bmf_min_i32(i, steps) / (f32)steps;
        ui_test_pointer(&in, 0, 50.0f, y, i <= steps, i == 0, i == steps + 1, 0);
        event = bmf_ui_pointer(ui, &L, &in, canvas);
    }
    return event;
}

static void test_ui_pointer(bmf_test* t) {
    bmf_ui_widget storage[16];
    bmf_ui_layout L;
    bmf_ui_state ui;
    bmf_memset(&ui, 0, sizeof ui);
    bmf_ui_canvas canvas = { 2.0f, { 10.0f, 0.0f } };   // canvas point = (screen - (10, 0)) / 2
    ui_test_screen(&L, storage, &ui);
    const u8 moved_hover = BMF_POINTER_FLAG_MOVED | BMF_POINTER_FLAG_HOVER;

    // Hover: the mouse, over the view, moved this tick, onto an enabled widget.
    bmf_input in = ui_test_input();
    ui_test_pointer(&in, 1, 10.0f + 2.0f * 50.0f, 40.0f, 0, 0, 0, moved_hover);
    bmf_ui_pointer_event e = bmf_ui_pointer(&ui, &L, &in, canvas);
    bmf_check(t, e.kind == BMF_UI_POINTER_HOVER && e.index == 0 && ui.focus_id == 1, __FILE__, __LINE__, "hover focuses");
    e = bmf_ui_pointer(&ui, &L, &in, canvas);
    bmf_check(t, e.kind == BMF_UI_POINTER_NONE, __FILE__, __LINE__, "hover on the focused widget: nothing");
    in.pointer[0].flags = BMF_POINTER_FLAG_HOVER;
    in.pointer[0].screen = bmf_v2_make(10.0f + 2.0f * 50.0f, 2.0f * 150.0f);
    e = bmf_ui_pointer(&ui, &L, &in, canvas);
    bmf_check(t, e.kind == BMF_UI_POINTER_NONE && ui.focus_id == 1, __FILE__, __LINE__, "not moved: no hover focus");
    in.pointer[0].flags = moved_hover;
    in.pointer[0].screen = bmf_v2_make(10.0f + 2.0f * 250.0f, 40.0f);
    e = bmf_ui_pointer(&ui, &L, &in, canvas);
    bmf_check(t, e.kind == BMF_UI_POINTER_NONE && ui.focus_id == 1, __FILE__, __LINE__, "a disabled widget takes no hover focus");

    // Mouse click: instant. Touch: the first tap only focuses (not instant), the second is.
    canvas.scale = 1.0f;
    canvas.offset = bmf_v2_make(0.0f, 0.0f);
    bmf_ui_set_focus(&ui, 1, 0);
    in = ui_test_input();
    ui_test_pointer(&in, 1, 50.0f, 127.0f, 1, 1, 0, moved_hover);   // row 1 (y 126..146)
    e = bmf_ui_pointer(&ui, &L, &in, canvas);
    bmf_check(t, e.kind == BMF_UI_POINTER_NONE && ui.press_active && ui.press_id == 5 && ui.press_arg == 1 && ui.press_in_list, __FILE__, __LINE__, "mouse press on row 1");
    ui_test_pointer(&in, 1, 50.0f, 127.0f, 0, 0, 1, BMF_POINTER_FLAG_HOVER);
    e = bmf_ui_pointer(&ui, &L, &in, canvas);
    bmf_check(t, e.kind == BMF_UI_POINTER_TAP && e.index == 3 && e.instant && !ui.press_active, __FILE__, __LINE__, "mouse release on it: an instant tap");
    in = ui_test_input();
    ui_test_pointer(&in, 0, 50.0f, 160.0f, 1, 1, 1, 0);   // a touch down and up within one tick on row 2
    e = bmf_ui_pointer(&ui, &L, &in, canvas);
    bmf_check(t, e.kind == BMF_UI_POINTER_TAP && e.index == 4 && !e.instant, __FILE__, __LINE__, "touch tap on an unfocused row: not instant");
    bmf_ui_set_focus(&ui, 5, 2);
    e = bmf_ui_pointer(&ui, &L, &in, canvas);
    bmf_check(t, e.kind == BMF_UI_POINTER_TAP && e.instant, __FILE__, __LINE__, "touch tap on the focused row: instant");
    in = ui_test_input();
    ui_test_pointer(&in, 0, 250.0f, 20.0f, 1, 1, 1, 0);
    e = bmf_ui_pointer(&ui, &L, &in, canvas);
    bmf_check(t, e.kind == BMF_UI_POINTER_TAP && e.index == 1, __FILE__, __LINE__, "a tap on a disabled widget is reported");
    ui_test_pointer(&in, 0, 50.0f, 20.0f, 1, 1, 0, 0);
    bmf_ui_pointer(&ui, &L, &in, canvas);
    ui_test_pointer(&in, 0, 150.0f, 20.0f + 3.0f, 0, 0, 1, 0);   // released off the widget it began on (no drag: moved but released at once)
    e = bmf_ui_pointer(&ui, &L, &in, canvas);
    bmf_check(t, e.kind == BMF_UI_POINTER_RELEASE, __FILE__, __LINE__, "released elsewhere: nothing to do");

    // A press that moves past the threshold drags (and never taps); the contact vanishing ends it.
    in = ui_test_input();
    ui_test_pointer(&in, 0, 50.0f, 20.0f, 1, 1, 0, 0);
    bmf_ui_pointer(&ui, &L, &in, canvas);
    ui_test_pointer(&in, 0, 55.0f, 20.0f, 1, 0, 0, 0);
    e = bmf_ui_pointer(&ui, &L, &in, canvas);
    bmf_check(t, e.kind == BMF_UI_POINTER_NONE && !ui.dragging, __FILE__, __LINE__, "5 units: not a drag yet");
    ui_test_pointer(&in, 0, 57.0f, 20.0f, 1, 0, 0, 0);
    e = bmf_ui_pointer(&ui, &L, &in, canvas);
    bmf_check(t, e.kind == BMF_UI_POINTER_DRAG && ui.dragging && ui.drag_pos.x == 57.0f, __FILE__, __LINE__, "7 units: a drag");
    ui_test_pointer(&in, 0, 50.0f, 20.0f, 0, 0, 1, 0);
    e = bmf_ui_pointer(&ui, &L, &in, canvas);
    bmf_check(t, e.kind == BMF_UI_POINTER_DRAG_END && ui.press_id == 1 && !ui.press_active, __FILE__, __LINE__, "released back on the widget after a drag: a drag end, no tap");
    ui_test_pointer(&in, 0, 50.0f, 20.0f, 1, 1, 0, 0);
    bmf_ui_pointer(&ui, &L, &in, canvas);
    in = ui_test_input();
    e = bmf_ui_pointer(&ui, &L, &in, canvas);
    bmf_check(t, e.kind == BMF_UI_POINTER_NONE && !ui.press_active, __FILE__, __LINE__, "the contact vanished: the press ends");
}

static void test_ui_scroll(bmf_test* t) {
    bmf_ui_widget storage[16];
    bmf_ui_layout L;
    bmf_ui_state ui;
    bmf_memset(&ui, 0, sizeof ui);
    ui_test_screen(&L, storage, &ui);
    bmf_check_eq_i64(t, bmf_ui_scroll_max(&L), 144, __FILE__, __LINE__, "max: 24 x 10 + 4 - 100");
    bmf_ui_layout fits = L;
    fits.list_rows = 3;
    bmf_check_eq_i64(t, bmf_ui_scroll_max(&fits), 0, __FILE__, __LINE__, "everything fits: 0");
    fits.list_row_height = 24.5f;
    fits.list_rows = 4;
    fits.list_view.h = 97.0f;
    bmf_check_eq_i64(t, bmf_ui_scroll_max(&fits), 5, __FILE__, __LINE__, "98 + 4 - 97: rounded up");
    bmf_ui_layout none;
    bmf_ui_layout_begin(&none, storage, 16);
    bmf_check_eq_i64(t, bmf_ui_scroll_max(&none), 0, __FILE__, __LINE__, "no list: 0");

    bmf_ui_scroll_to(&ui, &L, 9);
    bmf_check_eq_i64(t, ui.scroll, 144, __FILE__, __LINE__, "to the last row: the end");
    bmf_ui_scroll_to(&ui, &L, 5);
    bmf_check_eq_i64(t, ui.scroll, 120, __FILE__, __LINE__, "to row 5 from below: its top");
    bmf_ui_scroll_to(&ui, &L, 6);
    bmf_check_eq_i64(t, ui.scroll, 120, __FILE__, __LINE__, "to a row in view: no change");
    bmf_ui_scroll_to(&ui, &L, 0);
    bmf_check_eq_i64(t, ui.scroll, 0, __FILE__, __LINE__, "to the first row: 0");
    ui.scroll = 999;
    bmf_ui_scroll_to(&ui, &L, 9);
    bmf_check_eq_i64(t, ui.scroll, 144, __FILE__, __LINE__, "an out-of-range scroll is clamped");

    // Page keys: 100 / 24 = 4 rows shown, a page is 3.
    ui.scroll = 0;
    i32 row = bmf_ui_scroll_page(&ui, &L, 0, 1);
    bmf_check(t, row == 3 && ui.focus_id == 5 && ui.focus_arg == 3 && ui.scroll == 72, __FILE__, __LINE__, "page down: 3 rows, the view by as much");
    row = bmf_ui_scroll_page(&ui, &L, 8, 1);
    bmf_check(t, row == 9 && ui.scroll == 144, __FILE__, __LINE__, "page down near the end: the last row, clamped");
    row = bmf_ui_scroll_page(&ui, &L, 1, -1);
    bmf_check(t, row == 0 && ui.scroll == 0, __FILE__, __LINE__, "page up near the top: row 0, scroll 0");
    bmf_ui_scroll_wheel(&ui, &L, 1);
    bmf_check_eq_i64(t, ui.scroll, 72, __FILE__, __LINE__, "a wheel notch: three rows");
    bmf_ui_scroll_wheel(&ui, &L, 5);
    bmf_check_eq_i64(t, ui.scroll, 144, __FILE__, __LINE__, "wheel past the end: clamped");
    bmf_ui_scroll_wheel(&ui, &L, -9);
    bmf_check_eq_i64(t, ui.scroll, 0, __FILE__, __LINE__, "wheel past the top: clamped");
    bmf_check_eq_i64(t, ui.focus_arg, 0, __FILE__, __LINE__, "the wheel keeps the focus");

    // Dragging the list scrolls it, clamped at both ends, at 60 and 120 Hz alike (twice the
    // ticks, half the motion per tick).
    bmf_memset(&ui, 0, sizeof ui);
    bmf_ui_pointer_event e = ui_test_drag(&ui, 60.0f, 6);
    bmf_check(t, e.kind == BMF_UI_POINTER_DRAG_END && ui.scroll == 60, __FILE__, __LINE__, "a 60-unit drag up scrolls 60");
    bmf_ui_state ui120;
    bmf_memset(&ui120, 0, sizeof ui120);
    ui_test_drag(&ui120, 60.0f, 12);
    bmf_check_eq_i64(t, ui120.scroll, 60, __FILE__, __LINE__, "the same drag in twice the ticks: the same scroll");
    ui_test_drag(&ui, 80.0f, 6);
    ui_test_drag(&ui120, 80.0f, 12);
    bmf_check(t, ui.scroll == 140 && ui120.scroll == 140, __FILE__, __LINE__, "a second drag adds to it");
    ui_test_drag(&ui, 80.0f, 6);
    ui_test_drag(&ui120, 80.0f, 12);
    bmf_check(t, ui.scroll == 144 && ui120.scroll == 144, __FILE__, __LINE__, "past the end: clamped at 60 and 120 Hz");
    ui_test_drag(&ui, -190.0f, 6);
    ui_test_drag(&ui120, -190.0f, 12);
    bmf_check(t, ui.scroll == 0 && ui120.scroll == 0, __FILE__, __LINE__, "past the top: clamped at 0");

    // The thumb.
    bmf_v2 thumb = bmf_ui_scroll_thumb(&L, 72.0f, 24.0f);
    f32 length = 100.0f * 100.0f / 244.0f;
    bmf_check(t, thumb.y == length && thumb.x == 100.0f + (100.0f - length) * 0.5f, __FILE__, __LINE__, "thumb at half way");
    thumb = bmf_ui_scroll_thumb(&L, 0.0f, 60.0f);
    bmf_check(t, thumb.y == 60.0f && thumb.x == 100.0f, __FILE__, __LINE__, "thumb at the top, at its minimum length");
    thumb = bmf_ui_scroll_thumb(&fits, 0.0f, 24.0f);
    fits.list_rows = 3;
    thumb = bmf_ui_scroll_thumb(&fits, 0.0f, 24.0f);
    bmf_check(t, thumb.x == 0.0f && thumb.y == 0.0f, __FILE__, __LINE__, "nothing to scroll: no thumb");
}

static void test_ui_values(bmf_test* t) {
    bmf_check_eq_i64(t, bmf_ui_slider_value(100.0f, 100.0f, 200.0f, 0, 10), 0, __FILE__, __LINE__, "slider: the left end is min");
    bmf_check_eq_i64(t, bmf_ui_slider_value(200.0f, 100.0f, 200.0f, 0, 10), 10, __FILE__, __LINE__, "slider: the right end is max");
    bmf_check_eq_i64(t, bmf_ui_slider_value(146.0f, 100.0f, 200.0f, 0, 10), 5, __FILE__, __LINE__, "slider: the nearest step");
    bmf_check_eq_i64(t, bmf_ui_slider_value(-50.0f, 100.0f, 200.0f, 1, 10), 1, __FILE__, __LINE__, "slider: clamped left");
    bmf_check_eq_i64(t, bmf_ui_slider_value(500.0f, 100.0f, 200.0f, 1, 10), 10, __FILE__, __LINE__, "slider: clamped right");
    bmf_check_eq_i64(t, bmf_ui_slider_value(150.0f, 100.0f, 200.0f, 3, 3), 3, __FILE__, __LINE__, "slider: one value");
    bmf_check_eq_i64(t, bmf_ui_option_value(110.0f, 100.0f, 400.0f, 0, 2), 0, __FILE__, __LINE__, "options: the first chip");
    bmf_check_eq_i64(t, bmf_ui_option_value(250.0f, 100.0f, 400.0f, 0, 2), 1, __FILE__, __LINE__, "options: the middle chip");
    bmf_check_eq_i64(t, bmf_ui_option_value(399.0f, 100.0f, 400.0f, 0, 2), 2, __FILE__, __LINE__, "options: the last chip");
    bmf_check_eq_i64(t, bmf_ui_option_value(900.0f, 100.0f, 400.0f, 0, 2), 2, __FILE__, __LINE__, "options: clamped right");
    bmf_check_eq_i64(t, bmf_ui_option_value(0.0f, 100.0f, 400.0f, 1, 2), 1, __FILE__, __LINE__, "options: clamped left, from min");
}

static void test_ui_present(bmf_test* t) {
    bmf_rect none = bmf_rect_make(0, 0, 0, 0), a = bmf_rect_make(0, 0, 10, 10), b = bmf_rect_make(100, 50, 20, 30);
    bmf_rect r = bmf_ui_present_rect(none, b, 0, 1.0f / 60.0f);
    bmf_check(t, r.x == b.x && r.w == b.w, __FILE__, __LINE__, "nothing shown yet: jumps");
    r = bmf_ui_present_rect(a, b, 1, 1.0f / 60.0f);
    bmf_check(t, r.x == b.x && r.h == b.h, __FILE__, __LINE__, "snap: jumps");
    r = bmf_ui_present_rect(a, b, 0, 1.0f / 60.0f);
    f32 fast = 1.0f - bmf_expf(-18.0f * (1.0f / 60.0f));
    bmf_check(t, r.x == bmf_lerpf(0.0f, 100.0f, fast) && r.x > 0.0f && r.x < 100.0f, __FILE__, __LINE__, "moves part of the way at the rate");
    f32 s = 0.0f;
    i32 frames = 0;
    while (s != 100.0f && frames < 1000) {
        s = bmf_ui_present_scroll(s, 100, 0, 1.0f / 120.0f);
        frames++;
    }
    bmf_check(t, s == 100.0f && frames < 120, __FILE__, __LINE__, "the shown scroll lands on the scroll within a second");
    bmf_check(t, bmf_ui_present_scroll(30.0f, 100, 1, 0.01f) == 100.0f, __FILE__, __LINE__, "scroll snap");
    bmf_check(t, bmf_ui_present_scroll(99.97f, 100, 0, 0.0f) == 100.0f, __FILE__, __LINE__, "within 0.05: lands");
}

static void test_ui_text_fit(bmf_test* t) {
    bmf_str text = bmf_str_from_cstr("Effects volume");
    f32 width = bmf_text_measure(12.0f, text).x;
    bmf_check(t, bmf_ui_text_fit(12.0f, width + 1.0f, text) == 12.0f, __FILE__, __LINE__, "fits: the size itself");
    f32 size = bmf_ui_text_fit(12.0f, width * 0.5f, text);
    bmf_check(t, size == 12.0f * (width * 0.5f) / width, __FILE__, __LINE__, "too wide: scaled to the width");
    bmf_check(t, bmf_text_measure(size, text).x <= width * 0.5f + 1e-3f, __FILE__, __LINE__, "the fitted text fits");
}
