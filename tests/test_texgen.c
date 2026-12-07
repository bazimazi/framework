// test_texgen.c: procedural textures (src/asset/texgen.c, task 1B-33): noise statistics, lattice
// values and tiling; shape areas, orientation, outlines and compositing; the atlas (placement,
// pixels, extrusion and padding rings, pages, ids, determinism); a CPU golden of a sample atlas
// page and a WARP golden of its sprites drawn scaled, rotated and bilinear-filtered.
// Included after test_draw2d.c (uses its frame and target helpers) and test_gpu_d3d11.c.

static bmf_arena* texgen_test_arena(void) {
    static bmf_arena arena;
    static b32 ready;
    if (!ready) {
        i64 size = 64ll << 20;
        u8* base = (u8*)bmf_platform_reserve(size + BMF_PAGE_GRANULE);
        if (!base) bmf_panic("texgen test: reserve failed");
        bmf_arena_init(&arena, "texgen test", base, size);
        ready = 1;
    }
    bmf_arena_reset(&arena);
    return &arena;
}

// Sum of alpha / 255 over the image: the covered area in pixels.
static f64 texgen_test_area(const bmf_tex_image* image) {
    f64 sum = 0.0;
    for (i64 i = 0; i < (i64)image->width * image->height; i++) sum += (f64)image->pixels[i * 4 + 3] / 255.0;
    return sum;
}

static const u8* texgen_test_pixel(const bmf_tex_image* image, i32 x, i32 y) { return image->pixels + ((i64)y * image->width + x) * 4; }

// 1 when page texel `got` is image pixel `want` premultiplied (atlas pages are, 1B-61): round(c * a / 255).
static b32 texgen_test_premultiplied(const u8* got, const u8* want) {
    b32 same = got[3] == want[3];
    for (i32 k = 0; k < 3; k++) same &= got[k] == (u8)((want[k] * (u32)want[3] + 127) / 255);
    return same;
}

// ---------------------------------------------------------------- asset.texgen_noise
static void test_texgen_noise(bmf_test* t) {
    // Value noise at lattice points is the corner value itself; across the lattice the values are
    // uniform (histogram in 8 bins) and adjacent points uncorrelated.
    i32 bins[8] = { 0 };
    f64 sum = 0.0, sum_sq = 0.0, sum_xy = 0.0;
    enum { N = 256 };
    static f32 lattice[N][N];
    for (i32 y = 0; y < N; y++)
        for (i32 x = 0; x < N; x++) {
            f32 v = bmf_tex_gen_noise_sample(BMF_TEX_NOISE_VALUE, 7, (f32)x, (f32)y, 0, 0);
            lattice[y][x] = v;
            i32 bin = bmf_f32_to_i32(v * 8.0f);
            bins[bin > 7 ? 7 : bin]++;
            sum += v;
            sum_sq += (f64)v * v;
        }
    for (i32 y = 0; y < N; y++)
        for (i32 x = 0; x + 1 < N; x++) sum_xy += (f64)lattice[y][x] * lattice[y][x + 1];
    f64 mean = sum / (N * N), variance = sum_sq / (N * N) - mean * mean;
    f64 correlation = (sum_xy / (N * (N - 1)) - mean * mean) / variance;
    i32 worst_bin = 0;
    for (i32 b = 0; b < 8; b++) {
        i32 off = bins[b] - N * N / 8;
        if (off < 0) off = -off;
        if (off > worst_bin) worst_bin = off;
    }
    char note[300];
    bmf_fmt_buf(note, (i32)sizeof note, "value lattice: mean %f, variance %f (uniform 0.0833), neighbor correlation %f, worst bin off by %i of %i",
                mean, variance, correlation, worst_bin, N * N / 8);
    bmf_check(t, mean > 0.49 && mean < 0.51 && variance > 0.080 && variance < 0.087, __FILE__, __LINE__, note);
    bmf_check(t, correlation > -0.02 && correlation < 0.02 && worst_bin < N * N / 8 / 20, __FILE__, __LINE__, note);
    bmf_test_note(t, note);

    // Gradient noise is 0.5 at every lattice point (all four corner dots are 0 there) and spans
    // most of 0..1 between them; another seed gives other values.
    f32 lowest = 1.0f, highest = 0.0f;
    i32 at_lattice = 0, same_as_other_seed = 0;
    for (i32 y = 0; y < 200; y++)
        for (i32 x = 0; x < 200; x++) {
            f32 fx = (f32)x * 0.37f, fy = (f32)y * 0.41f;
            f32 v = bmf_tex_gen_noise_sample(BMF_TEX_NOISE_GRADIENT, 7, fx, fy, 0, 0);
            if (v < lowest) lowest = v;
            if (v > highest) highest = v;
            same_as_other_seed += v == bmf_tex_gen_noise_sample(BMF_TEX_NOISE_GRADIENT, 8, fx, fy, 0, 0);
            at_lattice += bmf_tex_gen_noise_sample(BMF_TEX_NOISE_GRADIENT, 7, (f32)x, (f32)y, 0, 0) != 0.5f;
        }
    bmf_fmt_buf(note, (i32)sizeof note, "gradient: range %f..%f over 40 000 samples, %i lattice points not 0.5, %i equal to seed 8", lowest, highest, at_lattice, same_as_other_seed);
    bmf_check(t, at_lattice == 0 && lowest < 0.2f && highest > 0.8f && lowest >= 0.0f && highest <= 1.0f && same_as_other_seed < 400, __FILE__, __LINE__, note);
    bmf_test_note(t, note);

    // Periods: sample(x + P) == sample(x) exactly (x and x + P exact in f32), both kinds; and a
    // tiled image's left and right edges continue each other like neighboring columns.
    i32 periodic_wrong = 0;
    for (i32 kind = 0; kind < 2; kind++)
        for (i32 i = 0; i < 400; i++) {
            f32 x = (f32)(i % 20) * 0.25f + 0.125f, y = (f32)(i / 20) * 0.5f + 0.0625f;
            f32 a = bmf_tex_gen_noise_sample((bmf_tex_noise_kind)kind, 3, x, y, 8, 4);
            periodic_wrong += a != bmf_tex_gen_noise_sample((bmf_tex_noise_kind)kind, 3, x + 8.0f, y, 8, 4);
            periodic_wrong += a != bmf_tex_gen_noise_sample((bmf_tex_noise_kind)kind, 3, x - 16.0f, y + 4.0f, 8, 4);
        }
    bmf_check_eq_i64(t, periodic_wrong, 0, __FILE__, __LINE__, "periodic samples repeat exactly");

    bmf_arena* arena = texgen_test_arena();
    bmf_tex_image image = bmf_tex_gen_image(arena, 64, 32, 0);
    bmf_tex_noise_desc desc = { BMF_TEX_NOISE_GRADIENT, 11, 4.0f, 5, 2.0f, 0.5f, 1, 0x000000FFu, 0xFFFFFFFFu };
    bmf_tex_gen_noise(&image, &desc);
    i32 seam = 0, inner = 0;
    for (i32 y = 0; y < 32; y++) {
        i32 d = (i32)texgen_test_pixel(&image, 63, y)[0] - (i32)texgen_test_pixel(&image, 0, y)[0];
        seam += d < 0 ? -d : d;
        d = (i32)texgen_test_pixel(&image, 31, y)[0] - (i32)texgen_test_pixel(&image, 32, y)[0];
        inner += d < 0 ? -d : d;
        d = (i32)texgen_test_pixel(&image, y * 2, 31)[0] - (i32)texgen_test_pixel(&image, y * 2, 0)[0];
        seam += d < 0 ? -d : d;
        d = (i32)texgen_test_pixel(&image, y * 2, 15)[0] - (i32)texgen_test_pixel(&image, y * 2, 16)[0];
        inner += d < 0 ? -d : d;
    }
    bmf_fmt_buf(note, (i32)sizeof note, "tiled 64x32 fBm: summed step across the wrap seams %i, across the middle lines %i", seam, inner);
    bmf_check(t, seam < inner * 2 + 64, __FILE__, __LINE__, note);
    bmf_test_note(t, note);

    // Same desc, same bytes; a different seed differs; the noise reaches both colors' range.
    bmf_tex_image again = bmf_tex_gen_image(arena, 64, 32, 0);
    bmf_tex_gen_noise(&again, &desc);
    bmf_check(t, bmf_memcmp(image.pixels, again.pixels, 64 * 32 * 4) == 0, __FILE__, __LINE__, "same desc, same pixels");
    desc.seed = 12;
    bmf_tex_gen_noise(&again, &desc);
    bmf_check(t, bmf_memcmp(image.pixels, again.pixels, 64 * 32 * 4) != 0, __FILE__, __LINE__, "another seed, other pixels");
    i32 opaque = 1;
    for (i32 i = 0; i < 64 * 32; i++) opaque &= image.pixels[i * 4 + 3] == 255;
    bmf_check(t, opaque, __FILE__, __LINE__, "opaque colors give opaque noise");
}

// ---------------------------------------------------------------- asset.texgen_shapes
static void test_texgen_shapes(bmf_test* t) {
    bmf_arena* arena = texgen_test_arena();
    char note[400];
    struct { const char* name; bmf_tex_shape_desc desc; f64 area; } cases[] = {
        { "circle r 20", { BMF_TEX_SHAPE_CIRCLE, { 32.0f, 32.0f }, 20.0f, 0, 0, { 0 }, 0, 0, 0xFFFFFFFFu, 0, 0, 0 }, BMF_PI * 400.0 },
        { "circle r 7.3 off-grid", { BMF_TEX_SHAPE_CIRCLE, { 20.3f, 41.7f }, 7.3f, 0, 0, { 0 }, 0, 0, 0xFFFFFFFFu, 0, 0, 0 }, BMF_PI * 7.3 * 7.3 },
        { "rect 40x20 corner 6", { BMF_TEX_SHAPE_RECT, { 32.0f, 32.0f }, 0, 0, 0, { 40.0f, 20.0f }, 6.0f, 0.0f, 0xFFFFFFFFu, 0, 0, 0 }, 800.0 - (4.0 - BMF_PI) * 36.0 },
        { "rect 40x20 rotated 0.5", { BMF_TEX_SHAPE_RECT, { 32.0f, 32.0f }, 0, 0, 0, { 40.0f, 20.0f }, 0.0f, 0.5f, 0xFFFFFFFFu, 0, 0, 0 }, 800.0 },
        { "star 5 tips 26/11", { BMF_TEX_SHAPE_STAR, { 32.0f, 32.0f }, 26.0f, 11.0f, 5, { 0 }, 0, 0, 0xFFFFFFFFu, 0, 0, 0 }, 5.0 * 26.0 * 11.0 * 0.58778525 },
        { "hexagon r 24 rotated", { BMF_TEX_SHAPE_POLYGON, { 32.0f, 32.0f }, 24.0f, 0, 6, { 0 }, 0, 0.3f, 0xFFFFFFFFu, 0, 0, 0 }, 0.5 * 6.0 * 576.0 * 0.86602540 },
        { "triangle r 24", { BMF_TEX_SHAPE_POLYGON, { 32.0f, 32.0f }, 24.0f, 0, 3, { 0 }, 0, 0, 0xFFFFFFFFu, 0, 0, 0 }, 0.5 * 3.0 * 576.0 * 0.86602540 },
        { "ring r 20 width 4 (no fill)", { BMF_TEX_SHAPE_CIRCLE, { 32.0f, 32.0f }, 20.0f, 0, 0, { 0 }, 0, 0, 0, 0xFFFFFFFFu, 4.0f, 0 }, BMF_PI * (400.0 - 256.0) },
        { "circle r 16 softness 6", { BMF_TEX_SHAPE_CIRCLE, { 32.0f, 32.0f }, 16.0f, 0, 0, { 0 }, 0, 0, 0xFFFFFFFFu, 0, 0, 6.0f }, BMF_PI * 256.0 },
    };
    // Area = summed coverage; within 1 % of the exact area (the soft circle: its blurred edge
    // gains area outside more than it loses inside, by about (softness + 1)^2 / 12 * 2 pi / 4).
    i32 case_count = (i32)(sizeof cases / sizeof cases[0]);
    char areas[1200];
    i32 used = 0, wrong_areas = 0;
    for (i32 c = 0; c < case_count; c++) {
        bmf_tex_image image = bmf_tex_gen_image(arena, 64, 64, 0);
        bmf_tex_gen_shape(&image, &cases[c].desc);
        f64 area = texgen_test_area(&image);
        f64 error = (area - cases[c].area) / cases[c].area;
        f64 limit = cases[c].desc.softness > 0.0f ? 0.02 : 0.01;
        wrong_areas += !(error > -limit && error < limit);
        used += bmf_fmt_buf(areas + used, (i32)sizeof areas - used, "%s%s %.2f%%", c ? ", " : "", cases[c].name, error * 100.0);
    }
    bmf_check(t, wrong_areas == 0, __FILE__, __LINE__, areas);
    bmf_test_note(t, areas);

    // Exact pixels: 40 circles with off-grid centers and radii, every pixel of the image equal to
    // the coverage formula round(255 * clamp(0.5 - (|p - c| - r), 0, 1)) (white over transparent);
    // so nothing near the edge is skipped by the shape's pixel box.
    i32 wrong_coverage = 0;
    for (i32 c = 0; c < 40; c++) {
        bmf_v2 center = bmf_v2_make(12.0f + (f32)c * 0.97f + (f32)(c % 7) * 0.13f, 20.0f + (f32)(c % 5) * 4.31f);
        f32 radius = 3.0f + (f32)(c % 9) * 1.17f + (f32)c * 0.05f;
        bmf_tex_shape_desc circle = { BMF_TEX_SHAPE_CIRCLE, center, radius, 0, 0, { 0 }, 0, 0, 0xFFFFFFFFu, 0, 0, 0 };
        bmf_tex_image image = bmf_tex_gen_image(arena, 64, 48, 0);
        bmf_tex_gen_shape(&image, &circle);
        for (i32 y = 0; y < 48; y++)
            for (i32 x = 0; x < 64; x++) {
                f32 dx = (f32)x + 0.5f - center.x, dy = (f32)y + 0.5f - center.y;
                f32 coverage = bmf_saturatef(0.5f - (bmf_sqrtf(dx * dx + dy * dy) - radius));
                wrong_coverage += texgen_test_pixel(&image, x, y)[3] != (u8)bmf_f32_to_i32(coverage * 255.0f + 0.5f);
            }
    }
    bmf_check_eq_i64(t, wrong_coverage, 0, __FILE__, __LINE__, "off-grid circles: pixels differing from the coverage formula");

    // Orientation: a 5-tip star's first tip points up, so pixel (32, 9) is inside and its mirror
    // (32, 54) (between the two lower tips) is not; rotation pi turns it over. Rect rotation is clockwise on screen.
    bmf_tex_shape_desc star = { BMF_TEX_SHAPE_STAR, { 32.0f, 32.0f }, 26.0f, 11.0f, 5, { 0 }, 0, 0, 0xFFFFFFFFu, 0, 0, 0 };
    bmf_tex_image image = bmf_tex_gen_image(arena, 64, 64, 0);
    bmf_tex_gen_shape(&image, &star);
    bmf_check(t, texgen_test_pixel(&image, 32, 9)[3] == 255 && texgen_test_pixel(&image, 32, 54)[3] == 0, __FILE__, __LINE__, "star tip up");
    star.rotation = BMF_PI;
    image = bmf_tex_gen_image(arena, 64, 64, 0);
    bmf_tex_gen_shape(&image, &star);
    bmf_check(t, texgen_test_pixel(&image, 32, 9)[3] == 0 && texgen_test_pixel(&image, 32, 54)[3] == 255, __FILE__, __LINE__, "star turned over");
    bmf_tex_shape_desc bar = { BMF_TEX_SHAPE_RECT, { 32.0f, 32.0f }, 0, 0, 0, { 50.0f, 4.0f }, 0.0f, BMF_PI * 0.25f, 0xFFFFFFFFu, 0, 0, 0 };
    image = bmf_tex_gen_image(arena, 64, 64, 0);
    bmf_tex_gen_shape(&image, &bar);
    // Clockwise on screen (y down): +x end goes down-right, so (46, 46) is on the bar and (46, 18) is not.
    bmf_check(t, texgen_test_pixel(&image, 46, 46)[3] == 255 && texgen_test_pixel(&image, 46, 18)[3] == 0, __FILE__, __LINE__, "rect rotation clockwise on screen");
    bar.rotation = BMF_PI * 0.5f;   // a quarter turn equals the swapped size
    image = bmf_tex_gen_image(arena, 64, 64, 0);
    bmf_tex_gen_shape(&image, &bar);
    bmf_tex_shape_desc upright = { BMF_TEX_SHAPE_RECT, { 32.0f, 32.0f }, 0, 0, 0, { 4.0f, 50.0f }, 0.0f, 0.0f, 0xFFFFFFFFu, 0, 0, 0 };
    bmf_tex_image expected = bmf_tex_gen_image(arena, 64, 64, 0);
    bmf_tex_gen_shape(&expected, &upright);
    i32 largest = 0;
    // Compared premultiplied: under alpha 0 the color bytes do not matter (a coverage of 1e-7
    // leaves alpha 0 with the shape's color).
    for (i32 i = 0; i < 64 * 64 * 4; i++) {
        i32 alpha_a = image.pixels[i | 3], alpha_b = expected.pixels[i | 3];
        i32 a = (i & 3) == 3 ? alpha_a : ((i32)image.pixels[i] * alpha_a + 127) / 255;
        i32 b = (i & 3) == 3 ? alpha_b : ((i32)expected.pixels[i] * alpha_b + 127) / 255;
        i32 d = a > b ? a - b : b - a;
        if (d > largest) largest = d;
    }
    bmf_fmt_buf(note, (i32)sizeof note, "quarter-turned 50x4 bar vs a 4x50 bar: largest premultiplied difference %i (at most 1)", largest);
    bmf_check(t, largest <= 1, __FILE__, __LINE__, note);

    // Outline plus fill: the band takes the outline color, the inside the fill, edges blend.
    bmf_tex_shape_desc ringed = { BMF_TEX_SHAPE_CIRCLE, { 32.0f, 32.0f }, 20.0f, 0, 0, { 0 }, 0, 0, 0x00FF00FFu, 0xFF0000FFu, 4.0f, 0 };
    image = bmf_tex_gen_image(arena, 64, 64, 0);
    bmf_tex_gen_shape(&image, &ringed);
    const u8* band = texgen_test_pixel(&image, 32, 13);    // 18.5 px from the center: in the band (16..20)
    const u8* inside = texgen_test_pixel(&image, 32, 32);
    bmf_check(t, band[0] == 255 && band[1] == 0 && band[3] == 255 && inside[0] == 0 && inside[1] == 255 && inside[3] == 255,
              __FILE__, __LINE__, "outline band red, inside green");
    bmf_check(t, texgen_test_pixel(&image, 32, 0)[3] == 0, __FILE__, __LINE__, "outside untouched");

    // Compositing (straight alpha over): half red over opaque blue gives (128, 0, 128, 255); over
    // transparent it keeps its color with alpha 128; a transparent shape changes nothing.
    image = bmf_tex_gen_image(arena, 8, 8, 0x0000FFFFu);
    bmf_tex_shape_desc half = { BMF_TEX_SHAPE_RECT, { 4.0f, 4.0f }, 0, 0, 0, { 8.0f, 8.0f }, 0.0f, 0.0f, 0xFF000080u, 0, 0, 0 };
    bmf_tex_gen_shape(&image, &half);
    const u8* p = texgen_test_pixel(&image, 3, 3);
    bmf_fmt_buf(note, (i32)sizeof note, "half red over blue: %i %i %i %i", p[0], p[1], p[2], p[3]);
    bmf_check(t, p[0] == 128 && p[1] == 0 && p[2] == 127 && p[3] == 255, __FILE__, __LINE__, note);
    image = bmf_tex_gen_image(arena, 8, 8, 0);
    bmf_tex_gen_shape(&image, &half);
    p = texgen_test_pixel(&image, 3, 3);
    bmf_fmt_buf(note, (i32)sizeof note, "half red over transparent: %i %i %i %i", p[0], p[1], p[2], p[3]);
    bmf_check(t, p[0] == 255 && p[1] == 0 && p[2] == 0 && p[3] == 128, __FILE__, __LINE__, note);

    // Shapes reaching past the image are clipped; gradients: linear ends and middle, radial ring.
    bmf_tex_shape_desc big = { BMF_TEX_SHAPE_CIRCLE, { -10.0f, 70.0f }, 30.0f, 0, 0, { 0 }, 0, 0, 0xFFFFFFFFu, 0, 0, 0 };
    image = bmf_tex_gen_image(arena, 64, 64, 0);
    bmf_tex_gen_shape(&image, &big);
    bmf_check(t, texgen_test_pixel(&image, 0, 63)[3] == 255 && texgen_test_pixel(&image, 63, 0)[3] == 0, __FILE__, __LINE__, "clipped circle");
    image = bmf_tex_gen_image(arena, 65, 4, 0);
    bmf_tex_gradient_desc linear = { .kind = BMF_TEX_GRADIENT_LINEAR, .from = { 0.5f, 0.0f }, .to = { 64.5f, 0.0f }, .from_color = 0x000000FFu, .to_color = 0xFF8000FFu };
    bmf_tex_gen_gradient(&image, &linear);
    bmf_check(t, texgen_test_pixel(&image, 0, 2)[0] == 0 && texgen_test_pixel(&image, 64, 2)[0] == 255 && texgen_test_pixel(&image, 32, 2)[0] == 128 &&
              texgen_test_pixel(&image, 32, 2)[1] == 64, __FILE__, __LINE__, "linear gradient ends and middle");
    image = bmf_tex_gen_image(arena, 64, 64, 0);
    bmf_tex_gradient_desc radial = { .kind = BMF_TEX_GRADIENT_RADIAL, .from = { 32.0f, 32.0f }, .to = { 52.0f, 32.0f }, .from_color = 0xFFFFFFFFu, .to_color = 0xFFFFFF00u };
    bmf_tex_gen_gradient(&image, &radial);
    bmf_check(t, texgen_test_pixel(&image, 31, 31)[3] > 245 && texgen_test_pixel(&image, 42, 31)[3] > 110 && texgen_test_pixel(&image, 42, 31)[3] < 145 &&
              texgen_test_pixel(&image, 0, 0)[3] == 0, __FILE__, __LINE__, "radial gradient: opaque center, half at half the radius, clear beyond");
}

// ---------------------------------------------------------------- asset.texgen_clip_falloff
// (2-06) bmf_tex_gen_clip: an opaque gradient clipped to a circle has exactly the alpha a white
// circle painted alone on a clear image has, with the gradient's colors kept; a half-transparent
// image keeps its lower alpha inside (min); a soft star clip equals a soft star's alpha. Gradient
// falloff: 0 and 1 give the same bytes as before (linear), 1.5 puts 0.5^1.5 of the alpha at half
// the radius (a glow's bright core), 0.5 puts 0.5^0.5 there.
// Multi-stop gradients (task B-04): two stops at 0 and 1 give exactly the two-color gradient's
// bytes (with falloff, over a filled image); three stops hit each color at its position and mix
// between them; before the first and after the last stop their colors hold; equal positions
// make a hard edge.
static void test_texgen_gradient_stops(bmf_test* t) {
    bmf_arena* arena = texgen_test_arena();
    bmf_tex_gradient_desc two = { .kind = BMF_TEX_GRADIENT_RADIAL, .from = { 20.5f, 17.0f }, .to = { 50.0f, 30.0f }, .from_color = 0x2040C0FFu,
                                  .to_color = 0xF0A01040u, .falloff = 1.5f };
    bmf_tex_image plain = bmf_tex_gen_image(arena, 64, 48, 0x10203080u);
    bmf_tex_gen_gradient(&plain, &two);
    bmf_tex_gradient_stop ends[2] = { { 0.0f, 0x2040C0FFu }, { 1.0f, 0xF0A01040u } };
    bmf_tex_gradient_desc two_stops = two;
    two_stops.stops = ends;
    two_stops.stop_count = 2;
    bmf_tex_image stopped = bmf_tex_gen_image(arena, 64, 48, 0x10203080u);
    bmf_tex_gen_gradient(&stopped, &two_stops);
    bmf_check_eq_mem(t, plain.pixels, stopped.pixels, 64 * 48 * 4, __FILE__, __LINE__, "stops 0 and 1 = from_color and to_color");

    // A row of 101 pixels with t = x / 100 at pixel x's center: red at 0.2, green at 0.5, blue at 0.8.
    bmf_tex_gradient_stop rgb[3] = { { 0.2f, 0xFF0000FFu }, { 0.5f, 0x00FF00FFu }, { 0.8f, 0x0000FFFFu } };
    bmf_tex_gradient_desc row = { .kind = BMF_TEX_GRADIENT_LINEAR, .from = { 0.5f, 0.0f }, .to = { 100.5f, 0.0f }, .stops = rgb, .stop_count = 3 };
    bmf_tex_image strip = bmf_tex_gen_image(arena, 101, 1, 0);
    bmf_tex_gen_gradient(&strip, &row);
    static const struct { i32 x; u8 r, g, b; } spots[] = {
        { 0, 255, 0, 0 }, { 10, 255, 0, 0 }, { 20, 255, 0, 0 }, { 35, 128, 128, 0 }, { 50, 0, 255, 0 }, { 65, 0, 128, 128 }, { 80, 0, 0, 255 }, { 100, 0, 0, 255 },
    };
    i32 spot_errors = 0;
    char note[400];
    i32 used = bmf_fmt_buf(note, (i32)sizeof note, "spots");
    for (i32 i = 0; i < (i32)(sizeof spots / sizeof spots[0]); i++) {
        const u8* p = texgen_test_pixel(&strip, spots[i].x, 0);
        i32 dr = (i32)p[0] - spots[i].r, dg = (i32)p[1] - spots[i].g, db = (i32)p[2] - spots[i].b;
        if (dr < -1 || dr > 1 || dg < -1 || dg > 1 || db < -1 || db > 1 || p[3] != 255) spot_errors++;
        used += bmf_fmt_buf(note + used, (i32)sizeof note - used, " %i:(%i,%i,%i,%i)", spots[i].x, (i32)p[0], (i32)p[1], (i32)p[2], (i32)p[3]);
    }
    bmf_check_eq_i64(t, spot_errors, 0, __FILE__, __LINE__, note);

    // A hard edge at 0.5: black up to it, white after (one 64-pixel row, no pixel in between).
    bmf_tex_gradient_stop edge[4] = { { 0.0f, 0x000000FFu }, { 0.5f, 0x000000FFu }, { 0.5f, 0xFFFFFFFFu }, { 1.0f, 0xFFFFFFFFu } };
    bmf_tex_gradient_desc edge_row = { .kind = BMF_TEX_GRADIENT_LINEAR, .from = { 0.0f, 0.0f }, .to = { 64.0f, 0.0f }, .stops = edge, .stop_count = 4 };
    bmf_tex_image hard = bmf_tex_gen_image(arena, 64, 1, 0);
    bmf_tex_gen_gradient(&hard, &edge_row);
    i32 edge_errors = 0;
    for (i32 x = 0; x < 64; x++) edge_errors += texgen_test_pixel(&hard, x, 0)[0] != (x < 32 ? 0 : 255);
    bmf_check_eq_i64(t, edge_errors, 0, __FILE__, __LINE__, "hard edge at 0.5: 32 black, 32 white");
}

static void test_texgen_clip_falloff(bmf_test* t) {
    bmf_arena* arena = texgen_test_arena();
    char note[400];
    // Clip to a circle: the alpha plane equals the painted circle's, colors stay the gradient's.
    bmf_tex_image painted = bmf_tex_gen_image(arena, 64, 64, 0);
    bmf_tex_shape_desc circle = { .kind = BMF_TEX_SHAPE_CIRCLE, .center = { 30.0f, 33.0f }, .radius = 20.5f, .fill = 0xFFFFFFFFu };
    bmf_tex_gen_shape(&painted, &circle);
    bmf_tex_image clipped = bmf_tex_gen_image(arena, 64, 64, 0);
    bmf_tex_gradient_desc ramp = { .kind = BMF_TEX_GRADIENT_LINEAR, .from = { 0.0f, 0.0f }, .to = { 64.0f, 0.0f }, .from_color = 0x2040C0FFu, .to_color = 0xF0A010FFu };
    bmf_tex_gen_gradient(&clipped, &ramp);
    bmf_tex_image reference = bmf_tex_gen_image(arena, 64, 64, 0);
    bmf_tex_gen_gradient(&reference, &ramp);
    circle.fill = 0;   // not used by a clip
    bmf_tex_gen_clip(&clipped, &circle);
    i32 alpha_errors = 0, color_errors = 0;
    for (i32 i = 0; i < 64 * 64; i++) {
        alpha_errors += clipped.pixels[i * 4 + 3] != painted.pixels[i * 4 + 3];
        for (i32 k = 0; k < 3; k++) color_errors += clipped.pixels[i * 4 + k] != reference.pixels[i * 4 + k];
    }
    // A half-transparent image: inside the clip the lower alpha (128) stays, outside 0.
    bmf_tex_image translucent = bmf_tex_gen_image(arena, 64, 64, 0x80FF4080u);
    bmf_tex_gen_clip(&translucent, &circle);
    u8 half_inside = texgen_test_pixel(&translucent, 30, 33)[3], half_outside = texgen_test_pixel(&translucent, 2, 2)[3];
    i32 min_errors = 0;   // everywhere, edges too: min(128, the circle's alpha), not a product
    for (i32 i = 0; i < 64 * 64; i++) min_errors += translucent.pixels[i * 4 + 3] != (painted.pixels[i * 4 + 3] < 0x80 ? painted.pixels[i * 4 + 3] : 0x80);
    // A soft star: the clip's alpha equals the soft star's.
    bmf_tex_shape_desc star = { .kind = BMF_TEX_SHAPE_STAR, .center = { 32.0f, 32.0f }, .radius = 28.0f, .inner_radius = 12.0f, .points = 5,
                                .rotation = 0.3f, .fill = 0xFFFFFFFFu, .softness = 3.0f };
    bmf_tex_image star_painted = bmf_tex_gen_image(arena, 64, 64, 0);
    bmf_tex_gen_shape(&star_painted, &star);
    bmf_tex_image star_clipped = bmf_tex_gen_image(arena, 64, 64, 0x102030FFu);
    bmf_tex_gen_clip(&star_clipped, &star);
    i32 star_errors = 0;
    for (i32 i = 0; i < 64 * 64; i++) star_errors += star_clipped.pixels[i * 4 + 3] != star_painted.pixels[i * 4 + 3];
    // Falloff: pixel (42, 32) is at t = 0.5 exactly (center 42.5 - 32.5 = 10 of a radius of 20).
    bmf_tex_gradient_desc glow = { .kind = BMF_TEX_GRADIENT_RADIAL, .from = { 32.5f, 32.5f }, .to = { 52.5f, 32.5f }, .from_color = 0xFFFFFFFFu, .to_color = 0xFFFFFF00u };
    bmf_tex_image linear0 = bmf_tex_gen_image(arena, 64, 64, 0);
    bmf_tex_gen_gradient(&linear0, &glow);
    glow.falloff = 1.0f;
    bmf_tex_image linear1 = bmf_tex_gen_image(arena, 64, 64, 0);
    bmf_tex_gen_gradient(&linear1, &glow);
    glow.falloff = 1.5f;
    bmf_tex_image bright = bmf_tex_gen_image(arena, 64, 64, 0);
    bmf_tex_gen_gradient(&bright, &glow);
    glow.falloff = 0.5f;
    bmf_tex_image wide = bmf_tex_gen_image(arena, 64, 64, 0);
    bmf_tex_gen_gradient(&wide, &glow);
    b32 linear_same = bmf_memcmp(linear0.pixels, linear1.pixels, 64 * 64 * 4) == 0;
    u8 at_half_linear = texgen_test_pixel(&linear0, 42, 32)[3], at_half_core = texgen_test_pixel(&bright, 42, 32)[3], at_half_wide = texgen_test_pixel(&wide, 42, 32)[3];
    u8 center_core = texgen_test_pixel(&bright, 32, 32)[3], edge_core = texgen_test_pixel(&bright, 32, 0)[3];
    bmf_fmt_buf(note, (i32)sizeof note, "circle clip: %i alpha and %i color differences; half alpha inside %i, outside %i, %i not the min; soft star: %i alpha differences; "
                "falloff 0 vs 1 %s; alpha at half the radius: linear %i, 1.5 %i (90), 0.5 %i (180); 1.5 at the center %i, past the edge %i",
                alpha_errors, color_errors, half_inside, half_outside, min_errors, star_errors, linear_same ? "same" : "differ", at_half_linear, at_half_core, at_half_wide,
                center_core, edge_core);
    bmf_check(t, alpha_errors == 0 && color_errors == 0, __FILE__, __LINE__, note);
    bmf_check(t, half_inside == 0x80 && half_outside == 0 && min_errors == 0 && star_errors == 0, __FILE__, __LINE__, note);
    bmf_check(t, linear_same && at_half_linear == 128 && at_half_core == 90 && at_half_wide == 180 && center_core > 250 && edge_core == 0, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- the sample atlas (goldens)
enum { TEXGEN_TEST_SPRITES = 10 };

// Builds the sample sprites into a 256-pixel atlas (ids BASE + 0..9) and ends the batch.
static void texgen_test_sample_atlas(bmf_arena* arena, b32 create_textures) {
    bmf_tex_gen_atlas_begin(arena, 256);
    u32 id = BMF_TEX_GEN_ID_BASE;
    // 0: tileable clouds (value noise fBm).
    bmf_tex_image image = bmf_tex_gen_image(arena, 64, 64, 0);
    bmf_tex_noise_desc clouds = { BMF_TEX_NOISE_VALUE, 1, 4.0f, 6, 2.0f, 0.55f, 1, 0x2050A0FFu, 0xF0F4FFFFu };
    bmf_tex_gen_noise(&image, &clouds);
    bmf_tex_gen_atlas_add(id++, &image);
    // 1: marble (gradient noise fBm, tiled) with a dark vignette.
    image = bmf_tex_gen_image(arena, 64, 64, 0);
    bmf_tex_noise_desc marble = { BMF_TEX_NOISE_GRADIENT, 2, 3.0f, 5, 2.0f, 0.6f, 1, 0x5A3A22FFu, 0xE8D2B0FFu };
    bmf_tex_gen_noise(&image, &marble);
    bmf_tex_gradient_desc vignette = { .kind = BMF_TEX_GRADIENT_RADIAL, .from = { 32.0f, 32.0f }, .to = { 32.0f, 76.0f }, .from_color = 0x00000000u, .to_color = 0x000000C0u };
    bmf_tex_gen_gradient(&image, &vignette);
    bmf_tex_gen_atlas_add(id++, &image);
    // 2: sky strip (linear gradient).
    image = bmf_tex_gen_image(arena, 96, 24, 0);
    bmf_tex_gradient_desc sky = { .kind = BMF_TEX_GRADIENT_LINEAR, .from = { 0.0f, 0.0f }, .to = { 0.0f, 24.0f }, .from_color = 0x1B2A6BFFu, .to_color = 0xF7B267FFu };
    bmf_tex_gen_gradient(&image, &sky);
    bmf_tex_gen_atlas_add(id++, &image);
    // 3: glow (radial gradient to transparent).
    image = bmf_tex_gen_image(arena, 48, 48, 0);
    bmf_tex_gradient_desc glow = { .kind = BMF_TEX_GRADIENT_RADIAL, .from = { 24.0f, 24.0f }, .to = { 47.0f, 24.0f }, .from_color = 0xFFF4C0FFu, .to_color = 0xFF800000u };
    bmf_tex_gen_gradient(&image, &glow);
    bmf_tex_gen_atlas_add(id++, &image);
    // 4: coin (circle, outline).
    image = bmf_tex_gen_image(arena, 32, 32, 0);
    bmf_tex_shape_desc coin = { BMF_TEX_SHAPE_CIRCLE, { 16.0f, 16.0f }, 14.5f, 0, 0, { 0 }, 0, 0, 0xFFD23FFFu, 0xB07810FFu, 2.5f, 0 };
    bmf_tex_gen_shape(&image, &coin);
    bmf_tex_gen_atlas_add(id++, &image);
    // 5: button (rotated rounded rectangle, outline).
    image = bmf_tex_gen_image(arena, 48, 32, 0);
    bmf_tex_shape_desc button = { BMF_TEX_SHAPE_RECT, { 24.0f, 16.0f }, 0, 0, 0, { 40.0f, 20.0f }, 6.0f, 0.2f, 0x3FA34DFFu, 0x1D5A27FFu, 2.0f, 0 };
    bmf_tex_gen_shape(&image, &button);
    bmf_tex_gen_atlas_add(id++, &image);
    // 6: star (5 tips, outline).
    image = bmf_tex_gen_image(arena, 48, 48, 0);
    bmf_tex_shape_desc star = { BMF_TEX_SHAPE_STAR, { 24.0f, 25.0f }, 22.0f, 9.5f, 5, { 0 }, 0, 0, 0xFFE14DFFu, 0x8A5A00FFu, 2.0f, 0 };
    bmf_tex_gen_shape(&image, &star);
    bmf_tex_gen_atlas_add(id++, &image);
    // 7: hexagon tile.
    image = bmf_tex_gen_image(arena, 40, 40, 0);
    bmf_tex_shape_desc hexagon = { BMF_TEX_SHAPE_POLYGON, { 20.0f, 20.0f }, 19.0f, 0, 6, { 0 }, 0, BMF_PI / 6.0f, 0x4D7CFFFFu, 0xFFFFFFFFu, 1.5f, 0 };
    bmf_tex_gen_shape(&image, &hexagon);
    bmf_tex_gen_atlas_add(id++, &image);
    // 8: soft particle (circle with softness).
    image = bmf_tex_gen_image(arena, 24, 24, 0);
    bmf_tex_shape_desc particle = { BMF_TEX_SHAPE_CIRCLE, { 12.0f, 12.0f }, 6.0f, 0, 0, { 0 }, 0, 0, 0xFFFFFFFFu, 0, 0, 8.0f };
    bmf_tex_gen_shape(&image, &particle);
    bmf_tex_gen_atlas_add(id++, &image);
    // 9: solid red 8x8 (the extrusion check of the WARP test).
    image = bmf_tex_gen_image(arena, 8, 8, 0xFF0000FFu);
    bmf_tex_gen_atlas_add(id++, &image);
    bmf_tex_gen_atlas_end(create_textures);
}

// ---------------------------------------------------------------- asset.texgen_atlas
static void test_texgen_atlas(bmf_test* t) {
    bmf_arena* arena = texgen_test_arena();
    // Images with distinct pixels; check placement, contents, rings, pages.
    bmf_tex_gen_atlas_begin(arena, 64);
    enum { COUNT = 12 };
    bmf_tex_image images[COUNT];
    for (i32 i = 0; i < COUNT; i++) {
        images[i] = bmf_tex_gen_image(arena, 5 + (i * 7) % 23, 4 + (i * 5) % 19, 0);
        for (i32 j = 0; j < images[i].width * images[i].height * 4; j++) images[i].pixels[j] = (u8)(i * 31 + j * 7 + 1);
        bmf_check(t, bmf_tex_gen_atlas_add((u32)BMF_TEX_GEN_ID_BASE + (u32)i * 3u, &images[i]), __FILE__, __LINE__, "image placed");
    }
    bmf_tex_image too_big = bmf_tex_gen_image(arena, 61, 10, 0);
    bmf_check(t, !bmf_tex_gen_atlas_add(BMF_TEX_GEN_ID_BASE + 100, &too_big), __FILE__, __LINE__, "61 + 4 border > 64: not placed");
    bmf_tex_image fits = bmf_tex_gen_image(arena, 60, 60, 0x10203040u);
    bmf_check(t, bmf_tex_gen_atlas_add(BMF_TEX_GEN_ID_BASE + 101, &fits), __FILE__, __LINE__, "60 + 4 border = 64: placed on a page of its own");
    bmf_tex_gen_atlas_end(0);
    i32 pages = bmf_tex_gen_atlas_page_count();
    bmf_check(t, pages >= 2, __FILE__, __LINE__, "more than one page");

    i32 wrong_pixels = 0, wrong_rings = 0, overlaps = 0;
    bmf_asset_sprite_info info[COUNT];
    for (i32 i = 0; i < COUNT; i++) {
        bmf_check(t, bmf_tex_gen_sprite((u32)BMF_TEX_GEN_ID_BASE + (u32)i * 3u, &info[i]), __FILE__, __LINE__, "sprite found");
        i32 pw, ph;
        const u8* page = bmf_tex_gen_atlas_page(info[i].page, &pw, &ph);
        bmf_check(t, info[i].width == images[i].width && info[i].height == images[i].height && info[i].x >= 2 && info[i].y >= 2 &&
                  info[i].x + info[i].width + 2 <= pw && info[i].y + info[i].height + 2 <= ph, __FILE__, __LINE__, "rect inside its page with the border");
        bmf_check(t, info[i].texture.id == 0, __FILE__, __LINE__, "no texture without the GPU");
        f32 du = info[i].uv.x * (f32)pw - (f32)info[i].x, dh = info[i].uv.h * (f32)ph - (f32)info[i].height;
        bmf_check(t, bmf_fabsf(du) < 1e-3f && bmf_fabsf(dh) < 1e-3f, __FILE__, __LINE__, "uv in page units");
        for (i32 y = -2; y < info[i].height + 2; y++)
            for (i32 x = -2; x < info[i].width + 2; x++) {
                const u8* got = page + ((i64)(info[i].y + y) * pw + info[i].x + x) * 4;
                if (x == -2 || y == -2 || x == info[i].width + 1 || y == info[i].height + 1) {
                    wrong_rings += got[0] | got[1] | got[2] | got[3] ? 1 : 0;   // padding: transparent
                    continue;
                }
                i32 sx = x < 0 ? 0 : x >= info[i].width ? info[i].width - 1 : x;
                i32 sy = y < 0 ? 0 : y >= info[i].height ? info[i].height - 1 : y;
                b32 ring = x < 0 || y < 0 || x >= info[i].width || y >= info[i].height;
                i32 differs = !texgen_test_premultiplied(got, texgen_test_pixel(&images[i], sx, sy));
                if (ring) wrong_rings += differs; else wrong_pixels += differs;
            }
        for (i32 j = 0; j < i; j++)
            if (info[j].page == info[i].page && info[i].x - 2 < info[j].x + info[j].width + 2 && info[j].x - 2 < info[i].x + info[i].width + 2 &&
                info[i].y - 2 < info[j].y + info[j].height + 2 && info[j].y - 2 < info[i].y + info[i].height + 2) overlaps++;
    }
    char note[200];
    bmf_fmt_buf(note, (i32)sizeof note, "%i images on %i pages of 64: %i wrong pixels, %i wrong extrusion or padding pixels, %i overlapping cells",
                COUNT + 1, pages, wrong_pixels, wrong_rings, overlaps);
    bmf_check(t, wrong_pixels == 0 && wrong_rings == 0 && overlaps == 0, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
    bmf_asset_sprite_info none;
    bmf_check(t, !bmf_tex_gen_sprite(BMF_TEX_GEN_ID_BASE + 1, &none) && !bmf_tex_gen_sprite(BMF_TEX_GEN_ID_BASE + 100, &none) &&
              !bmf_tex_gen_sprite(5, &none) && !bmf_tex_gen_sprite(BMF_TEX_GEN_ID_BASE + BMF_TEX_GEN_MAX_TEXTURES, &none), __FILE__, __LINE__, "unused and foreign ids");
    i32 pw, ph;
    bmf_tex_gen_atlas_page(pages - 1, &pw, &ph);
    bmf_check(t, pw == 64 && ph <= 64, __FILE__, __LINE__, "page cut to its used height");
    bmf_tex_gen_atlas_release();
    bmf_check(t, !bmf_tex_gen_sprite(BMF_TEX_GEN_ID_BASE, &none) && bmf_tex_gen_atlas_page_count() == 0, __FILE__, __LINE__, "released");

    // The same calls build the same page bytes.
    i64 start = bmf_platform_time_ns();
    texgen_test_sample_atlas(arena, 0);
    i64 build_us = (bmf_platform_time_ns() - start) / 1000;
    const u8* first = bmf_tex_gen_atlas_page(0, &pw, &ph);
    u64 hash = bmf_hash(first, (i64)pw * ph * 4, 0);
    bmf_tex_gen_atlas_release();
    texgen_test_sample_atlas(texgen_test_arena(), 0);
    const u8* second = bmf_tex_gen_atlas_page(0, &pw, &ph);
    bmf_check(t, bmf_hash(second, (i64)pw * ph * 4, 0) == hash, __FILE__, __LINE__, "same calls, same atlas");
    bmf_fmt_buf(note, (i32)sizeof note, "sample atlas: %i page(s), page 0 is %ix%i, hash %016lx, generated in %li us (this build)", bmf_tex_gen_atlas_page_count(), pw, ph, hash, build_us);
    bmf_test_note(t, note);
    // CPU golden of the sample page (exact generator output, any backend).
    test_golden_image(t, "texgen.atlas", second, pw, ph);
    bmf_tex_gen_atlas_release();
}

#if BMF_OS_WINDOWS   // D3D11
// ---------------------------------------------------------------- asset.texgen_d3d11
// The sample sprites drawn on WARP through draw2d: scaled up (bilinear), rotated and tinted over
// a gray background. The solid red sprite drawn 4x must stay pure red up to 1 pixel inside its
// edge: the extrusion ring keeps bilinear sampling from pulling in the transparent padding.
static void test_texgen_d3d11(bmf_test* t) {
    enum { W = 192, H = 128 };
    gpu_d3d11_test_init(t, 0, 0, 0, 1);
    bmf_draw2d_desc desc = { 0 };
    bmf_draw2d_init(&desc);
    texgen_test_sample_atlas(texgen_test_arena(), 1);
    bmf_gpu_texture target = draw2d_test_target(W, H);
    draw2d_test_begin_frame_pixels();
    bmf_asset_sprite_info s;
    static const struct { f32 x, y, scale, rotation; } place[TEXGEN_TEST_SPRITES] = {
        { 24.0f, 24.0f, 0.75f, 0.0f }, { 72.0f, 24.0f, 0.75f, 0.0f }, { 144.0f, 14.0f, 0.875f, 0.0f }, { 168.0f, 56.0f, 1.0f, 0.0f },
        { 20.0f, 68.0f, 1.0f, 0.0f }, { 64.0f, 70.0f, 1.0f, 0.3f }, { 112.0f, 64.0f, 1.0f, 0.0f }, { 24.0f, 108.0f, 0.75f, 0.0f },
        { 64.0f, 108.0f, 1.0f, 0.0f }, { 140.0f, 104.0f, 4.0f, 0.0f },
    };
    for (i32 i = 0; i < TEXGEN_TEST_SPRITES; i++) {
        bmf_check(t, bmf_tex_gen_sprite((u32)BMF_TEX_GEN_ID_BASE + (u32)i, &s) && s.texture.id != 0, __FILE__, __LINE__, "sample sprite with a texture");
        bmf_draw_texture(0, s.texture, s.uv, bmf_v2_make(place[i].x, place[i].y),
                        bmf_v2_make((f32)s.width * place[i].scale, (f32)s.height * place[i].scale), place[i].rotation, 0xFFFFFFFFu);
    }
    bmf_gpu_begin_frame();
    draw2d_test_begin_pass(target, (bmf_v4){ 0.25f, 0.25f, 0.25f, 1.0f });
    bmf_draw2d_flush(W, H, BMF_GPU_FORMAT_RGBA8_UNORM);
    bmf_gpu_end_pass();
    bmf_gpu_end_frame();
    bmf_check_eq_i64(t, bmf_draw2d_get_stats().batches, 1, __FILE__, __LINE__, "every sample sprite from one page: one draw");
    static u8 actual[W * H * 4];
    bmf_check_eq_i64(t, bmf_gpu_texture_read_begin(target), BMF_OK, __FILE__, __LINE__, "read_begin");
    bmf_check_eq_i64(t, bmf_gpu_texture_read_end(actual, (i64)sizeof actual), BMF_OK, __FILE__, __LINE__, "read_end");
    // The red square covers [124, 156) x [88, 120); its pixels from 1 inside the edge are pure red.
    i32 not_red = 0;
    for (i32 y = 89; y < 119; y++)
        for (i32 x = 125; x < 155; x++) {
            const u8* p = &actual[(y * W + x) * 4];
            not_red += !(p[0] == 255 && p[1] == 0 && p[2] == 0);
        }
    char note[120];
    bmf_fmt_buf(note, (i32)sizeof note, "solid sprite at 4x, bilinear: %i of 900 pixels inside its edge not pure red", not_red);
    bmf_check(t, not_red == 0, __FILE__, __LINE__, note);
    test_golden_image(t, "texgen.sprites", actual, W, H);
    bmf_gpu_texture_destroy(target);
    bmf_tex_gen_atlas_release();
    bmf_draw2d_shutdown();
    bmf_gpu_shutdown();
}
#endif
