// linux_main.c: runtime exe entry on Linux (task 3-21; D-03 as amended by A-16, spike 3-20).
// The exe is a PIE with PT_INTERP /lib64/ld-linux-x86-64.so.2: the system loader maps it, loads
// and initializes glibc (TCB, TLS, environ) and the other DT_NEEDED libraries, then jumps to
// `_start` (linux_core.c), which records the initial stack and calls bmf_linux_entry.
// Then the same flow as win32_main.c: parse the command line (SPEC §11.1), --help, the game, the
// engine loop. Exit code: 0 after a normal quit, 1 after a startup error (one {"event":"error"}
// line on stdout).
//   BMF_GAME_LINK_DLL     debug builds: game.so next to the exe, loaded from a uniquely named copy
//                         and hot reloaded when it changes (bmf_core_dll_open, SPEC §8.5; task 3-22b)
//   BMF_GAME_LINK_STATIC  release builds: game.c is compiled into this binary

void bmf_linux_entry(void) {
    bmf_platform_init();
    bmf_platform_args args = bmf_platform_get_args();
    char error[BMF_CORE_ERROR_MAX];
    bmf_core_options options;
    if (bmf_core_parse_args(args.count, args.values, &options, error, (i32)sizeof error) != BMF_OK) {
        bmf_core_print_error("bad_args", error);
        bmf_platform_exit(1);
    }
    if (options.help) {   // before the game is resolved: works without game.so
        bmf_core_print_help();
        bmf_platform_flush(BMF_STREAM_STDOUT);
        bmf_platform_exit(0);
    }
#if defined(BMF_GAME_LINK_DLL)
    const bmf_game_desc* game = bmf_core_dll_open(error, (i32)sizeof error);
    if (!game) {
        bmf_core_print_error("game_missing", error);
        bmf_platform_exit(1);
    }
    options.state_reserve = 256ll << 20;   // hot reload may grow the state block (as win32)
#else
    const bmf_game_desc* game = bmf_game();
    if (!game) {
        bmf_core_print_error("game_missing", "bmf_game() returned 0");
        bmf_platform_exit(1);
    }
#endif
    bmf_platform_exit(bmf_core_run(game, &options));
}
