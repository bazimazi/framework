// tests.c: the explicit test registry (task 1A-08). No auto-registration: every test is listed
// in TESTS below. Add a test file with #include and its tests to the table.
// Tests that need Windows (Win32, D3D11, WASAPI) are inside `#if BMF_OS_WINDOWS` here and in
// their files; the Linux runner (task 3-22b) leaves them out. `#if BMF_OS_LINUX` marks Linux-only ones.
// Naming: "<module>.<what>". Order: by module, in the order the modules are built.

#include "test_runner.c"
#include "test_base_builtins.c"
#include "test_base_memory.c"
#include "test_base_simd.c"
#include "test_base_hash_rng_sort.c"
#include "test_math.c"
#include "test_base_string.c"
#include "test_platform.c"
#include "test_platform_window.c"
#include "test_platform_audio.c"
#include "test_android.c"
#include "test_apple.c"   // the Objective-C bridge's tables (task 3-41), the CoreAudio rules (3-44): pure, every runner
#include "test_gpu.c"
#if BMF_OS_WINDOWS
#include "test_gpu_d3d11.c"   // D3D11: Windows only
#endif
#if BMF_GPU_HAS_VULKAN
#include "test_gpu_vulkan.c"   // Vulkan: win64 debug and agent builds (A-15); Linux on lavapipe (3-27)
#endif
#include "test_draw2d.c"
#include "test_draw2d_text.c"
#include "test_input.c"
#include "test_ui.c"
#include "test_core.c"
#include "test_reflect.c"
#include "test_protocol.c"
#include "test_png.c"
#include "test_inflate.c"
#include "test_png_decode.c"
#include "test_wav.c"
#include "test_bake.c"
#include "test_ttf.c"
#include "test_msdf.c"
#include "test_asset.c"
#include "test_font.c"
#include "test_shader.c"
#include "test_apk.c"
#include "test_texgen.c"
#include "test_serve.c"
#include "test_webgpu.c"
#include "test_shot.c"
#include "test_replay.c"
#include "test_snap.c"
#include "test_crash.c"
#include "test_profile.c"
#include "test_golden.c"
#include "test_perf.c"
#include "physics/test_phys_geom.c"
#include "physics/test_phys_manifold.c"
#include "physics/test_phys_world.c"
#include "physics/test_phys_broad.c"
#include "physics/test_phys_contact.c"
#include "physics/test_phys_solver.c"
#include "physics/test_phys_joint.c"
#include "physics/test_phys_toi.c"
#include "physics/test_phys_query.c"
#include "physics/test_phys_island.c"
#include "test_job.c"
#include "test_profile_zones.c"
#include "audio/test_mixer.c"
#include "audio/test_synth.c"
#include "audio/test_adpcm.c"

static const bmf_test_entry TESTS[] = {
    { "runner.check_records_location", test_runner_check_records_location, 0 },
    { "runner.eq_messages",            test_runner_eq_messages,            0 },

    { "base.builtins.memcpy",          test_builtins_memcpy,               0 },
    { "base.builtins.memset",          test_builtins_memset,               0 },
    { "base.builtins.memmove_overlap", test_builtins_memmove_overlap,      0 },
    { "base.builtins.memcmp",          test_builtins_memcmp,               0 },
#if !(BMF_OS_MACOS || BMF_OS_IOS)   // Apple refuses the frame at compile time instead (task 3-42)
    { "base.builtins.stack_probe",     test_builtins_stack_probe,          0 },
#endif
    { "base.builtins.float_use",       test_builtins_float_use,            0 },
    { "base.builtins.assert_crashes",  test_builtins_assert_crashes,       1 },
    { "base.builtins.panic_crashes",   test_builtins_panic_crashes,        1 },

    { "base.memory.arena_alignment",          test_memory_arena_alignment,            0 },
    { "base.memory.arena_pop_reset_fill",     test_memory_arena_pop_reset_fill,       0 },
    { "base.memory.arena_high_water_commit",  test_memory_arena_high_water_and_commit, 0 },
    { "base.memory.arena_guard_faults",       test_memory_arena_guard_faults,         1 },
    { "base.memory.arena_overflow_panics",    test_memory_arena_overflow_panics,      1 },
    { "base.memory.layout_and_scratch",       test_memory_layout_and_scratch,         0 },
    { "base.memory.pool_basic",               test_memory_pool_basic,                 0 },
    { "base.memory.pool_generations",         test_memory_pool_generations,           0 },
    { "base.memory.pool_dense_iteration",     test_memory_pool_dense_iteration,       0 },

    { "base.simd.matches_scalar",             test_simd_matches_scalar,               0 },
    { "base.simd.integer_and_memory",         test_simd_integer_and_memory,           0 },
    { "base.cpu.dispatch",                    test_cpu_dispatch,                      0 },

    { "base.hash.stream_equals_oneshot",      test_hash_stream_equals_oneshot,        0 },
    { "base.hash.avalanche",                  test_hash_avalanche,                    0 },
    { "base.hash.crc32_adler32_vectors",      test_hash_crc32_adler32_vectors,        0 },
    { "base.rng.pcg32_vectors",               test_rng_pcg32_vectors,                 0 },
    { "base.rng.ranges",                      test_rng_ranges,                        0 },
    { "base.sort.matches_insertion_stable",   test_sort_matches_insertion_and_is_stable, 0 },
    { "base.sort.varying_digits",             test_sort_varying_digits,               0 },

    { "base.math.constants",                  test_math_constants,                    0 },
    { "base.math.exact_ops",                  test_math_exact_ops,                    0 },
    { "base.math.special_values",             test_math_special_values,               0 },
    { "base.math.reduction_paths",            test_math_reduction_paths,              0 },
    { "base.math.sincos_matches",             test_math_sincos_matches,               0 },
    { "base.math.ulp_sin",                    test_math_ulp_sin,                      0 },
    { "base.math.ulp_cos",                    test_math_ulp_cos,                      0 },
    { "base.math.ulp_tan",                    test_math_ulp_tan,                      0 },
    { "base.math.ulp_asin",                   test_math_ulp_asin,                     0 },
    { "base.math.ulp_acos",                   test_math_ulp_acos,                     0 },
    { "base.math.ulp_atan",                   test_math_ulp_atan,                     0 },
    { "base.math.ulp_atan2",                  test_math_ulp_atan2,                    0 },
    { "base.math.ulp_exp",                    test_math_ulp_exp,                      0 },
    { "base.math.ulp_exp2",                   test_math_ulp_exp2,                     0 },
    { "base.math.ulp_log",                    test_math_ulp_log,                      0 },
    { "base.math.ulp_log2",                   test_math_ulp_log2,                     0 },
    { "base.math.ulp_pow",                    test_math_ulp_pow,                      0 },
    { "base.math.ulp_hypot",                  test_math_ulp_hypot,                    0 },
    { "base.math.scalar_helpers",             test_math_scalar_helpers,               0 },
    { "base.math.vectors",                    test_math_vectors,                      0 },
    { "base.math.rot_and_transform",          test_math_rot_and_transform,            0 },
    { "base.math.rect_aabb",                  test_math_rect_aabb,                    0 },
    { "base.math.colors",                     test_math_colors,                       0 },
    { "base.math.vector_output_hash",         test_math_vector_output_hash,           0 },
    { "base.math.fast_tier",                  test_math_fast_tier,                    0 },
    { "base.rng.normal",                      test_rng_normal,                        0 },

    { "base.string.str_ops",                  test_string_str_ops,                    0 },
    { "base.string.utf8",                     test_string_utf8,                       0 },
    { "base.string.utf16",                    test_string_utf16,                      0 },
    { "base.string.fmt_specifiers",           test_string_fmt_specifiers,             0 },
    { "base.string.fmt_hex_float",            test_string_fmt_hex_float,              0 },
    { "base.string.fmt_fixed",                test_string_fmt_fixed,                  0 },
    { "base.string.f32_known",                test_string_f32_known,                  0 },
    { "base.string.f32_roundtrip_10m",        test_string_f32_roundtrip,              0 },
    { "base.string.f32_is_shortest",          test_string_f32_is_shortest,            0 },
    { "base.string.parse_f32_exact",          test_string_parse_f32_exact,            0 },
    { "base.string.parse_f32_cases",          test_string_parse_f32_cases,            0 },
    { "base.string.parse_int",                test_string_parse_int,                  0 },
    { "base.string.json_writer",              test_string_json_writer,                0 },

#if BMF_OS_WINDOWS
    { "platform.command_line_split",          test_platform_command_line_split,       0 },
#endif
    { "platform.file_roundtrip",              test_platform_file_roundtrip,           0 },
    { "platform.atomic_write",                test_platform_atomic_write,             0 },
    { "platform.file_watch",                  test_platform_file_watch,               0 },
    { "platform.threads_atomic_counter",      test_platform_threads_atomic_counter,   0 },
    { "platform.semaphore",                   test_platform_semaphore,                0 },
#if BMF_OS_MACOS || BMF_OS_IOS   // task 3-42: run on a Mac
    { "platform.apple_stack_guards",          test_platform_apple_stack_guards,       0 },
    { "platform.apple_futex_fallback",        test_platform_apple_futex_fallback,     0 },
#endif
    { "platform.thread_fpu_state",            test_platform_thread_fpu_state,         0 },
    { "platform.fpu_save_restore",            test_platform_fpu_save_restore,         0 },
    { "platform.control_socket_rules",        test_platform_control_socket_rules,     0 },
    { "platform.time_and_sleep",              test_platform_time_and_sleep,           0 },
    { "platform.stdio_line_buffering",        test_platform_stdio_line_buffering,     0 },
    { "platform.library_load",                test_platform_library_load,             0 },
#if BMF_OS_LINUX || BMF_OS_ANDROID   // the shared Linux core (Android: task 3-32)
    { "platform.linux_start",                 test_platform_linux_start,              0 },
    { "platform.linux_clock",                 test_platform_linux_clock,              0 },
    { "platform.linux_signals",               test_platform_linux_signals,            0 },
#endif
#if BMF_OS_LINUX
    { "platform.evdev_key_table",             test_platform_evdev_key_table,          0 },
    { "platform.window_x11",                  test_platform_window_x11,               0 },
    { "platform.wayland_events",              test_platform_wayland_events,           0 },
    { "platform.wayland_tables",              test_platform_wayland_tables,           0 },
    { "platform.wayland_core_tables",         test_platform_wayland_core_tables,      0 },
    { "platform.wayland_xml",                 test_platform_wayland_xml,              0 },
    { "platform.window_wayland",              test_platform_window_wayland,           0 },
    { "platform.evdev_gamepads",              test_platform_evdev_gamepads,           0 },
#endif
#if BMF_OS_WINDOWS
    { "platform.scancode_table",              test_platform_scancode_table,           0 },
    { "platform.utf16_text",                  test_platform_utf16_text,               0 },
    { "platform.gamepad_dead_zone",           test_platform_gamepad_dead_zone,        0 },
#endif
    { "platform.event_queue",                 test_platform_event_queue,              0 },
    { "platform.android_lifecycle",           test_android_lifecycle,                 0 },
    { "platform.android_lifecycle_ticks",     test_android_lifecycle_ticks,           0 },
    { "platform.android_touch",               test_android_touch,                     0 },
    { "platform.android_keys",                test_android_keys,                      0 },
    { "platform.android_gamepad",             test_android_gamepad,                   0 },
    { "platform.android_audio_callback",      test_android_audio_callback,            0 },
    { "platform.android_audio_reopen",        test_android_audio_reopen,              0 },
    { "platform.android_audio_callback_cost", test_android_audio_callback_cost,       0 },
    { "platform.android_args",                test_android_args,                      0 },
    { "apple.objc_shapes",                    test_apple_objc_shapes,                 0 },
    { "apple.objc_encodings",                 test_apple_objc_encodings,              0 },
    { "apple.macos_keys",                     test_apple_macos_keys,                  0 },
    { "apple.macos_input",                    test_apple_macos_input,                 0 },
    { "apple.audio_callback",                 test_apple_audio_callback,              0 },
    { "apple.audio_rules",                    test_apple_audio_rules,                 0 },
    { "apple.audio_reopen",                   test_apple_audio_reopen,                0 },
    { "apple.audio_ios",                      test_apple_audio_ios,                   0 },
    { "apple.audio_callback_cost",            test_apple_audio_callback_cost,         0 },
    { "apple.ios_lifecycle",                  test_apple_ios_lifecycle,               0 },
    { "apple.ios_touches",                    test_apple_ios_touches,                 0 },
    { "apple.ios_rules",                      test_apple_ios_rules,                   0 },
    { "apple.ios_keys",                       test_apple_ios_keys,                    0 },
    { "apple.ios_bridge",                     test_apple_ios_bridge,                  0 },
#if BMF_OS_WINDOWS
    { "platform.window_messages",             test_platform_window_messages,          0 },
    { "platform.window_capture",              test_platform_window_capture,           0 },
    { "core.mouse_capture",                   test_core_mouse_capture,                0 },
    { "platform.audio.convert",               test_platform_audio_convert,            0 },
    { "platform.audio.underrun_rule",         test_platform_audio_underrun_rule,      0 },
#endif
    { "platform.audio.null_device",           test_platform_audio_null_device,        0 },
#if BMF_OS_WINDOWS
    { "platform.audio.device",                test_platform_audio_device,             0 },
#endif
#if BMF_OS_LINUX
    { "platform.audio.spa_format",            test_platform_audio_spa_format,         0 },
    { "platform.audio.linux_underrun_rule",   test_platform_audio_linux_underrun_rule, 0 },
    { "platform.audio.alsa_stream",           test_platform_audio_alsa_stream,        0 },
    { "platform.audio.pipewire_process",      test_platform_audio_pipewire_process,   0 },
    { "platform.audio.linux_device",          test_platform_audio_linux_device,       0 },
#endif

    { "gpu.null_lifecycle",                   test_gpu_null_lifecycle,                0 },
    { "gpu.null_api_usage",                   test_gpu_null_api_usage,                0 },
    { "gpu.validation_draw_outside_pass",     test_gpu_validation_draw_outside_pass,  1 },
    { "gpu.validation_format_mismatch",       test_gpu_validation_format_mismatch,    1 },
    { "gpu.validation_write_overlap",         test_gpu_validation_write_overlap,      1 },
    { "gpu.validation_vertex_read_past_end",  test_gpu_validation_vertex_read_past_end, 1 },
    { "gpu.validation_static_uniform_write",  test_gpu_validation_static_uniform_write, 1 },
    { "gpu.validation_scissor_outside",       test_gpu_validation_scissor_outside,    1 },
    { "gpu.timing_ring",                      test_gpu_timing_ring,                   0 },
    { "gpu.metal_compile_options",            test_gpu_metal_compile_options,         0 },
#if BMF_GPU_HAS_METAL   // task 3-43: a Mac
    { "gpu.metal_clear_readback",             test_gpu_metal_clear_readback,          0 },
#endif

#if BMF_OS_WINDOWS
    { "gpu.d3d11_headless",                   test_gpu_d3d11_headless,                0 },
    { "gpu.d3d11_surface_present",            test_gpu_d3d11_surface_present,         0 },
    { "gpu.d3d11_resize_stress",              test_gpu_d3d11_resize_stress,           0 },
    { "gpu.d3d11_hresult_text",               test_gpu_d3d11_hresult_text,            0 },
    { "gpu.d3d11_device_lost_panics",         test_gpu_d3d11_device_lost_panics,      1 },
    { "gpu.d3d11_buffers",                    test_gpu_d3d11_buffers,                 0 },
    { "gpu.d3d11_textures_samplers",          test_gpu_d3d11_textures_samplers,       0 },
    { "gpu.d3d11_clear_pixels",               test_gpu_d3d11_clear_pixels,            0 },
    { "gpu.d3d11_triangle_pixels",            test_gpu_d3d11_triangle_pixels,         0 },
    { "gpu.d3d11_texture_sampling",           test_gpu_d3d11_texture_sampling,        0 },
    { "gpu.d3d11_blend_depth",                test_gpu_d3d11_blend_depth,             0 },
    { "gpu.d3d11_scissor_pixels",             test_gpu_d3d11_scissor_pixels,          0 },
    { "gpu.d3d11_timing",                     test_gpu_d3d11_timing,                  0 },
    { "gpu.d3d11_shader_tables",              test_gpu_d3d11_shader_tables,           0 },
    { "gpu.d3d11_flat_varying",               test_gpu_d3d11_flat_varying,            0 },
    { "gpu.d3d11_validation_bindset_slots",   test_gpu_d3d11_validation_bindset_slots, 1 },
#endif
#if BMF_GPU_HAS_VULKAN
    { "gpu.vulkan_init",                      test_gpu_vulkan_init,                   0 },
    { "gpu.vulkan_memory_blocks",             test_gpu_vulkan_memory_blocks,          0 },
    { "gpu.vulkan_budget_panics",             test_gpu_vulkan_budget_panics,          1 },
    { "gpu.vulkan_clear",                     test_gpu_vulkan_clear,                  0 },
    { "gpu.vulkan_buffers",                   test_gpu_vulkan_buffers,                0 },
    { "gpu.vulkan_textures",                  test_gpu_vulkan_textures,               0 },
    { "gpu.vulkan_triangle_pixels",           test_gpu_vulkan_triangle_pixels,        0 },
    { "gpu.vulkan_texture_sampling",          test_gpu_vulkan_texture_sampling,       0 },
    { "gpu.vulkan_blend_depth",               test_gpu_vulkan_blend_depth,            0 },
    { "gpu.vulkan_scissor_pixels",            test_gpu_vulkan_scissor_pixels,         0 },
    { "gpu.vulkan_flat_varying",              test_gpu_vulkan_flat_varying,           0 },
    { "gpu.vulkan_readback_rows",             test_gpu_vulkan_readback_rows,          0 },
    { "gpu.vulkan_every_pipeline",            test_gpu_vulkan_every_pipeline,         0 },
    { "gpu.vulkan_draw_layout_check_panics",  test_gpu_vulkan_draw_layout_check_panics, 1 },
    { "gpu.vulkan_result_text",               test_gpu_vulkan_result_text,            0 },
    { "gpu.vulkan_device_lost_panics",        test_gpu_vulkan_device_lost_panics,     1 },
    { "gpu.vulkan_create_failure_panics",     test_gpu_vulkan_create_failure_panics,  1 },
#if BMF_OS_WINDOWS
    { "gpu.vulkan_surface_present",           test_gpu_vulkan_surface_present,        0 },
    { "gpu.vulkan_surface_lifecycle",         test_gpu_vulkan_surface_lifecycle,      0 },   // 3-33: Android's surface code on a Win32 window
#elif BMF_OS_LINUX   // Android: no window in the test runner (3-33)
    { "gpu.vulkan_linux_surface",             test_gpu_vulkan_linux_surface,          0 },
#endif
    { "gpu.vulkan_timing",                    test_gpu_vulkan_timing,                 0 },
#endif

    { "draw2d.instance_layout",               test_draw2d_instance_layout,            0 },
    { "draw2d.f16",                           test_draw2d_f16,                        0 },
    { "draw2d.submit_fields",                 test_draw2d_submit_fields,              0 },
    { "draw2d.batches_null",                  test_draw2d_batches_null,               0 },
    { "draw2d.blend_null",                    test_draw2d_blend_null,                 0 },
    { "draw2d.bindset_retire",                test_draw2d_bindset_retire,             0 },
    { "draw2d.budget",                        test_draw2d_budget,                     0 },
    { "draw2d.gather_avx2_twin",              test_draw2d_gather_avx2_twin,           0 },
#if BMF_OS_WINDOWS
    { "draw2d.d3d11_pixels",                  test_draw2d_d3d11_pixels,               0 },
    { "draw2d.d3d11_sdf_sheet",               test_draw2d_d3d11_sdf_sheet,            0 },
    { "draw2d.d3d11_curves",                  test_draw2d_d3d11_curves,               0 },
#endif
    { "draw2d.camera_math",                   test_draw2d_camera_math,                0 },
    { "draw2d.camera_submit",                 test_draw2d_camera_submit,              0 },
    { "draw2d.camera_pop_empty",              test_draw2d_camera_pop_empty,           1 },
#if BMF_OS_WINDOWS
    { "draw2d.d3d11_camera_pixels",           test_draw2d_d3d11_camera_pixels,        0 },
#endif
    { "draw2d.clear_color",                   test_draw2d_clear_color,                0 },
    { "draw2d.clip_null",                     test_draw2d_clip_null,                  0 },
#if BMF_OS_WINDOWS
    { "draw2d.d3d11_clip",                    test_draw2d_d3d11_clip,                 0 },
#endif
    { "draw2d.target_null",                   test_draw2d_target_null,                0 },
    { "draw2d.target_unset_sprite",           test_draw2d_target_unset_sprite,        1 },
    { "draw2d.target_overlap",                test_draw2d_target_overlap,             1 },
    { "draw2d.target_late",                   test_draw2d_target_late,                1 },
#if BMF_OS_WINDOWS
    { "draw2d.d3d11_target",                  test_draw2d_d3d11_target,               0 },
#endif
    { "draw2d.bench_sprites_10k",             test_draw2d_bench_sprites_10k,          0 },
    { "draw2d.text_glyph_data",               test_draw2d_text_glyph_data,            0 },
    { "draw2d.text_measure",                  test_draw2d_text_measure,               0 },
    { "draw2d.text_submit",                   test_draw2d_text_submit,                0 },
    { "draw2d.text_box",                      test_draw2d_text_box,                   0 },
#if BMF_OS_WINDOWS
    { "draw2d.d3d11_text_sheet",              test_draw2d_d3d11_text_sheet,           0 },
#endif
    { "draw2d.bench_text",                    test_draw2d_bench_text,                 0 },

    { "input.validation",                     test_input_validation,                  0 },
    { "input.edges_frames",                   test_input_edges_frames,                0 },
    { "input.short_presses",                  test_input_short_presses,               0 },
    { "input.axis_normalization",             test_input_axis_normalization,          0 },
    { "input.axis_square",                    test_input_axis_square,                 0 },
    { "input.bindings",                       test_input_bindings,                    0 },
    { "input.pointers",                       test_input_pointers,                    0 },
    { "input.pointer_flags",                  test_input_pointer_flags,               0 },
    { "input.touch_controls",                 test_input_touch_controls,              0 },
    { "input.view_size",                      test_input_view_size,                   0 },
    { "input.touch_ownership",                test_input_touch_ownership,             0 },
    { "input.injection",                      test_input_injection,                   0 },
    { "input.text",                           test_input_text,                        0 },
    { "input.aux",                            test_input_aux,                         0 },
    { "input.pressed_binding",                test_input_pressed_binding,             0 },
    { "input.binding_names",                  test_input_binding_names,               0 },
    { "ui.canvas",                             test_ui_canvas,                          0 },
    { "ui.layout",                             test_ui_layout,                          0 },
    { "ui.fix_focus",                          test_ui_fix_focus,                       0 },
    { "ui.overlay_focus",                      test_ui_overlay_focus,                   0 },
    { "ui.navigate",                           test_ui_navigate,                        0 },
    { "ui.nav_repeat",                         test_ui_nav_repeat,                      0 },
    { "ui.pointer",                            test_ui_pointer,                         0 },
    { "ui.scroll",                             test_ui_scroll,                          0 },
    { "ui.values",                             test_ui_values,                          0 },
    { "ui.present",                            test_ui_present,                         0 },
    { "ui.text_fit",                           test_ui_text_fit,                        0 },

    { "core.check_game",                      test_core_check_game,                   0 },
    { "core.parse_args",                      test_core_parse_args,                   0 },
    { "core.start_init",                      test_core_start_init,                   0 },
    { "core.fixed_step",                      test_core_fixed_step,                   0 },
    { "core.tick_input_events",               test_core_tick_input_events,            0 },
    { "core.sfx_to_mixer",                    test_core_sfx_to_mixer,                 0 },
    { "core.sfx_bind",                        test_core_sfx_bind,                     0 },
    { "core.sfx_play_ex",                     test_core_sfx_play_ex,                  0 },
    { "core.sfx_play_delayed",                test_core_sfx_play_delayed,             0 },
    { "core.sfx_bind_asset_id",               test_core_sfx_bind_asset_id,            1 },
    { "core.save",                            test_core_save,                         0 },
    { "core.swap",                            test_core_swap,                         0 },
    { "core.frame_null",                      test_core_frame_null,                   0 },
#if BMF_OS_WINDOWS
    { "core.frame_d3d11",                     test_core_frame_d3d11,                  0 },
#endif
    { "core.sfx_in_draw",                     test_core_sfx_in_draw,                  1 },

    { "reflect.fields_hash",                  test_reflect_fields_hash,               0 },
    { "reflect.get",                          test_reflect_get,                       0 },
    { "reflect.arrays",                       test_reflect_arrays,                    0 },
    { "reflect.paths",                        test_reflect_paths,                     0 },
    { "reflect.set",                          test_reflect_set,                       0 },
    { "reflect.dump",                         test_reflect_dump,                      0 },
    { "reflect.suggest",                      test_reflect_suggest,                   0 },
    { "reflect.nonfinite",                    test_reflect_nonfinite,                 0 },
    { "reflect.strided",                      test_reflect_strided,                   0 },
    { "reflect.core",                         test_reflect_core,                      0 },

    { "protocol.commands",                    test_protocol_commands,                 0 },
    { "protocol.large_response",              test_protocol_large_response,           0 },
    { "protocol.phys_query",                  test_protocol_phys_query,               0 },
#if BMF_OS_WINDOWS || BMF_OS_LINUX   // a rendering backend (Linux: Vulkan on lavapipe, task 3-27)
    { "protocol.phys_draw",                   test_protocol_phys_draw,                0 },
#endif
    { "protocol.mouse",                       test_protocol_mouse,                    0 },
    { "protocol.audio",                       test_protocol_audio,                    0 },
    { "protocol.present",                     test_protocol_present,                  0 },
    { "protocol.present_read_in_tick",        test_protocol_present_read_in_tick,     1 },
    { "protocol.process",                     test_protocol_process,                  0 },
    { "protocol.gpu_flag",                    test_protocol_gpu_flag,                 0 },
#if BMF_OS_WINDOWS
    { "protocol.hardware_gpu",                test_protocol_hardware_gpu,             0 },
#endif

    { "png.roundtrip",                        test_png_roundtrip,                     0 },
    { "png.reference",                        test_png_reference,                     0 },
    { "png.errors",                           test_png_errors,                        0 },
    { "png.compressed",                       test_png_compressed,                    0 },
    { "inflate.zlib_vectors",                 test_inflate_zlib_vectors,              0 },
    { "inflate.roundtrip",                    test_inflate_roundtrip,                 0 },
    { "inflate.errors",                       test_inflate_errors,                    0 },
    { "inflate.fuzz",                         test_inflate_fuzz,                      0 },
    { "inflate.throughput",                   test_inflate_throughput,                0 },
    { "png.decode_vectors",                   test_png_decode_vectors,                0 },
    { "png.decode_corpus",                    test_png_decode_corpus,                 0 },
    { "png.decode_errors",                    test_png_decode_errors,                 0 },
    { "png.fuzz",                             test_png_fuzz,                          0 },
    { "png.decode_throughput",                test_png_decode_throughput,             0 },
    { "wav.formats",                          test_wav_formats,                       0 },
    { "wav.resample",                         test_wav_resample,                      0 },
    { "wav.errors",                           test_wav_errors,                        0 },
    { "wav.fuzz",                             test_wav_fuzz,                          0 },
    { "wav.throughput",                       test_wav_throughput,                    0 },
    { "asset.skyline",                        test_asset_skyline,                     0 },
    { "platform.dir_list",                    test_platform_dir_list,                 0 },
    { "bake.names",                           test_bake_names,                        0 },
    { "bake.fixture",                         test_bake_fixture,                      0 },
    { "bake.errors",                          test_bake_errors,                       0 },
    { "ttf.read",                             test_ttf_read,                          0 },
    { "ttf.errors",                           test_ttf_errors,                        0 },
    { "ttf.fuzz",                             test_ttf_fuzz,                          0 },
    { "msdf.distance_error",                  test_msdf_distance_error,               0 },
    { "shader.parse",                         test_shader_parse,                      0 },
    { "shader.emit",                          test_shader_emit,                       0 },
    { "shader.errors",                        test_shader_errors,                     0 },
    { "shader.fuzz",                          test_shader_fuzz,                       0 },
    { "shader.spirv_module",                  test_shader_spirv_module,               0 },
    { "shader.spirv_coverage",                test_shader_spirv_coverage,             0 },
    { "shader.spirv_check",                   test_shader_spirv_check,                0 },
    { "shader.msl_text",                      test_shader_msl_text,                   0 },
#if BMF_OS_WINDOWS
    { "shader.spirv_header",                  test_shader_spirv_header,               0 },
#endif
    { "apk.sha256",                           test_apk_sha256,                        0 },
    { "apk.bignum",                           test_apk_bignum,                        0 },
    { "apk.rsa_openssl",                      test_apk_rsa_openssl,                   0 },
    { "apk.rsa_generate",                     test_apk_rsa_generate,                  0 },
    { "apk.key_certificate",                  test_apk_key_and_certificate,           0 },
    { "apk.manifest",                         test_apk_manifest,                      0 },
    { "apk.zip",                              test_apk_zip,                           0 },
    { "apk.sign_v2",                          test_apk_sign_v2,                       0 },
    { "asset.load",                           test_asset_load,                        0 },
    { "asset.corrupt",                        test_asset_corrupt,                     0 },
    { "asset.fuzz",                           test_asset_fuzz,                        0 },
    { "bake.font",                            test_bake_font,                         0 },
    { "asset.font",                           test_asset_font,                        0 },
    { "draw2d.text_font",                     test_draw2d_text_font,                  0 },
#if BMF_OS_WINDOWS
    { "draw2d.d3d11_text_font",               test_draw2d_d3d11_text_font,            0 },
#endif
    { "draw2d.bench_text_font",               test_draw2d_bench_text_font,            0 },
    { "asset.texgen_noise",                   test_texgen_noise,                      0 },
    { "asset.texgen_shapes",                  test_texgen_shapes,                     0 },
    { "asset.texgen_gradient_stops",          test_texgen_gradient_stops,             0 },
    { "asset.texgen_clip_falloff",            test_texgen_clip_falloff,               0 },
    { "asset.texgen_atlas",                   test_texgen_atlas,                      0 },
#if BMF_OS_WINDOWS
    { "asset.texgen_d3d11",                   test_texgen_d3d11,                      0 },
#endif
    { "serve.sha1_base64",                    test_serve_sha1_base64,                 0 },
    { "serve.websocket_frames",               test_serve_websocket_frames,            0 },
    { "serve.http",                           test_serve_http,                        0 },
    { "webgpu.goldens",                       test_webgpu_goldens,                    0 },
    { "vulkan.goldens",                       test_vulkan_goldens,                    0 },

    { "shot.diff",                            test_shot_diff,                         0 },
    { "shot.size_flag",                       test_shot_size_flag,                    0 },
#if BMF_OS_WINDOWS || BMF_OS_LINUX   // a rendering backend (Linux: Vulkan on lavapipe, task 3-27)
    { "shot.capture",                         test_shot_capture,                      0 },
#endif
    { "shot.no_gpu",                          test_shot_no_gpu,                       0 },

    { "snap.roundtrip",                       test_snap_roundtrip,                    0 },
    { "snap.slots",                           test_snap_slots,                        0 },
    { "snap.nonfinite",                       test_snap_nonfinite,                    0 },
    { "snap.recordings",                      test_snap_recordings,                   0 },
    { "replay.rle",                           test_replay_rle,                        0 },
    { "replay.roundtrip",                     test_replay_roundtrip,                  0 },
    { "replay.mutated",                       test_replay_mutated,                    0 },
    { "replay.session",                       test_replay_session,                    0 },
    { "replay.expect",                        test_replay_expect,                     0 },
    { "replay.errors",                        test_replay_errors,                     0 },
    { "replay.restart",                       test_replay_restart,                    0 },
    { "replay.aux",                           test_replay_aux,                        0 },

    { "crash.null_write",                     test_crash_null_write,                  0 },
    { "crash.assert",                         test_crash_assert,                      0 },
    { "crash.divide_by_zero",                 test_crash_divide_by_zero,              0 },
    { "crash.panic",                          test_crash_panic,                       0 },
    { "crash.stack_overflow",                 test_crash_stack_overflow,              0 },
    { "crash.zone_order",                     test_crash_zone_order,                  0 },
    { "crash.zone_left_open",                 test_crash_zone_left_open,              0 },
    { "crash.ubsan_trap",                     test_crash_ubsan_trap,                  0 },

    { "profile.busy_loop",                    test_profile_busy_loop,                 0 },
    { "profile.report",                       test_profile_report,                    0 },
    { "profile.gpu_report",                   test_profile_gpu_report,                0 },
    { "profile.engine_zones",                 test_profile_engine_zones,              0 },
    { "log.ring",                             test_log_ring,                          0 },
    { "log.echo",                             test_log_echo,                          0 },

    { "golden.lint",                          test_golden_lint,                       0 },
    { "golden.lint_arg_order",                test_golden_lint_arg_order,             0 },
    { "golden.lint_fp_mode",                  test_golden_lint_fp_mode,               0 },
    { "golden.compare",                       test_golden_compare,                    0 },
    { "golden.update_names",                  test_golden_update_names,               0 },
    { "perf.budget_parse",                    test_perf_budget_parse,                 0 },
    { "perf.check",                           test_perf_check,                        0 },

    { "physics.geom.hull_basic",              test_phys_hull_basic,                   0 },
    { "physics.geom.hull_degenerate",         test_phys_hull_degenerate,              0 },
    { "physics.geom.hull_random",             test_phys_hull_random,                  0 },
    { "physics.geom.polygon_make",            test_phys_polygon_make,                 0 },
    { "physics.geom.mass_analytic",           test_phys_mass_analytic,                0 },
    { "physics.geom.aabb",                    test_phys_aabb,                         0 },
    { "physics.geom.transform",               test_phys_transform,                    0 },
    { "physics.geom.chain_segment",           test_phys_chain_segment,                0 },
    { "physics.manifold.pairs",               test_phys_manifold_pairs,               0 },
    { "physics.manifold.feature_ids",         test_phys_manifold_feature_ids,         0 },
    { "physics.manifold.random_vs_gjk",       test_phys_manifold_random,              0 },
    { "physics.manifold.chain_sweep",         test_phys_chain_sweep,                  0 },
    { "physics.world.layout",                 test_phys_world_layout,                 0 },
    { "physics.world.bodies_shapes",          test_phys_world_bodies_shapes,          0 },
    { "physics.world.churn",                  test_phys_world_churn,                  0 },
    { "physics.world.relocate",               test_phys_world_relocate,               0 },
    { "physics.world.integrate",              test_phys_world_integrate,              0 },
    { "physics.world.reflect",                test_phys_world_reflect,                0 },
    { "physics.world.wrong_size_asserts",     test_phys_world_wrong_size_asserts,     1 },
    { "physics.world.stale_handle_asserts",   test_phys_world_stale_handle_asserts,   1 },
    { "physics.broad.reference",              test_phys_broad_reference,              0 },
    { "physics.broad.deterministic",          test_phys_broad_deterministic,          0 },
    { "physics.broad.circles_2k",             test_phys_broad_circles_2k,             0 },
    { "physics.broad.avx2_twin",              test_phys_broad_avx2_twin,              0 },
    { "physics.broad.avx2_simulation",        test_phys_broad_avx2_simulation,        0 },
    { "physics.contact.touch_sequence",       test_phys_contact_touch_sequence,       0 },
    { "physics.contact.warm_start",           test_phys_contact_warm_start,           0 },
    { "physics.contact.sensors_and_rules",    test_phys_contact_sensors_and_rules,    0 },
    { "physics.contact.overflow",             test_phys_contact_overflow,             0 },
    { "physics.solver.box_stack",             test_phys_solver_box_stack,             0 },
    { "physics.solver.circle_pile",           test_phys_solver_circle_pile,           0 },
    { "physics.solver.restitution",           test_phys_solver_restitution,           0 },
    { "physics.solver.restitution_touching",  test_phys_solver_restitution_touching,  0 },
    { "physics.solver.push_out",              test_phys_solver_push_out,              0 },
    { "physics.solver.friction_slope",        test_phys_solver_friction_slope,        0 },
    { "physics.solver.deterministic",         test_phys_solver_deterministic,         0 },
    { "physics.solver.rolling_resistance",    test_phys_solver_rolling_resistance,    0 },
    { "physics.joint.pendulum",               test_phys_joint_pendulum,               0 },
    { "physics.joint.chain",                  test_phys_joint_chain,                  0 },
    { "physics.joint.ragdoll",                test_phys_joint_ragdoll,                0 },
    { "physics.joint.motor",                  test_phys_joint_motor,                  0 },
    { "physics.joint.distance",               test_phys_joint_distance,               0 },
    { "physics.joint.weld",                   test_phys_joint_weld,                   0 },
    { "physics.joint.mouse",                  test_phys_joint_mouse,                  0 },
    { "physics.joint.angular_spring",         test_phys_joint_angular_spring,         0 },
    { "physics.joint.world_anchors",          test_phys_joint_world_anchors,          0 },
    { "physics.toi.no_tunnel",                test_phys_toi_no_tunnel,                0 },
    { "physics.toi.spinning",                 test_phys_toi_spinning,                 0 },
    { "physics.toi.lines_and_rolling",        test_phys_toi_lines_and_rolling,        0 },
    { "physics.query.raycast",                test_phys_query_raycast,                0 },
    { "physics.query.cast_shape",             test_phys_query_cast_shape,             0 },
    { "physics.query.overlap",                test_phys_query_overlap,                0 },
    { "physics.query.overlap_cast",           test_phys_query_overlap_cast,           0 },
    { "physics.island.pile_sleeps",           test_phys_island_pile_sleeps,           0 },
    { "physics.island.wake",                  test_phys_island_wake,                  0 },
    { "physics.island.wake_more",             test_phys_island_wake_more,             0 },
    { "physics.island.deterministic",         test_phys_island_deterministic,         0 },
    { "physics.island.moving_member",         test_phys_island_moving_member,         0 },
    { "job.parallel_for",                     test_job_parallel_for,                  0 },
    { "physics.jobs.deterministic",           test_physics_jobs_deterministic,        0 },
    { "physics.distance.gjk",                 test_phys_distance_gjk,                 0 },
    { "physics.distance.shape_cast",          test_phys_shape_cast,                   0 },

    { "audio.mixer.render_hash",              test_mixer_render_hash,                 0 },
    { "audio.mixer.no_clicks",                test_mixer_no_clicks,                   0 },
    { "audio.mixer.resampler",                test_mixer_resampler,                   0 },
    { "audio.mixer.stealing",                 test_mixer_stealing,                    0 },
    { "audio.mixer.command_ring",             test_mixer_command_ring,                0 },
    { "audio.mixer.soft_clip",                test_mixer_soft_clip,                   0 },
    { "audio.mixer.delay",                    test_mixer_delay,                       0 },
    { "audio.mixer.cost",                     test_mixer_cost,                        0 },
    { "audio.mixer.adpcm",                    test_mixer_adpcm,                       0 },
    { "audio.mixer.music_cost",               test_mixer_music_cost,                  0 },
    { "audio.adpcm.tables",                   test_adpcm_tables,                      0 },
    { "audio.adpcm.format",                   test_adpcm_format,                      0 },
    { "audio.adpcm.snr",                      test_adpcm_snr,                         0 },
    { "audio.adpcm.hostile",                  test_adpcm_hostile,                     0 },
    { "audio.synth.presets",                  test_synth_presets,                     0 },
    { "audio.synth.oscillators",              test_synth_oscillators,                 0 },
    { "audio.synth.envelope",                 test_synth_envelope,                    0 },
    { "audio.synth.pitch",                    test_synth_pitch,                       0 },
    { "audio.synth.filters",                  test_synth_filters,                     0 },
    { "audio.synth.curves",                   test_synth_curves,                      0 },
    { "audio.synth.bandpass",                 test_synth_bandpass,                    0 },
};
