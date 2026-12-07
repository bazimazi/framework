// apple_main.c: runtime exe entry on macOS and iOS (task 3-40; D-03 as amended by A-16).
// dyld maps the Mach-O executable, loads libSystem, libobjc and the frameworks it names
// (LC_LOAD_DYLIB, linked against build.c's .tbd stubs), runs their initializers and calls the
// LC_MAIN entry bmf_apple_main (apple_core.c), which records the arguments and calls
// bmf_apple_entry. Then the same flow as linux_main.c: parse the command line (SPEC §11.1),
// --help, the game, the engine loop. Exit code: 0 after a normal quit, 1 after a startup error
// (one {"event":"error"} line on stdout). Apple runtimes link the game statically in every
// configuration (no hot reload until a later task proposes one); the macOS window is AppKit's
// (macos_window.c, task 3-42). macOS only since 3-45: iOS enters through UIApplicationMain
// (ios_main.c).

void bmf_apple_entry(void) {
    bmf_platform_init();
    bmf_platform_args args = bmf_platform_get_args();
    char error[BMF_CORE_ERROR_MAX];
    bmf_core_options options;
    if (bmf_core_parse_args(args.count, args.values, &options, error, (i32)sizeof error) != BMF_OK) {
        bmf_core_print_error("bad_args", error);
        bmf_platform_exit(1);
    }
    if (options.help) {
        bmf_core_print_help();
        bmf_platform_flush(BMF_STREAM_STDOUT);
        bmf_platform_exit(0);
    }
    const bmf_game_desc* game = bmf_game();
    if (!game) {
        bmf_core_print_error("game_missing", "bmf_game() returned 0");
        bmf_platform_exit(1);
    }
    bmf_platform_exit(bmf_core_run(game, &options));
}
