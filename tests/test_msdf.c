// test_msdf.c: the MSDF generator (tools/bake/msdf.c, task 2-20) measured against exact
// distances to the fixture font's outlines. Uses tests/test_ttf.c's fixture loader and
// tests/test_inflate.c's arena. Included after test_ttf.c.
//
// msdf.distance_error: every glyph of bmftest.ttf is made as the baker makes it (48 pixels per
// em, range 6 pixels, cell = outline box + 4 pixels a side) and compared with exact distances
// computed here independently (each edge sampled 32 times, then a ternary refinement; inside by
// the nonzero rule on the edges flattened to 32 segments). Three measures, in pixels at 48 px/em:
// 1. Stored distances (gated: < 1/16): every texel whose exact distance is inside the field's
//    range (|d| < 2.5) and whose nearest outline point is at least 1.5 px from a corner (at a
//    corner the median keeps the corner sharp, so it differs from the rounded true distance by
//    design): |(median of the 8-bit channels - 0.5) x range - d|. This is the generator's own
//    accuracy: solver, signs, coloring, quantization.
// 2. The rendered outline on regular edges (gated: < 1/16): probes on edges at t = (k + 0.5) / 16,
//    sampled like the GPU (bilinear per channel on the 8-bit texels, then the median), where the
//    exact distance is 0. Regular: the edge's radius of curvature is at least 3 px everywhere, no
//    other edge within 2 px, no corner within 1.5 px. Bilinear interpolation reconstructs a
//    distance field exactly only where it is linear over a texel, so tighter curves and nearby
//    features give larger errors at any generator quality (measure 3).
// 3. Every probe (reported, not gated): the same sampling on every edge at the outline and 0.5 px
//    to either side, except within 1.5 px of a corner or where another edge is nearer than the
//    probe's own offset. The fixture's rounded corners have a 1.44 px radius and its diagonal
//    neighbours pinch to 1 px, far below what the 48 px atlas resolves linearly.

static void msdf_test_point(const bmf_ttf_edge* e, f64 t, f64 scale, f64* x, f64* y, f64* dx, f64* dy) {
    if (e->kind == BMF_TTF_EDGE_LINE) {
        *x = (e->x[0] + (e->x[1] - e->x[0]) * t) * scale;
        *y = (e->y[0] + (e->y[1] - e->y[0]) * t) * scale;
        *dx = (e->x[1] - e->x[0]) * scale;
        *dy = (e->y[1] - e->y[0]) * scale;
        return;
    }
    f64 u = 1.0 - t;
    *x = (u * u * e->x[0] + 2.0 * u * t * e->x[1] + t * t * e->x[2]) * scale;
    *y = (u * u * e->y[0] + 2.0 * u * t * e->y[1] + t * t * e->y[2]) * scale;
    *dx = 2.0 * (u * (e->x[1] - e->x[0]) + t * (e->x[2] - e->x[1])) * scale;
    *dy = 2.0 * (u * (e->y[1] - e->y[0]) + t * (e->y[2] - e->y[1])) * scale;
}

// Distance from (px, py) to an edge (pixels) and the nearest point, by 32 samples and a ternary
// refinement: an independent reference, not the generator's cubic solver.
static f64 msdf_test_edge_distance(const bmf_ttf_edge* e, f64 scale, f64 px, f64 py, f64* nearest_x, f64* nearest_y) {
    f64 best_t = 0.0, best = 1e300, x, y, dx, dy;
    for (i32 k = 0; k <= 32; k++) {
        msdf_test_point(e, (f64)k / 32.0, scale, &x, &y, &dx, &dy);
        f64 d = (x - px) * (x - px) + (y - py) * (y - py);
        if (d < best) { best = d; best_t = (f64)k / 32.0; }
    }
    f64 low = best_t - 1.0 / 32.0 < 0.0 ? 0.0 : best_t - 1.0 / 32.0, high = best_t + 1.0 / 32.0 > 1.0 ? 1.0 : best_t + 1.0 / 32.0;
    for (i32 i = 0; i < 36; i++) {   // the bracket shrinks to (2/3)^36 of 1/16: below 1e-7
        f64 a = low + (high - low) / 3.0, b = high - (high - low) / 3.0, xa, ya, xb, yb;
        msdf_test_point(e, a, scale, &xa, &ya, &dx, &dy);
        msdf_test_point(e, b, scale, &xb, &yb, &dx, &dy);
        if ((xa - px) * (xa - px) + (ya - py) * (ya - py) < (xb - px) * (xb - px) + (yb - py) * (yb - py)) high = b; else low = a;
    }
    msdf_test_point(e, (low + high) * 0.5, scale, &x, &y, &dx, &dy);
    *nearest_x = x;
    *nearest_y = y;
    return __builtin_sqrt((x - px) * (x - px) + (y - py) * (y - py));
}

// The edge's control box grown by `reach` does not contain (px, py): the edge is farther.
static b32 msdf_test_box_far(const bmf_ttf_edge* e, f64 scale, f64 px, f64 py, f64 reach) {
    f64 x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
    for (i32 m = 0; m < (e->kind == BMF_TTF_EDGE_LINE ? 2 : 3); m++) {
        x0 = e->x[m] * scale < x0 ? e->x[m] * scale : x0;
        x1 = e->x[m] * scale > x1 ? e->x[m] * scale : x1;
        y0 = e->y[m] * scale < y0 ? e->y[m] * scale : y0;
        y1 = e->y[m] * scale > y1 ? e->y[m] * scale : y1;
    }
    return px < x0 - reach || px > x1 + reach || py < y0 - reach || py > y1 + reach;
}

// Median distance (pixels) of the 8-bit field at (u, v) in texel coordinates (texel centers at
// integers), bilinear per channel with clamped edges.
static f64 msdf_test_sample(const u8* cell, i32 w, i32 h, f64 u, f64 v, f64 range) {
    i32 c0 = (i32)__builtin_floor(u), r0 = (i32)__builtin_floor(v);
    f64 fu = u - (f64)c0, fv = v - (f64)r0;
    f64 channel[3];
    for (i32 ch = 0; ch < 3; ch++) {
        f64 texel[4];
        for (i32 n = 0; n < 4; n++) {
            i32 cc = c0 + (n & 1), rr = r0 + (n >> 1);
            cc = cc < 0 ? 0 : cc >= w ? w - 1 : cc;
            rr = rr < 0 ? 0 : rr >= h ? h - 1 : rr;
            texel[n] = (f64)cell[((i64)rr * w + cc) * 4 + ch] / 255.0;
        }
        channel[ch] = (texel[0] * (1.0 - fu) + texel[1] * fu) * (1.0 - fv) + (texel[2] * (1.0 - fu) + texel[3] * fu) * fv;
    }
    f64 lo = channel[0] < channel[1] ? channel[0] : channel[1], hi = channel[0] < channel[1] ? channel[1] : channel[0];
    f64 median = channel[2] < lo ? lo : channel[2] > hi ? hi : channel[2];
    return (median - 0.5) * range;
}

typedef struct msdf_test_stat { f64 max, sum; i64 count, over; } msdf_test_stat;
static void msdf_test_add(msdf_test_stat* s, f64 error) {
    error = error < 0.0 ? -error : error;
    s->max = error > s->max ? error : s->max;
    s->sum += error;
    s->count++;
    s->over += error >= 1.0 / 16.0;
}

static void test_msdf_distance_error(bmf_test* t) {
    if (!ttf_test_load(t)) return;
    bmf_ttf_font font;
    const char* detail = "";
    if (bmf_ttf_open(ttf_test_fonts[0], ttf_test_font_sizes[0], &font, &detail) != BMF_OK) {
        bmf_check(t, 0, __FILE__, __LINE__, detail);
        return;
    }
    bmf_arena* arena = decode_test_arena();
    const f64 scale = 48.0 / 1000.0, range = 6.0, margin = 4.0;
    static u8 cell[256 * 256 * 4];
    static f64 corner_x[512], corner_y[512];
    msdf_test_stat stored = { 0 }, regular = { 0 }, probes[3] = { { 0 }, { 0 }, { 0 } };
    i64 corrected = 0, corners = 0, generate_ns = 0;
    i32 glyphs = 0, worst_stored = -1, worst_regular = -1;
    for (i32 g = 0; g < font.glyph_count; g++) {
        bmf_arena_pop_to(arena, 0);
        bmf_ttf_outline o;
        if (bmf_ttf_glyph_outline(&font, g, arena, &o, &detail) != BMF_OK || o.edge_count == 0) continue;
        glyphs++;
        i32 xl = (i32)__builtin_floor(o.x_min * scale - margin), yl = (i32)__builtin_floor(o.y_min * scale - margin);
        i32 w = (i32)__builtin_ceil(o.x_max * scale + margin) - xl, h = (i32)__builtin_ceil(o.y_max * scale + margin) - yl;
        BMF_ASSERT(w * h * 4 <= (i32)sizeof cell);
        bmf_msdf_desc desc = { o.edges, o.edge_count, scale, -(f64)xl, -(f64)yl, range, w, h };
        bmf_msdf_stats stats;
        i64 start = bmf_platform_time_ns();
        bmf_check(t, bmf_msdf_generate(&desc, arena, cell, (i64)w * 4, &stats) == BMF_OK, __FILE__, __LINE__, "generate");
        generate_ns += bmf_platform_time_ns() - start;
        corrected += stats.corrected;

        // Corners: edge starts where the direction turns by more than 5 degrees.
        i32 corner_count = 0;
        for (i32 i = 0; i < o.edge_count; i++) {
            i32 first = i;
            while (first > 0 && o.edges[first - 1].contour == o.edges[i].contour) first--;
            i32 last = i;
            while (last + 1 < o.edge_count && o.edges[last + 1].contour == o.edges[i].contour) last++;
            f64 ax, ay, adx, ady, bx, by, bdx, bdy;
            msdf_test_point(&o.edges[i == first ? last : i - 1], 1.0, scale, &ax, &ay, &adx, &ady);
            msdf_test_point(&o.edges[i], 0.0, scale, &bx, &by, &bdx, &bdy);
            f64 la = __builtin_sqrt(adx * adx + ady * ady), lb = __builtin_sqrt(bdx * bdx + bdy * bdy);
            f64 cross = (adx * bdy - ady * bdx) / (la * lb), dot = (adx * bdx + ady * bdy) / (la * lb);
            if ((dot <= 0.0 || cross > 0.0872 || cross < -0.0872) && corner_count < 512) {
                corner_x[corner_count] = bx;
                corner_y[corner_count] = by;
                corner_count++;
            }
        }
        corners += corner_count;

        // ---- 1: stored distances at texel centers
        for (i32 r = 0; r < h; r++)
            for (i32 c = 0; c < w; c++) {
                f64 px = (f64)xl + (f64)c + 0.5, py = (f64)yl + (f64)(h - r) - 0.5;
                f64 best = 1e300, nx = 0.0, ny = 0.0;
                for (i32 i = 0; i < o.edge_count; i++) {
                    if (msdf_test_box_far(&o.edges[i], scale, px, py, best)) continue;
                    f64 qx, qy, d = msdf_test_edge_distance(&o.edges[i], scale, px, py, &qx, &qy);
                    if (d < best) { best = d; nx = qx; ny = qy; }
                }
                if (best >= 2.5) continue;
                b32 near_corner = 0;
                for (i32 k = 0; k < corner_count && !near_corner; k++)
                    near_corner = (nx - corner_x[k]) * (nx - corner_x[k]) + (ny - corner_y[k]) * (ny - corner_y[k]) < 2.25;
                if (near_corner) continue;
                // Inside: nonzero winding of a ray to +x against each edge flattened to 32 segments.
                i32 winding = 0;
                for (i32 i = 0; i < o.edge_count; i++)
                    for (i32 k = 0; k < 32 && !msdf_test_box_far(&o.edges[i], scale, o.edges[i].x[0] * scale, py, 0.0); k++) {   // skip edges above or below
                        f64 x0, y0, x1, y1, d0, d1;
                        msdf_test_point(&o.edges[i], (f64)k / 32.0, scale, &x0, &y0, &d0, &d1);
                        msdf_test_point(&o.edges[i], (f64)(k + 1) / 32.0, scale, &x1, &y1, &d0, &d1);
                        if ((y0 <= py) == (y1 <= py)) continue;
                        f64 x = x0 + (py - y0) * (x1 - x0) / (y1 - y0);
                        if (x > px) winding += y1 > y0 ? 1 : -1;
                    }
                f64 exact = winding != 0 ? best : -best;
                const u8* texel = cell + ((i64)r * w + c) * 4;
                f64 lo = texel[0] < texel[1] ? texel[0] : texel[1], hi = texel[0] < texel[1] ? texel[1] : texel[0];
                f64 median = (f64)texel[2] < lo ? lo : (f64)texel[2] > hi ? hi : (f64)texel[2];
                f64 error = (median / 255.0 - 0.5) * range - exact;
                if ((error < 0.0 ? -error : error) > stored.max) worst_stored = g;
                msdf_test_add(&stored, error);
            }

        // ---- 2 and 3: the reconstructed outline
        for (i32 i = 0; i < o.edge_count; i++) {
            const bmf_ttf_edge* e = &o.edges[i];
            f64 smallest_radius = 1e300;
            if (e->kind == BMF_TTF_EDGE_QUAD)
                for (i32 k = 0; k <= 16; k++) {
                    f64 x, y, dx, dy;
                    msdf_test_point(e, (f64)k / 16.0, scale, &x, &y, &dx, &dy);
                    f64 ddx = 2.0 * (e->x[0] - 2.0 * e->x[1] + e->x[2]) * scale, ddy = 2.0 * (e->y[0] - 2.0 * e->y[1] + e->y[2]) * scale;
                    f64 speed = __builtin_sqrt(dx * dx + dy * dy), cross = dx * ddy - dy * ddx;
                    f64 radius = cross != 0.0 ? speed * speed * speed / (cross < 0.0 ? -cross : cross) : 1e300;
                    smallest_radius = radius < smallest_radius ? radius : smallest_radius;
                }
            for (i32 k = 0; k < 16; k++) {
                f64 qx, qy, tx, ty;
                msdf_test_point(e, ((f64)k + 0.5) / 16.0, scale, &qx, &qy, &tx, &ty);
                f64 tl = __builtin_sqrt(tx * tx + ty * ty);
                f64 nx = ty / tl, ny = -tx / tl;   // right of the direction of travel: inside
                b32 near_corner = 0;
                for (i32 c = 0; c < corner_count && !near_corner; c++)
                    near_corner = (qx - corner_x[c]) * (qx - corner_x[c]) + (qy - corner_y[c]) * (qy - corner_y[c]) < 2.25;
                if (near_corner) continue;
                for (i32 side = -1; side <= 1; side++) {
                    f64 s = 0.5 * (f64)side;
                    f64 px = qx + nx * s, py = qy + ny * s;
                    f64 others = 1e300;   // the nearest other edge, up to 2 px away
                    for (i32 j = 0; j < o.edge_count; j++) {
                        if (j == i || msdf_test_box_far(&o.edges[j], scale, px, py, 2.0)) continue;
                        f64 ox, oy, d = msdf_test_edge_distance(&o.edges[j], scale, px, py, &ox, &oy);
                        others = d < others ? d : others;
                    }
                    f64 offset = s < 0.0 ? -s : s;
                    if (others < offset + 0.05) continue;   // another edge decides the distance there
                    f64 reconstructed = msdf_test_sample(cell, w, h, px - (f64)xl - 0.5, (f64)h - (py - (f64)yl) - 0.5, range);
                    msdf_test_add(&probes[side + 1], reconstructed - s);
                    if (side == 0 && smallest_radius >= 3.0 && others >= 2.0) {
                        f64 error = reconstructed < 0.0 ? -reconstructed : reconstructed;
                        if (error > regular.max) worst_regular = g;
                        msdf_test_add(&regular, reconstructed);
                    }
                }
            }
        }
    }
    bmf_check(t, stored.count > 10000 && regular.count > 1000, __FILE__, __LINE__, "enough texels and probes");
    char message[200];
    bmf_fmt_buf(message, (i32)sizeof message, "stored distances: largest error %f px (glyph %i), limit 1/16", (f32)stored.max, worst_stored);
    bmf_check(t, stored.max < 1.0 / 16.0, __FILE__, __LINE__, message);
    bmf_fmt_buf(message, (i32)sizeof message, "outline on regular edges: largest error %f px (glyph %i), limit 1/16", (f32)regular.max, worst_regular);
    bmf_check(t, regular.max < 1.0 / 16.0, __FILE__, __LINE__, message);
    // The fixture's contours follow TrueType's orientation and do not overlap, so the median's sign
    // agrees with the fill rule everywhere: a texel the error correction had to replace means a
    // sign or coloring bug (the correction would hide it as a plainer, rounder field).
    bmf_check_eq_i64(t, corrected, 0, __FILE__, __LINE__, "no texel needed the error correction");
    char note[700];
    bmf_fmt_buf(note, (i32)sizeof note,
                "%i glyphs, 48 px/em, range 6 px, %li corners, %li texels corrected, generate %li ms (-O0). Stored: %li texels, max %f, mean %f px. "
                "Outline, regular edges: %li probes, max %f, mean %f px. Every probe (inside -0.5 / 0 / +0.5 px): max %f / %f / %f, mean %f / %f / %f px, "
                "%li / %li / %li of %li / %li / %li at or over 1/16",
                glyphs, corners, corrected, generate_ns / 1000000, stored.count, (f32)stored.max, (f32)(stored.sum / (f64)stored.count),
                regular.count, (f32)regular.max, (f32)(regular.sum / (f64)regular.count),
                (f32)probes[0].max, (f32)probes[1].max, (f32)probes[2].max, (f32)(probes[0].sum / (f64)probes[0].count),
                (f32)(probes[1].sum / (f64)probes[1].count), (f32)(probes[2].sum / (f64)probes[2].count),
                probes[0].over, probes[1].over, probes[2].over, probes[0].count, probes[1].count, probes[2].count);
    bmf_test_note(t, note);
}
