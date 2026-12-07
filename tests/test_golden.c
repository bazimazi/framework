// Tests for tools/test/golden.c (task 1A-41): the simulation lint, the image comparison with the
// SPEC §15 tolerances, and how --update-golden names select goldens. The game goldens themselves
// run in `test.exe --golden` (build test's golden phase).

// ---------------------------------------------------------------- golden.lint
static void test_golden_lint(bmf_test* t) {
    golden_init();
    const char* source =
        "// (i32)1.5f in a comment, bmf_fast_sqrtf too\n"                 // 1
        "/* rdtsc\n __builtin_fma */\n"                                    // 2, 3
        "static const char* s = \"(i32)1.5f bmf_fast_\";\n"               // 4
        "i32 a = (i32)(v * 0.5f);\n"                                       // 5: flagged
        "i32 b = (i32)bmf_floorf(x);\n"                                    // 6: flagged
        "u32 c = (u32) 1.5;\n"                                             // 7: flagged
        "f32 d = bmf_fast_sqrtf(x);\n"                                     // 8: flagged
        "u64 e = __rdtsc();\n"                                             // 9: flagged
        "f32 f = __builtin_fmaf(x, y, z);\n"                               // 10: flagged
        "i32 g = (i32)bmf_rng_range_f32(&r, 0.0f, 1.0f);\n"                // 11: flagged
        "i32 h = (i32)sizeof(x) + (i32)(sizeof a / sizeof b) + (u32)0x10 + (i32)count;\n"   // 12: fine
        "i32 k = bmf_f32_to_i32(1.5f) + (i32)offsetof(s, f) + (i32)(n + 1);\n"            // 13: fine
        "f32 m = (f32)i * 0.5f; char q = '\"';\n"                          // 14: fine
        "__m256 n = _mm256_fmadd_ps(a, b, c); __m128 o = _mm_rsqrt_ps(a);\n"   // 15: flagged twice (task 2-50)
        "__m256 p = _mm256_rcp_ps(a); __m256 q = _mm256_cmp_ps(a, b, _CMP_LE_OQ);\n";   // 16: flagged once
    char report[2048];
    i32 findings = golden_lint_source("x.c", source, bmf_cstr_len(source), report, (i32)sizeof report);
    bmf_check_eq_i64(t, findings, 10, __FILE__, __LINE__, report);
    const char* expected[] = {
        "x.c:5: raw float-to-int cast", "x.c:6: raw float-to-int cast", "x.c:7: raw float-to-int cast",
        "x.c:8: bmf_fast_* math", "x.c:9: rdtsc", "x.c:10: FMA", "x.c:11: raw float-to-int cast",
        "x.c:15: FMA", "x.c:15: approximate reciprocals", "x.c:16: approximate reciprocals",
    };
    for (i32 i = 0; i < (i32)(sizeof expected / sizeof expected[0]); i++)
        bmf_check(t, bmf_str_find(bmf_str_from_cstr(report), bmf_str_from_cstr(expected[i]), 0) >= 0, __FILE__, __LINE__, expected[i]);
    // A clean file.
    const char* clean = "i32 n = (i32)(sizeof x / sizeof x[0]);\nf32 y = bmf_floorf(x);\n";
    bmf_check_eq_i64(t, golden_lint_source("y.c", clean, bmf_cstr_len(clean), report, (i32)sizeof report), 0, __FILE__, __LINE__, report);
}

// ---------------------------------------------------------------- golden.lint_arg_order
// The argument-order rule (task 3-22c): two arguments of one call that draw from a stream.
static void test_golden_lint_arg_order(bmf_test* t) {
    golden_init();
    const char* source =
        "// bmf_v2_make(bmf_rng_f32(r), bmf_rng_f32(r)) in a comment\n"                        // 1
        "static const char* s = \"f(bmf_rng_f32(r), bmf_rng_f32(r))\";\n"                       // 2
        "bmf_v2 a = bmf_v2_make(bmf_rng_f32(r), bmf_rng_f32(r));\n"                              // 3: flagged
        "bmf_v2 b = bmf_v2_make(bmf_rng_f32(r) * 2.0f - 1.0f,\n"                                 // 4: flagged (two lines)
        "                       1.0f - bmf_rng_range_f32(r, 0.0f, 1.0f));\n"                     // 5
        "static f32 pick(bmf_rng *r) { return bmf_rng_f32(r); }\n"                               // 6: a local drawing function
        "f32 c = bmf_fmaxf(pick(r), 0.5f) + bmf_fminf(sqr(pick(r)), 1.0f);\n"                    // 7: fine (operands)
        "f32 d = bmf_fmaxf(sqr(pick(r)), pick(r));\n"                                            // 8: flagged (nested)
        "i32 e = kern(&font, (i32)(decode_test_next(&x) % 9), (i32)(decode_test_next(&x) % 9));\n"   // 9: flagged
        "f32 f = bmf_rng_f32(r) + bmf_rng_f32(r) * 2.0f;\n"                                      // 10: fine (one expression)
        "bmf_v2 g = { bmf_rng_f32(r), bmf_rng_f32(r) };\n"                                       // 11: fine (initializer list)
        "if (bmf_rng_f32(r) < 0.5f && bmf_rng_f32(r) < 0.5f) {}\n"                               // 12: fine (a condition)
        "while (ib_rng_next(&s) > 0.5f) { use(f, ib_rng_next(&s), vs_random_direction(rng)); }\n"   // 13: flagged (in use)
        "f32 h = bmf_v2_make(bmf_rng_f32(r), bmf_v2_length(v)).x;\n";                            // 14: fine (one draw)
    char report[4096];
    i32 findings = golden_lint_arg_order_source("x.c", source, bmf_cstr_len(source), report, (i32)sizeof report);
    bmf_check_eq_i64(t, findings, 5, __FILE__, __LINE__, report);
    const char* expected[] = {
        "x.c:3: bmf_v2_make(...): 2 arguments draw (bmf_rng_f32, bmf_rng_f32)", "x.c:4: bmf_v2_make(...): 2 arguments draw (bmf_rng_f32, bmf_rng_range_f32)",
        "x.c:8: bmf_fmaxf(...): 2 arguments draw (pick, pick)", "x.c:9: kern(...): 2 arguments draw (decode_test_next, decode_test_next)",
        "x.c:13: use(...): 2 arguments draw (ib_rng_next, vs_random_direction)",
    };
    for (i32 i = 0; i < (i32)(sizeof expected / sizeof expected[0]); i++)
        bmf_check(t, bmf_str_find(bmf_str_from_cstr(report), bmf_str_from_cstr(expected[i]), 0) >= 0, __FILE__, __LINE__, expected[i]);
    // Without the local function, `pick` is not a drawing function (and, with the signature table
    // emptied, not a function taking a pointer either).
    golden_lint_signatures_reset();
    const char* clean = "f32 d = bmf_fmaxf(sqr(pick(r)), pick(r));\nbmf_v2 v = bmf_v2_make(next_x, rng_y);\n";
    bmf_check_eq_i64(t, golden_lint_arg_order_source("y.c", clean, bmf_cstr_len(clean), report, (i32)sizeof report), 0, __FILE__, __LINE__, report);
    // Two arguments passing one pointer to non-const pointer parameters (follow-ups from 3-04: the
    // shape of 3-04's SPIR-V id-allocation bug), from declarations anywhere in the scanned files.
    const char* pointers =
        "static u32 new_id(spirv_writer* w) { return w->bound++; }\n"                                  // 1: non-const pointer
        "u32 type_of(spirv_writer *w, u32 base);\n"                                                     // 2: a declaration
        "static u32 peek(const spirv_writer* w) { return w->bound; }\n"                                 // 3: const: reads only
        "void emit3(spirv_writer* w, u32 op, u32 a, u32 b);\n"                                          // 4
        "emit3(w, 7u, type_of(w, 1u), new_id(w));\n"                                                    // 5: flagged (w)
        "emit3(w, 7u, 1u, new_id(w));\n"                                                                // 6: fine (one argument calls)
        "emit3(w, 7u, peek(w), new_id(w));\n"                                                           // 7: fine (peek takes const)
        "emit3(w, new_id(&other), new_id(&another), 1u);\n"                                             // 8: fine (different pointers)
        "u32 k = new_id(w) + new_id(w);\n"                                                              // 9: fine (operands)
        "emit3(w, 7u, type_of( & state.writer, 2u), wrap(new_id(&state.writer)));\n"                    // 10: flagged (blanks ignored, nested)
        "return emit3(w, 7u, new_id(w), 0u);\n";                                                        // 11: fine
    findings = golden_lint_arg_order_source("z.c", pointers, bmf_cstr_len(pointers), report, (i32)sizeof report);
    bmf_check_eq_i64(t, findings, 2, __FILE__, __LINE__, report);
    const char* expected_pointers[] = {
        "z.c:5: emit3(...): 2 arguments pass 'w' to a non-const pointer parameter (type_of, new_id)",
        "z.c:10: emit3(...): 2 arguments pass '&state.writer' to a non-const pointer parameter (type_of, new_id)",
    };
    for (i32 i = 0; i < (i32)(sizeof expected_pointers / sizeof expected_pointers[0]); i++)
        bmf_check(t, bmf_str_find(bmf_str_from_cstr(report), bmf_str_from_cstr(expected_pointers[i]), 0) >= 0, __FILE__, __LINE__, expected_pointers[i]);
    // An argument reading a variable whose address another argument passes to a non-const pointer
    // parameter (task 3-91, 3-30's `bmf_check(t, f(&why), ..., why)`: win64 reads `why` first).
    const char* addresses =
        "b32 check_apk(why_text* why);\n"                                      // 1: non-const pointer
        "void read_into(i32* out);\n"                                          // 2
        "i32 peek_at(const i32* p);\n"                                         // 3: const: reads only
        "bmf_check(t, check_apk(&why), __FILE__, __LINE__, why);\n"            // 4: flagged
        "i32 a = sum(x, read_into(&x));\n"                                     // 5: flagged
        "i32 b = sum(&x, read_into(&x));\n"                                    // 6: fine (an address, not a read)
        "i32 c = sum(x, peek_at(&x));\n"                                       // 7: fine (const)
        "i32 d = sum(y_x + q.x + q->x, read_into(&x));\n"                      // 8: fine (other names, members)
        "i32 e = sum((i32)sizeof x, read_into(&x));\n"                         // 9: fine (sizeof)
        "i32 f = sum(s.count * 2, wrap(read_into(&s.count)));\n"               // 10: flagged (a member, nested)
        "i32 g = sum(p->n, read_into(&p->n));\n"                               // 11: flagged
        "i32 h = sum(x(1), read_into(&x));\n"                                  // 12: fine (a call named x)
        "i32 k = read_into(&x) + x;\n"                                         // 13: fine (one expression)
        "i32 m = sum(read_into(&x), 1) + x;\n"                                 // 14: fine (x is not an argument)
        "i32 n = sum(x, other(&x));\n"                                         // 15: fine (other: no declaration)
        "i32 o = sum(s.count, read_into(&s.total));\n"                         // 16: fine (another member)
        "i32 r = sum(y && x, read_into(&x));\n";                               // 17: flagged (`&&` reads)
    findings = golden_lint_arg_order_source("q.c", addresses, bmf_cstr_len(addresses), report, (i32)sizeof report);
    bmf_check_eq_i64(t, findings, 5, __FILE__, __LINE__, report);
    const char* expected_addresses[] = {
        "q.c:4: bmf_check(...): an argument reads 'why' while another passes '&why' to a non-const pointer parameter (check_apk)",
        "q.c:5: sum(...): an argument reads 'x' while another passes '&x' to a non-const pointer parameter (read_into)",
        "q.c:10: sum(...): an argument reads 's.count' while another passes '&s.count' to a non-const pointer parameter (read_into)",
        "q.c:11: sum(...): an argument reads 'p->n' while another passes '&p->n' to a non-const pointer parameter (read_into)",
        "q.c:17: sum(...): an argument reads 'x' while another passes '&x' to a non-const pointer parameter (read_into)",
    };
    for (i32 i = 0; i < (i32)(sizeof expected_addresses / sizeof expected_addresses[0]); i++)
        bmf_check(t, bmf_str_find(bmf_str_from_cstr(report), bmf_str_from_cstr(expected_addresses[i]), 0) >= 0, __FILE__, __LINE__, expected_addresses[i]);
}

// ---------------------------------------------------------------- golden.lint_fp_mode
// The FP-mode rule (task 3-36a): pragmas and attributes that change the FP mode the build sets.
static void test_golden_lint_fp_mode(bmf_test* t) {
    golden_init();
    const char* source =
        "// #pragma clang fp contract(fast) in a comment, __attribute__((optnone)) too\n"        // 1
        "static const char* s = \"#pragma STDC FP_CONTRACT ON\";\n"                              // 2
        "#pragma clang fp contract(fast)\n"                                                      // 3: flagged
        "  #  pragma STDC FP_CONTRACT ON\n"                                                      // 4: flagged
        "#pragma float_control(precise, off)\n"                                                  // 5: flagged
        "#pragma clang fp reassociate(on)\n"                                                     // 6: flagged
        "#define FUSED _Pragma(\"clang fp contract(fast)\")\n"                                   // 7: flagged
        "static void f(void) __attribute__((optnone));\n"                                        // 8: flagged
        "__attribute__((target(\"avx2,fma\"))) static void g(void);\n"                          // 9: flagged
        "__attribute__((optimize(\"fast-math\"))) static void h(void);\n"                        // 10: flagged
        "#pragma STDC FENV_ACCESS ON\n"                                                          // 11: flagged
        "#pragma GCC optimize(\"Ofast\")\n"                                                      // 12: flagged
        "#pragma once\n"                                                                         // 13: fine
        "#pragma pack(push, 1)\n"                                                                // 14: fine
        "__attribute__((target(\"avx2\"))) static void k(void);\n"                               // 15: fine
        "i32 x = target(3) + optimize(y) + clang_fp;\n"                                          // 16: fine
        "#define LOOP _Pragma(\"clang loop unroll(full)\")\n";                                   // 17: fine
    char report[4096];
    i32 findings = golden_lint_fp_mode_source("x.c", source, bmf_cstr_len(source), report, (i32)sizeof report);
    bmf_check_eq_i64(t, findings, 10, __FILE__, __LINE__, report);
    const char* expected[] = {
        "x.c:3: #pragma clang fp", "x.c:4: #pragma STDC FP mode", "x.c:5: an FP-mode pragma", "x.c:6: #pragma clang fp",
        "x.c:7: #pragma clang fp", "x.c:8: the optnone attribute", "x.c:9: a target attribute with fma",
        "x.c:10: the optimize attribute", "x.c:11: #pragma STDC FP mode", "x.c:12: an optimize pragma",
    };
    for (i32 i = 0; i < (i32)(sizeof expected / sizeof expected[0]); i++)
        bmf_check(t, bmf_str_find(bmf_str_from_cstr(report), bmf_str_from_cstr(expected[i]), 0) >= 0, __FILE__, __LINE__, expected[i]);
    const char* clean = "#pragma once\n#include \"bmf.h\"\nBMF_TARGET_AVX2 static void k(void) {}\n";
    bmf_check_eq_i64(t, golden_lint_fp_mode_source("y.c", clean, bmf_cstr_len(clean), report, (i32)sizeof report), 0, __FILE__, __LINE__, report);
}

// ---------------------------------------------------------------- golden.compare
static void test_golden_compare(bmf_test* t) {
    golden_init();
    enum { W = 16, H = 16 };   // 256 pixels: one differing pixel is 0.39%, over the 0.1% limit
    static u8 image[W * H * 4], other[W * H * 4], png[8192];
    for (i32 i = 0; i < W * H * 4; i++) image[i] = (u8)(i * 7);
    char dir[1200], path[1200], stem[1200], message[1024];
    bmf_fmt_buf(dir, (i32)sizeof dir, "%s/out/test/golden", golden_root_dir);
    bmf_platform_dir_create(dir);
    bmf_fmt_buf(path, (i32)sizeof path, "%s/unit_compare.png", dir);
    bmf_fmt_buf(stem, (i32)sizeof stem, "%s/unit_compare.actual", dir);
    i64 size = bmf_png_write(image, W, H, png, (i64)sizeof png);
    bmf_check_eq_i64(t, bmf_platform_file_write_atomic(path, png, size), BMF_OK, __FILE__, __LINE__, "write the golden");

    bmf_memcpy(other, image, sizeof other);
    i32 max_diff = -1;
    i64 over = -1;
    bmf_check(t, golden_compare_image(path, other, W, H, stem, message, (i32)sizeof message, &max_diff, &over) && max_diff == 0 && over == 0,
              __FILE__, __LINE__, "identical: exact (max channel difference 0)");
    other[100] = (u8)(other[100] + 2);   // within the tolerance of 2
    other[200] = (u8)(other[200] - 2);
    bmf_check(t, golden_compare_image(path, other, W, H, stem, message, (i32)sizeof message, &max_diff, &over) && max_diff == 2 && over == 0,
              __FILE__, __LINE__, "within +-2: passes, and the drift (2) is reported (task 2-60)");
    other[100] = (u8)(other[100] + 1);   // 3 off: one pixel of 256 differs
    b32 ok = golden_compare_image(path, other, W, H, stem, message, (i32)sizeof message, &max_diff, &over);
    bmf_check(t, !ok && max_diff == 3 && over == 1 &&
                 bmf_str_starts_with(bmf_str_from_cstr(message), bmf_str_from_cstr("1 of 256 pixels differ by more than 2 (0.390625%, at most 0.1%), largest channel difference 3, first at (9, 1)")),
              __FILE__, __LINE__, message);
    char diff_path[1300];
    bmf_fmt_buf(diff_path, (i32)sizeof diff_path, "%s.diff.png", stem);
    bmf_file_info info;
    bmf_check(t, bmf_platform_file_info(diff_path, &info) == BMF_OK && info.size > 0 && info.size <= bmf_png_write_stored_size(W, H), __FILE__, __LINE__, "diff image written");
    // Wrong size and a missing golden.
    bmf_check(t, !golden_compare_image(path, other, 8, 8, stem, message, (i32)sizeof message, &max_diff, &over) && max_diff == -1 &&
                 bmf_str_find(bmf_str_from_cstr(message), bmf_str_from_cstr("is 16x16, the image is 8x8"), 0) >= 0, __FILE__, __LINE__, message);
    bmf_fmt_buf(path, (i32)sizeof path, "%s/no_such_golden.png", dir);
    bmf_check(t, !golden_compare_image(path, other, W, H, stem, message, (i32)sizeof message, 0, 0) &&
                 bmf_str_starts_with(bmf_str_from_cstr(message), bmf_str_from_cstr("no golden")), __FILE__, __LINE__, message);
    bmf_fmt_buf(path, (i32)sizeof path, "%s/unit_compare.png", dir);
    bmf_platform_file_delete(path);
    bmf_platform_file_delete(diff_path);
    bmf_fmt_buf(path, (i32)sizeof path, "%s.png", stem);
    bmf_platform_file_delete(path);
}

// ---------------------------------------------------------------- golden.update_names
static void test_golden_update_names(bmf_test* t) {
    const char* saved = golden_update_name;
    golden_update_name = "hello";
    bmf_check(t, golden_update_matches("hello") && golden_update_matches("hello.bounce") && !golden_update_matches("hellos.bounce") && !golden_update_matches("draw2d.font"),
              __FILE__, __LINE__, "a game name selects its scenarios");
    golden_update_name = "draw2d.font";
    bmf_check(t, golden_update_matches("draw2d.font") && !golden_update_matches("draw2d.shapes") && !golden_update_matches("draw2d"), __FILE__, __LINE__, "one golden");
    golden_update_name = 0;
    bmf_check(t, !golden_update_matches("hello"), __FILE__, __LINE__, "no update without --update-golden");
    golden_update_name = saved;
}
