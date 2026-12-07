// Tests for src/debug/protocol.c (task 1A-31): every command's exact response in-process, and the
// real stdin/stdout path in a child process (`test.exe --game-child protocol --headless --control
// --no-gpu` with a piped script).

// ---------------------------------------------------------------- the protocol test game
typedef struct protocol_test_state {
    i32 ticks;
    i32 jump_down;        // `jump` down on the last tick
    i32 jump_presses;     // pressed edges seen
    i32 jump_releases;    // released edges seen
    bmf_v2 move;          // axis of `move` on the last tick
    bmf_v2 aim;           // pointer 0 (world) on the last tick
    i32 aim_down;
    i32 count;            // live count of `values`
    f32 values[4];
} protocol_test_state;

static const bmf_field PROTOCOL_TEST_FIELDS[] = {
    { "ticks", BMF_FIELD_I32, offsetof(protocol_test_state, ticks), 1, 0 },
    { "jump.down", BMF_FIELD_I32, offsetof(protocol_test_state, jump_down), 1, 0 },
    { "jump.presses", BMF_FIELD_I32, offsetof(protocol_test_state, jump_presses), 1, 0 },
    { "jump.releases", BMF_FIELD_I32, offsetof(protocol_test_state, jump_releases), 1, 0 },
    { "move", BMF_FIELD_V2, offsetof(protocol_test_state, move), 1, 0 },
    { "aim", BMF_FIELD_V2, offsetof(protocol_test_state, aim), 1, 0 },
    { "aim.down", BMF_FIELD_I32, offsetof(protocol_test_state, aim_down), 1, 0 },
    { "count", BMF_FIELD_I32, offsetof(protocol_test_state, count), 1, 0 },
    { "values", BMF_FIELD_F32, offsetof(protocol_test_state, values), 4, "count" },
};

static const bmf_action PROTOCOL_TEST_ACTIONS[] = {
    { "jump", BMF_ACTION_BUTTON, { BMF_KEY_SPACE, BMF_MOUSE_RIGHT, BMF_MOUSE_WHEEL_UP } },
    { "move", BMF_ACTION_AXIS2, { BMF_KEYS_WASD } },
    { "aim", BMF_ACTION_POINTER, { 0 } },
};

static void protocol_test_init(bmf_ctx* cx, void* state, u64 seed) {
    protocol_test_state* s = (protocol_test_state*)state;
    s->count = 2;
    for (i32 i = 0; i < 4; i++) s->values[i] = 0.5f + (f32)i;
}

static void protocol_test_tick(bmf_ctx* cx, void* state, const bmf_input* in) {
    protocol_test_state* s = (protocol_test_state*)state;
    s->ticks++;
    s->jump_down = bmf_input_down(in, 0);
    s->jump_presses += bmf_input_pressed(in, 0);
    s->jump_releases += bmf_input_released(in, 0);
    s->move = in->axis[0];
    s->aim = in->pointer[0].world;
    s->aim_down = in->pointer[0].down;
}

// A red 1 m circle at (values[0], 0): what the shot tests (tests/test_shot.c) look for.
static void protocol_test_draw(bmf_ctx* cx, const void* state, f32 alpha) {
    const protocol_test_state* s = (const protocol_test_state*)state;
    bmf_draw_circle(0, bmf_v2_make(s->values[0], 0.0f), 1.0f, 0xFF0000FFu);
}

static bmf_game_desc protocol_test_game(void) {
    bmf_game_desc game;
    bmf_memset(&game, 0, sizeof game);
    game.api_version = BMF_API_VERSION;
    game.name = "protocol_test";
    game.state_size = (i32)sizeof(protocol_test_state);
    game.fields = PROTOCOL_TEST_FIELDS;
    game.field_count = (i32)(sizeof PROTOCOL_TEST_FIELDS / sizeof PROTOCOL_TEST_FIELDS[0]);
    game.state_layout_hash = bmf_fields_hash(game.fields, game.field_count);
    game.actions = PROTOCOL_TEST_ACTIONS;
    game.action_count = (i32)(sizeof PROTOCOL_TEST_ACTIONS / sizeof PROTOCOL_TEST_ACTIONS[0]);
    game.init = protocol_test_init;
    game.tick = protocol_test_tick;
    game.draw = protocol_test_draw;
    return game;
}

static bmf_game_desc snap_test_game(void);    // tests/test_snap.c
static bmf_game_desc crash_test_game(void);   // tests/test_crash.c
static bmf_game_desc profile_test_game(void); // tests/test_profile.c

// `test.exe --game-child GAME FLAGS...`: runs a test game like a runtime exe. GAME is `protocol`
// (the game above), `snap` (tests/test_snap.c), `crash` (tests/test_crash.c) or `profile`
// (tests/test_profile.c).
static i32 test_game_child_main(i32 count, const char* const* values) {
    if (count < 3) return 3;
    b32 snap = bmf_cstr_eq(values[2], "snap"), crashes = bmf_cstr_eq(values[2], "crash"), profiled = bmf_cstr_eq(values[2], "profile");
    if (!snap && !crashes && !profiled && !bmf_cstr_eq(values[2], "protocol")) return 3;
    bmf_core_options options;
    char error[BMF_CORE_ERROR_MAX];
    if (bmf_core_parse_args(count - 2, values + 2, &options, error, (i32)sizeof error) != BMF_OK) {
        bmf_core_print_error("bad_args", error);
        return 1;
    }
    bmf_game_desc game = snap ? snap_test_game() : crashes ? crash_test_game() : profiled ? profile_test_game() : protocol_test_game();
    i32 code = bmf_core_run(&game, &options);
    bmf_platform_flush(BMF_STREAM_STDOUT);
    return code;
}

// ---------------------------------------------------------------- in-process harness
static struct {
    char text[2 * 1024 * 1024];
    i32 length;
} protocol_capture;

static void protocol_test_output(const char* line, i32 length, void* user) {
    (void)user;
    if (protocol_capture.length + length + 2 > (i32)sizeof protocol_capture.text) return;
    bmf_memcpy(protocol_capture.text + protocol_capture.length, line, length);
    protocol_capture.length += length;
    protocol_capture.text[protocol_capture.length++] = '\n';
    protocol_capture.text[protocol_capture.length] = 0;
}

// Executes `request` and checks that the output (events and the response, each ending in '\n')
// is exactly `expected`.
static void protocol_expect(bmf_test* t, const char* request, const char* expected, i32 line) {
    protocol_capture.length = 0;
    protocol_capture.text[0] = 0;
    bmf_protocol_execute(bmf_str_from_cstr(request));
    char message[1024];
    bmf_fmt_buf(message, (i32)sizeof message, "'%s': expected %s got %s", request, expected, protocol_capture.text);
    bmf_check(t, bmf_cstr_eq(protocol_capture.text, expected), __FILE__, line, message);
}

static void protocol_test_start(bmf_test* t, const bmf_game_desc* game) {
    char error[BMF_CORE_ERROR_MAX];
    bmf_core_options options;
    bmf_memset(&options, 0, sizeof options);
    options.time_scale = 1.0f;
    options.control = 1;
    bmf_check_eq_i64(t, bmf_core_start(game, &options, error, (i32)sizeof error), BMF_OK, __FILE__, __LINE__, error);
    bmf_draw2d_view view = { 1280, 720, 1.0f };
    bmf_core_set_view(view);
    bmf_protocol_begin(protocol_test_output, 0);
}

static void protocol_test_finish(void) {
    bmf_protocol_end();
    bmf_core_stop();
}

// ---------------------------------------------------------------- protocol.commands
static void test_protocol_commands(bmf_test* t) {
    bmf_game_desc game = protocol_test_game();
    protocol_test_start(t, &game);

    protocol_expect(t, "hello", "{\"ok\":1,\"bmf\":1,\"game\":\"protocol_test\",\"tick_rate\":60}\n", __LINE__);
    protocol_expect(t, "", "", __LINE__);                       // not a request: no response
    protocol_expect(t, "   \t ", "", __LINE__);
    protocol_expect(t, "# step 100", "", __LINE__);
    bmf_check(t, !bmf_protocol_running(), __FILE__, __LINE__, "paused at start");

    // step and get.
    protocol_expect(t, "step 2", "{\"ok\":1,\"tick\":2}\n", __LINE__);
    protocol_expect(t, "step 0", "{\"ok\":1,\"tick\":2}\n", __LINE__);
    protocol_expect(t, "  get   ticks ", "{\"ok\":1,\"path\":\"ticks\",\"value\":2}\n", __LINE__);
    protocol_expect(t, "get tick", "{\"ok\":1,\"path\":\"tick\",\"value\":2}\n", __LINE__);

    // press: down from the next tick for TICKS ticks, then released.
    protocol_expect(t, "press jump 2", "{\"ok\":1}\n", __LINE__);
    protocol_expect(t, "step 1", "{\"ok\":1,\"tick\":3}\n", __LINE__);
    protocol_expect(t, "get jump.down", "{\"ok\":1,\"path\":\"jump.down\",\"value\":1}\n", __LINE__);
    protocol_expect(t, "step 1", "{\"ok\":1,\"tick\":4}\n", __LINE__);
    protocol_expect(t, "dump jump", "{\"ok\":1,\"fields\":{\"jump.down\":1,\"jump.presses\":1,\"jump.releases\":0}}\n", __LINE__);
    protocol_expect(t, "step 1", "{\"ok\":1,\"tick\":5}\n", __LINE__);
    protocol_expect(t, "dump jump", "{\"ok\":1,\"fields\":{\"jump.down\":0,\"jump.presses\":1,\"jump.releases\":1}}\n", __LINE__);
    protocol_expect(t, "press jump", "{\"ok\":1}\n", __LINE__);   // default 1 tick
    protocol_expect(t, "step 2", "{\"ok\":1,\"tick\":7}\n", __LINE__);
    protocol_expect(t, "dump jump", "{\"ok\":1,\"fields\":{\"jump.down\":0,\"jump.presses\":2,\"jump.releases\":2}}\n", __LINE__);

    // axis, with a watch: events come before the response of the step that caused them.
    protocol_expect(t, "watch move", "{\"ok\":1,\"path\":\"move\",\"value\":[0,0]}\n", __LINE__);
    protocol_expect(t, "watch move", "{\"ok\":1,\"path\":\"move\",\"value\":[0,0]}\n", __LINE__);   // no duplicate
    protocol_expect(t, "axis move 0.5 -0.25 2", "{\"ok\":1}\n", __LINE__);
    protocol_expect(t, "step 3",
                    "{\"event\":\"watch\",\"path\":\"move\",\"tick\":8,\"value\":[0.5,-0.25]}\n"
                    "{\"event\":\"watch\",\"path\":\"move\",\"tick\":10,\"value\":[0,0]}\n"
                    "{\"ok\":1,\"tick\":10}\n", __LINE__);
    protocol_expect(t, "step 1", "{\"ok\":1,\"tick\":11}\n", __LINE__);   // unchanged: no event
    protocol_expect(t, "unwatch move", "{\"ok\":1,\"path\":\"move\"}\n", __LINE__);
    protocol_expect(t, "unwatch move", "{\"ok\":0,\"error\":\"not_watched\",\"detail\":\"'move' is not watched\"}\n", __LINE__);
    protocol_expect(t, "axis move 1 0", "{\"ok\":1}\n", __LINE__);
    protocol_expect(t, "step 1", "{\"ok\":1,\"tick\":12}\n", __LINE__);   // unwatched: no event
    protocol_expect(t, "get move", "{\"ok\":1,\"path\":\"move\",\"value\":[1,0]}\n", __LINE__);

    // A watch on an element that stops existing reports the error, then the value again.
    protocol_expect(t, "watch values[1]", "{\"ok\":1,\"path\":\"values[1]\",\"value\":1.5}\n", __LINE__);
    protocol_expect(t, "set count 1", "{\"ok\":1,\"path\":\"count\",\"value\":1}\n", __LINE__);
    protocol_expect(t, "step 1", "{\"event\":\"watch\",\"path\":\"values[1]\",\"tick\":13,\"error\":\"index_out_of_range\"}\n{\"ok\":1,\"tick\":13}\n", __LINE__);
    protocol_expect(t, "set count 2", "{\"ok\":1,\"path\":\"count\",\"value\":2}\n", __LINE__);
    protocol_expect(t, "step 1", "{\"event\":\"watch\",\"path\":\"values[1]\",\"tick\":14,\"value\":1.5}\n{\"ok\":1,\"tick\":14}\n", __LINE__);
    protocol_expect(t, "unwatch values[1]", "{\"ok\":1,\"path\":\"values[1]\"}\n", __LINE__);

    // pointer (world by default, or screen) and raw keys through the bindings.
    protocol_expect(t, "pointer 0 1.5 2 down", "{\"ok\":1}\n", __LINE__);
    protocol_expect(t, "step 1", "{\"ok\":1,\"tick\":15}\n", __LINE__);
    protocol_expect(t, "dump aim", "{\"ok\":1,\"fields\":{\"aim\":[1.5,2],\"aim.down\":1}}\n", __LINE__);
    protocol_expect(t, "pointer 0 736 232 move screen", "{\"ok\":1}\n", __LINE__);
    protocol_expect(t, "pointer 0 -1 -1 up world", "{\"ok\":1}\n", __LINE__);
    protocol_expect(t, "step 1", "{\"ok\":1,\"tick\":16}\n", __LINE__);
    protocol_expect(t, "dump aim", "{\"ok\":1,\"fields\":{\"aim\":[-1,-1],\"aim.down\":0}}\n", __LINE__);
    protocol_expect(t, "key space down", "{\"ok\":1}\n", __LINE__);
    protocol_expect(t, "step 1", "{\"ok\":1,\"tick\":17}\n", __LINE__);
    protocol_expect(t, "key space up", "{\"ok\":1}\n", __LINE__);
    protocol_expect(t, "step 1", "{\"ok\":1,\"tick\":18}\n", __LINE__);
    protocol_expect(t, "dump jump", "{\"ok\":1,\"fields\":{\"jump.down\":0,\"jump.presses\":3,\"jump.releases\":3}}\n", __LINE__);

    // set, get, dump and their errors (reflection).
    protocol_expect(t, "set values[1] 2.5", "{\"ok\":1,\"path\":\"values[1]\",\"value\":2.5}\n", __LINE__);
    protocol_expect(t, "get values", "{\"ok\":1,\"path\":\"values\",\"value\":[0.5,2.5]}\n", __LINE__);
    protocol_expect(t, "dump val", "{\"ok\":1,\"fields\":{\"values\":[0.5,2.5]}}\n", __LINE__);
    protocol_expect(t, "dump",
                    "{\"ok\":1,\"fields\":{\"tick\":18,\"ticks\":18,\"jump.down\":0,\"jump.presses\":3,\"jump.releases\":3,"
                    "\"move\":[0,0],\"aim\":[0,0],\"aim.down\":0,\"count\":2,\"values\":[0.5,2.5]}}\n", __LINE__);   // pointer slot empty again
    protocol_expect(t, "get values[2]", "{\"ok\":0,\"error\":\"index_out_of_range\",\"detail\":\"values[2]: index 2 out of range: live count 2 (count), capacity 4\"}\n", __LINE__);
    protocol_expect(t, "get valuse", "{\"ok\":0,\"error\":\"unknown_path\",\"detail\":\"no field 'valuse'; did you mean 'values'?\"}\n", __LINE__);
    protocol_expect(t, "get ticks[0]", "{\"ok\":0,\"error\":\"bad_path\",\"detail\":\"'ticks' is not an array\"}\n", __LINE__);
    protocol_expect(t, "set move 1", "{\"ok\":0,\"error\":\"bad_value\",\"detail\":\"move is v2: needs 2 values, got 1\"}\n", __LINE__);
    protocol_expect(t, "set tick 5", "{\"ok\":0,\"error\":\"read_only\",\"detail\":\"tick is read-only (it advances with step)\"}\n", __LINE__);

    // run and pause.
    protocol_expect(t, "run", "{\"ok\":1,\"tick\":18,\"running\":true}\n", __LINE__);
    bmf_check(t, bmf_protocol_running(), __FILE__, __LINE__, "running after run");
    protocol_expect(t, "pause", "{\"ok\":1,\"tick\":18,\"running\":false}\n", __LINE__);
    bmf_check(t, !bmf_protocol_running(), __FILE__, __LINE__, "paused after pause");

    // Argument and command errors.
    protocol_expect(t, "\xEF\xBB\xBFhello", "{\"ok\":1,\"bmf\":1,\"game\":\"protocol_test\",\"tick_rate\":60}\n", __LINE__);   // a BOM is skipped
    protocol_expect(t, "help",
        "{\"ok\":1,\"commands\":[\"help\",\"hello\",\"step N (N >= 0)\",\"run\",\"pause\",\"press ACTION [TICKS >= 1]\",\"axis ACTION X Y [TICKS >= 1]\","
        "\"pointer I(0..3) X Y down|up|move|leave [world|screen] [touch|mouse|mouse_right]\",\"key NAME down|up\",\"wheel DX DY (notches, +y up)\",\"motion DX DY (relative mouse motion in counts, +y down: the next tick's bmf_mouse_delta)\",\"focus on|off (the window gains or loses the keyboard focus)\",\"capture [on|off] (the platform takes or ends the mouse capture; alone: the state)\",\"get PATH\",\"set PATH VALUE...\",\"expect PATH VALUE (VALUE as get prints it)\",\"dump [PREFIX]\",\"watch PATH\",\"unwatch PATH\","
        "\"reload\",\"quit\",\"shot PATH.png [W H]\",\"audio | audio export ID PATH (a sound as a 16-bit WAV file) | audio preset NAME (its bmf_sfx_desc)\",\"record start PATH | record stop\",\"replay PATH\",\"snap save|load NAME\",\"restart (init again with the same seed, flags and save file; the tick goes on)\",\"hash\",\"profile N (N >= 0)\",\"mem\","
        "\"log [debug|info|warn|error]\",\"phys query ray X Y DX DY [FIELD] | phys query point X Y [FIELD] | phys query aabb MINX MINY MAXX MAXY [FIELD] | phys draw on [FIELD] | phys draw off\"]}\n", __LINE__);
    protocol_expect(t, "help me", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: help\"}\n", __LINE__);
    protocol_expect(t, "stpe 1", "{\"ok\":0,\"error\":\"unknown_command\",\"detail\":\"no command 'stpe'; did you mean 'step'?\"}\n", __LINE__);
    protocol_expect(t, "frobnicate", "{\"ok\":0,\"error\":\"unknown_command\",\"detail\":\"no command 'frobnicate' (help, hello, step, run, pause, press, axis, pointer, key, wheel, motion, focus, capture, get, set, expect, dump, watch, unwatch, hash, snap, restart, shot, audio, record, replay, profile, mem, log, phys, reload, quit)\"}\n", __LINE__);
    protocol_expect(t, "step", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: step N (N >= 0)\"}\n", __LINE__);
    protocol_expect(t, "step -1", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: step N (N >= 0)\"}\n", __LINE__);
    protocol_expect(t, "step x", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: step N (N >= 0)\"}\n", __LINE__);
    protocol_expect(t, "step 1 2", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: step N (N >= 0)\"}\n", __LINE__);
    protocol_expect(t, "hello there", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: hello\"}\n", __LINE__);
    protocol_expect(t, "press jump 0", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: press ACTION [TICKS >= 1]\"}\n", __LINE__);
    protocol_expect(t, "press nothere", "{\"ok\":0,\"error\":\"unknown_action\",\"detail\":\"no action 'nothere'\"}\n", __LINE__);
    protocol_expect(t, "press move", "{\"ok\":0,\"error\":\"unknown_action\",\"detail\":\"'move' is not a button action\"}\n", __LINE__);
    protocol_expect(t, "axis jump 1 0", "{\"ok\":0,\"error\":\"unknown_action\",\"detail\":\"'jump' is not an axis2 action\"}\n", __LINE__);
    protocol_expect(t, "axis move nan 0", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: axis ACTION X Y [TICKS >= 1]\"}\n", __LINE__);
    protocol_expect(t, "pointer 4 0 0 down", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: pointer I(0..3) X Y down|up|move|leave [world|screen] [touch|mouse|mouse_right]\"}\n", __LINE__);
    protocol_expect(t, "pointer 0 0 0 sideways", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: pointer I(0..3) X Y down|up|move|leave [world|screen] [touch|mouse|mouse_right]\"}\n", __LINE__);
    protocol_expect(t, "pointer 0 0 0 down sky", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: pointer I(0..3) X Y down|up|move|leave [world|screen] [touch|mouse|mouse_right]\"}\n", __LINE__);
    protocol_expect(t, "key nokey down", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"no key 'nokey' (names like a, 1, space, left_shift, f12, in any case)\"}\n", __LINE__);
    protocol_expect(t, "key space sideways", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: key NAME down|up\"}\n", __LINE__);
    protocol_expect(t, "watch nothere", "{\"ok\":0,\"error\":\"unknown_path\",\"detail\":\"no field 'nothere' (dump lists the fields)\"}\n", __LINE__);
    protocol_expect(t, "get a b c d e f g h i j k l m n o p q",
                    "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: get PATH\"}\n", __LINE__);   // 18 tokens: over the limit
    protocol_expect(t, "shot a.png", "{\"ok\":0,\"error\":\"not_supported\",\"detail\":\"no display is open (shots need the runtime's renderer)\"}\n", __LINE__);
    protocol_expect(t, "shot a.png 10", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: shot PATH.png [W H]\"}\n", __LINE__);
    protocol_expect(t, "reload", "{\"ok\":0,\"error\":\"not_supported\",\"detail\":\"reload needs the debug build, where the game is a DLL (D-13)\"}\n", __LINE__);

    // hash and snap (task 1A-34; values and round trips in tests/test_snap.c).
    protocol_expect(t, "hash now", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: hash\"}\n", __LINE__);
    protocol_expect(t, "snap save", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: snap save|load NAME\"}\n", __LINE__);
    protocol_expect(t, "snap keep a", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: snap save|load NAME\"}\n", __LINE__);
    protocol_expect(t, "snap save a/b", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"snapshot names are 1..31 characters of A-Z a-z 0-9 _ . -\"}\n", __LINE__);
    protocol_expect(t, "snap load never", "{\"ok\":0,\"error\":\"unknown_snap\",\"detail\":\"no snapshot 'never' (snap save never first)\"}\n", __LINE__);

    // profile, mem, log (task 1A-36; reports in tests/test_profile.c).
    protocol_expect(t, "profile", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: profile N (N >= 0)\"}\n", __LINE__);
    protocol_expect(t, "profile -1", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: profile N (N >= 0)\"}\n", __LINE__);
    protocol_expect(t, "mem all", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: mem\"}\n", __LINE__);
    protocol_expect(t, "log loud", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"no log level 'loud' (debug, info, warn, error)\"}\n", __LINE__);

    // phys query (1B-09): this game has no physics field; malformed requests answer with the usage.
    const char* phys_usage = "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: phys query ray X Y DX DY [FIELD] | phys query point X Y [FIELD] | phys query aabb MINX MINY MAXX MAXY [FIELD] | phys draw on [FIELD] | phys draw off\"}\n";
    protocol_expect(t, "phys query ray 0 0 1 0", "{\"ok\":0,\"error\":\"unknown_path\",\"detail\":\"the game has no physics field (BMF_FIELD_PHYS)\"}\n", __LINE__);
    protocol_expect(t, "phys query point 0 0 world", "{\"ok\":0,\"error\":\"unknown_path\",\"detail\":\"no physics field 'world'\"}\n", __LINE__);
    protocol_expect(t, "phys query ray 0 0 1", phys_usage, __LINE__);
    protocol_expect(t, "phys query cone 0 0", phys_usage, __LINE__);
    protocol_expect(t, "phys ask point 0 0", phys_usage, __LINE__);
    protocol_expect(t, "phys query point 0 nan", phys_usage, __LINE__);

    // Error codes are a closed set with spellings.
    for (i32 e = 0; e < BMF_PROTOCOL_ERROR_COUNT; e++)
        bmf_check(t, !bmf_cstr_eq(bmf_protocol_error_code((bmf_protocol_error)e), "?"), __FILE__, __LINE__, "error code spelling");

    // quit.
    bmf_check(t, !bmf_core_quit_requested(), __FILE__, __LINE__, "no quit yet");
    protocol_expect(t, "quit", "{\"ok\":1}\n", __LINE__);
    bmf_check(t, bmf_core_quit_requested(), __FILE__, __LINE__, "quit requested");

    // A hold still active when the protocol ends is released (nothing stays injected).
    protocol_expect(t, "press jump 100", "{\"ok\":1}\n", __LINE__);
    bmf_protocol_end();
    bmf_core_step(2);
    protocol_test_state* s = (protocol_test_state*)bmf_core_state();
    bmf_check(t, s->jump_down == 0, __FILE__, __LINE__, "hold released by bmf_protocol_end");
    bmf_core_stop();
}

// ---------------------------------------------------------------- protocol.large_response
typedef struct protocol_big_state { u8 bytes[400000]; } protocol_big_state;
static const bmf_field PROTOCOL_BIG_FIELDS[] = { { "bytes", BMF_FIELD_U8, 0, 400000, 0 } };
static void protocol_big_init(bmf_ctx* cx, void* state, u64 seed) { bmf_memset(state, 255, sizeof(protocol_big_state)); }

static void test_protocol_large_response(bmf_test* t) {
    bmf_game_desc game = protocol_test_game();
    game.name = "protocol_big";
    game.state_size = (i32)sizeof(protocol_big_state);
    game.fields = PROTOCOL_BIG_FIELDS;
    game.field_count = 1;
    game.state_layout_hash = bmf_fields_hash(PROTOCOL_BIG_FIELDS, 1);
    game.init = protocol_big_init;   // tick and draw stay the protocol test game's: never called here
    protocol_test_start(t, &game);
    // 400 000 x "255," is 1.6 MB: over the 1 MiB response limit.
    protocol_expect(t, "dump", "{\"ok\":0,\"error\":\"response_too_large\",\"detail\":\"the response is over 1048576 bytes (use dump PREFIX or get PATH[i])\"}\n", __LINE__);
    protocol_expect(t, "get bytes[399999]", "{\"ok\":1,\"path\":\"bytes[399999]\",\"value\":255}\n", __LINE__);
    protocol_test_finish();
}

// ---------------------------------------------------------------- protocol.phys_query
// A game with two physics worlds: `a` holds a static 1 x 1 box at the origin, `b` a disc of radius
// 0.5 at (5, 0). `phys query` answers on the first world unless FIELD names one.
typedef struct protocol_phys_state {
    BMF_PHYS_DECL(4, 4, 0, 4) a;
    BMF_PHYS_DECL(4, 4, 0, 4) b;
} protocol_phys_state;

static const bmf_field PROTOCOL_PHYS_FIELDS[] = {
    { "a", BMF_FIELD_PHYS, offsetof(protocol_phys_state, a.world), 1, 0 },
    { "b", BMF_FIELD_PHYS, offsetof(protocol_phys_state, b.world), 1, 0 },
};

static void protocol_phys_init(bmf_ctx* cx, void* state, u64 seed) {
    protocol_phys_state* s = (protocol_phys_state*)state;
    bmf_phys_world_desc d = bmf_phys_world_desc_default();
    d.max_bodies = 4;
    d.max_shapes = 4;
    d.max_joints = 0;
    d.max_contacts = 4;
    bmf_phys_init(&s->a.world, sizeof s->a, &d);
    bmf_phys_init(&s->b.world, sizeof s->b, &d);
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bd.type = BMF_PHYS_BODY_STATIC;
    bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
    sd.geometry = bmf_phys_geometry_polygon(bmf_phys_polygon_make_box(0.5f, 0.5f));
    bmf_phys_shape_create(&s->a.world, bmf_phys_body_create(&s->a.world, &bd), &sd);
    bd.position = bmf_v2_make(5.0f, 0.0f);
    sd.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.5f);
    bmf_phys_shape_create(&s->b.world, bmf_phys_body_create(&s->b.world, &bd), &sd);
}

static void test_protocol_phys_query(bmf_test* t) {
    bmf_game_desc game = protocol_test_game();
    game.name = "protocol_phys";
    game.state_size = (i32)sizeof(protocol_phys_state);
    game.fields = PROTOCOL_PHYS_FIELDS;
    game.field_count = 2;
    game.state_layout_hash = bmf_fields_hash(PROTOCOL_PHYS_FIELDS, 2);
    game.init = protocol_phys_init;   // tick and draw stay the protocol test game's: never called here
    protocol_test_start(t, &game);
    protocol_expect(t, "phys query point 0 0", "{\"ok\":1,\"field\":\"a\",\"count\":1,\"shapes\":[1]}\n", __LINE__);
    protocol_expect(t, "phys query point 0 0 b", "{\"ok\":1,\"field\":\"b\",\"count\":0,\"shapes\":[]}\n", __LINE__);
    protocol_expect(t, "phys query point 5 0.25 b", "{\"ok\":1,\"field\":\"b\",\"count\":1,\"shapes\":[1]}\n", __LINE__);
    protocol_expect(t, "phys query ray -5 0 10 0",
                    "{\"ok\":1,\"field\":\"a\",\"count\":1,\"hits\":[{\"shape\":1,\"body\":1,\"point\":[-0.5,0],\"normal\":[-1,0],\"fraction\":0.45}]}\n", __LINE__);
    protocol_expect(t, "phys query ray 0 0 10 0 b",
                    "{\"ok\":1,\"field\":\"b\",\"count\":1,\"hits\":[{\"shape\":1,\"body\":1,\"point\":[4.5,0],\"normal\":[-1,0],\"fraction\":0.45}]}\n", __LINE__);
    protocol_expect(t, "phys query aabb -1 -1 1 1 b", "{\"ok\":1,\"field\":\"b\",\"count\":0,\"shapes\":[]}\n", __LINE__);
    protocol_expect(t, "phys query aabb -1 -1 1 1", "{\"ok\":1,\"field\":\"a\",\"count\":1,\"shapes\":[1]}\n", __LINE__);
    protocol_expect(t, "phys query point 0 0 c", "{\"ok\":0,\"error\":\"unknown_path\",\"detail\":\"no physics field 'c'\"}\n", __LINE__);
    protocol_test_finish();
}

// ---------------------------------------------------------------- protocol.mouse (2-11 friction)
// `pointer 0 X Y down|up|move [world|screen] mouse|mouse_right` drives the mouse itself: pointer 0
// with id 1 (kept while it hovers after the release) and the mouse button bindings (jump is also
// bound to BMF_MOUSE_RIGHT). The mouse is only pointer 0.
static void test_protocol_mouse(bmf_test* t) {
    bmf_game_desc game = protocol_test_game();
    protocol_test_start(t, &game);
    protocol_expect(t, "pointer 0 2 1 down mouse", "{\"ok\":1}\n", __LINE__);
    protocol_expect(t, "step 1", "{\"ok\":1,\"tick\":1}\n", __LINE__);
    protocol_expect(t, "dump aim", "{\"ok\":1,\"fields\":{\"aim\":[2,1],\"aim.down\":1}}\n", __LINE__);
    protocol_expect(t, "pointer 0 3 1 up mouse", "{\"ok\":1}\n", __LINE__);
    protocol_expect(t, "step 2", "{\"ok\":1,\"tick\":3}\n", __LINE__);
    protocol_expect(t, "dump aim", "{\"ok\":1,\"fields\":{\"aim\":[3,1],\"aim.down\":0}}\n", __LINE__);   // hovering: still pointer 0
    bmf_input in;
    bmf_input_sample_tick(&in);
    bmf_check(t, in.pointer[0].id == 1 && !in.pointer[0].down, __FILE__, __LINE__, "the hovering mouse keeps id 1 in slot 0");
    protocol_expect(t, "pointer 0 3 1 down mouse_right", "{\"ok\":1}\n", __LINE__);
    protocol_expect(t, "step 1", "{\"ok\":1,\"tick\":4}\n", __LINE__);
    protocol_expect(t, "dump jump", "{\"ok\":1,\"fields\":{\"jump.down\":1,\"jump.presses\":1,\"jump.releases\":0}}\n", __LINE__);
    protocol_expect(t, "dump aim", "{\"ok\":1,\"fields\":{\"aim\":[3,1],\"aim.down\":0}}\n", __LINE__);   // the right button is no pointer press
    protocol_expect(t, "pointer 0 3 1 up mouse_right screen", "{\"ok\":1}\n", __LINE__);
    protocol_expect(t, "step 1", "{\"ok\":1,\"tick\":5}\n", __LINE__);
    protocol_expect(t, "get jump.down", "{\"ok\":1,\"path\":\"jump.down\",\"value\":0}\n", __LINE__);
    // wheel (2-12 friction): jump is also bound to BMF_MOUSE_WHEEL_UP; two notches are two presses
    // on consecutive taps, a half notch waits for the other half, a notch down presses nothing here.
    protocol_expect(t, "wheel 0 2", "{\"ok\":1}\n", __LINE__);
    protocol_expect(t, "step 4", "{\"ok\":1,\"tick\":9}\n", __LINE__);
    protocol_expect(t, "dump jump", "{\"ok\":1,\"fields\":{\"jump.down\":0,\"jump.presses\":3,\"jump.releases\":3}}\n", __LINE__);
    protocol_expect(t, "wheel 0 0.5", "{\"ok\":1}\n", __LINE__);
    protocol_expect(t, "step 1", "{\"ok\":1,\"tick\":10}\n", __LINE__);
    protocol_expect(t, "get jump.presses", "{\"ok\":1,\"path\":\"jump.presses\",\"value\":3}\n", __LINE__);
    protocol_expect(t, "wheel 0 0.5", "{\"ok\":1}\n", __LINE__);
    protocol_expect(t, "wheel 0 -1", "{\"ok\":1}\n", __LINE__);
    protocol_expect(t, "step 2", "{\"ok\":1,\"tick\":12}\n", __LINE__);
    protocol_expect(t, "get jump.presses", "{\"ok\":1,\"path\":\"jump.presses\",\"value\":4}\n", __LINE__);
    protocol_expect(t, "wheel 0 x", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: wheel DX DY (notches, +y up)\"}\n", __LINE__);
    protocol_expect(t, "pointer 1 0 0 down mouse", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"the mouse is pointer 0 (id 1)\"}\n", __LINE__);
    // leave (task B-07): the mouse left the view: id 1 and its position stay, HOVER goes; the
    // next move brings it back (MOVED only if the position changed). Touch-like pointers do not leave.
    bmf_input_sample_tick(&in);
    bmf_check(t, in.pointer[0].id == 1 && in.pointer[0].flags == BMF_POINTER_FLAG_HOVER, __FILE__, __LINE__, "the mouse hovers, still");
    protocol_expect(t, "pointer 0 0 0 leave mouse", "{\"ok\":1}\n", __LINE__);
    bmf_input_sample_tick(&in);
    bmf_check(t, in.pointer[0].id == 1 && in.pointer[0].flags == 0, __FILE__, __LINE__, "left: no flags, id 1 kept");
    protocol_expect(t, "pointer 0 3 1 move mouse screen", "{\"ok\":1}\n", __LINE__);
    bmf_input_sample_tick(&in);
    bmf_check(t, in.pointer[0].flags == BMF_POINTER_FLAG_HOVER, __FILE__, __LINE__, "back at the same place: hover, not moved");
    protocol_expect(t, "pointer 0 0 0 leave", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"only the mouse leaves: pointer 0 X Y leave mouse\"}\n", __LINE__);
    protocol_test_finish();
}

// ---------------------------------------------------------------- protocol.audio (task 1B-62)
// The game plays sound 7 (bound to a 0.1 s tone) and sound 8 (unbound) in its first tick.
static void protocol_audio_tick(bmf_ctx* cx, void* state, const bmf_input* in) {
    protocol_test_state* s = (protocol_test_state*)state;
    s->ticks++;
    if (s->ticks == 1) {
        bmf_sfx_play(cx, 7, 1.0f, 0.0f);
        bmf_sfx_play(cx, 8, 0.5f, 0.0f);
    }
}

// The `audio` response without its counters that depend on the audio thread's timing.
static b32 protocol_audio_has(const char* text, const char* part) {
    return bmf_str_find(bmf_str_from_cstr(text), bmf_str_from_cstr(part), 0) >= 0;
}

static void test_protocol_audio(bmf_test* t) {
    bmf_game_desc game = protocol_test_game();
    game.name = "protocol_audio";
    game.tick = protocol_audio_tick;
    protocol_test_start(t, &game);
    protocol_expect(t, "audio", "{\"ok\":1,\"mode\":\"closed\",\"device_rate\":0,\"device_channels\":0,\"period_frames\":0,\"buffer_frames\":0,"
                    "\"frames_rendered\":0,\"underruns\":0,\"opens\":0,\"voices_playing\":0,\"plays\":0,\"voices_stolen\":0,\"plays_dropped\":0,"
                    "\"commands_dropped\":0,\"music_blocks\":0,\"sfx_played\":0,\"sfx_silent\":0,\"sfx_dropped\":0}\n", __LINE__);
    static i16 tone[4800];
    for (i32 i = 0; i < 4800; i++) tone[i] = (i16)((i / 50) % 2 ? 8000 : -8000);
    bmf_mixer_sound sound = { tone, 4800, 1, 48000, 0 };
    bmf_core_sound_set(7, sound);
    bmf_core_audio_open(1);   // the null device: the audio thread renders in real time and discards
    protocol_expect(t, "step 1", "{\"ok\":1,\"tick\":1}\n", __LINE__);
    // The play reaches the mixer when the audio thread next renders (within one 10 ms period). Wait
    // for both counters: the mixer counts the play when a render starts, the stream its frames after it returns.
    i64 waited = 0;
    while ((bmf_atomic_load_i64(&bmf_core_audio_mixer()->stats.plays) < 1 || bmf_platform_audio_stats().frames_rendered == 0) && waited < 2000000000) {
        bmf_platform_sleep_ns(1000000);
        waited += 1000000;
    }
    protocol_capture.length = 0;
    bmf_protocol_execute(bmf_str_from_cstr("audio"));
    const char* text = protocol_capture.text;
    char message[1400];
    bmf_fmt_buf(message, (i32)sizeof message, "audio after a bound and an unbound sfx: %s", text);
    bmf_check(t, protocol_audio_has(text, "\"mode\":\"null\"") && protocol_audio_has(text, "\"period_frames\":480") &&
              protocol_audio_has(text, "\"plays\":1,") && protocol_audio_has(text, "\"plays_dropped\":0,\"commands_dropped\":0,\"music_blocks\":0,\"sfx_played\":2,\"sfx_silent\":1,\"sfx_dropped\":0}") &&
              !protocol_audio_has(text, "\"frames_rendered\":0,"), __FILE__, __LINE__, message);
    bmf_test_note(t, text);

    // audio export (task 2-05): the bound tone as a mono 16-bit 48 kHz WAV, byte for byte; the
    // response names the codec and hashes the samples (task 2-30).
    char expected_export[400];
    bmf_fmt_buf(expected_export, (i32)sizeof expected_export,
                "{\"ok\":1,\"path\":\"out/test/protocol_audio.wav\",\"id\":7,\"frames\":4800,\"channels\":1,\"sample_rate\":48000,\"bytes\":9644,"
                "\"codec\":\"pcm16\",\"pcm_hash\":\"%016lx\"}\n", bmf_hash(tone, 9600, 0));
    protocol_expect(t, "audio export 7 out/test/protocol_audio.wav", expected_export, __LINE__);
    bmf_arena* arena = bmf_core_memory()->frame.base ? &bmf_core_memory()->frame : 0;
    bmf_str file = { 0, 0 };
    b32 read = arena && bmf_platform_file_read("out/test/protocol_audio.wav", arena, &file) == BMF_OK;
    static const u8 header[44] = { 'R', 'I', 'F', 'F', 0xA4, 0x25, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0,
                                   0x80, 0xBB, 0, 0, 0x00, 0x77, 1, 0, 2, 0, 16, 0, 'd', 'a', 't', 'a', 0x80, 0x25, 0, 0 };
    bmf_check(t, read && file.len == 9644 && bmf_memcmp(file.ptr, header, 44) == 0 && bmf_memcmp(file.ptr + 44, tone, 9600) == 0,
              __FILE__, __LINE__, "the WAV file: RIFF header, then the samples");
    if (arena) bmf_arena_reset(arena);
    // Music (task 2-30): an ADPCM sound exports its decoded samples, decoded block by block.
    static u8 adpcm[19 * BMF_ADPCM_CHANNEL_BYTES];
    static i16 decoded[19 * BMF_ADPCM_BLOCK_FRAMES];
    bmf_adpcm_encode(tone, 4800, 1, adpcm);
    for (i32 b = 0; b < 19; b++) bmf_adpcm_decode_block(adpcm, 4800, 1, b, decoded + b * BMF_ADPCM_BLOCK_FRAMES);
    bmf_mixer_sound music = { 0, 4800, 1, 48000, adpcm };
    bmf_core_sound_set(9, music);
    bmf_fmt_buf(expected_export, (i32)sizeof expected_export,
                "{\"ok\":1,\"path\":\"out/test/protocol_music.wav\",\"id\":9,\"frames\":4800,\"channels\":1,\"sample_rate\":48000,\"bytes\":9644,"
                "\"codec\":\"adpcm4\",\"pcm_hash\":\"%016lx\"}\n", bmf_hash(decoded, 9600, 0));
    protocol_expect(t, "audio export 9 out/test/protocol_music.wav", expected_export, __LINE__);
    read = arena && bmf_platform_file_read("out/test/protocol_music.wav", arena, &file) == BMF_OK;
    bmf_check(t, read && file.len == 9644 && bmf_memcmp(file.ptr, header, 44) == 0 && bmf_memcmp(file.ptr + 44, decoded, 9600) == 0,
              __FILE__, __LINE__, "the music WAV file: the same header, then the decoded samples");
    if (arena) bmf_arena_reset(arena);
    bmf_mixer_sound unbound = { 0, 0, 0, 0, 0 };
    bmf_core_sound_set(9, unbound);
    protocol_expect(t, "audio export 8 out/test/x.wav",
                    "{\"ok\":0,\"error\":\"bad_value\",\"detail\":\"no sound under id 8 (asset ids from assets.h, bound ids from bmf_sfx_bind)\"}\n", __LINE__);
    protocol_expect(t, "audio export 7", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: audio | audio export ID PATH (a sound as a 16-bit WAV file) | audio preset NAME (its bmf_sfx_desc)\"}\n", __LINE__);
    // audio preset (2-10 friction): every field of a preset, as bmf_sfx_preset returns it.
    protocol_capture.length = 0;
    bmf_protocol_execute(bmf_str_from_cstr("audio preset jump"));
    bmf_check(t, protocol_audio_has(protocol_capture.text, "{\"ok\":1,\"preset\":\"jump\",\"wave\":\"") &&
              protocol_audio_has(protocol_capture.text, "\"repeat\":") && protocol_audio_has(protocol_capture.text, "\"seed\":"),
              __FILE__, __LINE__, protocol_capture.text);
    protocol_expect(t, "audio preset tuba", "{\"ok\":0,\"error\":\"bad_value\",\"detail\":\"no preset 'tuba' (jump, coin, hit, explosion, power_up, ...: bmf_sfx_preset_name)\"}\n", __LINE__);

    bmf_core_audio_close();
    bmf_mixer_sound none = { 0, 0, 0, 0, 0 };
    bmf_core_sound_set(7, none);
    protocol_test_finish();
}

// ---------------------------------------------------------------- protocol.process
#if BMF_OS_LINUX || BMF_OS_ANDROID
// Linux (task 3-22b): the runner itself (/proc/self/exe) as `--game-child GAME <flags>`, the flags
// split as test_linux_split does; 256 + the signal when a signal ended the child.
static u32 test_spawn_game(const char* game_name, const char* flags, const char* script, i32 script_length, char* out, i32 capacity) {
    static char words[4096];
    const char* argv[64] = { "/proc/self/exe", "--game-child", game_name };
    i32 count = 3 + test_linux_split(flags, words, (i32)sizeof words, argv + 3, 60);
    argv[count] = 0;
    return test_linux_spawn(argv, script, script_length, out, capacity);
}
#endif
#if BMF_OS_MACOS
// macOS (task 3-42): the runner itself (bmf_apple_exe_path) as `--game-child GAME <flags>`, as Linux.
static u32 test_spawn_game(const char* game_name, const char* flags, const char* script, i32 script_length, char* out, i32 capacity) {
    static char words[4096];
    const char* argv[64] = { bmf_apple_exe_path(), "--game-child", game_name };
    i32 count = 3 + test_linux_split(flags, words, (i32)sizeof words, argv + 3, 60);
    argv[count] = 0;
    return test_apple_spawn(argv, script, script_length, out, capacity);
}
#endif
#if BMF_OS_WINDOWS
// Runs this test exe as `--game-child GAME <flags>` with `script` on stdin; collects stdout
// (and stderr) into out[0..capacity) and returns the exit code (0xFFFFFFFF if it did not start).
static u32 test_spawn_game(const char* game_name, const char* flags, const char* script, i32 script_length, char* out, i32 capacity) {
    WCHAR exe[1024];
    u32 n = GetModuleFileNameW(0, exe, 1024);
    exe[n] = 0;
    WCHAR cmd[2048];
    i32 len = 0;
    cmd[len++] = '"';
    for (u32 i = 0; i < n; i++) cmd[len++] = exe[i];
    const char* rest = "\" --game-child ";
    for (const char* c = rest; *c; c++) cmd[len++] = (WCHAR)*c;
    for (const char* c = game_name; *c && len < 1900; c++) cmd[len++] = (WCHAR)*c;
    cmd[len++] = ' ';
    for (const char* c = flags; *c && len < 2000; c++) cmd[len++] = (WCHAR)*c;   // ASCII flags
    cmd[len] = 0;
    SECURITY_ATTRIBUTES sa = { sizeof(SECURITY_ATTRIBUTES), 0, 1 };
    HANDLE in_read = 0, in_write = 0, out_read = 0, out_write = 0;
    if (!CreatePipe(&in_read, &in_write, &sa, 1 << 16)) return 0xFFFFFFFFu;
    if (!CreatePipe(&out_read, &out_write, &sa, 1 << 16)) return 0xFFFFFFFFu;
    SetHandleInformation(in_write, WIN32_HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(out_read, WIN32_HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si;
    bmf_memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = WIN32_STARTF_USESTDHANDLES;
    si.hStdInput = in_read;
    si.hStdOutput = out_write;
    si.hStdError = out_write;
    PROCESS_INFORMATION pi;
    bmf_memset(&pi, 0, sizeof pi);
    b32 started = CreateProcessW(exe, cmd, 0, 0, 1, 0, 0, 0, &si, &pi) != 0;
    CloseHandle(in_read);
    CloseHandle(out_write);
    if (started) {
        u32 written = 0;
        WriteFile(in_write, script, (u32)script_length, &written, 0);
    }
    CloseHandle(in_write);   // end of stdin
    i32 used = 0;
    if (started) {
        u32 got = 0;
        while (used < capacity - 1 && ReadFile(out_read, out + used, (u32)(capacity - 1 - used), &got, 0) && got) used += (i32)got;
    }
    out[used] = 0;
    CloseHandle(out_read);
    if (!started) return 0xFFFFFFFFu;
    WaitForSingleObject(pi.hProcess, (u32)WIN32_INFINITE);
    u32 code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return code;
}

#endif
#if BMF_OS_WINDOWS || BMF_OS_LINUX || BMF_OS_ANDROID || BMF_OS_MACOS
static u32 protocol_test_spawn(const char* flags, const char* script, i32 script_length, char* out, i32 capacity) {
    return test_spawn_game("protocol", flags, script, script_length, out, capacity);
}
#endif

static void test_protocol_process(bmf_test* t) {
#if BMF_OS_WINDOWS || BMF_OS_LINUX || BMF_OS_ANDROID || BMF_OS_MACOS
    static char script[8192];
    static char out[16384];
    // A scripted session: responses in order, watch events before their step's response, a line
    // over the limit answered with line_too_long, then quit.
    i32 length = bmf_fmt_buf(script, (i32)sizeof script, "hello\r\nstep 3\npress jump\nwatch jump.presses\nstep 2\nget jump.releases\ndump jump\n");
    for (i32 i = 0; i < 5000; i++) script[length++] = 'x';
    script[length++] = '\n';
    length += bmf_fmt_buf(script + length, (i32)sizeof script - length, "bogosity\n# a comment\n\nquit\nstep 1\n");   // far from every command (B-21a: `bogus` is now 2 edits from `focus`)
    u32 code = protocol_test_spawn("--headless --control --no-gpu", script, length, out, (i32)sizeof out);
    const char* expected =
        "{\"event\":\"start\",\"game\":\"protocol_test\",\"tick_rate\":60,\"seed\":0,\"mode\":\"headless\",\"gpu\":\"null\",\"software\":0,\"assets\":0,\"link\":\"static\"}\n"
        "{\"ok\":1,\"bmf\":1,\"game\":\"protocol_test\",\"tick_rate\":60}\n"
        "{\"ok\":1,\"tick\":3}\n"
        "{\"ok\":1}\n"
        "{\"ok\":1,\"path\":\"jump.presses\",\"value\":0}\n"
        "{\"event\":\"watch\",\"path\":\"jump.presses\",\"tick\":4,\"value\":1}\n"
        "{\"ok\":1,\"tick\":5}\n"
        "{\"ok\":1,\"path\":\"jump.releases\",\"value\":1}\n"
        "{\"ok\":1,\"fields\":{\"jump.down\":0,\"jump.presses\":1,\"jump.releases\":1}}\n"
        "{\"ok\":0,\"error\":\"line_too_long\",\"detail\":\"a request line is at most 4095 bytes\"}\n"
        "{\"ok\":0,\"error\":\"unknown_command\",\"detail\":\"no command 'bogosity' (help, hello, step, run, pause, press, axis, pointer, key, wheel, motion, focus, capture, get, set, expect, dump, watch, unwatch, hash, snap, restart, shot, audio, record, replay, profile, mem, log, phys, reload, quit)\"}\n"
        "{\"ok\":1}\n"
        "{\"event\":\"quit\",\"tick\":5,";   // frames depends on how lines were batched
    char message[2048];
    bmf_fmt_buf(message, (i32)sizeof message, "exit %u, output:\n%s", code, out);
    bmf_check(t, code == 0 && bmf_str_starts_with(bmf_str_from_cstr(out), bmf_str_from_cstr(expected)), __FILE__, __LINE__, message);
    i32 lines = 0;
    for (const char* c = out; *c; c++) lines += *c == '\n';
    bmf_check_eq_i64(t, lines, 13, __FILE__, __LINE__, "nothing after the quit line (the step after quit is not run)");

    // The end of stdin quits too (no quit command; the last line has no newline).
    code = protocol_test_spawn("--headless --control --no-gpu", "step 4\nget ticks", 16, out, (i32)sizeof out);
    const char* expected_eof =
        "{\"ok\":1,\"tick\":4}\n"
        "{\"ok\":1,\"path\":\"ticks\",\"value\":4}\n"
        "{\"event\":\"quit\",\"tick\":4,";
    bmf_fmt_buf(message, (i32)sizeof message, "exit %u, output:\n%s", code, out);
    i32 after_start = bmf_str_find_byte(bmf_str_from_cstr(out), '\n', 0) + 1;
    bmf_check(t, code == 0 && after_start > 0 && bmf_str_starts_with(bmf_str_from_cstr(out + after_start), bmf_str_from_cstr(expected_eof)), __FILE__, __LINE__, message);

    // Without --control nothing is read from stdin: a headless run ticks freely until killed, so
    // only the control path is tested here. A bad flag still fails before the protocol starts.
    code = protocol_test_spawn("--control --tick-rate 7", "", 0, out, (i32)sizeof out);
    bmf_check(t, code == 1 && bmf_str_find(bmf_str_from_cstr(out), bmf_str_from_cstr("\"error\":\"bad_args\""), 0) >= 0, __FILE__, __LINE__, out);
#endif
}

// ---------------------------------------------------------------- protocol.gpu_flag (task 3-10)
// `--gpu NAME` picks the backend, the start line names it ("gpu", "software"), and an explicit
// backend that is not compiled in (or cannot start) stops the run at start with
// gpu_backend_unavailable instead of falling back to the null backend.
static void protocol_test_gpu_run(bmf_test* t, const char* flags, const char* expected, b32 fails, i32 line) {
    static char out[16384];
    char message[17000];
    u32 code = protocol_test_spawn(flags, "quit\n", 5, out, (i32)sizeof out);
    b32 found = bmf_str_find(bmf_str_from_cstr(out), bmf_str_from_cstr(expected), 0) >= 0;
    bmf_fmt_buf(message, (i32)sizeof message, "%s: expected %s'%s'; exit %u, output:\n%s", flags, fails ? "exit 1 and " : "", expected, code, out);
    b32 error_line = bmf_str_find(bmf_str_from_cstr(out), bmf_str_from_cstr("{\"event\":\"error\",\"error\":\"gpu_backend_unavailable\""), 0) >= 0;
    bmf_check(t, found && (fails ? code == 1 && error_line : code == 0),
              __FILE__, line, message);
}

static void test_protocol_gpu_flag(bmf_test* t) {
#if BMF_OS_WINDOWS || BMF_OS_LINUX || BMF_OS_ANDROID
    protocol_test_gpu_run(t, "--headless --control --gpu null", "\"gpu\":\"null\",\"software\":0,", 0, __LINE__);
    protocol_test_gpu_run(t, "--headless --control --gpu webgpu", "\"detail\":\"--gpu webgpu: WebGPU exists in web builds only\"", 1, __LINE__);
#if BMF_OS_WINDOWS
    protocol_test_gpu_run(t, "--headless --control --gpu d3d11", "\"gpu\":\"d3d11\",\"software\":1,", 0, __LINE__);   // WARP
#else
    protocol_test_gpu_run(t, "--headless --control --gpu d3d11", "\"detail\":\"--gpu d3d11: D3D11 exists in Windows builds only\"", 1, __LINE__);
#endif
    // Vulkan (A-15: in this debug runner; Linux: every build, task 3-27): the start line names it
    // when this machine can start it (what an in-process init gets), else the run stops with the
    // same reason.
    bmf_gpu_desc desc;
    bmf_memset(&desc, 0, sizeof desc);
    desc.backend = BMF_GPU_BACKEND_VULKAN;
    desc.software = 1;
    char expected[600];
    b32 vulkan = bmf_gpu_init(&desc) == BMF_OK;
    if (vulkan) {
        bmf_fmt_buf(expected, (i32)sizeof expected, "\"gpu\":\"vulkan\",\"software\":%i,", bmf_gpu_adapter_software() ? 1 : 0);
        bmf_test_note(t, bmf_gpu_adapter_name());
        bmf_gpu_shutdown();
    } else {
        bmf_fmt_buf(expected, (i32)sizeof expected, "\"detail\":\"--gpu vulkan: %s\"", bmf_gpu_unavailable_reason());
        bmf_test_note(t, bmf_gpu_unavailable_reason());
    }
    protocol_test_gpu_run(t, "--headless --control --gpu vulkan", expected, !vulkan, __LINE__);
#elif BMF_OS_MACOS   // task 3-42: the null backend runs; the other platforms' backends stop the run
    protocol_test_gpu_run(t, "--headless --control --gpu null", "\"gpu\":\"null\",\"software\":0,", 0, __LINE__);
    protocol_test_gpu_run(t, "--headless --control --gpu webgpu", "\"detail\":\"--gpu webgpu: WebGPU exists in web builds only\"", 1, __LINE__);
    protocol_test_gpu_run(t, "--headless --control --gpu d3d11", "\"detail\":\"--gpu d3d11: D3D11 exists in Windows builds only\"", 1, __LINE__);
    // Metal (task 3-43): the start line names it where this Mac starts it (as an in-process init does).
    bmf_gpu_desc desc;
    bmf_memset(&desc, 0, sizeof desc);
    desc.backend = BMF_GPU_BACKEND_METAL;
    b32 metal = bmf_gpu_init(&desc) == BMF_OK;
    char expected[600];
    if (metal) { bmf_fmt_buf(expected, (i32)sizeof expected, "\"gpu\":\"metal\",\"software\":0,"); bmf_test_note(t, bmf_gpu_adapter_name()); bmf_gpu_shutdown(); }
    else bmf_fmt_buf(expected, (i32)sizeof expected, "\"detail\":\"--gpu metal: %s\"", bmf_gpu_unavailable_reason());
    protocol_test_gpu_run(t, "--headless --control --gpu metal", expected, !metal, __LINE__);
#endif
}

#if BMF_OS_WINDOWS   // D3D11
// ---------------------------------------------------------------- protocol.hardware_gpu (task 2-06)
// `--headless --hardware-gpu` runs on the device a hardware request gets (WARP where the machine
// has no hardware adapter); plain `--headless` on WARP. The adapter comes from `profile`'s report.
static void test_protocol_hardware_gpu(bmf_test* t) {
#if BMF_OS_WINDOWS
    gpu_d3d11_test_init(t, 0, 0, 0, 0);   // what a hardware request gets in this process
    char expected[160], message[2048];
    bmf_fmt_buf(expected, (i32)sizeof expected, "\"adapter\":\"%s\",\"software\":%i", gpu_d3d11.adapter_name, gpu_d3d11.warp ? 1 : 0);
    bmf_gpu_shutdown();
    static char out[16384];
    u32 code = protocol_test_spawn("--headless --hardware-gpu --control", "profile 2\nquit\n", 15, out, (i32)sizeof out);
    bmf_fmt_buf(message, (i32)sizeof message, "expected %s; exit %u, output:\n%s", expected, code, out);
    bmf_check(t, code == 0 && bmf_str_find(bmf_str_from_cstr(out), bmf_str_from_cstr(expected), 0) >= 0, __FILE__, __LINE__, message);
    code = protocol_test_spawn("--headless --control", "profile 2\nquit\n", 15, out, (i32)sizeof out);
    bmf_check(t, code == 0 && bmf_str_find(bmf_str_from_cstr(out), bmf_str_from_cstr("\"adapter\":\"Microsoft Basic Render Driver\",\"software\":1"), 0) >= 0,
              __FILE__, __LINE__, out);
    bmf_test_note(t, expected);
#endif
}
#endif

// ---------------------------------------------------------------- protocol.present (task 2-01)
// A game with a presentation block: the present callback runs once after init (2-05: zeroed block,
// empty input) and after every tick with the new state;
// draw sees it as cx->present; the protocol reads and writes it (get, set, dump); a set there is
// not hashed; snap save/load restores it; a tick that reads it crashes in a debug build.
typedef struct present_test_state { i32 ticks; i32 value; } present_test_state;
typedef struct present_test_block { i32 seen; i32 last_value; f32 smooth; } present_test_block;
static const bmf_field PRESENT_TEST_FIELDS[] = {
    { "ticks", BMF_FIELD_I32, offsetof(present_test_state, ticks), 1, 0 },
    { "value", BMF_FIELD_I32, offsetof(present_test_state, value), 1, 0 },
};
static const bmf_field PRESENT_TEST_BLOCK_FIELDS[] = {
    { "seen", BMF_FIELD_I32, offsetof(present_test_block, seen), 1, 0 },
    { "last_value", BMF_FIELD_I32, offsetof(present_test_block, last_value), 1, 0 },
    { "smooth", BMF_FIELD_F32, offsetof(present_test_block, smooth), 1, 0 },
};
static struct { i32 draw_seen; b32 tick_reads; const void* leaked; } present_test;
static void present_test_init(bmf_ctx* cx, void* state, u64 seed) {}
static void present_test_tick(bmf_ctx* cx, void* state, const bmf_input* in) {
    present_test_state* s = (present_test_state*)state;
    s->ticks++;
    s->value += 3;
    if (present_test.tick_reads) present_test.draw_seen = ((const present_test_block*)present_test.leaked)->seen;   // planted: reads the block in tick
}
static void present_test_present(bmf_ctx* cx, const void* state, void* present, const bmf_input* in) {
    const present_test_state* s = (const present_test_state*)state;
    present_test_block* p = (present_test_block*)present;
    p->seen++;
    p->last_value = s->value;
    p->smooth += ((f32)s->value - p->smooth) * 0.5f;
    present_test.leaked = present;
}
static void present_test_draw(bmf_ctx* cx, const void* state, f32 alpha) {
    if (cx->present) present_test.draw_seen = ((const present_test_block*)cx->present)->seen;
}
static bmf_game_desc present_test_game(void) {
    bmf_game_desc game;
    bmf_memset(&game, 0, sizeof game);
    game.api_version = BMF_API_VERSION;
    game.name = "present_test";
    game.state_size = (i32)sizeof(present_test_state);
    game.fields = PRESENT_TEST_FIELDS;
    game.field_count = 2;
    game.state_layout_hash = bmf_fields_hash(game.fields, game.field_count);
    game.init = present_test_init;
    game.tick = present_test_tick;
    game.draw = present_test_draw;
    game.present_size = (i32)sizeof(present_test_block);
    game.present_fields = PRESENT_TEST_BLOCK_FIELDS;
    game.present_field_count = 3;
    game.present = present_test_present;
    return game;
}

static void test_protocol_present(bmf_test* t) {
    char error[BMF_CORE_ERROR_MAX];
    bmf_game_desc game = present_test_game();
    bmf_core_options options;
    bmf_memset(&options, 0, sizeof options);
    options.time_scale = 1.0f;
    options.control = 1;
    bmf_check_eq_i64(t, bmf_core_start(&game, &options, error, (i32)sizeof error), BMF_OK, __FILE__, __LINE__, error);
    bmf_protocol_begin(protocol_test_output, 0);
    protocol_expect(t, "get seen", "{\"ok\":1,\"path\":\"seen\",\"value\":1}\n", __LINE__);   // present ran after init
    protocol_expect(t, "step 4", "{\"ok\":1,\"tick\":4}\n", __LINE__);
    protocol_expect(t, "get seen", "{\"ok\":1,\"path\":\"seen\",\"value\":5}\n", __LINE__);
    protocol_expect(t, "get last_value", "{\"ok\":1,\"path\":\"last_value\",\"value\":12}\n", __LINE__);
    protocol_expect(t, "dump", "{\"ok\":1,\"fields\":{\"tick\":4,\"ticks\":4,\"value\":12},\"present\":{\"seen\":5,\"last_value\":12,\"smooth\":9.1875}}\n", __LINE__);
    u64 hash = bmf_core_state_hash();
    protocol_expect(t, "set smooth 2.5", "{\"ok\":1,\"path\":\"smooth\",\"value\":2.5}\n", __LINE__);
    bmf_check(t, bmf_core_state_hash() == hash, __FILE__, __LINE__, "a set in the presentation block does not change the state hash");
    protocol_expect(t, "snap save a", "{\"ok\":1,\"name\":\"a\",\"tick\":4}\n", __LINE__);
    protocol_expect(t, "step 2", "{\"ok\":1,\"tick\":6}\n", __LINE__);
    protocol_expect(t, "snap load a", "{\"ok\":1,\"name\":\"a\",\"tick\":4}\n", __LINE__);
    protocol_expect(t, "get smooth", "{\"ok\":1,\"path\":\"smooth\",\"value\":2.5}\n", __LINE__);
    bmf_core_draw(0.0f);
    bmf_check_eq_i64(t, present_test.draw_seen, 5, __FILE__, __LINE__, "draw sees the block as cx->present (the snapshot's copy)");
    protocol_expect(t, "get nothere", "{\"ok\":0,\"error\":\"unknown_path\",\"detail\":\"no field 'nothere' (dump lists the fields)\"}\n", __LINE__);
    bmf_protocol_end();
    bmf_core_stop();
}

// A tick that reads the presentation block crashes in a debug build (expected crash).
static void test_protocol_present_read_in_tick(bmf_test* t) {
    char error[BMF_CORE_ERROR_MAX];
    bmf_game_desc game = present_test_game();
    bmf_core_options options;
    bmf_memset(&options, 0, sizeof options);
    options.time_scale = 1.0f;
    bmf_check_eq_i64(t, bmf_core_start(&game, &options, error, (i32)sizeof error), BMF_OK, __FILE__, __LINE__, error);
    bmf_core_step(1);                 // present ran once: the block's address is known
    present_test.tick_reads = 1;
    bmf_core_step(1);                 // the planted read in tick
}
