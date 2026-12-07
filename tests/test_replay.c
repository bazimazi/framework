// Tests for src/debug/replay.c (task 1A-33): the RLE codec, record then replay giving the same
// hash sequence (protocol and process), verification failing at the expected checkpoint with a
// field diff after one input byte is mutated, the session recording, and the error paths.
// Uses the protocol test game and helpers of tests/test_protocol.c.

// ---------------------------------------------------------------- replay.rle
static void test_replay_rle(bmf_test* t) {
    static u8 data[4096], encoded[4096 + 64], decoded[4096];
    i32 sizes[] = { 0, 1, 2, 3, 127, 128, 129, 130, 257, 4096 };
    for (i32 pattern = 0; pattern < 4; pattern++) {
        for (i32 s = 0; s < (i32)(sizeof sizes / sizeof sizes[0]); s++) {
            i64 n = sizes[s];
            bmf_rng rng;
            bmf_rng_seed(&rng, (u64)(pattern * 100 + s), 3);
            for (i64 i = 0; i < n; i++) {
                u32 r = bmf_rng_next_u32(&rng);
                data[i] = pattern == 0 ? 0                                   // all zero
                        : pattern == 1 ? (u8)r                                // noise
                        : pattern == 2 ? (u8)((i / ((r >> 28) + 1)) & 3)      // short runs
                        : (u8)(i % 300 < 150 ? 7 : (u8)r);                    // long runs and noise
            }
            i64 size = bmf_replay_rle_encode(data, n, encoded);
            char message[96];
            bmf_fmt_buf(message, (i32)sizeof message, "pattern %i, %li bytes", pattern, n);
            bmf_check(t, size <= bmf_replay_rle_bound(n), __FILE__, __LINE__, message);
            bmf_check_eq_i64(t, bmf_replay_rle_decode(encoded, size, decoded, n), size, __FILE__, __LINE__, message);
            bmf_check_eq_mem(t, decoded, data, n, __FILE__, __LINE__, message);
        }
    }
    // 224 zero bytes (an unchanged bmf_input delta) take 4 bytes: two runs.
    bmf_memset(data, 0, 224);
    bmf_check_eq_i64(t, bmf_replay_rle_encode(data, 224, encoded), 4, __FILE__, __LINE__, "224 zeros");
    // Malformed input: truncated literal, truncated run, too much output.
    const u8 truncated_literal[] = { 5, 1, 2 };
    const u8 truncated_run[] = { 200 };
    const u8 too_long[] = { 255, 9 };
    bmf_check_eq_i64(t, bmf_replay_rle_decode(truncated_literal, 3, decoded, 6), -1, __FILE__, __LINE__, "truncated literal");
    bmf_check_eq_i64(t, bmf_replay_rle_decode(truncated_run, 1, decoded, 74), -1, __FILE__, __LINE__, "truncated run");
    bmf_check_eq_i64(t, bmf_replay_rle_decode(too_long, 2, decoded, 10), -1, __FILE__, __LINE__, "run longer than the output");
}

// ---------------------------------------------------------------- helpers
static char replay_test_dir[1024];

static void replay_test_path(char* out, i32 capacity, const char* name) {
    if (!replay_test_dir[0]) bmf_platform_exe_dir(replay_test_dir, (i32)sizeof replay_test_dir);
    bmf_fmt_buf(out, capacity, "%s%s", replay_test_dir, name);
}

static void replay_test_start(bmf_test* t, u64 seed) {
    bmf_game_desc game = protocol_test_game();
    char error[BMF_CORE_ERROR_MAX];
    bmf_core_options options;
    bmf_memset(&options, 0, sizeof options);
    options.time_scale = 1.0f;
    options.control = 1;
    options.seed = seed;
    bmf_check_eq_i64(t, bmf_core_start(&game, &options, error, (i32)sizeof error), BMF_OK, __FILE__, __LINE__, error);
    bmf_core_set_view((bmf_draw2d_view){ 1280, 720, 1.0f });
    bmf_protocol_begin(protocol_test_output, 0);
}

static void replay_test_run(const char* request) {
    protocol_capture.length = 0;
    protocol_capture.text[0] = 0;
    bmf_protocol_execute(bmf_str_from_cstr(request));
}

enum { REPLAY_TEST_TICKS = 250 };
static u64 replay_test_hashes[REPLAY_TEST_TICKS + 1];

// Records a session with every kind of input and a protocol `set`, from tick 10 to tick 260:
// 250 ticks; hashes[i] = state hash after i recorded ticks.
static void replay_test_record(bmf_test* t, const char* path) {
    replay_test_start(t, 7);
    replay_test_run("step 10");
    char request[1200];
    bmf_fmt_buf(request, (i32)sizeof request, "record start %s", path);
    replay_test_run(request);
    bmf_check(t, core_test_contains(protocol_capture.text, "\"tick\":10}"), __FILE__, __LINE__, protocol_capture.text);
    replay_test_hashes[0] = bmf_core_state_hash();
    for (i32 i = 1; i <= REPLAY_TEST_TICKS; i++) {
        if (i == 5) replay_test_run("press jump 3");
        if (i == 40) replay_test_run("axis move 0.25 -0.5 30");
        if (i == 75) replay_test_run("pointer 0 1.5 2 down");
        if (i == 80) replay_test_run("pointer 0 1.5 2 up");
        if (i == 100) replay_test_run("set values[1] 9.5");
        if (i == 130) replay_test_run("key space down");
        if (i == 133) replay_test_run("key space up");
        if (i == 200) replay_test_run("press jump");
        bmf_core_step(1);
        replay_test_hashes[i] = bmf_core_state_hash();
    }
    replay_test_run("record stop");
    bmf_check(t, core_test_contains(protocol_capture.text, "{\"ok\":1,\"ticks\":250,\"bytes\":"), __FILE__, __LINE__, protocol_capture.text);
    bmf_check(t, core_test_contains(protocol_capture.text, "\"checkpoints\":6}"), __FILE__, __LINE__, protocol_capture.text);   // 10, 70, 130, 190, 250, 260
    bmf_protocol_end();
    bmf_core_stop();
}

// ---------------------------------------------------------------- replay.roundtrip
static void test_replay_roundtrip(bmf_test* t) {
    char path[1200], request[1300];
    replay_test_path(path, (i32)sizeof path, "replay_test.bmfr");
    replay_test_record(t, path);

    // A fresh run (another seed: the replay brings its own start state) replays it.
    replay_test_start(t, 99);
    bmf_fmt_buf(request, (i32)sizeof request, "replay %s", path);
    replay_test_run(request);
    bmf_check(t, core_test_contains(protocol_capture.text, "\"start_tick\":10,\"end_tick\":260,\"checkpoints\":6}"), __FILE__, __LINE__, protocol_capture.text);
    bmf_check(t, bmf_replay_playing() && bmf_core_ctx()->tick == 10, __FILE__, __LINE__, "playing from tick 10");
    b32 same = bmf_core_state_hash() == replay_test_hashes[0];
    i32 first_difference = -1;
    for (i32 i = 1; i <= REPLAY_TEST_TICKS; i++) {
        protocol_capture.length = 0;
        bmf_core_step(1);
        if (bmf_core_state_hash() != replay_test_hashes[i] && first_difference < 0) first_difference = i;
    }
    same &= first_difference < 0;
    char message[256];
    bmf_fmt_buf(message, (i32)sizeof message, "identical hash sequence (first difference after %i ticks)", first_difference);
    bmf_check(t, same, __FILE__, __LINE__, message);
    // The last tick ends the replay with the verdict; later ticks take live input again.
    bmf_check(t, core_test_contains(protocol_capture.text, "{\"event\":\"replay\",\"verify\":\"ok\",\"ticks\":250,\"checkpoints\":6,\"hash\":\""), __FILE__, __LINE__, protocol_capture.text);
    bmf_check(t, !bmf_replay_playing() && bmf_replay_verified(), __FILE__, __LINE__, "replay over, verified");
    bmf_protocol_end();
    bmf_core_stop();
}

// ---------------------------------------------------------------- replay.mutated
static void test_replay_mutated(bmf_test* t) {
    char path[1200], bad_path[1200], request[1300];
    replay_test_path(path, (i32)sizeof path, "replay_test.bmfr");
    replay_test_path(bad_path, (i32)sizeof bad_path, "replay_mutated.bmfr");
    replay_test_record(t, path);
    bmf_arena* arena = &bmf_core_memory()->permanent;
    i64 mark = bmf_arena_mark(arena);
    bmf_str file;
    bmf_check_eq_i64(t, bmf_platform_file_read(path, arena, &file), BMF_OK, __FILE__, __LINE__, "read the replay");
    u8* bytes = (u8*)file.ptr;

    // Tick 139 (the 130th recorded tick) samples `key space down`: its delta record starts with a
    // literal run of one byte, 0x01 (bit 0 of `down`). Clearing it flips `jump` down for every later
    // tick until a delta flips it back (XOR chain): the state diverges from tick 139 on.
    i64 at = bmf_replay_input_offset(bytes, file.len, 139);
    bmf_check(t, at > 0 && bytes[at] == 0x00 && bytes[at + 1] == 0x01, __FILE__, __LINE__, "tick 139: literal run of one byte 0x01");
    bytes[at + 1] = 0x00;
    bmf_check_eq_i64(t, bmf_platform_file_write_atomic(bad_path, bytes, file.len), BMF_OK, __FILE__, __LINE__, "write the mutated replay");
    bmf_arena_pop_to(arena, mark);

    // Verification fails at the first checkpoint after the divergence (190), names the field that
    // differs (jump.down: 1 instead of 0) and shows its value at the last good checkpoint (130).
    replay_test_start(t, 7);
    bmf_fmt_buf(request, (i32)sizeof request, "replay %s", bad_path);
    replay_test_run(request);
    static char events[1 << 16];
    events[0] = 0;
    i32 events_length = 0;
    for (i32 i = 0; i < REPLAY_TEST_TICKS && bmf_replay_playing(); i++) {
        protocol_capture.length = 0;
        protocol_capture.text[0] = 0;
        bmf_core_step(1);
        if (protocol_capture.length && events_length + protocol_capture.length < (i32)sizeof events) {
            bmf_memcpy(events + events_length, protocol_capture.text, protocol_capture.length + 1);
            events_length += protocol_capture.length;
        }
    }
    bmf_check(t, core_test_contains(events, "{\"event\":\"replay\",\"verify\":\"mismatch\",\"tick\":190,\"last_match\":130,\"expected\":\""), __FILE__, __LINE__, events);
    bmf_check(t, core_test_contains(events, "\"fields\":[{\"path\":\"jump.down\",\"value\":1,\"at_last_match\":0}]}"), __FILE__, __LINE__, events);
    bmf_check(t, !bmf_replay_playing() && !bmf_replay_verified(), __FILE__, __LINE__, "stopped at the mismatch");
    bmf_check_eq_i64(t, bmf_core_ctx()->tick, 190, __FILE__, __LINE__, "the replay stopped at tick 190");
    bmf_protocol_end();
    bmf_core_stop();

    // Second mutation: tick 209 (`press jump`) has the delta [0x00 0x01] [run 7 x 0x00] [0x00 0x01]:
    // clear the `pressed` byte (offset + 5). From tick 210 on the XOR chain keeps `pressed` set, so
    // jump.presses grows each tick; at the last good checkpoint (190) it was 2 (0 at the start).
    mark = bmf_arena_mark(arena);
    bmf_check_eq_i64(t, bmf_platform_file_read(path, arena, &file), BMF_OK, __FILE__, __LINE__, "read the replay again");
    bytes = (u8*)file.ptr;
    at = bmf_replay_input_offset(bytes, file.len, 209);
    bmf_check(t, at > 0 && bytes[at + 1] == 0x01 && bytes[at + 4] == 0x00 && bytes[at + 5] == 0x01, __FILE__, __LINE__, "tick 209 delta layout");
    bytes[at + 5] = 0x00;
    bmf_check_eq_i64(t, bmf_platform_file_write_atomic(bad_path, bytes, file.len), BMF_OK, __FILE__, __LINE__, "write the second mutation");
    bmf_arena_pop_to(arena, mark);
    replay_test_start(t, 7);
    replay_test_run(request);
    events[0] = 0;
    events_length = 0;
    for (i32 i = 0; i < REPLAY_TEST_TICKS && bmf_replay_playing(); i++) {
        protocol_capture.length = 0;
        protocol_capture.text[0] = 0;
        bmf_core_step(1);
        if (protocol_capture.length && events_length + protocol_capture.length < (i32)sizeof events) {
            bmf_memcpy(events + events_length, protocol_capture.text, protocol_capture.length + 1);
            events_length += protocol_capture.length;
        }
    }
    bmf_check(t, core_test_contains(events, "\"verify\":\"mismatch\",\"tick\":250,\"last_match\":190,"), __FILE__, __LINE__, events);
    bmf_check(t, core_test_contains(events, "\"path\":\"jump.presses\",\"value\":") && core_test_contains(events, "\"at_last_match\":2}"), __FILE__, __LINE__, events);
    bmf_protocol_end();
    bmf_core_stop();

#if BMF_OS_WINDOWS || BMF_OS_LINUX
    // The same through --replay --verify in a process: exit 0 for the good file, 1 for the (second) mutated one.
    static char out[1 << 16];
    char flags[1400];
    bmf_fmt_buf(flags, (i32)sizeof flags, "--replay \"%s\" --verify", path);
    u32 code = protocol_test_spawn(flags, "", 0, out, (i32)sizeof out);
    bmf_check(t, code == 0 && core_test_contains(out, "{\"event\":\"replay\",\"verify\":\"ok\",\"ticks\":250,\"checkpoints\":6,"), __FILE__, __LINE__, out);
    bmf_fmt_buf(flags, (i32)sizeof flags, "--replay \"%s\" --verify", bad_path);
    code = protocol_test_spawn(flags, "", 0, out, (i32)sizeof out);
    bmf_check(t, code == 1 && core_test_contains(out, "\"verify\":\"mismatch\",\"tick\":250,\"last_match\":190"), __FILE__, __LINE__, out);
    // Without --verify the replay plays (headless, null GPU) and the run ends with it.
    bmf_fmt_buf(flags, (i32)sizeof flags, "--replay \"%s\" --headless --no-gpu", path);
    code = protocol_test_spawn(flags, "", 0, out, (i32)sizeof out);
    bmf_check(t, code == 0 && core_test_contains(out, "{\"event\":\"replay\",\"state\":\"end\",\"tick\":260}") && core_test_contains(out, "{\"event\":\"quit\",\"tick\":260,"),
              __FILE__, __LINE__, out);
#endif
    bmf_platform_file_delete(bad_path);
    bmf_platform_file_delete(path);
}

// ---------------------------------------------------------------- replay.session
static void test_replay_session(bmf_test* t) {
    char path[1200], request[1300], error[256];
    replay_test_path(path, (i32)sizeof path, "replay_session.bmfr");
    replay_test_start(t, 3);
    replay_test_run("press jump 5");
    replay_test_run("step 77");
    replay_test_run("set count 4");
    replay_test_run("step 5");
    u64 expected = bmf_core_state_hash();
    bmf_check_eq_i64(t, bmf_replay_write_session(path, error, (i32)sizeof error), BMF_OK, __FILE__, __LINE__, error);
    replay_test_run("step 3");   // the session keeps recording after a write
    bmf_protocol_end();
    bmf_core_stop();

    replay_test_start(t, 3);
    bmf_fmt_buf(request, (i32)sizeof request, "replay %s", path);
    replay_test_run(request);
    bmf_check(t, core_test_contains(protocol_capture.text, "\"start_tick\":0,\"end_tick\":82,\"checkpoints\":3}"), __FILE__, __LINE__, protocol_capture.text);   // 0, 60, 82
    protocol_capture.length = 0;
    replay_test_run("step 82");
    bmf_check(t, core_test_contains(protocol_capture.text, "{\"event\":\"replay\",\"verify\":\"ok\",\"ticks\":82,\"checkpoints\":3,"), __FILE__, __LINE__, protocol_capture.text);
    bmf_check(t, bmf_core_state_hash() == expected, __FILE__, __LINE__, "the session replays to the same state (the set included)");
    bmf_protocol_end();
    bmf_core_stop();
    bmf_platform_file_delete(path);
}

// ---------------------------------------------------------------- replay.expect
// `expect PATH VALUE` (task 1B-63): checks the value text now, and a recording carries it (record
// 0x04) so --verify checks it at the same point; a doctored expectation fails with the field, the
// expected and the actual value, also through --replay --verify in a process (exit 1).
static void test_replay_expect(bmf_test* t) {
    char path[1200], bad_path[1200], request[1300];
    replay_test_path(path, (i32)sizeof path, "replay_expect.bmfr");
    replay_test_path(bad_path, (i32)sizeof bad_path, "replay_expect_bad.bmfr");
    replay_test_start(t, 5);
    replay_test_run("step 5");
    bmf_fmt_buf(request, (i32)sizeof request, "record start %s", path);
    replay_test_run(request);
    replay_test_run("step 3");
    protocol_expect(t, "expect ticks 8", "{\"ok\":1,\"path\":\"ticks\",\"value\":8}\n", __LINE__);
    protocol_expect(t, "expect ticks 9", "{\"ok\":0,\"error\":\"expect_failed\",\"detail\":\"ticks: expected 9, actual 8\"}\n", __LINE__);
    protocol_expect(t, "expect move [0,0]", "{\"ok\":1,\"path\":\"move\",\"value\":[0,0]}\n", __LINE__);
    protocol_expect(t, "expect move [0, 0]", "{\"ok\":0,\"error\":\"expect_failed\",\"detail\":\"move: expected [0, 0], actual [0,0]\"}\n", __LINE__);   // the text as get prints it
    protocol_expect(t, "expect nothere 1", "{\"ok\":0,\"error\":\"unknown_path\",\"detail\":\"no field 'nothere' (dump lists the fields)\"}\n", __LINE__);
    protocol_expect(t, "expect ticks", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: expect PATH VALUE (VALUE as get prints it)\"}\n", __LINE__);
    replay_test_run("set count 3");
    replay_test_run("step 70");
    protocol_expect(t, "expect count 3", "{\"ok\":1,\"path\":\"count\",\"value\":3}\n", __LINE__);
    replay_test_run("record stop");
    bmf_check(t, core_test_contains(protocol_capture.text, "{\"ok\":1,\"ticks\":73,"), __FILE__, __LINE__, protocol_capture.text);
    bmf_protocol_end();
    bmf_core_stop();

    // Played with verification: both expectations hold.
    replay_test_start(t, 5);
    bmf_fmt_buf(request, (i32)sizeof request, "replay %s", path);
    replay_test_run(request);
    protocol_capture.length = 0;
    replay_test_run("step 73");
    bmf_check(t, core_test_contains(protocol_capture.text, "{\"event\":\"replay\",\"verify\":\"ok\",\"ticks\":73,"), __FILE__, __LINE__, protocol_capture.text);
    bmf_protocol_end();
    bmf_core_stop();

    // The first expectation's value text "8" (bytes "ticks8": path then value) becomes "7".
    bmf_arena* arena = &bmf_core_memory()->permanent;
    i64 mark = bmf_arena_mark(arena);
    bmf_str file;
    bmf_check_eq_i64(t, bmf_platform_file_read(path, arena, &file), BMF_OK, __FILE__, __LINE__, "read the replay");
    i32 at = bmf_str_find(file, bmf_str_from_cstr("ticks8"), 0);
    bmf_check(t, at > 0 && bmf_str_find(file, bmf_str_from_cstr("ticks8"), at + 1) < 0, __FILE__, __LINE__, "one expectation record for ticks");
    if (at > 0) ((u8*)file.ptr)[at + 5] = '7';
    bmf_check_eq_i64(t, bmf_platform_file_write_atomic(bad_path, file.ptr, file.len), BMF_OK, __FILE__, __LINE__, "write the doctored replay");
    bmf_arena_pop_to(arena, mark);
    replay_test_start(t, 5);
    bmf_fmt_buf(request, (i32)sizeof request, "replay %s", bad_path);
    replay_test_run(request);
    protocol_capture.length = 0;
    replay_test_run("step 73");
    bmf_check(t, core_test_contains(protocol_capture.text, "{\"event\":\"replay\",\"verify\":\"expect_failed\",\"tick\":8,\"path\":\"ticks\",\"expected\":\"7\",\"actual\":\"8\"}"),
              __FILE__, __LINE__, protocol_capture.text);
    bmf_check(t, !bmf_replay_playing() && !bmf_replay_verified(), __FILE__, __LINE__, "stopped at the failed expectation");
    bmf_check_eq_i64(t, bmf_core_ctx()->tick, 78, __FILE__, __LINE__, "from tick 5: the replay stopped at tick 8, live ticks after it");
    bmf_protocol_end();
    bmf_core_stop();

#if BMF_OS_WINDOWS || BMF_OS_LINUX
    static char out[1 << 16];
    char flags[1400];
    bmf_fmt_buf(flags, (i32)sizeof flags, "--replay \"%s\" --verify", path);
    u32 code = protocol_test_spawn(flags, "", 0, out, (i32)sizeof out);
    bmf_check(t, code == 0 && core_test_contains(out, "{\"event\":\"replay\",\"verify\":\"ok\",\"ticks\":73,"), __FILE__, __LINE__, out);
    bmf_fmt_buf(flags, (i32)sizeof flags, "--replay \"%s\" --verify", bad_path);
    code = protocol_test_spawn(flags, "", 0, out, (i32)sizeof out);
    bmf_check(t, code == 1 && core_test_contains(out, "\"verify\":\"expect_failed\",\"tick\":8,\"path\":\"ticks\",\"expected\":\"7\",\"actual\":\"8\"}"), __FILE__, __LINE__, out);
#endif
    bmf_platform_file_delete(bad_path);
    bmf_platform_file_delete(path);
}

// ---------------------------------------------------------------- replay.errors
static void test_replay_errors(bmf_test* t) {
    char path[1200], request[1300], error[256];
    replay_test_path(path, (i32)sizeof path, "replay_errors.bmfr");
    replay_test_start(t, 1);
    protocol_expect(t, "record stop", "{\"ok\":0,\"error\":\"record_failed\",\"detail\":\"not recording (record start PATH first)\"}\n", __LINE__);
    protocol_expect(t, "record go", "{\"ok\":0,\"error\":\"bad_args\",\"detail\":\"usage: record start PATH | record stop\"}\n", __LINE__);
    protocol_expect(t, "replay nothere.bmfr", "{\"ok\":0,\"error\":\"replay_failed\",\"detail\":\"cannot read 'nothere.bmfr'\"}\n", __LINE__);
    bmf_fmt_buf(request, (i32)sizeof request, "record start %s", path);
    replay_test_run(request);
    replay_test_run(request);
    bmf_check(t, core_test_contains(protocol_capture.text, "{\"ok\":0,\"error\":\"record_failed\",\"detail\":\"already recording to"), __FILE__, __LINE__, protocol_capture.text);
    // A hot reload breaks the explicit recording.
    bmf_game_desc same = *bmf_core_game();
    bmf_check_eq_i64(t, bmf_core_swap_game(&same, error, (i32)sizeof error), BMF_CORE_SWAP_KEPT, __FILE__, __LINE__, error);
    protocol_expect(t, "record stop", "{\"ok\":0,\"error\":\"record_failed\",\"detail\":\"the recording broke: the game was hot-reloaded during the recording\"}\n", __LINE__);
    replay_test_run(request);
    replay_test_run("step 3");
    replay_test_run("record stop");
    bmf_check(t, core_test_contains(protocol_capture.text, "{\"ok\":1,\"ticks\":3,"), __FILE__, __LINE__, protocol_capture.text);
    bmf_protocol_end();
    bmf_core_stop();

    // Another game cannot play it.
    bmf_game_desc other = core_test_game();
    bmf_core_options options = core_test_options();
    bmf_check_eq_i64(t, bmf_core_start(&other, &options, error, (i32)sizeof error), BMF_OK, __FILE__, __LINE__, error);
    bmf_protocol_begin(protocol_test_output, 0);
    bmf_fmt_buf(request, (i32)sizeof request, "replay %s", path);
    replay_test_run(request);
    bmf_check(t, core_test_contains(protocol_capture.text, "{\"ok\":0,\"error\":\"replay_failed\",\"detail\":") &&
                 core_test_contains(protocol_capture.text, "was recorded with another game name (game \\\"protocol_test\\\", 60 Hz)"), __FILE__, __LINE__, protocol_capture.text);
    // A file that is not a replay.
    bmf_check_eq_i64(t, bmf_platform_file_write_atomic(path, "not a replay at all", 19), BMF_OK, __FILE__, __LINE__, "write junk");
    replay_test_run(request);
    bmf_check(t, core_test_contains(protocol_capture.text, "is not a .bmfr replay of version 1..4"), __FILE__, __LINE__, protocol_capture.text);
    bmf_protocol_end();
    bmf_core_stop();
    bmf_platform_file_delete(path);
}

// ---------------------------------------------------------------- replay.restart (task 2-06)
// A save round trip in one recording: a game that reads its save in init and writes it at tick 3
// runs with --save FILE (none yet), `restart` re-runs init, which now loads what the run wrote;
// the tick goes on, the presentation block is rebuilt, a second restart counts. The replay then
// verifies with the save file deleted (the restart record carries the state after init), the
// block is rebuilt there too, and `restart` is refused while a replay plays.
typedef struct restart_test_state { i32 ticks; i32 loaded; i32 inits; i32 level_used; } restart_test_state;
typedef struct restart_test_block { i32 seen; i32 loaded; } restart_test_block;
static const bmf_field RESTART_TEST_FIELDS[] = {
    { "ticks", BMF_FIELD_I32, offsetof(restart_test_state, ticks), 1, 0 },
    { "loaded", BMF_FIELD_I32, offsetof(restart_test_state, loaded), 1, 0 },
    { "inits", BMF_FIELD_I32, offsetof(restart_test_state, inits), 1, 0 },
    { "level_used", BMF_FIELD_I32, offsetof(restart_test_state, level_used), 1, 0 },
};
static const bmf_field RESTART_TEST_BLOCK_FIELDS[] = {
    { "seen", BMF_FIELD_I32, offsetof(restart_test_block, seen), 1, 0 },
    { "shown", BMF_FIELD_I32, offsetof(restart_test_block, loaded), 1, 0 },
};
static void restart_test_init(bmf_ctx* cx, void* state, u64 seed) {
    restart_test_state* s = (restart_test_state*)state;
    i32 value = 0;
    s->loaded = bmf_save_read(cx, &value, (i32)sizeof value) == (i32)sizeof value ? value : -1;
    s->inits = 1 + (i32)cx->tick;   // cx->tick is 0 in every init
    bmf_arena_push(cx->level, 4096);   // as a bound sound would: the level arena starts empty again
    s->level_used = (i32)cx->level->used;
}
static void restart_test_tick(bmf_ctx* cx, void* state, const bmf_input* in) {
    restart_test_state* s = (restart_test_state*)state;
    s->ticks++;
    if (s->ticks == 3) {
        i32 value = 30 + s->loaded;
        bmf_save_write(cx, &value, (i32)sizeof value);
    }
}
static void restart_test_present(bmf_ctx* cx, const void* state, void* present, const bmf_input* in) {
    restart_test_block* p = (restart_test_block*)present;
    p->seen++;
    p->loaded = ((const restart_test_state*)state)->loaded;
}
static void restart_test_draw(bmf_ctx* cx, const void* state, f32 alpha) {}

static void restart_test_begin(bmf_test* t, const char* save_path) {
    bmf_game_desc game;
    bmf_memset(&game, 0, sizeof game);
    game.api_version = BMF_API_VERSION;
    game.name = "restart_test";
    game.state_size = (i32)sizeof(restart_test_state);
    game.fields = RESTART_TEST_FIELDS;
    game.field_count = 4;
    game.state_layout_hash = bmf_fields_hash(game.fields, game.field_count);
    game.init = restart_test_init;
    game.tick = restart_test_tick;
    game.draw = restart_test_draw;
    game.present_size = (i32)sizeof(restart_test_block);
    game.present_fields = RESTART_TEST_BLOCK_FIELDS;
    game.present_field_count = 2;
    game.present = restart_test_present;
    char error[BMF_CORE_ERROR_MAX];
    bmf_core_options options;
    bmf_memset(&options, 0, sizeof options);
    options.time_scale = 1.0f;
    options.control = 1;
    options.headless = 1;
    options.save_path = save_path;
    bmf_check_eq_i64(t, bmf_core_start(&game, &options, error, (i32)sizeof error), BMF_OK, __FILE__, __LINE__, error);
    bmf_protocol_begin(protocol_test_output, 0);
}

static void test_replay_restart(bmf_test* t) {
    char path[1200], save[1200], request[1300];
    replay_test_path(path, (i32)sizeof path, "replay_restart.bmfr");
    replay_test_path(save, (i32)sizeof save, "replay_restart.sav");
    bmf_platform_file_delete(save);
    restart_test_begin(t, save);
    bmf_fmt_buf(request, (i32)sizeof request, "record start %s", path);
    replay_test_run(request);
    protocol_expect(t, "expect loaded -1", "{\"ok\":1,\"path\":\"loaded\",\"value\":-1}\n", __LINE__);
    replay_test_run("step 5");                                   // tick 3 writes 29
    protocol_expect(t, "restart", "{\"ok\":1,\"tick\":5,\"restarts\":1}\n", __LINE__);
    protocol_expect(t, "expect loaded 29", "{\"ok\":1,\"path\":\"loaded\",\"value\":29}\n", __LINE__);
    protocol_expect(t, "expect ticks 0", "{\"ok\":1,\"path\":\"ticks\",\"value\":0}\n", __LINE__);
    protocol_expect(t, "expect inits 1", "{\"ok\":1,\"path\":\"inits\",\"value\":1}\n", __LINE__);
    protocol_expect(t, "expect level_used 4096", "{\"ok\":1,\"path\":\"level_used\",\"value\":4096}\n", __LINE__);
    protocol_expect(t, "get tick", "{\"ok\":1,\"path\":\"tick\",\"value\":5}\n", __LINE__);
    protocol_expect(t, "expect seen 1", "{\"ok\":1,\"path\":\"seen\",\"value\":1}\n", __LINE__);   // rebuilt: zeroed, present once
    protocol_expect(t, "expect shown 29", "{\"ok\":1,\"path\":\"shown\",\"value\":29}\n", __LINE__);
    replay_test_run("step 4");                                   // tick 3 of the new run writes 59
    protocol_expect(t, "restart", "{\"ok\":1,\"tick\":9,\"restarts\":2}\n", __LINE__);
    protocol_expect(t, "expect loaded 59", "{\"ok\":1,\"path\":\"loaded\",\"value\":59}\n", __LINE__);
    replay_test_run("step 2");
    protocol_expect(t, "expect seen 3", "{\"ok\":1,\"path\":\"seen\",\"value\":3}\n", __LINE__);
    u64 live_hash = bmf_core_state_hash();
    replay_test_run("record stop");
    bmf_check(t, core_test_contains(protocol_capture.text, "{\"ok\":1,\"ticks\":11,"), __FILE__, __LINE__, protocol_capture.text);
    bmf_protocol_end();
    bmf_core_stop();

    // Played back without the save file: the restart records carry the loaded values.
    bmf_platform_file_delete(save);
    restart_test_begin(t, 0);
    bmf_fmt_buf(request, (i32)sizeof request, "replay %s", path);
    replay_test_run(request);
    protocol_expect(t, "restart", "{\"ok\":0,\"error\":\"not_supported\",\"detail\":\"a replay is playing: restart drives the state only in a live run\"}\n", __LINE__);
    replay_test_run("step 6");
    protocol_expect(t, "get loaded", "{\"ok\":1,\"path\":\"loaded\",\"value\":29}\n", __LINE__);
    protocol_expect(t, "get seen", "{\"ok\":1,\"path\":\"seen\",\"value\":2}\n", __LINE__);   // rebuilt at the restart, then one tick
    protocol_capture.length = 0;
    replay_test_run("step 5");
    bmf_check(t, core_test_contains(protocol_capture.text, "{\"event\":\"replay\",\"verify\":\"ok\",\"ticks\":11,"), __FILE__, __LINE__, protocol_capture.text);
    bmf_check(t, bmf_core_state_hash() == live_hash, __FILE__, __LINE__, "the replayed end state hashes as the live one");
    protocol_expect(t, "get shown", "{\"ok\":1,\"path\":\"shown\",\"value\":59}\n", __LINE__);
    bmf_protocol_end();
    bmf_core_stop();
    bmf_platform_file_delete(path);
}

// ---------------------------------------------------------------- replay.aux (task B-21a)
// A game that reads the second per-tick record (motion, focus, capture, the pressed binding) into
// its state and asks for the capture on C (released on R): recorded through the protocol's
// motion / focus / capture / key lines in a run without a window (requests granted at once), it
// replays to the same hashes; a file without aux records (as version 3 wrote) plays with zero aux
// even right after a file that ended captured; a mutated aux record is found by --verify; a
// replay's capture requests do not reach the live input.
typedef struct aux_test_state {
    i32 ticks, motion_x, motion_y, unfocused_ticks, captured_ticks, presses, last_binding, presses_injected;
} aux_test_state;
static const bmf_field AUX_TEST_FIELDS[] = {
    { "ticks", BMF_FIELD_I32, offsetof(aux_test_state, ticks), 1, 0 },
    { "motion_x", BMF_FIELD_I32, offsetof(aux_test_state, motion_x), 1, 0 },
    { "motion_y", BMF_FIELD_I32, offsetof(aux_test_state, motion_y), 1, 0 },
    { "unfocused_ticks", BMF_FIELD_I32, offsetof(aux_test_state, unfocused_ticks), 1, 0 },
    { "captured_ticks", BMF_FIELD_I32, offsetof(aux_test_state, captured_ticks), 1, 0 },
    { "presses", BMF_FIELD_I32, offsetof(aux_test_state, presses), 1, 0 },
    { "last_binding", BMF_FIELD_I32, offsetof(aux_test_state, last_binding), 1, 0 },
    { "presses_injected", BMF_FIELD_I32, offsetof(aux_test_state, presses_injected), 1, 0 },
};
static const bmf_action AUX_TEST_ACTIONS[] = { { "act", BMF_ACTION_BUTTON, { BMF_KEY_SPACE } } };
static void aux_test_init(bmf_ctx* cx, void* state, u64 seed) { (void)cx; (void)state; (void)seed; }
static void aux_test_tick(bmf_ctx* cx, void* state, const bmf_input* in) {
    (void)cx;
    aux_test_state* s = (aux_test_state*)state;
    s->ticks++;
    bmf_v2 d = bmf_mouse_delta(in);
    s->motion_x += bmf_f32_to_i32(d.x * 256.0f);   // exact: multiples of 1/256
    s->motion_y += bmf_f32_to_i32(d.y * 256.0f);
    if (!bmf_input_focused(in)) s->unfocused_ticks++;
    if (bmf_mouse_captured(in)) s->captured_ticks++;
    u16 pressed = bmf_input_pressed_binding(in);
    if (pressed) { s->presses++; s->last_binding = pressed; }
    if (bmf_input_pressed(in, 0)) s->presses_injected++;
    if (pressed == BMF_KEY_C) bmf_mouse_capture(1);
    if (pressed == BMF_KEY_R) bmf_mouse_capture(0);
}
static void aux_test_draw(bmf_ctx* cx, const void* state, f32 alpha) { (void)cx; (void)state; (void)alpha; }

static void aux_test_begin(bmf_test* t) {
    bmf_game_desc game;
    bmf_memset(&game, 0, sizeof game);
    game.api_version = BMF_API_VERSION;
    game.name = "aux_test";
    game.state_size = (i32)sizeof(aux_test_state);
    game.fields = AUX_TEST_FIELDS;
    game.field_count = (i32)(sizeof AUX_TEST_FIELDS / sizeof AUX_TEST_FIELDS[0]);
    game.state_layout_hash = bmf_fields_hash(game.fields, game.field_count);
    game.actions = AUX_TEST_ACTIONS;
    game.action_count = 1;
    game.init = aux_test_init;
    game.tick = aux_test_tick;
    game.draw = aux_test_draw;
    char error[BMF_CORE_ERROR_MAX];
    bmf_core_options options;
    bmf_memset(&options, 0, sizeof options);
    options.time_scale = 1.0f;
    options.control = 1;
    options.headless = 1;
    bmf_check_eq_i64(t, bmf_core_start(&game, &options, error, (i32)sizeof error), BMF_OK, __FILE__, __LINE__, error);
    bmf_protocol_begin(protocol_test_output, 0);
}

// Plays `path` from a fresh run with --verify semantics (the protocol's replay checks every
// checkpoint) to its end; returns 1 when it ended verified, with `fields` dumped into `out`.
static b32 aux_test_play(bmf_test* t, const char* path, char* out, i32 capacity) {
    aux_test_begin(t);
    char request[1300];
    bmf_fmt_buf(request, (i32)sizeof request, "replay %s", path);
    replay_test_run(request);
    b32 started = core_test_contains(protocol_capture.text, "{\"ok\":1,");
    protocol_capture.length = 0;
    for (i32 i = 0; i < 400 && bmf_replay_playing(); i++) bmf_core_step(1);
    b32 verified = started && !bmf_replay_playing() && bmf_replay_verified() && core_test_contains(protocol_capture.text, "\"verify\":\"ok\"");
    replay_test_run("dump");
    bmf_fmt_buf(out, capacity, "%s", protocol_capture.text);
    return verified;
}

static void test_replay_aux(bmf_test* t) {
    char path[1200], v3_path[1200], request[1300];
    replay_test_path(path, (i32)sizeof path, "replay_aux.bmfr");
    replay_test_path(v3_path, (i32)sizeof v3_path, "replay_aux_v3.bmfr");

    // Recorded live.
    aux_test_begin(t);
    bmf_fmt_buf(request, (i32)sizeof request, "record start %s", path);
    replay_test_run(request);
    replay_test_run("step 2");
    protocol_expect(t, "motion 3.5 -2", "{\"ok\":1}\n", __LINE__);
    replay_test_run("step 1");
    protocol_expect(t, "expect motion_x 896", "{\"ok\":1,\"path\":\"motion_x\",\"value\":896}\n", __LINE__);
    protocol_expect(t, "key C down", "{\"ok\":1}\n", __LINE__);   // tick: the capture request, granted at once (no window)
    replay_test_run("step 1");
    protocol_expect(t, "capture", "{\"ok\":1,\"focused\":1,\"captured\":1,\"requested\":1,\"motion\":[0,0]}\n", __LINE__);
    replay_test_run("key c up");
    protocol_expect(t, "motion 1.5 -0.25", "{\"ok\":1}\n", __LINE__);
    protocol_expect(t, "capture", "{\"ok\":1,\"focused\":1,\"captured\":1,\"requested\":1,\"motion\":[1.5,-0.25]}\n", __LINE__);
    protocol_expect(t, "motion -1.5 0.25", "{\"ok\":1}\n", __LINE__);
    replay_test_run("motion 10 0");
    replay_test_run("motion 0.5 1");
    replay_test_run("step 3");
    protocol_expect(t, "expect captured_ticks 3", "{\"ok\":1,\"path\":\"captured_ticks\",\"value\":3}\n", __LINE__);
    protocol_expect(t, "expect motion_x 3584", "{\"ok\":1,\"path\":\"motion_x\",\"value\":3584}\n", __LINE__);
    protocol_expect(t, "focus off", "{\"ok\":1,\"focused\":0}\n", __LINE__);
    replay_test_run("motion 50 50");   // ignored while unfocused
    replay_test_run("step 2");
    protocol_expect(t, "capture", "{\"ok\":1,\"focused\":0,\"captured\":0,\"requested\":0,\"motion\":[0,0]}\n", __LINE__);
    protocol_expect(t, "expect unfocused_ticks 2", "{\"ok\":1,\"path\":\"unfocused_ticks\",\"value\":2}\n", __LINE__);
    protocol_expect(t, "expect motion_y -256", "{\"ok\":1,\"path\":\"motion_y\",\"value\":-256}\n", __LINE__);
    replay_test_run("key c down");     // a request while unfocused: ignored
    replay_test_run("step 1");
    protocol_expect(t, "capture", "{\"ok\":1,\"focused\":0,\"captured\":0,\"requested\":0,\"motion\":[0,0]}\n", __LINE__);
    protocol_expect(t, "focus on", "{\"ok\":1,\"focused\":1}\n", __LINE__);
    replay_test_run("key c up");
    replay_test_run("key c down");
    replay_test_run("step 2");
    protocol_expect(t, "capture off", "{\"ok\":1,\"focused\":1,\"captured\":0,\"requested\":0,\"motion\":[0,0]}\n", __LINE__);   // the platform ended it
    replay_test_run("key Space down");
    replay_test_run("press act");
    replay_test_run("step 3");
    protocol_expect(t, "expect captured_ticks 4", "{\"ok\":1,\"path\":\"captured_ticks\",\"value\":4}\n", __LINE__);
    char space_request[64], space_response[96];
    bmf_fmt_buf(space_request, (i32)sizeof space_request, "expect last_binding %i", (i32)BMF_KEY_SPACE);
    bmf_fmt_buf(space_response, (i32)sizeof space_response, "{\"ok\":1,\"path\":\"last_binding\",\"value\":%i}\n", (i32)BMF_KEY_SPACE);
    protocol_expect(t, space_request, space_response, __LINE__);
    protocol_expect(t, "capture on", "{\"ok\":1,\"focused\":1,\"captured\":1,\"requested\":0,\"motion\":[0,0]}\n", __LINE__);
    replay_test_run("step 2");
    replay_test_run("dump");
    char live[4096];
    bmf_fmt_buf(live, (i32)sizeof live, "%s", protocol_capture.text);
    u64 live_hash = bmf_core_state_hash();
    replay_test_run("record stop");
    bmf_check(t, core_test_contains(protocol_capture.text, "{\"ok\":1,\"ticks\":17,"), __FILE__, __LINE__, protocol_capture.text);
    bmf_protocol_end();
    bmf_core_stop();
    bmf_check(t, core_test_contains(live, "\"presses\":4") && core_test_contains(live, "\"captured_ticks\":6"), __FILE__, __LINE__, live);

    // The file: version 4 with aux records; a replay gives the same end state.
    bmf_file_map map;
    bmf_check_eq_i64(t, bmf_platform_file_map(path, &map), BMF_OK, __FILE__, __LINE__, "map the recording");
    bmf_replay_header header;
    bmf_memcpy(&header, map.data, sizeof header);
    i32 aux_records = 0;
    for (i64 at = 0; at < header.stream_bytes;) {
        u8 tag = ((const u8*)map.data)[header.stream_offset + at];
        if (tag == 6) aux_records++;
        i64 n = replay_record_size((const u8*)map.data + header.stream_offset, header.stream_bytes, at);
        if (n < 0) break;
        at += n;
    }
    bmf_platform_file_unmap(&map);
    bmf_check(t, header.version == 4 && aux_records >= 8 && aux_records <= 20, __FILE__, __LINE__, "version 4 with aux records only where the aux changed");
    char replayed[4096];
    bmf_check(t, aux_test_play(t, path, replayed, (i32)sizeof replayed), __FILE__, __LINE__, "the recording verifies");
    bmf_check(t, bmf_cstr_eq(replayed, live), __FILE__, __LINE__, replayed);
    bmf_check(t, bmf_core_state_hash() == live_hash, __FILE__, __LINE__, "the same end hash");
    // The replay's capture requests (tick asks on C) never reached the live input.
    protocol_expect(t, "capture", "{\"ok\":1,\"focused\":1,\"captured\":0,\"requested\":0,\"motion\":[0,0]}\n", __LINE__);
    bmf_protocol_end();
    bmf_core_stop();

    // A recording without aux changes (injected actions only) is what version 3 wrote: patched to
    // version 3, it plays with zero aux, also right after a replay that ended captured.
    aux_test_begin(t);
    bmf_fmt_buf(request, (i32)sizeof request, "record start %s", v3_path);
    replay_test_run(request);
    replay_test_run("press act 2");
    replay_test_run("step 6");
    replay_test_run("record stop");
    bmf_protocol_end();
    bmf_core_stop();
    bmf_check_eq_i64(t, bmf_platform_file_map(v3_path, &map), BMF_OK, __FILE__, __LINE__, "map the v3 recording");
    static u8 copy[1 << 16];
    i64 size = map.size;
    b32 fits = size <= (i64)sizeof copy;
    if (fits) bmf_memcpy(copy, map.data, size);
    bmf_platform_file_unmap(&map);
    bmf_check(t, fits, __FILE__, __LINE__, "small recording");
    bmf_memcpy(&header, copy, sizeof header);
    b32 no_aux = 1;
    for (i64 at = 0; at < header.stream_bytes;) {
        if (copy[header.stream_offset + at] == 6) no_aux = 0;
        i64 n = replay_record_size(copy + header.stream_offset, header.stream_bytes, at);
        if (n < 0) break;
        at += n;
    }
    bmf_check(t, no_aux, __FILE__, __LINE__, "no aux record without a change");
    header.version = 3;
    bmf_memcpy(copy, &header, sizeof header);
    bmf_check_eq_i64(t, bmf_platform_file_write_atomic(v3_path, copy, size), BMF_OK, __FILE__, __LINE__, "write the v3 file");
    char v3_dump[4096];
    bmf_check(t, aux_test_play(t, path, replayed, (i32)sizeof replayed), __FILE__, __LINE__, "the v4 file first (ends captured)");
    char request2[1300];
    bmf_fmt_buf(request2, (i32)sizeof request2, "replay %s", v3_path);
    replay_test_run(request2);
    protocol_capture.length = 0;
    for (i32 i = 0; i < 50 && bmf_replay_playing(); i++) bmf_core_step(1);
    b32 v3_verified = bmf_replay_verified() && core_test_contains(protocol_capture.text, "\"verify\":\"ok\"");
    replay_test_run("dump");
    bmf_fmt_buf(v3_dump, (i32)sizeof v3_dump, "%s", protocol_capture.text);
    bmf_check(t, v3_verified, __FILE__, __LINE__, "the version 3 file verifies after the v4 one");
    bmf_check(t, core_test_contains(v3_dump, "\"captured_ticks\":0") && core_test_contains(v3_dump, "\"unfocused_ticks\":0") &&
                 core_test_contains(v3_dump, "\"motion_x\":0") && core_test_contains(v3_dump, "\"presses\":0") && core_test_contains(v3_dump, "\"presses_injected\":1"),
              __FILE__, __LINE__, v3_dump);
    bmf_protocol_end();
    bmf_core_stop();

    // One aux byte changed (the first aux record's motion): --verify finds it.
    bmf_check_eq_i64(t, bmf_platform_file_map(path, &map), BMF_OK, __FILE__, __LINE__, "map again");
    size = map.size;
    fits = size <= (i64)sizeof copy;
    if (fits) bmf_memcpy(copy, map.data, size);
    bmf_platform_file_unmap(&map);
    bmf_memcpy(&header, copy, sizeof header);
    b32 mutated = 0;
    for (i64 at = 0; fits && at < header.stream_bytes && !mutated;) {
        u8* record = copy + header.stream_offset + at;
        i64 n = replay_record_size(copy + header.stream_offset, header.stream_bytes, at);
        if (n < 0) break;
        if (record[0] == 6 && record[1] < 128) { record[2] ^= 0x01; mutated = 1; }   // a literal run: its first byte (mouse_dx's low byte)
        at += n;
    }
    bmf_check(t, mutated, __FILE__, __LINE__, "an aux record to mutate");
    bmf_check_eq_i64(t, bmf_platform_file_write_atomic(v3_path, copy, size), BMF_OK, __FILE__, __LINE__, "write the mutated file");
    b32 verified = aux_test_play(t, v3_path, replayed, (i32)sizeof replayed);
    bmf_check(t, !verified, __FILE__, __LINE__, "the mutated aux is a mismatch");
    bmf_protocol_end();
    bmf_core_stop();
    bmf_platform_file_delete(path);
    bmf_platform_file_delete(v3_path);
}
