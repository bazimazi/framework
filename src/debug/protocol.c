// protocol.c: the control protocol (task 1A-31). Contracts in protocol.h, invariants in
// src/debug/README.md.

// ---------------------------------------------------------------- state
typedef struct protocol_watch {
    char path[BMF_FIELD_NAME_MAX + 32];   // name plus [index]
    u64 last_hash;                        // hash of the last reported value text (or error code)
} protocol_watch;

static struct {
    b32 active;
    b32 running;
    bmf_protocol_output_fn output;
    void* output_user;
    i32 button_hold[BMF_INPUT_MAX_ACTIONS];   // ticks left per BUTTON action held by `press`
    i32 axis_hold[BMF_INPUT_MAX_ACTIONS];     // ticks left per AXIS2 action set by `axis`
    protocol_watch watches[BMF_PROTOCOL_MAX_WATCHES];
    i32 watch_count;
    i32 phys_draw_field;   // `phys draw on`: the physics field's index + 1; 0 = off
} protocol;

// One response or event line is built here (static: no heap, too big for the stack).
static char protocol_response[BMF_PROTOCOL_RESPONSE_MAX];
static char protocol_event[64 * 1024];
static char protocol_value[64 * 1024];   // a watched value, before it goes into an event or response

const char* bmf_protocol_error_code(bmf_protocol_error error) {
    switch (error) {
    case BMF_PROTOCOL_OK: return "ok";
    case BMF_PROTOCOL_UNKNOWN_COMMAND: return "unknown_command";
    case BMF_PROTOCOL_BAD_ARGS: return "bad_args";
    case BMF_PROTOCOL_UNKNOWN_ACTION: return "unknown_action";
    case BMF_PROTOCOL_UNKNOWN_PATH: return "unknown_path";
    case BMF_PROTOCOL_BAD_PATH: return "bad_path";
    case BMF_PROTOCOL_INDEX_OUT_OF_RANGE: return "index_out_of_range";
    case BMF_PROTOCOL_BAD_VALUE: return "bad_value";
    case BMF_PROTOCOL_READ_ONLY: return "read_only";
    case BMF_PROTOCOL_NOT_WATCHED: return "not_watched";
    case BMF_PROTOCOL_TOO_MANY_WATCHES: return "too_many_watches";
    case BMF_PROTOCOL_RESPONSE_TOO_LARGE: return "response_too_large";
    case BMF_PROTOCOL_LINE_TOO_LONG: return "line_too_long";
    case BMF_PROTOCOL_NOT_SUPPORTED: return "not_supported";
    case BMF_PROTOCOL_NOT_IMPLEMENTED: return "not_implemented";
    case BMF_PROTOCOL_RELOAD_REJECTED: return "reload_rejected";
    case BMF_PROTOCOL_IO_FAILED: return "io_failed";
    case BMF_PROTOCOL_RECORD_FAILED: return "record_failed";
    case BMF_PROTOCOL_REPLAY_FAILED: return "replay_failed";
    case BMF_PROTOCOL_UNKNOWN_SNAP: return "unknown_snap";
    case BMF_PROTOCOL_TOO_MANY_SNAPS: return "too_many_snaps";
    case BMF_PROTOCOL_NONFINITE_STATE: return "nonfinite_state";
    case BMF_PROTOCOL_EXPECT_FAILED: return "expect_failed";
    default: return "?";
    }
}

static bmf_protocol_error protocol_from_reflect(bmf_reflect_status status) {
    switch (status) {
    case BMF_REFLECT_OK: return BMF_PROTOCOL_OK;
    case BMF_REFLECT_UNKNOWN_PATH: return BMF_PROTOCOL_UNKNOWN_PATH;
    case BMF_REFLECT_BAD_PATH: return BMF_PROTOCOL_BAD_PATH;
    case BMF_REFLECT_INDEX_OUT_OF_RANGE: return BMF_PROTOCOL_INDEX_OUT_OF_RANGE;
    case BMF_REFLECT_BAD_VALUE: return BMF_PROTOCOL_BAD_VALUE;
    case BMF_REFLECT_READ_ONLY: return BMF_PROTOCOL_READ_ONLY;
    default: return BMF_PROTOCOL_BAD_PATH;
    }
}

static void protocol_write_line(const char* line, i32 length) {
    if (protocol.output) { protocol.output(line, length, protocol.output_user); return; }
    bmf_platform_write(BMF_STREAM_STDOUT, line, length);
    bmf_platform_write(BMF_STREAM_STDOUT, "\n", 1);
    bmf_platform_flush(BMF_STREAM_STDOUT);
}

void bmf_protocol_write_event(const char* line, i32 length) { protocol_write_line(line, length); }

// ---------------------------------------------------------------- lifecycle
void bmf_protocol_begin(bmf_protocol_output_fn output, void* user) {
    bmf_memset(&protocol, 0, sizeof protocol);
    protocol.active = 1;
    protocol.output = output;
    protocol.output_user = user;
}

void bmf_protocol_end(void) {
    if (!protocol.active) return;
    for (i32 a = 0; a < BMF_INPUT_MAX_ACTIONS; a++) {
        if (protocol.button_hold[a] > 0) bmf_input_inject_button(a, 0);
        if (protocol.axis_hold[a] > 0) bmf_input_inject_axis(a, 0, bmf_v2_make(0.0f, 0.0f));
    }
    bmf_memset(&protocol, 0, sizeof protocol);
}

b32 bmf_protocol_running(void) { return protocol.running; }

// ---------------------------------------------------------------- watches
// Adds "value":V (or "error":CODE when the path no longer resolves, e.g. the live count shrank)
// to `w` and returns a hash of what was added.
static u64 protocol_watch_value(const protocol_watch* watch, bmf_json_writer* w) {
    b32 in_present;
    bmf_reflect r = bmf_core_reflect_for(bmf_str_from_cstr(watch->path), &in_present);
    char detail[256];
    bmf_json_writer value;
    bmf_json_init(&value, protocol_value, (i32)sizeof protocol_value);
    bmf_reflect_status status = bmf_reflect_get(&r, bmf_str_from_cstr(watch->path), &value, detail, (i32)sizeof detail);
    i32 start = w->len;
    if (status == BMF_REFLECT_OK) {
        bmf_json_key(w, "value");
        bmf_json_raw(w, protocol_value);
    } else {
        bmf_json_key(w, "error");
        bmf_json_string(w, bmf_reflect_status_code(status));
    }
    return bmf_hash(w->buf + start, w->len - start, 0);
}

void bmf_protocol_after_draw(void) {
    if (!protocol.active || protocol.phys_draw_field == 0) return;
    bmf_reflect r = bmf_core_reflect();
    if (protocol.phys_draw_field > r.field_count) return;   // the game changed (reload)
    const bmf_field* field = &r.fields[protocol.phys_draw_field - 1];
    const bmf_phys_world* world = (const bmf_phys_world*)(r.state + field->offset);
    if (field->type != BMF_FIELD_PHYS || world->magic != PHYS_MAGIC) return;
    bmf_camera camera = bmf_draw2d_layer_camera(0);
    if (camera.space != BMF_CAMERA_WORLD) camera = bmf_camera_world_default();
    bmf_draw_camera_push(255, &camera);
    bmf_phys_debug_draw(world, 255, BMF_PHYS_DRAW_ALL, 1.5f / camera.pixels_per_unit);
    bmf_draw_camera_pop(255);
}

void bmf_protocol_after_tick(void) {
    if (!protocol.active) return;
    for (i32 a = 0; a < BMF_INPUT_MAX_ACTIONS; a++) {
        if (protocol.button_hold[a] > 0 && --protocol.button_hold[a] == 0) bmf_input_inject_button(a, 0);
        if (protocol.axis_hold[a] > 0 && --protocol.axis_hold[a] == 0) bmf_input_inject_axis(a, 0, bmf_v2_make(0.0f, 0.0f));
    }
    for (i32 i = 0; i < protocol.watch_count; i++) {
        protocol_watch* watch = &protocol.watches[i];
        bmf_json_writer w;
        bmf_json_init(&w, protocol_event, (i32)sizeof protocol_event);
        bmf_json_object_begin(&w);
        bmf_json_key(&w, "event"); bmf_json_string(&w, "watch");
        bmf_json_key(&w, "path"); bmf_json_string(&w, watch->path);
        bmf_json_key(&w, "tick"); bmf_json_i64(&w, bmf_core_ctx()->tick);
        u64 hash = protocol_watch_value(watch, &w);
        bmf_json_object_end(&w);
        if (hash == watch->last_hash) continue;
        watch->last_hash = hash;
        protocol_write_line(protocol_event, w.len);
    }
}

// ---------------------------------------------------------------- commands
// A handler gets the arguments after the command name (count within the table's bounds) and a
// writer that already holds {"ok":1 ; it adds its fields, or returns an error with a detail.
typedef bmf_protocol_error (*protocol_handler)(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity);

static b32 protocol_parse_count(bmf_str token, i32 min, i32* out) {
    i32 v;
    if (bmf_parse_i32(token, &v) != BMF_OK || v < min) return 0;
    *out = v;
    return 1;
}

static b32 protocol_parse_finite(bmf_str token, f32* out) {
    f32 v;
    if (bmf_parse_f32(token, &v) != BMF_OK || (bmf_f32_bits(v) & 0x7F800000u) == 0x7F800000u) return 0;
    *out = v;
    return 1;
}

// Finds an action by name and checks its type.
static bmf_protocol_error protocol_find_action(bmf_str name, bmf_action_type type, i32* out, char* detail, i32 detail_capacity) {
    i32 action = bmf_input_action_find(name);
    if (action < 0) {
        bmf_fmt_buf(detail, detail_capacity, "no action '%S'", name);
        return BMF_PROTOCOL_UNKNOWN_ACTION;
    }
    bmf_action_type actual = bmf_input_action_type(action);
    if (actual == BMF_ACTION_AXIS2_SQUARE) actual = BMF_ACTION_AXIS2;   // `axis` drives both kinds (task B-08)
    if (actual != type) {
        bmf_fmt_buf(detail, detail_capacity, "'%S' is not %s action", name, type == BMF_ACTION_BUTTON ? "a button" : "an axis2");
        return BMF_PROTOCOL_UNKNOWN_ACTION;
    }
    *out = action;
    return BMF_PROTOCOL_OK;
}

static bmf_protocol_error protocol_cmd_hello(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    bmf_json_key(w, "bmf"); bmf_json_i64(w, BMF_API_VERSION);
    bmf_json_key(w, "game"); bmf_json_string(w, bmf_core_game()->name);
    bmf_json_key(w, "tick_rate"); bmf_json_i64(w, bmf_core_ctx()->tick_rate);
    return BMF_PROTOCOL_OK;
}

static bmf_protocol_error protocol_cmd_step(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    i32 ticks;
    if (!protocol_parse_count(args[0], 0, &ticks)) return BMF_PROTOCOL_BAD_ARGS;
    bmf_core_step(ticks);
    bmf_json_key(w, "tick"); bmf_json_i64(w, bmf_core_ctx()->tick);
    return BMF_PROTOCOL_OK;
}

static bmf_protocol_error protocol_cmd_run(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    protocol.running = 1;
    bmf_json_key(w, "tick"); bmf_json_i64(w, bmf_core_ctx()->tick);
    bmf_json_key(w, "running"); bmf_json_bool(w, 1);
    return BMF_PROTOCOL_OK;
}

static bmf_protocol_error protocol_cmd_pause(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    protocol.running = 0;
    bmf_json_key(w, "tick"); bmf_json_i64(w, bmf_core_ctx()->tick);
    bmf_json_key(w, "running"); bmf_json_bool(w, 0);
    return BMF_PROTOCOL_OK;
}

static bmf_protocol_error protocol_cmd_press(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    i32 ticks = 1;
    if (count > 1 && !protocol_parse_count(args[1], 1, &ticks)) return BMF_PROTOCOL_BAD_ARGS;
    i32 action;
    bmf_protocol_error e = protocol_find_action(args[0], BMF_ACTION_BUTTON, &action, detail, detail_capacity);
    if (e != BMF_PROTOCOL_OK) return e;
    bmf_input_inject_button(action, 1);
    protocol.button_hold[action] = ticks;
    return BMF_PROTOCOL_OK;
}

static bmf_protocol_error protocol_cmd_axis(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    f32 x, y;
    i32 ticks = 1;
    if (!protocol_parse_finite(args[1], &x) || !protocol_parse_finite(args[2], &y)) return BMF_PROTOCOL_BAD_ARGS;
    if (count > 3 && !protocol_parse_count(args[3], 1, &ticks)) return BMF_PROTOCOL_BAD_ARGS;
    i32 action;
    bmf_protocol_error e = protocol_find_action(args[0], BMF_ACTION_AXIS2, &action, detail, detail_capacity);
    if (e != BMF_PROTOCOL_OK) return e;
    bmf_input_inject_axis(action, 1, bmf_v2_make(x, y));
    protocol.axis_hold[action] = ticks;
    return BMF_PROTOCOL_OK;
}

static bmf_protocol_error protocol_cmd_pointer(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    i32 slot;
    f32 x, y;
    if (!protocol_parse_count(args[0], 0, &slot) || slot >= BMF_INPUT_MAX_POINTERS) return BMF_PROTOCOL_BAD_ARGS;
    if (!protocol_parse_finite(args[1], &x) || !protocol_parse_finite(args[2], &y)) return BMF_PROTOCOL_BAD_ARGS;
    bmf_input_pointer_change change;
    if (bmf_str_eq_cstr(args[3], "down")) change = BMF_INPUT_POINTER_DOWN;
    else if (bmf_str_eq_cstr(args[3], "up")) change = BMF_INPUT_POINTER_UP;
    else if (bmf_str_eq_cstr(args[3], "move")) change = BMF_INPUT_POINTER_MOVE;
    else if (bmf_str_eq_cstr(args[3], "leave")) change = BMF_INPUT_POINTER_LEAVE;   // the mouse left the view (task B-07)
    else return BMF_PROTOCOL_BAD_ARGS;
    b32 world = 1;
    i32 device = 0;   // 0 an injected contact (touch-like), 1 the mouse with its left button, 2 with its right
    for (i32 a = 4; a < count; a++) {
        if (bmf_str_eq_cstr(args[a], "screen")) world = 0;
        else if (bmf_str_eq_cstr(args[a], "world")) world = 1;
        else if (bmf_str_eq_cstr(args[a], "touch")) device = 0;
        else if (bmf_str_eq_cstr(args[a], "mouse")) device = 1;
        else if (bmf_str_eq_cstr(args[a], "mouse_right")) device = 2;
        else return BMF_PROTOCOL_BAD_ARGS;
    }
    if (device == 0) {
        if (change == BMF_INPUT_POINTER_LEAVE) {
            bmf_fmt_buf(detail, detail_capacity, "only the mouse leaves: pointer 0 X Y leave mouse");
            return BMF_PROTOCOL_BAD_ARGS;
        }
        bmf_input_inject_pointer(slot, change, bmf_v2_make(x, y), world);
        return BMF_PROTOCOL_OK;
    }
    if (slot != 0) {
        bmf_fmt_buf(detail, detail_capacity, "the mouse is pointer 0 (id 1)");
        return BMF_PROTOCOL_BAD_ARGS;
    }
    bmf_input_inject_mouse(change, bmf_v2_make(x, y), world, device == 2 ? BMF_MOUSE_BUTTON_RIGHT : BMF_MOUSE_BUTTON_LEFT);
    return BMF_PROTOCOL_OK;
}

// `wheel DX DY` (2-12 friction): mouse wheel notches (+y away from the user, +x right) as the
// platform reports them; whole notches press the BMF_MOUSE_WHEEL_* bindings.
static bmf_protocol_error protocol_cmd_wheel(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    f32 dx, dy;
    if (!protocol_parse_finite(args[0], &dx) || !protocol_parse_finite(args[1], &dy)) return BMF_PROTOCOL_BAD_ARGS;
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = BMF_EVENT_MOUSE_WHEEL;
    event.delta.x = dx;
    event.delta.y = dy;
    bmf_input_event(&event);
    return BMF_PROTOCOL_OK;
}

// `motion DX DY` (task B-21a): relative mouse motion in counts, as the platform reports it (one
// MOUSE_DELTA event): the next tick's bmf_mouse_delta, while focused.
static bmf_protocol_error protocol_cmd_motion(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    f32 dx, dy;
    if (!protocol_parse_finite(args[0], &dx) || !protocol_parse_finite(args[1], &dy)) return BMF_PROTOCOL_BAD_ARGS;
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    event.type = BMF_EVENT_MOUSE_DELTA;
    event.delta.x = dx;
    event.delta.y = dy;
    bmf_input_event(&event);
    return BMF_PROTOCOL_OK;
}

// `focus on|off` (task B-21a): the window gains or loses the keyboard focus, as the platform's
// FOCUS_GAINED / FOCUS_LOST (the platform's releases of held keys before a loss are not sent:
// release them with `key NAME up` first where it matters).
static bmf_protocol_error protocol_cmd_focus(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    if (bmf_str_eq_cstr(args[0], "on")) event.type = BMF_EVENT_FOCUS_GAINED;
    else if (bmf_str_eq_cstr(args[0], "off")) event.type = BMF_EVENT_FOCUS_LOST;
    else return BMF_PROTOCOL_BAD_ARGS;
    bmf_input_event(&event);
    bmf_json_key(w, "focused"); bmf_json_i64(w, (bmf_input_aux_flags() & BMF_INPUT_AUX_UNFOCUSED) ? 0 : 1);
    return BMF_PROTOCOL_OK;
}

// `capture [on|off]` (task B-21a): with on/off, the platform's answer to a capture request
// (MOUSE_CAPTURED: it holds the mouse now, taken only while focused; MOUSE_RELEASED: it ended,
// as Escape in a browser, which drops the game's request); without, the state as the next tick
// will see it, the game's standing request and the motion waiting for the next tick (counts).
static bmf_protocol_error protocol_cmd_capture(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    if (count == 1) {
        bmf_event event;
        bmf_memset(&event, 0, sizeof event);
        if (bmf_str_eq_cstr(args[0], "on")) event.type = BMF_EVENT_MOUSE_CAPTURED;
        else if (bmf_str_eq_cstr(args[0], "off")) event.type = BMF_EVENT_MOUSE_RELEASED;
        else return BMF_PROTOCOL_BAD_ARGS;
        bmf_input_event(&event);
    }
    u8 flags = bmf_input_aux_flags();
    bmf_json_key(w, "focused"); bmf_json_i64(w, (flags & BMF_INPUT_AUX_UNFOCUSED) ? 0 : 1);
    bmf_json_key(w, "captured"); bmf_json_i64(w, (flags & BMF_INPUT_AUX_CAPTURED) ? 1 : 0);
    bmf_json_key(w, "requested"); bmf_json_i64(w, bmf_input_capture_requested());
    bmf_v2 motion = bmf_input_pending_motion();
    bmf_json_key(w, "motion");
    bmf_json_array_begin(w);
    bmf_json_f32(w, motion.x);
    bmf_json_f32(w, motion.y);
    bmf_json_array_end(w);
    return BMF_PROTOCOL_OK;
}

static bmf_protocol_error protocol_cmd_key(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    bmf_key key = bmf_key_from_name(args[0]);
    if (key == BMF_KEY_NONE) {
        bmf_fmt_buf(detail, detail_capacity, "no key '%S' (names like a, 1, space, left_shift, f12, in any case)", args[0]);
        return BMF_PROTOCOL_BAD_ARGS;
    }
    bmf_event event;
    bmf_memset(&event, 0, sizeof event);
    if (bmf_str_eq_cstr(args[1], "down")) event.type = BMF_EVENT_KEY_DOWN;
    else if (bmf_str_eq_cstr(args[1], "up")) event.type = BMF_EVENT_KEY_UP;
    else return BMF_PROTOCOL_BAD_ARGS;
    event.key.key = key;
    bmf_input_event(&event);
    return BMF_PROTOCOL_OK;
}

static bmf_protocol_error protocol_cmd_get(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    b32 in_present;
    bmf_reflect r = bmf_core_reflect_for(args[0], &in_present);   // the state's field, else the presentation block's (2-01)
    bmf_json_key(w, "path"); bmf_json_str(w, args[0]);
    bmf_json_key(w, "value");
    return protocol_from_reflect(bmf_reflect_get(&r, args[0], w, detail, detail_capacity));
}

static bmf_protocol_error protocol_cmd_set(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    b32 in_present;
    bmf_reflect r = bmf_core_reflect_for(args[0], &in_present);
    bmf_reflect_status status = bmf_reflect_set(&r, args[0], args + 1, count - 1, detail, detail_capacity);
    if (status != BMF_REFLECT_OK) return protocol_from_reflect(status);
    // The state changed outside a tick: recordings must carry the write (replay.h, record 0x03).
    // The presentation block is not recorded (2-01).
    if (!in_present) {
        bmf_reflect_target target;
        bmf_reflect_resolve(&r, args[0], &target, detail, detail_capacity);
        i32 offset, size;
        bmf_reflect_target_bytes(&r, target, &offset, &size);
        bmf_replay_note_state_write(offset, size);
    }
    bmf_json_key(w, "path"); bmf_json_str(w, args[0]);
    bmf_json_key(w, "value");
    return protocol_from_reflect(bmf_reflect_get(&r, args[0], w, detail, detail_capacity));
}

// expect PATH VALUE... (task 1B-63): the value text `get PATH` prints must equal the arguments after
// PATH joined by one space. A match is recorded (replay.h record 0x04) for --replay --verify.
static bmf_protocol_error protocol_cmd_expect(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    char expected_text[BMF_PROTOCOL_LINE_MAX];
    i32 expected_length = 0;
    for (i32 a = 1; a < count; a++)
        expected_length += bmf_fmt_buf(expected_text + expected_length, (i32)sizeof expected_text - expected_length, a > 1 ? " %S" : "%S", args[a]);
    bmf_str expected = bmf_str_make(expected_text, expected_length);   // shorter than the request line
    static char actual_text[BMF_REPLAY_EXPECT_VALUE_MAX + 1];
    bmf_json_writer value;
    bmf_json_init(&value, actual_text, BMF_REPLAY_EXPECT_VALUE_MAX);   // one byte left for the NUL
    b32 in_present;
    bmf_reflect r = bmf_core_reflect_for(args[0], &in_present);
    bmf_reflect_status status = bmf_reflect_get(&r, args[0], &value, detail, detail_capacity);
    if (status != BMF_REFLECT_OK) return protocol_from_reflect(status);
    if (value.overflow || args[0].len > BMF_REPLAY_EXPECT_PATH_MAX) {
        bmf_fmt_buf(detail, detail_capacity, "'%S': expectations take paths up to %i bytes and values up to %i bytes (expect an element: PATH[i])",
                    args[0], (i32)BMF_REPLAY_EXPECT_PATH_MAX, (i32)BMF_REPLAY_EXPECT_VALUE_MAX);
        return BMF_PROTOCOL_BAD_ARGS;
    }
    actual_text[value.len] = 0;
    bmf_str actual = bmf_str_make(actual_text, value.len);
    if (!bmf_str_eq(actual, expected)) {
        bmf_fmt_buf(detail, detail_capacity, "%S: expected %S, actual %S", args[0], expected, actual);
        return BMF_PROTOCOL_EXPECT_FAILED;
    }
    bmf_replay_note_expect(args[0], actual);
    bmf_json_key(w, "path"); bmf_json_str(w, args[0]);
    bmf_json_key(w, "value"); bmf_json_raw(w, actual_text);
    return BMF_PROTOCOL_OK;
}

static bmf_protocol_error protocol_cmd_dump(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    bmf_reflect r = bmf_core_reflect();
    bmf_json_key(w, "fields");
    bmf_reflect_dump(&r, count > 0 ? args[0] : bmf_str_make(0, 0), w);
    if (bmf_core_present()) {   // the presentation block's fields (2-01)
        bmf_reflect present = bmf_core_reflect_present();
        bmf_json_key(w, "present");
        bmf_reflect_dump(&present, count > 0 ? args[0] : bmf_str_make(0, 0), w);
    }
    return BMF_PROTOCOL_OK;
}

static i32 protocol_watch_find(bmf_str path) {
    for (i32 i = 0; i < protocol.watch_count; i++)
        if (bmf_str_eq_cstr(path, protocol.watches[i].path)) return i;
    return -1;
}

static bmf_protocol_error protocol_cmd_watch(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    b32 in_present;
    bmf_reflect r = bmf_core_reflect_for(args[0], &in_present);
    bmf_reflect_target target;
    bmf_reflect_status status = bmf_reflect_resolve(&r, args[0], &target, detail, detail_capacity);
    if (status != BMF_REFLECT_OK) return protocol_from_reflect(status);
    i32 index = protocol_watch_find(args[0]);
    if (index < 0) {
        if (protocol.watch_count >= BMF_PROTOCOL_MAX_WATCHES) {
            bmf_fmt_buf(detail, detail_capacity, "at most %i watches", (i32)BMF_PROTOCOL_MAX_WATCHES);
            return BMF_PROTOCOL_TOO_MANY_WATCHES;
        }
        if (args[0].len >= (i32)sizeof protocol.watches[0].path) return BMF_PROTOCOL_BAD_ARGS;   // resolve already bounds names
        index = protocol.watch_count++;
        protocol_watch* watch = &protocol.watches[index];
        bmf_memcpy(watch->path, args[0].ptr, args[0].len);
        watch->path[args[0].len] = 0;
    }
    bmf_json_key(w, "path"); bmf_json_str(w, args[0]);
    protocol.watches[index].last_hash = protocol_watch_value(&protocol.watches[index], w);
    return BMF_PROTOCOL_OK;
}

static bmf_protocol_error protocol_cmd_unwatch(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    i32 index = protocol_watch_find(args[0]);
    if (index < 0) {
        bmf_fmt_buf(detail, detail_capacity, "'%S' is not watched", args[0]);
        return BMF_PROTOCOL_NOT_WATCHED;
    }
    for (i32 i = index; i + 1 < protocol.watch_count; i++) protocol.watches[i] = protocol.watches[i + 1];   // events keep watch order
    protocol.watch_count--;
    bmf_json_key(w, "path"); bmf_json_str(w, args[0]);
    return BMF_PROTOCOL_OK;
}

static bmf_protocol_error protocol_cmd_reload(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
#if defined(BMF_GAME_LINK_DLL)
    bmf_core_swap_result result = bmf_core_dll_reload(detail, detail_capacity);
    if (result == BMF_CORE_SWAP_REJECTED) return BMF_PROTOCOL_RELOAD_REJECTED;
    bmf_json_key(w, "state"); bmf_json_string(w, result == BMF_CORE_SWAP_KEPT ? "kept" : "reset");
    bmf_json_key(w, "tick"); bmf_json_i64(w, bmf_core_ctx()->tick);
    return BMF_PROTOCOL_OK;
#else
    bmf_fmt_buf(detail, detail_capacity, "reload needs the debug build, where the game is a DLL (D-13)");
    return BMF_PROTOCOL_NOT_SUPPORTED;
#endif
}

// A `shot` whose readback is still in flight (WebGPU).
static struct {
    b32 deferred;
    i64 tick;
} protocol_shot;

static bmf_protocol_error protocol_cmd_shot(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    if (count == 2) return BMF_PROTOCOL_BAD_ARGS;
    i32 width = 0, height = 0;
    if (count == 3 && (!protocol_parse_count(args[1], 1, &width) || !protocol_parse_count(args[2], 1, &height))) return BMF_PROTOCOL_BAD_ARGS;
    char path[BMF_PLATFORM_PATH_MAX];
    if (args[0].len >= (i32)sizeof path) return BMF_PROTOCOL_BAD_ARGS;
    bmf_memcpy(path, args[0].ptr, args[0].len);
    path[args[0].len] = 0;
    i32 out_width = 0, out_height = 0;
    i64 bytes = 0;
    bmf_err err = bmf_shot_begin(path, width, height, detail, detail_capacity);
    if (err == BMF_OK) err = bmf_shot_finish(&out_width, &out_height, &bytes, detail, detail_capacity);
    if (err == BMF_ERR_PENDING) {
        // WebGPU: the pixels come back after later frames. The response is written then
        // (protocol_shot_poll), and no other request runs before it, so responses keep their order.
        protocol_shot.deferred = 1;
        protocol_shot.tick = bmf_core_ctx()->tick;
        return BMF_PROTOCOL_OK;
    }
    if (err == BMF_ERR_UNSUPPORTED) return BMF_PROTOCOL_NOT_SUPPORTED;
    if (err == BMF_ERR_IO) return BMF_PROTOCOL_IO_FAILED;
    if (err != BMF_OK) return BMF_PROTOCOL_BAD_ARGS;
    bmf_json_key(w, "path"); bmf_json_string(w, path);
    bmf_json_key(w, "width"); bmf_json_i64(w, out_width);
    bmf_json_key(w, "height"); bmf_json_i64(w, out_height);
    bmf_json_key(w, "bytes"); bmf_json_i64(w, bytes);
    bmf_json_key(w, "tick"); bmf_json_i64(w, bmf_core_ctx()->tick);
    return BMF_PROTOCOL_OK;
}

// Copies a token into a NUL-terminated path buffer; 0 when it does not fit.
static b32 protocol_path(bmf_str token, char* path, i32 capacity) {
    if (token.len >= capacity) return 0;
    bmf_memcpy(path, token.ptr, token.len);
    path[token.len] = 0;
    return 1;
}

static bmf_protocol_error protocol_cmd_record(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    char path[BMF_PLATFORM_PATH_MAX];
    if (bmf_str_eq_cstr(args[0], "start") && count == 2) {
        if (!protocol_path(args[1], path, (i32)sizeof path)) return BMF_PROTOCOL_BAD_ARGS;
        if (bmf_replay_record_start(path, detail, detail_capacity) != BMF_OK) return BMF_PROTOCOL_RECORD_FAILED;
        bmf_json_key(w, "path"); bmf_json_string(w, path);
        bmf_json_key(w, "tick"); bmf_json_i64(w, bmf_core_ctx()->tick);
        return BMF_PROTOCOL_OK;
    }
    if (bmf_str_eq_cstr(args[0], "stop") && count == 1) {
        i64 ticks = 0, bytes = 0;
        i32 checkpoints = 0;
        bmf_err err = bmf_replay_record_stop(&ticks, &bytes, &checkpoints, detail, detail_capacity);
        if (err == BMF_ERR_IO) return BMF_PROTOCOL_IO_FAILED;
        if (err != BMF_OK) return BMF_PROTOCOL_RECORD_FAILED;
        bmf_json_key(w, "ticks"); bmf_json_i64(w, ticks);
        bmf_json_key(w, "bytes"); bmf_json_i64(w, bytes);
        bmf_json_key(w, "checkpoints"); bmf_json_i64(w, checkpoints);
        return BMF_PROTOCOL_OK;
    }
    return BMF_PROTOCOL_BAD_ARGS;
}

static bmf_protocol_error protocol_cmd_replay(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    char path[BMF_PLATFORM_PATH_MAX];
    if (!protocol_path(args[0], path, (i32)sizeof path)) return BMF_PROTOCOL_BAD_ARGS;
    bmf_replay_header h;
    if (bmf_replay_peek(path, &h, detail, detail_capacity) != BMF_OK) return BMF_PROTOCOL_REPLAY_FAILED;
    if (bmf_replay_play_begin(path, 1, detail, detail_capacity) != BMF_OK) return BMF_PROTOCOL_REPLAY_FAILED;
    bmf_json_key(w, "path"); bmf_json_string(w, path);
    bmf_json_key(w, "start_tick"); bmf_json_i64(w, h.start_tick);
    bmf_json_key(w, "end_tick"); bmf_json_i64(w, h.end_tick);
    bmf_json_key(w, "checkpoints"); bmf_json_i64(w, h.checkpoint_count);
    return BMF_PROTOCOL_OK;
}

static bmf_protocol_error protocol_cmd_hash(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    u64 hash = 0;
    char path[BMF_FIELD_NAME_MAX + 32];
    if (!bmf_snap_hash(&hash, path, (i32)sizeof path)) {
        bmf_fmt_buf(detail, detail_capacity, "'%s' is NaN or Inf at tick %li: never allowed in the state (D-37 rule 11)", path, bmf_core_ctx()->tick);
        return BMF_PROTOCOL_NONFINITE_STATE;
    }
    char hex[20];
    bmf_fmt_buf(hex, (i32)sizeof hex, "%016lx", hash);
    bmf_json_key(w, "tick"); bmf_json_i64(w, bmf_core_ctx()->tick);
    bmf_json_key(w, "hash"); bmf_json_string(w, hex);
    return BMF_PROTOCOL_OK;
}

// restart (task 2-06): init again on a zeroed state with the same seed and flags (a --save file is
// read again), the tick going on; recorded as a restart record, so replays play it back without
// init or the save file. Not while a replay plays (its records drive the state).
static bmf_protocol_error protocol_cmd_restart(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    if (bmf_replay_playing()) {
        bmf_fmt_buf(detail, detail_capacity, "a replay is playing: restart drives the state only in a live run");
        return BMF_PROTOCOL_NOT_SUPPORTED;
    }
    bmf_core_restart();
    bmf_replay_note_restart();
    bmf_json_key(w, "tick"); bmf_json_i64(w, bmf_core_ctx()->tick);
    bmf_json_key(w, "restarts"); bmf_json_i64(w, bmf_core_get_stats().restarts);
    return BMF_PROTOCOL_OK;
}

static bmf_protocol_error protocol_cmd_snap(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    bmf_snap_status status;
    if (bmf_str_eq_cstr(args[0], "save")) status = bmf_snap_save(args[1], detail, detail_capacity);
    else if (bmf_str_eq_cstr(args[0], "load")) {
        i64 tick = 0;
        status = bmf_snap_load(args[1], &tick, detail, detail_capacity);
    } else return BMF_PROTOCOL_BAD_ARGS;
    if (status == BMF_SNAP_UNKNOWN) return BMF_PROTOCOL_UNKNOWN_SNAP;
    if (status == BMF_SNAP_FULL) return BMF_PROTOCOL_TOO_MANY_SNAPS;
    if (status == BMF_SNAP_NO_MEMORY) return BMF_PROTOCOL_NOT_SUPPORTED;
    if (status != BMF_SNAP_OK) return BMF_PROTOCOL_BAD_ARGS;
    bmf_json_key(w, "name"); bmf_json_str(w, args[1]);
    bmf_json_key(w, "tick"); bmf_json_i64(w, bmf_core_ctx()->tick);
    return BMF_PROTOCOL_OK;
}

// A `profile` report waiting for the GPU pass times of its frames (task 2-40): on the web they come
// back between animation frames. The response is written up to its "gpu" object at once (so the
// frames that run meanwhile change nothing in it) and finished by protocol_profile_poll; no other
// request runs before it, so responses keep their order. The writer still points at
// protocol_response, which nothing else writes meanwhile.
// On the web a long `profile N` (task 2-06) runs spread over animation frames: at most
// PROTOCOL_PROFILE_WEB_CHUNK frames per poll, each chunk only once no earlier frame is in flight
// (or after PROTOCOL_PROFILE_WAIT_NS), so its frames are timed instead of dropped (one synchronous
// burst could keep only BMF_GPU_TIMING_FRAMES in flight). The engine renders no frames of its own
// meanwhile (bmf_protocol_profiling), so the window holds exactly the N frames.
static const i64 PROTOCOL_PROFILE_WAIT_NS = 5000000000ll;   // then the report says how many are still pending
enum { PROTOCOL_PROFILE_WEB_CHUNK = BMF_GPU_TIMING_FRAMES / 2 };
static struct {
    b32 deferred;
    i64 started_ns;            // when the wait for GPU results (or for ring room) began
    i32 ticks;                 // the request's N
    i32 ticks_left;            // web: frames of the window still to run (0 once all ran)
    bmf_json_writer writer;
} protocol_profile;

static void protocol_write_error(bmf_protocol_error error, const char* detail);   // below, with the dispatch

// Runs the next chunk of a spread web `profile` (above) and, after the last one, writes the report
// up to its "gpu" object. Returns 1 while the response is not complete (frames to run, or GPU
// results to wait for).
static b32 protocol_profile_web_step(void) {
    // The ring is free once nothing is in flight: results come back and are popped in frame order,
    // so one late frame holds the slots of every later one, back or not.
    if (bmf_profile_gpu_pending() > 0 && bmf_platform_time_ns() - protocol_profile.started_ns < PROTOCOL_PROFILE_WAIT_NS) return 1;
    i32 frames = protocol_profile.ticks_left < PROTOCOL_PROFILE_WEB_CHUNK ? protocol_profile.ticks_left : PROTOCOL_PROFILE_WEB_CHUNK;
    bmf_core_step_frames(frames);
    protocol_profile.ticks_left -= frames;
    protocol_profile.started_ns = bmf_platform_time_ns();
    if (protocol_profile.ticks_left > 0) return 1;
    bmf_json_writer* w = &protocol_profile.writer;
    bmf_json_key(w, "tick"); bmf_json_i64(w, bmf_core_ctx()->tick);
    bmf_json_key(w, "ticks"); bmf_json_i64(w, protocol_profile.ticks);
    bmf_profile_write_report(w);
    return bmf_profile_gpu_end_window() > 0;   // results still in flight: protocol_profile_poll finishes it
}

static bmf_protocol_error protocol_cmd_profile(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    i32 ticks = 0;
    if (!protocol_parse_count(args[0], 0, &ticks)) return BMF_PROTOCOL_BAD_ARGS;
    if (ticks > 0) {
        bmf_profile_window_reset();   // the report covers exactly these ticks
        if (BMF_OS_WEB && bmf_core_display_is_open() && bmf_gpu_timing_get_info().available && ticks > PROTOCOL_PROFILE_WEB_CHUNK) {
            protocol_profile.deferred = 1;   // spread over animation frames (task 2-06)
            protocol_profile.ticks = ticks;
            protocol_profile.ticks_left = ticks;
            protocol_profile.started_ns = bmf_platform_time_ns();
            protocol_profile.writer = *w;
            protocol_profile_web_step();   // the first chunk when the ring has room (else a later poll); always continues in polls
            return BMF_PROTOCOL_OK;
        }
        if (bmf_core_display_is_open()) bmf_core_step_frames(ticks);   // a frame per tick: draw zones measured (2-05)
        else bmf_core_step(ticks);
    }
    protocol_profile.ticks_left = 0;
    bmf_json_key(w, "tick"); bmf_json_i64(w, bmf_core_ctx()->tick);
    bmf_json_key(w, "ticks"); bmf_json_i64(w, ticks);
    bmf_profile_write_report(w);
    if (bmf_profile_gpu_end_window() > 0) {   // natively it waited already: the web
        protocol_profile.deferred = 1;
        protocol_profile.started_ns = bmf_platform_time_ns();
        protocol_profile.writer = *w;
        return BMF_PROTOCOL_OK;
    }
    bmf_profile_write_gpu(w);
    bmf_profile_window_reset();       // `profile 0` later reports what happened since this one
    return BMF_PROTOCOL_OK;
}

b32 bmf_protocol_profiling(void) { return protocol_profile.deferred && protocol_profile.ticks_left > 0; }

// Finishes a deferred `profile` once its frames' GPU results are back (or after
// PROTOCOL_PROFILE_WAIT_NS). Returns 1 while it is still waiting.
static b32 protocol_profile_poll(void) {
    if (!protocol_profile.deferred) return 0;
    if (protocol_profile.ticks_left > 0) {   // a spread web profile: run its next chunk
        if (protocol_profile_web_step()) return 1;
    }
    if (bmf_profile_gpu_pending() > 0 && bmf_platform_time_ns() - protocol_profile.started_ns < PROTOCOL_PROFILE_WAIT_NS) return 1;
    protocol_profile.deferred = 0;
    bmf_json_writer* w = &protocol_profile.writer;
    bmf_profile_write_gpu(w);
    bmf_profile_window_reset();
    bmf_json_object_end(w);
    if (w->overflow) {
        char detail[128];
        bmf_fmt_buf(detail, (i32)sizeof detail, "the response is over %i bytes", (i32)BMF_PROTOCOL_RESPONSE_MAX);
        protocol_write_error(BMF_PROTOCOL_RESPONSE_TOO_LARGE, detail);
        return 0;
    }
    protocol_write_line(protocol_response, w->len);
    return 0;
}

// `audio` (task 1B-62): the stream (platform audio stats) and the mixer, so an agent can check
// sound without hearing it. Mixer counters are written by the audio side; each is read whole.
// `audio export ID PATH` (task 2-05): the sound under ID (an asset or a bmf_sfx_bind sound) as a
// 16-bit PCM WAV file, so an agent can listen to it or analyze it elsewhere. Music (ADPCM, task
// 2-30) is decoded block by block with the mixer's decoder into the export arena (address space
// of its own, reserved on first use and grown like the shot arena; never the game's budget).
// The response's pcm_hash (bmf_hash of the WAV's sample bytes) is the decoder hash `build test`
// compares between win64 and wasm.
static bmf_arena protocol_export_arena;

static bmf_protocol_error protocol_audio_export(const bmf_str* args, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    i32 id = 0;
    char path[BMF_PLATFORM_PATH_MAX];
    if (bmf_parse_i32(args[1], &id) != BMF_OK || id < 0 || !protocol_path(args[2], path, (i32)sizeof path)) return BMF_PROTOCOL_BAD_ARGS;
    bmf_mixer_sound sound = bmf_core_sound_get((u32)id);
    if (sound.frame_count <= 0) {
        bmf_fmt_buf(detail, detail_capacity, "no sound under id %i (asset ids from assets.h, bound ids from bmf_sfx_bind)", id);
        return BMF_PROTOCOL_BAD_VALUE;
    }
    const i16* samples = sound.samples;
    if (sound.adpcm) {
        i64 needed = (i64)sound.frame_count * sound.channel_count * 2 + 64;
        if (protocol_export_arena.reserved < needed) {
            i64 size = needed > (16ll << 20) ? needed : (16ll << 20);
            size = (size + BMF_PAGE_GRANULE - 1) / BMF_PAGE_GRANULE * BMF_PAGE_GRANULE;
            u8* base = (u8*)bmf_platform_reserve(size + BMF_PAGE_GRANULE);   // plus a guard granule; an older, smaller range stays unused
            if (!base) {
                bmf_fmt_buf(detail, detail_capacity, "no address space for %li bytes of decoded music", needed);
                return BMF_PROTOCOL_NOT_SUPPORTED;
            }
            bmf_arena_init(&protocol_export_arena, "audio_export", base, size);
        }
        bmf_arena_reset(&protocol_export_arena);
        i16* decoded = (i16*)bmf_arena_push(&protocol_export_arena, needed);
        i32 blocks = bmf_adpcm_block_count(sound.frame_count);
        for (i32 b = 0; b < blocks; b++)
            bmf_adpcm_decode_block(sound.adpcm, sound.frame_count, sound.channel_count, b, decoded + (i64)b * BMF_ADPCM_BLOCK_FRAMES * sound.channel_count);
        samples = decoded;
    }
    // RIFF/WAVE header, little-endian: "fmt " PCM 16-bit, then "data".
    u32 data_bytes = (u32)sound.frame_count * (u32)sound.channel_count * 2u;
    u32 block = (u32)sound.channel_count * 2u;
    u32 fields[11] = {
        0x46464952u, 36u + data_bytes, 0x45564157u,                 // "RIFF", size, "WAVE"
        0x20746d66u, 16u, 1u | (u32)sound.channel_count << 16,     // "fmt ", 16, PCM | channels
        (u32)sound.sample_rate, (u32)sound.sample_rate * block,     // rate, bytes per second
        block | 16u << 16,                                          // block align | bits per sample
        0x61746164u, data_bytes,                                    // "data", size
    };
    const void* parts[2] = { fields, samples };
    i64 sizes[2] = { (i64)sizeof fields, (i64)data_bytes };
    if (bmf_platform_file_write_atomic_parts(path, parts, sizes, 2) != BMF_OK) {
        bmf_fmt_buf(detail, detail_capacity, "could not write '%s'", path);
        return BMF_PROTOCOL_IO_FAILED;
    }
    bmf_json_key(w, "path"); bmf_json_string(w, path);
    bmf_json_key(w, "id"); bmf_json_i64(w, id);
    bmf_json_key(w, "frames"); bmf_json_i64(w, sound.frame_count);
    bmf_json_key(w, "channels"); bmf_json_i64(w, sound.channel_count);
    bmf_json_key(w, "sample_rate"); bmf_json_i64(w, sound.sample_rate);
    bmf_json_key(w, "bytes"); bmf_json_i64(w, (i64)sizeof fields + data_bytes);
    char hex[20];
    bmf_fmt_buf(hex, (i32)sizeof hex, "%016lx", bmf_hash(samples, (i64)data_bytes, 0));
    bmf_json_key(w, "codec"); bmf_json_string(w, sound.adpcm ? "adpcm4" : "pcm16");
    bmf_json_key(w, "pcm_hash"); bmf_json_string(w, hex);
    return BMF_PROTOCOL_OK;
}

// `audio preset NAME` (2-10 friction): a bmf_sfx_preset's field values, to change one field
// knowing the rest (API.md does not list them).
static bmf_protocol_error protocol_audio_preset(bmf_str name, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    i32 found = -1;
    for (i32 p = 0; p < BMF_SFX_PRESET_COUNT; p++)
        if (bmf_str_eq_cstr(name, bmf_sfx_preset_name((bmf_sfx_preset_id)p))) found = p;
    if (found < 0) {
        bmf_fmt_buf(detail, detail_capacity, "no preset '%S' (jump, coin, hit, explosion, power_up, ...: bmf_sfx_preset_name)", name);
        return BMF_PROTOCOL_BAD_VALUE;
    }
    bmf_sfx_desc d = bmf_sfx_preset((bmf_sfx_preset_id)found);
    static const char* const waves[BMF_SFX_WAVE_COUNT] = { "square", "saw", "sine", "triangle", "noise" };
    bmf_json_key(w, "preset"); bmf_json_str(w, name);
    bmf_json_key(w, "wave"); bmf_json_string(w, (u32)d.wave < BMF_SFX_WAVE_COUNT ? waves[d.wave] : "?");
    const char* names[] = { "gain", "attack", "decay", "sustain_level", "sustain", "release", "frequency", "slide", "delta_slide", "jump",
                            "jump_time", "vibrato_depth", "vibrato_rate", "duty", "duty_sweep", "lowpass", "lowpass_sweep",
                            "lowpass_resonance", "highpass", "highpass_sweep", "repeat", "attack_curve", "decay_curve", "release_curve",
                            "bandpass", "bandpass_sweep", "bandpass_q" };
    const f32 values[] = { d.gain, d.attack, d.decay, d.sustain_level, d.sustain, d.release, d.frequency, d.slide, d.delta_slide, d.jump,
                           d.jump_time, d.vibrato_depth, d.vibrato_rate, d.duty, d.duty_sweep, d.lowpass, d.lowpass_sweep,
                           d.lowpass_resonance, d.highpass, d.highpass_sweep, d.repeat, d.attack_curve, d.decay_curve, d.release_curve,
                           d.bandpass, d.bandpass_sweep, d.bandpass_q };
    for (i32 i = 0; i < (i32)(sizeof values / sizeof values[0]); i++) { bmf_json_key(w, names[i]); bmf_json_f32(w, values[i]); }
    bmf_json_key(w, "seed"); bmf_json_u64(w, d.seed);
    return BMF_PROTOCOL_OK;
}

static bmf_protocol_error protocol_cmd_audio(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    if (count > 0) {
        if (count == 2 && bmf_str_eq_cstr(args[0], "preset")) return protocol_audio_preset(args[1], w, detail, detail_capacity);
        if (count != 3 || !bmf_str_eq_cstr(args[0], "export")) return BMF_PROTOCOL_BAD_ARGS;
        return protocol_audio_export(args, w, detail, detail_capacity);
    }
    static const char* const modes[] = { "closed", "null", "low_latency", "shared", "web", "pipewire", "alsa", "aaudio", "coreaudio" };
    bmf_audio_stats a = bmf_platform_audio_stats();
    // The mixer's counters belong to the open stream (reset when one opens): none while closed.
    static const bmf_mixer_stats closed_mixer;
    const bmf_mixer_stats* m = a.mode == BMF_AUDIO_MODE_CLOSED ? &closed_mixer : &bmf_core_audio_mixer()->stats;
    bmf_core_stats c = bmf_core_get_stats();
    bmf_json_key(w, "mode"); bmf_json_string(w, (u32)a.mode < (u32)(sizeof modes / sizeof modes[0]) ? modes[a.mode] : "unknown");
    bmf_json_key(w, "device_rate"); bmf_json_i64(w, a.device_rate);
    bmf_json_key(w, "device_channels"); bmf_json_i64(w, a.device_channels);
    bmf_json_key(w, "period_frames"); bmf_json_i64(w, a.period_frames);
    bmf_json_key(w, "buffer_frames"); bmf_json_i64(w, a.buffer_frames);
    bmf_json_key(w, "frames_rendered"); bmf_json_i64(w, a.frames_rendered);
    bmf_json_key(w, "underruns"); bmf_json_i64(w, a.underruns);
    bmf_json_key(w, "opens"); bmf_json_i64(w, a.opens);
    bmf_json_key(w, "voices_playing"); bmf_json_i64(w, bmf_atomic_load_i32(&m->voices_playing));
    bmf_json_key(w, "plays"); bmf_json_i64(w, bmf_atomic_load_i64(&m->plays));
    bmf_json_key(w, "voices_stolen"); bmf_json_i64(w, bmf_atomic_load_i64(&m->voices_stolen));
    bmf_json_key(w, "plays_dropped"); bmf_json_i64(w, bmf_atomic_load_i64(&m->plays_dropped));
    bmf_json_key(w, "commands_dropped"); bmf_json_i64(w, bmf_atomic_load_i64(&m->commands_dropped));
    bmf_json_key(w, "music_blocks"); bmf_json_i64(w, bmf_atomic_load_i64(&m->adpcm_blocks));   // ADPCM blocks decoded (task 2-30)
    bmf_json_key(w, "sfx_played"); bmf_json_i64(w, c.sfx_played);
    bmf_json_key(w, "sfx_silent"); bmf_json_i64(w, c.sfx_silent);
    bmf_json_key(w, "sfx_dropped"); bmf_json_i64(w, c.sfx_dropped);
    return BMF_PROTOCOL_OK;
}

static bmf_protocol_error protocol_cmd_mem(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    bmf_profile_write_mem(w);
    return BMF_PROTOCOL_OK;
}

static bmf_protocol_error protocol_cmd_log(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    bmf_log_level min = BMF_LOG_DEBUG;
    if (count == 1) {
        i32 found = -1;
        for (i32 l = 0; l < BMF_LOG_LEVEL_COUNT; l++)
            if (bmf_str_eq_cstr(args[0], bmf_log_level_name((bmf_log_level)l))) found = l;
        if (found < 0) {
            bmf_fmt_buf(detail, detail_capacity, "no log level '%S' (debug, info, warn, error)", args[0]);
            return BMF_PROTOCOL_BAD_ARGS;
        }
        min = (bmf_log_level)found;
    }
    bmf_log_drain(w, min);
    return BMF_PROTOCOL_OK;
}

static bmf_protocol_error protocol_cmd_quit(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    bmf_core_request_quit();
    return BMF_PROTOCOL_OK;
}

// `phys query ray X Y DX DY [FIELD]`, `phys query point X Y [FIELD]`, `phys query aabb MINX MINY
// MAXX MAXY [FIELD]` (task 1B-09): the world queries of bmf.h on a BMF_FIELD_PHYS field (the first one
// unless FIELD names one), with a filter that sees every shape. Answers {"field", "count" (all
// matches), "hits": [{shape, body, point, normal, fraction}...]} for rays, {"field", "count",
// "shapes": [handle...]} for points and boxes; at most 64 listed, in the queries' order.
enum { PROTOCOL_PHYS_QUERY_MAX = 64 };

static bmf_protocol_error protocol_cmd_phys(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    if (bmf_str_eq_cstr(args[0], "draw")) {
        // `phys draw on [FIELD]` / `phys draw off` (task 1B-11): the overlay of bmf_protocol_after_draw.
        if (count == 2 && bmf_str_eq_cstr(args[1], "off")) {
            protocol.phys_draw_field = 0;
            bmf_json_key(w, "draw"); bmf_json_bool(w, 0);
            return BMF_PROTOCOL_OK;
        }
        if (!bmf_str_eq_cstr(args[1], "on") || count > 3) return BMF_PROTOCOL_BAD_ARGS;
        bmf_reflect r = bmf_core_reflect();
        i32 found = -1;
        for (i32 f = 0; f < r.field_count && found < 0; f++)
            if (r.fields[f].type == BMF_FIELD_PHYS && (count == 2 || bmf_str_eq_cstr(args[2], r.fields[f].name))) found = f;
        if (found < 0) {
            if (count == 3) bmf_fmt_buf(detail, detail_capacity, "no physics field '%S'", args[2]);
            else bmf_fmt_buf(detail, detail_capacity, "the game has no physics field (BMF_FIELD_PHYS)");
            return BMF_PROTOCOL_UNKNOWN_PATH;
        }
        protocol.phys_draw_field = found + 1;
        bmf_json_key(w, "draw"); bmf_json_bool(w, 1);
        bmf_json_key(w, "field"); bmf_json_string(w, r.fields[found].name);
        return BMF_PROTOCOL_OK;
    }
    if (!bmf_str_eq_cstr(args[0], "query") || count < 2) return BMF_PROTOCOL_BAD_ARGS;
    i32 numbers = bmf_str_eq_cstr(args[1], "ray") ? 4 : bmf_str_eq_cstr(args[1], "point") ? 2 : bmf_str_eq_cstr(args[1], "aabb") ? 4 : -1;
    if (numbers < 0 || (count != 2 + numbers && count != 3 + numbers)) return BMF_PROTOCOL_BAD_ARGS;
    f32 v[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    for (i32 i = 0; i < numbers; i++)
        if (!protocol_parse_finite(args[2 + i], &v[i])) return BMF_PROTOCOL_BAD_ARGS;
    bmf_reflect r = bmf_core_reflect();
    const bmf_field* field = 0;
    for (i32 f = 0; f < r.field_count && !field; f++) {
        if (r.fields[f].type != BMF_FIELD_PHYS) continue;
        if (count == 3 + numbers && !bmf_str_eq_cstr(args[2 + numbers], r.fields[f].name)) continue;
        field = &r.fields[f];
    }
    if (!field) {
        if (count == 3 + numbers) bmf_fmt_buf(detail, detail_capacity, "no physics field '%S'", args[2 + numbers]);
        else bmf_fmt_buf(detail, detail_capacity, "the game has no physics field (BMF_FIELD_PHYS)");
        return BMF_PROTOCOL_UNKNOWN_PATH;
    }
    const bmf_phys_world* world = (const bmf_phys_world*)(r.state + field->offset);
    if (world->magic != PHYS_MAGIC) {
        bmf_fmt_buf(detail, detail_capacity, "the physics world '%s' is not initialized (bmf_phys_init in init)", field->name);
        return BMF_PROTOCOL_BAD_PATH;
    }
    bmf_json_key(w, "field"); bmf_json_string(w, field->name);
    if (numbers == 4 && bmf_str_eq_cstr(args[1], "ray")) {
        static bmf_phys_query_hit hits[PROTOCOL_PHYS_QUERY_MAX];
        i32 total = bmf_phys_raycast(world, bmf_v2_make(v[0], v[1]), bmf_v2_make(v[2], v[3]), bmf_phys_query_filter_all(), hits, PROTOCOL_PHYS_QUERY_MAX);
        bmf_json_key(w, "count"); bmf_json_i64(w, total);
        bmf_json_key(w, "hits");
        bmf_json_array_begin(w);
        for (i32 i = 0; i < total && i < PROTOCOL_PHYS_QUERY_MAX; i++) {
            bmf_json_object_begin(w);
            bmf_json_key(w, "shape"); bmf_json_u64(w, hits[i].shape);
            bmf_json_key(w, "body"); bmf_json_u64(w, hits[i].body);
            bmf_json_key(w, "point"); bmf_json_array_begin(w); bmf_json_f32(w, hits[i].point.x); bmf_json_f32(w, hits[i].point.y); bmf_json_array_end(w);
            bmf_json_key(w, "normal"); bmf_json_array_begin(w); bmf_json_f32(w, hits[i].normal.x); bmf_json_f32(w, hits[i].normal.y); bmf_json_array_end(w);
            bmf_json_key(w, "fraction"); bmf_json_f32(w, hits[i].fraction);
            bmf_json_object_end(w);
        }
        bmf_json_array_end(w);
        return BMF_PROTOCOL_OK;
    }
    static bmf_handle shapes[PROTOCOL_PHYS_QUERY_MAX];
    i32 total = 0;
    if (numbers == 2) {
        total = bmf_phys_overlap_point(world, bmf_v2_make(v[0], v[1]), bmf_phys_query_filter_all(), shapes, PROTOCOL_PHYS_QUERY_MAX);
    } else {
        if (v[0] > v[2] || v[1] > v[3]) {
            bmf_fmt_buf(detail, detail_capacity, "aabb needs MINX <= MAXX and MINY <= MAXY");
            return BMF_PROTOCOL_BAD_ARGS;
        }
        bmf_aabb box = { { v[0], v[1] }, { v[2], v[3] } };
        total = bmf_phys_overlap_aabb(world, box, bmf_phys_query_filter_all(), shapes, PROTOCOL_PHYS_QUERY_MAX);
    }
    bmf_json_key(w, "count"); bmf_json_i64(w, total);
    bmf_json_key(w, "shapes");
    bmf_json_array_begin(w);
    for (i32 i = 0; i < total && i < PROTOCOL_PHYS_QUERY_MAX; i++) bmf_json_u64(w, shapes[i]);
    bmf_json_array_end(w);
    return BMF_PROTOCOL_OK;
}

// The dispatch table: adding a command is one row. `task` names the task that implements a
// command not available yet (its handler is 0).
typedef struct protocol_command {
    const char* name;
    i32 min_args;
    i32 max_args;
    protocol_handler handler;
    const char* usage;
    const char* task;
} protocol_command;

static bmf_protocol_error protocol_cmd_help(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity);

static const protocol_command PROTOCOL_COMMANDS[] = {
    { "help",    0, 0, protocol_cmd_help,    "help", 0 },
    { "hello",   0, 0, protocol_cmd_hello,   "hello", 0 },
    { "step",    1, 1, protocol_cmd_step,    "step N (N >= 0)", 0 },
    { "run",     0, 0, protocol_cmd_run,     "run", 0 },
    { "pause",   0, 0, protocol_cmd_pause,   "pause", 0 },
    { "press",   1, 2, protocol_cmd_press,   "press ACTION [TICKS >= 1]", 0 },
    { "axis",    3, 4, protocol_cmd_axis,    "axis ACTION X Y [TICKS >= 1]", 0 },
    { "pointer", 4, 6, protocol_cmd_pointer, "pointer I(0..3) X Y down|up|move|leave [world|screen] [touch|mouse|mouse_right]", 0 },
    { "key",     2, 2, protocol_cmd_key,     "key NAME down|up", 0 },
    { "wheel",   2, 2, protocol_cmd_wheel,   "wheel DX DY (notches, +y up)", 0 },
    { "motion",  2, 2, protocol_cmd_motion,  "motion DX DY (relative mouse motion in counts, +y down: the next tick's bmf_mouse_delta)", 0 },
    { "focus",   1, 1, protocol_cmd_focus,   "focus on|off (the window gains or loses the keyboard focus)", 0 },
    { "capture", 0, 1, protocol_cmd_capture, "capture [on|off] (the platform takes or ends the mouse capture; alone: the state)", 0 },
    { "get",     1, 1, protocol_cmd_get,     "get PATH", 0 },
    { "set",     2, 5, protocol_cmd_set,     "set PATH VALUE...", 0 },
    { "expect",  2, BMF_PROTOCOL_MAX_TOKENS - 1, protocol_cmd_expect, "expect PATH VALUE (VALUE as get prints it)", 0 },
    { "dump",    0, 1, protocol_cmd_dump,    "dump [PREFIX]", 0 },
    { "watch",   1, 1, protocol_cmd_watch,   "watch PATH", 0 },
    { "unwatch", 1, 1, protocol_cmd_unwatch, "unwatch PATH", 0 },
    { "reload",  0, 0, protocol_cmd_reload,  "reload", 0 },
    { "quit",    0, 0, protocol_cmd_quit,    "quit", 0 },
    { "shot",    1, 3, protocol_cmd_shot, "shot PATH.png [W H]", 0 },
    { "audio",   0, 3, protocol_cmd_audio, "audio | audio export ID PATH (a sound as a 16-bit WAV file) | audio preset NAME (its bmf_sfx_desc)", 0 },
    { "record",  1, 2, protocol_cmd_record, "record start PATH | record stop", 0 },
    { "replay",  1, 1, protocol_cmd_replay, "replay PATH", 0 },
    { "snap",    2, 2, protocol_cmd_snap, "snap save|load NAME", 0 },
    { "restart", 0, 0, protocol_cmd_restart, "restart (init again with the same seed, flags and save file; the tick goes on)", 0 },
    { "hash",    0, 0, protocol_cmd_hash, "hash", 0 },
    { "profile", 1, 1, protocol_cmd_profile, "profile N (N >= 0)", 0 },
    { "mem",     0, 0, protocol_cmd_mem, "mem", 0 },
    { "log",     0, 1, protocol_cmd_log, "log [debug|info|warn|error]", 0 },
    { "phys",    2, 7, protocol_cmd_phys, "phys query ray X Y DX DY [FIELD] | phys query point X Y [FIELD] | phys query aabb MINX MINY MAXX MAXY [FIELD] | phys draw on [FIELD] | phys draw off", 0 },
};
enum { PROTOCOL_COMMAND_COUNT = (i32)(sizeof PROTOCOL_COMMANDS / sizeof PROTOCOL_COMMANDS[0]) };

// Every command's usage line (commands of later tasks say which task brings them).
static bmf_protocol_error protocol_cmd_help(const bmf_str* args, i32 count, bmf_json_writer* w, char* detail, i32 detail_capacity) {
    bmf_json_key(w, "commands");
    bmf_json_array_begin(w);
    for (i32 c = 0; c < PROTOCOL_COMMAND_COUNT; c++) {
        char text[256];
        if (PROTOCOL_COMMANDS[c].task) bmf_fmt_buf(text, (i32)sizeof text, "%s (task %s)", PROTOCOL_COMMANDS[c].usage, PROTOCOL_COMMANDS[c].task);
        else bmf_fmt_buf(text, (i32)sizeof text, "%s", PROTOCOL_COMMANDS[c].usage);
        bmf_json_string(w, text);
    }
    bmf_json_array_end(w);
    return BMF_PROTOCOL_OK;
}

static void protocol_write_error(bmf_protocol_error error, const char* detail) {
    bmf_json_writer w;
    bmf_json_init(&w, protocol_response, (i32)sizeof protocol_response);
    bmf_json_object_begin(&w);
    bmf_json_key(&w, "ok"); bmf_json_i64(&w, 0);
    bmf_json_key(&w, "error"); bmf_json_string(&w, bmf_protocol_error_code(error));
    bmf_json_key(&w, "detail"); bmf_json_string(&w, detail);
    bmf_json_object_end(&w);
    protocol_write_line(protocol_response, w.len);
}

void bmf_protocol_execute(bmf_str line) {
    BMF_ASSERT(protocol.active);
    // A UTF-8 byte order mark (Windows PowerShell 5.1 pipes one in front of the first line) is skipped.
    if (line.len >= 3 && line.ptr[0] == 0xEF && line.ptr[1] == 0xBB && line.ptr[2] == 0xBF) line = bmf_str_slice(line, 3, line.len);
    // Tokens: split on spaces and tabs.
    bmf_str tokens[BMF_PROTOCOL_MAX_TOKENS];
    i32 count = 0;
    b32 too_many = 0;
    for (i32 i = 0; i < line.len;) {
        while (i < line.len && (line.ptr[i] == ' ' || line.ptr[i] == '\t' || line.ptr[i] == '\r')) i++;
        if (i >= line.len) break;
        i32 start = i;
        while (i < line.len && line.ptr[i] != ' ' && line.ptr[i] != '\t' && line.ptr[i] != '\r') i++;
        if (count < BMF_PROTOCOL_MAX_TOKENS) tokens[count++] = bmf_str_slice(line, start, i);
        else too_many = 1;
    }
    if (count == 0 || tokens[0].ptr[0] == '#') return;   // not a request

    char detail[1024];
    detail[0] = 0;
    const protocol_command* command = 0;
    for (i32 c = 0; c < PROTOCOL_COMMAND_COUNT; c++)
        if (bmf_str_eq_cstr(tokens[0], PROTOCOL_COMMANDS[c].name)) command = &PROTOCOL_COMMANDS[c];
    if (!command) {
        const char* best = 0;
        i32 best_distance = 3;   // suggest within 2 edits
        for (i32 c = 0; c < PROTOCOL_COMMAND_COUNT; c++) {
            i32 d = bmf_str_edit_distance(tokens[0], bmf_str_from_cstr(PROTOCOL_COMMANDS[c].name));
            if (d >= 0 && d < best_distance) { best = PROTOCOL_COMMANDS[c].name; best_distance = d; }
        }
        if (best) bmf_fmt_buf(detail, (i32)sizeof detail, "no command '%S'; did you mean '%s'?", tokens[0], best);
        else bmf_fmt_buf(detail, (i32)sizeof detail, "no command '%S' (help, hello, step, run, pause, press, axis, pointer, key, wheel, motion, focus, capture, get, set, expect, dump, watch, unwatch, hash, snap, restart, shot, audio, record, replay, profile, mem, log, phys, reload, quit)", tokens[0]);
        protocol_write_error(BMF_PROTOCOL_UNKNOWN_COMMAND, detail);
        return;
    }
    i32 args = count - 1;
    if (too_many || args < command->min_args || args > command->max_args) {
        bmf_fmt_buf(detail, (i32)sizeof detail, "usage: %s", command->usage);
        protocol_write_error(BMF_PROTOCOL_BAD_ARGS, detail);
        return;
    }
    if (!command->handler) {
        bmf_fmt_buf(detail, (i32)sizeof detail, "%s arrives with task %s", command->name, command->task);
        protocol_write_error(BMF_PROTOCOL_NOT_IMPLEMENTED, detail);
        return;
    }
    bmf_json_writer w;
    bmf_json_init(&w, protocol_response, (i32)sizeof protocol_response);
    bmf_json_object_begin(&w);
    bmf_json_key(&w, "ok"); bmf_json_i64(&w, 1);
    bmf_protocol_error error = command->handler(tokens + 1, args, &w, detail, (i32)sizeof detail);
    if (protocol_shot.deferred || protocol_profile.deferred) return;   // answered later (protocol_shot_poll, protocol_profile_poll)
    if (error == BMF_PROTOCOL_OK) bmf_json_object_end(&w);   // on an error the half-written response is dropped
    if (error == BMF_PROTOCOL_BAD_ARGS && !detail[0]) bmf_fmt_buf(detail, (i32)sizeof detail, "usage: %s", command->usage);
    if (error == BMF_PROTOCOL_OK && w.overflow) {
        error = BMF_PROTOCOL_RESPONSE_TOO_LARGE;
        bmf_fmt_buf(detail, (i32)sizeof detail, "the response is over %i bytes (use dump PREFIX or get PATH[i])", (i32)BMF_PROTOCOL_RESPONSE_MAX);
    }
    if (error != BMF_PROTOCOL_OK) { protocol_write_error(error, detail); return; }
    protocol_write_line(protocol_response, w.len);
}

// ---------------------------------------------------------------- stdin reader thread
typedef struct protocol_line {
    i32 length;
    b32 truncated;   // longer than BMF_PROTOCOL_LINE_MAX - 1: answered with line_too_long
    b32 eof;         // the end of stdin (no text)
    char text[BMF_PROTOCOL_LINE_MAX];
} protocol_line;

// Single producer (the reader thread) / single consumer (the main thread). `written` and `read`
// only grow; slot = counter % BMF_PROTOCOL_QUEUE_LINES. Each side waits on the other's counter.
static struct {
    protocol_line lines[BMF_PROTOCOL_QUEUE_LINES];
    i32 written;
    i32 read;
    b32 claimed;    // producer side: the slot at `written` is being filled
    b32 started;    // bmf_protocol_start ran (the page may feed requests)
    bmf_thread thread;
} protocol_queue;

// The line being filled lives in the slot at `written` (not published yet); it is claimed only
// when the queue has room for it, so the producer never writes a slot the consumer still reads.
static b32 protocol_queue_has_room(void) {
    return protocol_queue.written - bmf_atomic_load_i32(&protocol_queue.read) < BMF_PROTOCOL_QUEUE_LINES;
}

static protocol_line* protocol_queue_current(void) { return &protocol_queue.lines[protocol_queue.written % BMF_PROTOCOL_QUEUE_LINES]; }

static void protocol_queue_publish(void) {
    bmf_atomic_store_i32(&protocol_queue.written, protocol_queue.written + 1);
    bmf_platform_futex_wake_all(&protocol_queue.written);
    if (protocol_queue_has_room()) {
        protocol_line* next = protocol_queue_current();
        next->length = 0;
        next->truncated = 0;
        next->eof = 0;
        protocol_queue.claimed = 1;
    } else {
        protocol_queue.claimed = 0;
    }
}

// Claims the slot of the line being filled when it is free. Returns 0 when the queue is full.
static b32 protocol_queue_claim(void) {
    if (protocol_queue.claimed) return 1;
    if (!protocol_queue_has_room()) return 0;
    protocol_line* line = protocol_queue_current();
    line->length = 0;
    line->truncated = 0;
    line->eof = 0;
    protocol_queue.claimed = 1;
    return 1;
}

i32 bmf_protocol_feed(const char* data, i32 length) {
    i32 taken = 0;
    while (taken < length) {
        if (!protocol_queue_claim()) break;   // full: the main thread has to catch up
        protocol_line* line = protocol_queue_current();
        char c = data[taken++];
        if (c == '\n') { protocol_queue_publish(); continue; }
        if (line->length < BMF_PROTOCOL_LINE_MAX - 1) line->text[line->length++] = c;
        else line->truncated = 1;
    }
    return taken;
}

b32 bmf_protocol_feed_end(void) {
    if (!protocol_queue_claim()) return 0;
    protocol_line* line = protocol_queue_current();
    if (line->length > 0 || line->truncated) {   // a last line without a newline
        protocol_queue_publish();
        if (!protocol_queue_claim()) return 0;   // the end goes in on the next call
        line = protocol_queue_current();
    }
    line->eof = 1;
    protocol_queue_publish();
    return 1;
}

#if !BMF_OS_WEB   // the stdin reader thread (the web has neither threads nor stdin)
// Waits (reader thread) until the main thread took a line, when the queue is full.
static void protocol_reader_wait_for_room(void) {
    for (;;) {
        i32 read = bmf_atomic_load_i32(&protocol_queue.read);
        if (protocol_queue.written - read < BMF_PROTOCOL_QUEUE_LINES) return;
        bmf_platform_futex_wait(&protocol_queue.read, read);
    }
}

static void protocol_reader(void* user) {
    (void)user;
    char chunk[4096];
    for (;;) {
        i32 got = bmf_platform_stdin_read(chunk, (i32)sizeof chunk);
        if (got <= 0) break;
        for (i32 at = 0; at < got;) {
            at += bmf_protocol_feed(chunk + at, got - at);
            if (at < got) protocol_reader_wait_for_room();
        }
    }
    while (!bmf_protocol_feed_end()) protocol_reader_wait_for_room();
}
#endif

void bmf_protocol_start(void) {
    bmf_protocol_begin(0, 0);
    protocol_queue.written = 0;
    protocol_queue.read = 0;
    protocol_queue.claimed = 0;
    protocol_queue.started = 1;
#if !BMF_OS_WEB
    protocol_queue.thread = bmf_platform_thread_start(protocol_reader, 0, 64 * 1024, "bmf stdin");
#endif
}

b32 bmf_protocol_started(void) { return protocol_queue.started; }

// Finishes a deferred `shot` and writes its response. Returns 1 while it is still pending.
static b32 protocol_shot_poll(void) {
    if (!protocol_shot.deferred) return 0;
    char detail[1024];
    i32 width = 0, height = 0;
    i64 bytes = 0;
    char path[BMF_PLATFORM_PATH_MAX];
    bmf_memcpy(path, bmf_shot_pending_path(), bmf_cstr_len(bmf_shot_pending_path()) + 1);
    bmf_err err = bmf_shot_finish(&width, &height, &bytes, detail, (i32)sizeof detail);
    if (err == BMF_ERR_PENDING) return 1;
    protocol_shot.deferred = 0;
    if (err != BMF_OK) {
        protocol_write_error(err == BMF_ERR_IO ? BMF_PROTOCOL_IO_FAILED : BMF_PROTOCOL_BAD_ARGS, detail);
        return 0;
    }
    bmf_json_writer w;
    bmf_json_init(&w, protocol_response, (i32)sizeof protocol_response);
    bmf_json_object_begin(&w);
    bmf_json_key(&w, "ok"); bmf_json_i64(&w, 1);
    bmf_json_key(&w, "path"); bmf_json_string(&w, path);
    bmf_json_key(&w, "width"); bmf_json_i64(&w, width);
    bmf_json_key(&w, "height"); bmf_json_i64(&w, height);
    bmf_json_key(&w, "bytes"); bmf_json_i64(&w, bytes);
    bmf_json_key(&w, "tick"); bmf_json_i64(&w, protocol_shot.tick);
    bmf_json_object_end(&w);
    protocol_write_line(protocol_response, w.len);
    return 0;
}

void bmf_protocol_poll(b32 wait) {
    for (;;) {
        if (protocol_shot_poll() || protocol_profile_poll()) return;   // a shot's pixels or a profile's GPU times are not back yet: later requests wait
        i32 read = protocol_queue.read;   // only this thread writes it
        i32 written = bmf_atomic_load_i32(&protocol_queue.written);
        if (written == read) {
            if (!wait || BMF_OS_WEB) return;   // the web cannot block: the page feeds between frames
#if BMF_OS_IOS
            // iOS (task 3-45a, `--headless --control socket`): the engine runs on the main thread,
            // which must keep pumping UIKit's run loop (a blocked one freezes the app and misses the
            // lifecycle): wait for a request in 1 ms steps for at most 16 ms, then let the frame pump.
            for (i32 step = 0; step < 16 && bmf_atomic_load_i32(&protocol_queue.written) == written; step++) bmf_platform_sleep_ns(1000000);
            if (bmf_atomic_load_i32(&protocol_queue.written) == written) return;
            continue;
#endif
            bmf_platform_futex_wait(&protocol_queue.written, written);
            continue;
        }
        protocol_line* line = &protocol_queue.lines[read % BMF_PROTOCOL_QUEUE_LINES];
        b32 eof = line->eof;
        if (eof) {
            bmf_core_request_quit();
        } else if (line->truncated) {
            char detail[128];
            bmf_fmt_buf(detail, (i32)sizeof detail, "a request line is at most %i bytes", (i32)BMF_PROTOCOL_LINE_MAX - 1);
            protocol_write_error(BMF_PROTOCOL_LINE_TOO_LONG, detail);
        } else {
            bmf_protocol_execute(bmf_str_make(line->text, line->length));
        }
        bmf_atomic_store_i32(&protocol_queue.read, read + 1);
        bmf_platform_futex_wake_one(&protocol_queue.read);
        if (eof || bmf_core_quit_requested()) return;
        wait = 0;   // one request handled: let the frame continue
    }
}
