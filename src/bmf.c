// bmf.c: the unity root of every bmf binary (D-08). Each binary is one translation unit.
// build.c writes a generated root that defines exactly one build mode and then includes this
// file (and, depending on the mode, the game's game.c or the test runner after it):
//   BMF_BUILD_RUNTIME_EXE   the runtime exe; plus BMF_GAME_LINK_DLL (debug, D-13) or
//                           BMF_GAME_LINK_STATIC (release: game.c is included after this file)
//   BMF_BUILD_GAME_DLL      a game DLL for hot reload (game.c is included after this file)
//   BMF_BUILD_TESTS         the unit-test runner (tools/test/test_main.c provides the entry)
//   BMF_BUILD_TOOL          a tool built on the engine (the baker: tools/bake/bake_main.c provides
//                           the entry); compiled like the test runner

#if defined(BMF_BUILD_RUNTIME_EXE) + defined(BMF_BUILD_GAME_DLL) + defined(BMF_BUILD_TESTS) + defined(BMF_BUILD_TOOL) != 1
#error "bmf.c: define exactly one of BMF_BUILD_RUNTIME_EXE, BMF_BUILD_GAME_DLL, BMF_BUILD_TESTS, BMF_BUILD_TOOL (build.c does this)"
#endif
#if defined(BMF_BUILD_RUNTIME_EXE) && (defined(BMF_GAME_LINK_DLL) + defined(BMF_GAME_LINK_STATIC) != 1)
#error "bmf.c: the runtime exe needs exactly one of BMF_GAME_LINK_DLL, BMF_GAME_LINK_STATIC"
#endif

// The public header first, then the internal headers, then the implementation. The game DLL
// (debug builds, D-13) compiles only bmf.h and base_builtins.c (memcpy, _fltused, stack probe:
// code clang emits calls to), so a game that uses anything outside bmf.h fails to compile in
// debug. Every engine function is imported from the runtime exe, which exports its bmf_*
// functions (build.c), so the DLL and the exe share one engine with one copy of each module's state.
#include "bmf.h"
#include "base/base_builtins.c"

#if !defined(BMF_BUILD_GAME_DLL)
#include "base/base_memory.h"
#include "base/base_string.h"
#include "base/base_png.h"
#include "base/base_cpu.h"
#include "platform/platform.h"
#include "job/job.h"
#include "gpu/gpu.h"
#include "draw2d/draw2d.h"
#include "input/input.h"
#include "debug/reflect.h"
#include "debug/protocol.h"
#include "debug/shot.h"
#include "debug/replay.h"
#include "debug/snap.h"
#include "debug/crash.h"
#include "debug/profile.h"
#include "audio/adpcm.h"
#include "audio/mixer.h"
#include "audio/synth.h"
#include "asset/pak.h"
#include "asset/skyline.h"
#include "asset/asset.h"
#include "asset/texgen.h"
#include "core/core.h"
#include "physics2d/physics2d.h"

#include "base/base_memory.c"
#include "base/base_math.c"
#include "base/base_hash.c"
#include "base/base_cpu.c"
#include "base/base_sort.c"
#include "base/base_string.c"
#include "base/base_png_write.c"
#if defined(BMF_BUILD_TESTS) || defined(BMF_BUILD_TOOL)
#include "base/base_png_read_stored.c"   // golden comparisons only: the runtime never decodes (SPEC §14.3)
#endif

#include "platform/platform_common.c"
#if BMF_OS_WINDOWS
#include "platform/win32/win32_api.h"
#include "platform/win32/win32_core.c"
#include "platform/win32/win32_crash.c"
#include "platform/win32/win32_window.c"
#include "platform/win32/win32_audio.c"
#endif
#if BMF_OS_WEB
#include "platform/web/web_platform.c"
#include "platform/web/web_audio.c"
#endif

#if BMF_OS_WINDOWS
#include "gpu/d3d11/gpu_d3d11.c"
#endif
#if BMF_OS_WEB
#include "out/gen/shaders_web.h"   // shader ids and WGSL sources (build.c)
#include "gpu/webgpu/gpu_webgpu.c"
#endif
#include "gpu/gpu.c"

#include "draw2d/draw2d.c"
#include "draw2d/font_stroke.c"
#include "draw2d/font_msdf.c"

#include "input/input.c"

#include "job/job.c"

#include "physics2d/phys_geom.c"
#include "physics2d/phys_distance.c"
#include "physics2d/phys_manifold.c"
#include "physics2d/phys_world.c"
#include "physics2d/phys_broad.c"
#include "physics2d/phys_contact.c"
#include "physics2d/phys_solver.c"
#include "physics2d/phys_joint.c"
#include "physics2d/phys_toi.c"
#include "physics2d/phys_query.c"
#include "physics2d/phys_island.c"
#include "physics2d/phys_debug.c"

#include "audio/adpcm.c"
#include "audio/mixer.c"
#include "audio/synth.c"

#include "asset/skyline.c"
#include "asset/asset.c"
#include "asset/texgen.c"

#include "debug/reflect.c"

#include "core/core.c"

#include "debug/protocol.c"
#include "debug/shot.c"
#include "debug/replay.c"
#include "debug/snap.c"
#include "debug/crash.c"
#include "debug/profile.c"
#include "debug/log.c"
#endif // !BMF_BUILD_GAME_DLL

#if defined(BMF_BUILD_RUNTIME_EXE) && BMF_OS_WINDOWS
#include "platform/win32/win32_main.c"
#endif
#if defined(BMF_BUILD_RUNTIME_EXE) && BMF_OS_WEB
#if defined(BMF_GAME_LINK_DLL)
#error "bmf.c: the web has no DLLs: web runtimes link the game statically (build.c does this)"
#endif
#include "platform/web/web_main.c"
#endif

#if defined(BMF_BUILD_GAME_DLL) && BMF_OS_WINDOWS
// DLL entry (DllMain signature). The game DLL does no work at load or unload: the runtime calls
// bmf_game() after LoadLibrary (D-13, SPEC §8.5).
i32 bmf_dll_entry(void* instance, u32 reason, void* reserved);
i32 bmf_dll_entry(void* instance, u32 reason, void* reserved) { return 1; }
#endif
