// ui.c: the UI helpers (task B-21b; bmf.h section "UI helpers", API-ui.md). Pure functions over the
// game's bmf_ui_state, a bmf_ui_layout over the caller's widget array and the tick's bmf_input: no
// engine state, no allocation, no callbacks. Everything tick reaches here is deterministic (D-37):
// integer state, f32 math with bmf_f32_to_i32 for every float-to-int step, no bmf_fast_*.
// The formulas are the ones games/emberdeck had before the module (its replays stay valid); see
// README.md for the rules and their tests.
// bmf-lint: sim

// ---------------------------------------------------------------- the canvas
bmf_ui_canvas bmf_ui_canvas_fit(bmf_v2 size, bmf_v2 view) {
    bmf_ui_canvas canvas;
    if (view.x <= 0.0f || view.y <= 0.0f || size.x <= 0.0f || size.y <= 0.0f) {
        canvas.scale = 1.0f;
        canvas.offset = bmf_v2_make(0.0f, 0.0f);
        return canvas;
    }
    canvas.scale = bmf_fminf(view.x / size.x, view.y / size.y);
    canvas.offset = bmf_v2_make((view.x - size.x * canvas.scale) * 0.5f, (view.y - size.y * canvas.scale) * 0.5f);
    return canvas;
}

bmf_v2 bmf_ui_canvas_point(bmf_ui_canvas canvas, bmf_v2 screen) {
    return bmf_v2_div(bmf_v2_sub(screen, canvas.offset), canvas.scale);
}

bmf_camera bmf_ui_canvas_camera(bmf_ui_canvas canvas) {
    bmf_camera camera = bmf_camera_screen_default();
    camera.pixels_per_unit = canvas.scale;
    camera.position = bmf_v2_make(-canvas.offset.x / canvas.scale, -canvas.offset.y / canvas.scale);
    return camera;
}

// ---------------------------------------------------------------- widgets and the layout
void bmf_ui_layout_begin(bmf_ui_layout* layout, bmf_ui_widget* widgets, i32 capacity) {
    BMF_ASSERT(layout && widgets && capacity >= 1);
    bmf_memset(layout, 0, sizeof *layout);
    layout->widgets = widgets;
    layout->capacity = capacity;
}

i32 bmf_ui_add(bmf_ui_layout* layout, bmf_rect rect, i32 id, i32 arg, u32 flags) {
    if (layout->count >= layout->capacity) {
        layout->dropped++;
        return -1;
    }
    i32 index = layout->count++;
    bmf_ui_widget* widget = &layout->widgets[index];
    widget->rect = rect;
    widget->id = id;
    widget->arg = arg;
    widget->flags = flags;
    widget->column = layout->column;
    return index;
}

void bmf_ui_set_list(bmf_ui_layout* layout, i32 id, bmf_rect view, f32 row_height, f32 pad, i32 rows) {
    BMF_ASSERT(id >= 1 && row_height > 0.0f && rows >= 0);
    layout->list_id = id;
    layout->list_rows = rows;
    layout->list_view = view;
    layout->list_row_height = row_height;
    layout->list_pad = pad;
}

f32 bmf_ui_list_row_top(const bmf_ui_layout* layout, i32 row, f32 scroll) {
    return layout->list_view.y + layout->list_pad + layout->list_row_height * (f32)row - scroll;
}

i32 bmf_ui_find(const bmf_ui_layout* layout, i32 id, i32 arg) {
    for (i32 i = 0; i < layout->count; i++)
        if (layout->widgets[i].id == id && layout->widgets[i].arg == arg) return i;
    return -1;
}

i32 bmf_ui_hit(const bmf_ui_layout* layout, bmf_v2 point) {
    for (i32 i = layout->count - 1; i >= 0; i--) {
        const bmf_ui_widget* w = &layout->widgets[i];
        if (!bmf_rect_contains(w->rect, point)) continue;
        if (layout->list_id != 0 && w->id == layout->list_id && !bmf_rect_contains(layout->list_view, point)) continue;
        return i;
    }
    return -1;
}

// ---------------------------------------------------------------- focus and overlays
void bmf_ui_set_focus(bmf_ui_state* ui, i32 id, i32 arg) {
    ui->focus_id = id;
    ui->focus_arg = arg;
}

b32 bmf_ui_fix_focus(bmf_ui_state* ui, const bmf_ui_layout* layout) {
    i32 index = bmf_ui_find(layout, ui->focus_id, ui->focus_arg);
    if (index >= 0 && !(layout->widgets[index].flags & BMF_UI_WIDGET_DISABLED)) return 0;
    // The same id with the nearest arg (the first one on a tie).
    i32 best = -1, best_distance = 1 << 30;
    for (i32 i = 0; i < layout->count; i++) {
        const bmf_ui_widget* w = &layout->widgets[i];
        if (w->id != ui->focus_id || (w->flags & BMF_UI_WIDGET_DISABLED)) continue;
        i32 distance = w->arg > ui->focus_arg ? w->arg - ui->focus_arg : ui->focus_arg - w->arg;
        if (distance < best_distance) {
            best = i;
            best_distance = distance;
        }
    }
    for (i32 i = 0; i < layout->count && best < 0; i++)
        if ((layout->widgets[i].flags & (BMF_UI_WIDGET_DEFAULT | BMF_UI_WIDGET_DISABLED)) == BMF_UI_WIDGET_DEFAULT) best = i;
    for (i32 i = 0; i < layout->count && best < 0; i++)
        if (!(layout->widgets[i].flags & BMF_UI_WIDGET_DISABLED)) best = i;
    if (best < 0) return 0;
    ui->focus_id = layout->widgets[best].id;
    ui->focus_arg = layout->widgets[best].arg;
    return 1;
}

void bmf_ui_cancel_press(bmf_ui_state* ui) {
    ui->press_active = 0;
    ui->dragging = 0;
}

void bmf_ui_overlay_open(bmf_ui_state* ui, i32 focus_id, i32 focus_arg) {
    ui->saved_focus_id = ui->focus_id;
    ui->saved_focus_arg = ui->focus_arg;
    bmf_ui_cancel_press(ui);
    bmf_ui_set_focus(ui, focus_id, focus_arg);
}

void bmf_ui_overlay_close(bmf_ui_state* ui) {
    bmf_ui_cancel_press(ui);
    bmf_ui_set_focus(ui, ui->saved_focus_id, ui->saved_focus_arg);
}

// ---------------------------------------------------------------- keys and gamepads
bmf_ui_direction bmf_ui_nav_read(bmf_ui_state* ui, const bmf_input* in, const bmf_ui_nav_actions* actions, i32 tick_rate) {
    bmf_ui_direction dir = BMF_UI_DIRECTION_NONE;
    if (bmf_input_down(in, actions->up)) dir = BMF_UI_DIRECTION_UP;
    else if (bmf_input_down(in, actions->down)) dir = BMF_UI_DIRECTION_DOWN;
    else if (bmf_input_down(in, actions->left)) dir = BMF_UI_DIRECTION_LEFT;
    else if (bmf_input_down(in, actions->right)) dir = BMF_UI_DIRECTION_RIGHT;
    if (dir == BMF_UI_DIRECTION_NONE && actions->stick >= 0 && actions->stick < BMF_INPUT_MAX_AXES) {
        bmf_v2 stick = in->axis[actions->stick];
        if (bmf_v2_length_sq(stick) > 0.25f) {
            if (bmf_fabsf(stick.x) > bmf_fabsf(stick.y)) dir = stick.x > 0.0f ? BMF_UI_DIRECTION_RIGHT : BMF_UI_DIRECTION_LEFT;
            else dir = stick.y > 0.0f ? BMF_UI_DIRECTION_UP : BMF_UI_DIRECTION_DOWN;   // axes are +y up
        }
    }
    if (dir == BMF_UI_DIRECTION_NONE) {
        ui->nav_dir = BMF_UI_DIRECTION_NONE;
        ui->nav_hold_ticks = 0;
        return BMF_UI_DIRECTION_NONE;
    }
    b32 fresh = (i32)dir != ui->nav_dir;
    if (bmf_input_pressed(in, actions->up) || bmf_input_pressed(in, actions->down) || bmf_input_pressed(in, actions->left) ||
        bmf_input_pressed(in, actions->right))
        fresh = 1;
    if (fresh) {
        ui->nav_dir = (i32)dir;
        ui->nav_hold_ticks = 0;
        return dir;
    }
    ui->nav_hold_ticks++;
    i32 delay = bmf_f32_to_i32(BMF_UI_REPEAT_DELAY * (f32)tick_rate);
    i32 period = bmf_max_i32(1, bmf_f32_to_i32(BMF_UI_REPEAT_PERIOD * (f32)tick_rate));
    if (ui->nav_hold_ticks >= delay && (ui->nav_hold_ticks - delay) % period == 0) return dir;
    return BMF_UI_DIRECTION_NONE;
}

// The nearest enabled widget from widget `from` in direction `dir` (along + 2 x across, center to
// center; more than one unit along), among all columns (`column` < 0) or only the others than
// `from`'s (`column` = from's column, `other_columns` 1). -1 when none.
static i32 ui_nav_nearest(const bmf_ui_layout* layout, i32 from, bmf_ui_direction dir, b32 other_columns) {
    bmf_v2 c = bmf_rect_center(layout->widgets[from].rect);
    i32 column = layout->widgets[from].column;
    i32 best = -1;
    f32 best_score = BMF_F32_MAX;
    for (i32 i = 0; i < layout->count; i++) {
        const bmf_ui_widget* w = &layout->widgets[i];
        if (i == from || (w->flags & BMF_UI_WIDGET_DISABLED)) continue;
        if (other_columns && w->column == column) continue;
        bmf_v2 d = bmf_v2_sub(bmf_rect_center(w->rect), c);
        f32 along = dir == BMF_UI_DIRECTION_UP ? -d.y : dir == BMF_UI_DIRECTION_DOWN ? d.y : dir == BMF_UI_DIRECTION_LEFT ? -d.x : d.x;
        f32 across = (dir == BMF_UI_DIRECTION_UP || dir == BMF_UI_DIRECTION_DOWN) ? bmf_fabsf(d.x) : bmf_fabsf(d.y);
        if (along <= 1.0f) continue;
        f32 score = along + across * 2.0f;
        if (score < best_score) {
            best_score = score;
            best = i;
        }
    }
    return best;
}

bmf_ui_nav bmf_ui_navigate(bmf_ui_state* ui, const bmf_ui_layout* layout, bmf_ui_direction dir) {
    bmf_ui_nav result = { BMF_UI_NAV_NONE, -1, 0 };
    if (dir == BMF_UI_DIRECTION_NONE || ui->press_active) return result;
    i32 from = bmf_ui_find(layout, ui->focus_id, ui->focus_arg);
    if (from < 0) return result;
    const bmf_ui_widget* w = &layout->widgets[from];
    i32 to = -1;
    if ((w->flags & BMF_UI_WIDGET_ADJUST) && (dir == BMF_UI_DIRECTION_LEFT || dir == BMF_UI_DIRECTION_RIGHT)) {
        // The left/right rule: a fresh press at the value's limit leaves for another column that way.
        u32 limit = dir == BMF_UI_DIRECTION_LEFT ? BMF_UI_WIDGET_AT_MIN : BMF_UI_WIDGET_AT_MAX;
        if ((w->flags & limit) && ui->nav_hold_ticks == 0) to = ui_nav_nearest(layout, from, dir, 1);
        if (to < 0) {
            result.kind = BMF_UI_NAV_ADJUST;
            result.index = from;
            result.step = dir == BMF_UI_DIRECTION_RIGHT ? 1 : -1;
            return result;
        }
    } else {
        to = ui_nav_nearest(layout, from, dir, 0);
    }
    if (to < 0 && layout->wrap && (dir == BMF_UI_DIRECTION_UP || dir == BMF_UI_DIRECTION_DOWN)) {
        // Wrap inside the column: the furthest widget the other way (straight across first).
        bmf_v2 c = bmf_rect_center(w->rect);
        f32 best_score = BMF_F32_MAX;
        for (i32 i = 0; i < layout->count; i++) {
            const bmf_ui_widget* other = &layout->widgets[i];
            if (i == from || (other->flags & BMF_UI_WIDGET_DISABLED) || other->column != w->column) continue;
            bmf_v2 d = bmf_v2_sub(bmf_rect_center(other->rect), c);
            f32 away = dir == BMF_UI_DIRECTION_UP ? d.y : -d.y;
            if (away <= 1.0f) continue;
            f32 score = -away + bmf_fabsf(d.x) * 2.0f;
            if (score < best_score) {
                best_score = score;
                to = i;
            }
        }
    }
    if (to < 0) return result;
    const bmf_ui_widget* target = &layout->widgets[to];
    bmf_ui_set_focus(ui, target->id, target->arg);
    if (layout->list_id != 0 && target->id == layout->list_id) bmf_ui_scroll_to(ui, layout, target->arg);
    result.kind = BMF_UI_NAV_MOVED;
    result.index = to;
    return result;
}

// ---------------------------------------------------------------- pointers
bmf_ui_pointer_event bmf_ui_pointer(bmf_ui_state* ui, const bmf_ui_layout* layout, const bmf_input* in, bmf_ui_canvas canvas) {
    bmf_ui_pointer_event event = { BMF_UI_POINTER_NONE, -1, { 0.0f, 0.0f }, 0 };
    // The pointer of the press in progress, else the first that went down this tick.
    i32 slot = -1;
    if (ui->press_active) {
        for (i32 i = 0; i < BMF_INPUT_MAX_POINTERS; i++)
            if (in->pointer[i].id == ui->press_pointer) slot = i;
        if (slot < 0) bmf_ui_cancel_press(ui);   // the contact is gone
    }
    for (i32 i = 0; i < BMF_INPUT_MAX_POINTERS && slot < 0; i++)
        if (in->pointer[i].id != 0 && in->pointer[i].pressed) slot = i;
    if (slot < 0) {
        // Hover-to-focus: the mouse (slot 0, id 1) over the view and moved this tick.
        const bmf_pointer* mouse = &in->pointer[0];
        u8 both = BMF_POINTER_FLAG_HOVER | BMF_POINTER_FLAG_MOVED;
        if (mouse->id != 1 || (mouse->flags & both) != both) return event;
        bmf_v2 pos = bmf_ui_canvas_point(canvas, mouse->screen);
        i32 hit = bmf_ui_hit(layout, pos);
        if (hit < 0 || (layout->widgets[hit].flags & BMF_UI_WIDGET_DISABLED)) return event;
        if (bmf_ui_focused(ui, &layout->widgets[hit])) return event;
        bmf_ui_set_focus(ui, layout->widgets[hit].id, layout->widgets[hit].arg);
        event.kind = BMF_UI_POINTER_HOVER;
        event.index = hit;
        event.position = pos;
        return event;
    }
    const bmf_pointer* p = &in->pointer[slot];
    bmf_v2 pos = bmf_ui_canvas_point(canvas, p->screen);
    event.position = pos;
    if (p->pressed && !ui->press_active) {
        i32 hit = bmf_ui_hit(layout, pos);
        ui->press_active = 1;
        ui->press_pointer = p->id;
        ui->press_pos = pos;
        ui->drag_pos = pos;
        ui->dragging = 0;
        ui->press_id = hit >= 0 ? layout->widgets[hit].id : 0;
        ui->press_arg = hit >= 0 ? layout->widgets[hit].arg : 0;
        ui->press_was_focused = hit >= 0 && bmf_ui_focused(ui, &layout->widgets[hit]);
        ui->press_in_list = layout->list_id != 0 && bmf_rect_contains(layout->list_view, pos);
        ui->press_scroll = ui->scroll;
    }
    if (!ui->press_active) return event;
    if (p->down) {
        ui->drag_pos = pos;
        if (!ui->dragging && bmf_v2_distance(pos, ui->press_pos) > BMF_UI_DRAG_DISTANCE) ui->dragging = 1;
        if (ui->dragging && ui->press_in_list) {
            i32 delta = bmf_f32_to_i32(bmf_roundf(pos.y - ui->press_pos.y));
            ui->scroll = bmf_clamp_i32(ui->press_scroll - delta, 0, bmf_ui_scroll_max(layout));
        }
        if (ui->dragging) event.kind = BMF_UI_POINTER_DRAG;
    }
    if (p->released) {
        b32 was_drag = ui->dragging;
        bmf_ui_cancel_press(ui);
        event.kind = was_drag ? BMF_UI_POINTER_DRAG_END : BMF_UI_POINTER_RELEASE;
        if (!was_drag) {
            i32 hit = bmf_ui_hit(layout, pos);
            if (hit >= 0 && layout->widgets[hit].id == ui->press_id && layout->widgets[hit].arg == ui->press_arg) {
                event.kind = BMF_UI_POINTER_TAP;
                event.index = hit;
                event.instant = p->id == 1 || ui->press_was_focused;
            }
        }
    }
    return event;
}

// ---------------------------------------------------------------- the scroll list
i32 bmf_ui_scroll_max(const bmf_ui_layout* layout) {
    if (layout->list_id == 0) return 0;
    f32 content = layout->list_row_height * (f32)layout->list_rows + 2.0f * layout->list_pad;
    f32 extra = content - layout->list_view.h;
    return extra > 0.0f ? bmf_f32_to_i32(bmf_ceilf(extra)) : 0;
}

void bmf_ui_scroll_to(bmf_ui_state* ui, const bmf_ui_layout* layout, i32 row) {
    if (layout->list_id == 0) return;
    f32 height = layout->list_row_height;
    i32 top = bmf_f32_to_i32(height * (f32)row);
    i32 bottom = bmf_f32_to_i32(height * (f32)(row + 1) + 2.0f * layout->list_pad);
    i32 view = bmf_f32_to_i32(layout->list_view.h);
    if (top < ui->scroll) ui->scroll = top;
    if (bottom > ui->scroll + view) ui->scroll = bottom - view;
    ui->scroll = bmf_clamp_i32(ui->scroll, 0, bmf_ui_scroll_max(layout));
}

i32 bmf_ui_scroll_page(bmf_ui_state* ui, const bmf_ui_layout* layout, i32 from_row, i32 pages) {
    if (layout->list_id == 0 || layout->list_rows <= 0) return from_row;
    f32 height = layout->list_row_height;
    i32 rows = bmf_max_i32(1, bmf_f32_to_i32(layout->list_view.h / height) - 1);
    i32 delta = rows * pages;
    i32 row = bmf_clamp_i32(bmf_clamp_i32(from_row, 0, layout->list_rows - 1) + delta, 0, layout->list_rows - 1);
    bmf_ui_set_focus(ui, layout->list_id, row);
    ui->scroll = bmf_clamp_i32(ui->scroll + bmf_f32_to_i32(height * (f32)delta), 0, bmf_ui_scroll_max(layout));
    bmf_ui_scroll_to(ui, layout, row);
    return row;
}

void bmf_ui_scroll_wheel(bmf_ui_state* ui, const bmf_ui_layout* layout, i32 notches) {
    if (layout->list_id == 0) return;
    i32 step = bmf_f32_to_i32(layout->list_row_height * 3.0f);
    ui->scroll = bmf_clamp_i32(ui->scroll + step * notches, 0, bmf_ui_scroll_max(layout));
}

bmf_v2 bmf_ui_scroll_thumb(const bmf_ui_layout* layout, f32 scroll, f32 min_length) {
    f32 max_scroll = (f32)bmf_ui_scroll_max(layout);
    if (max_scroll <= 0.0f) return bmf_v2_make(0.0f, 0.0f);
    bmf_rect view = layout->list_view;
    f32 content = layout->list_row_height * (f32)layout->list_rows + 2.0f * layout->list_pad;
    f32 length = bmf_fmaxf(min_length, view.h * view.h / content);
    f32 top = view.y + (view.h - length) * bmf_saturatef(scroll / max_scroll);
    return bmf_v2_make(top, length);
}

// ---------------------------------------------------------------- values, animation, text
i32 bmf_ui_slider_value(f32 x, f32 x0, f32 x1, i32 min, i32 max) {
    if (max <= min || x1 <= x0) return min;
    f32 t = bmf_saturatef((x - x0) / (x1 - x0));
    return min + bmf_f32_to_i32(bmf_roundf(t * (f32)(max - min)));
}

i32 bmf_ui_option_value(f32 x, f32 x0, f32 x1, i32 min, i32 max) {
    if (max <= min || x1 <= x0) return min;
    i32 options = max - min + 1;
    f32 t = bmf_saturatef((x - x0) / (x1 - x0));
    return min + bmf_clamp_i32(bmf_f32_to_i32(t * (f32)options), 0, options - 1);
}

bmf_rect bmf_ui_present_rect(bmf_rect shown, bmf_rect target, b32 snap, f32 dt) {
    if (snap || shown.w <= 0.0f) return target;
    f32 fast = 1.0f - bmf_expf(-BMF_UI_PRESENT_RATE * dt);
    shown.x = bmf_lerpf(shown.x, target.x, fast);
    shown.y = bmf_lerpf(shown.y, target.y, fast);
    shown.w = bmf_lerpf(shown.w, target.w, fast);
    shown.h = bmf_lerpf(shown.h, target.h, fast);
    return shown;
}

f32 bmf_ui_present_scroll(f32 shown, i32 scroll, b32 snap, f32 dt) {
    f32 fast = 1.0f - bmf_expf(-BMF_UI_PRESENT_RATE * dt);
    f32 next = snap ? (f32)scroll : bmf_lerpf(shown, (f32)scroll, fast);
    if (bmf_fabsf(next - (f32)scroll) < 0.05f) next = (f32)scroll;
    return next;
}

f32 bmf_ui_text_fit(f32 size, f32 width, bmf_str text) {
    f32 w = bmf_text_measure(size, text).x;
    return w > width && w > 0.0f ? size * width / w : size;
}
