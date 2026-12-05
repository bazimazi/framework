// msdf.c: the baker's MSDF generator (task 2-20). Contract and method in msdf.h.

#include "msdf.h"

enum { MSDF_RED = 1, MSDF_GREEN = 2, MSDF_BLUE = 4, MSDF_YELLOW = 3, MSDF_MAGENTA = 5, MSDF_CYAN = 6, MSDF_WHITE = 7 };

typedef struct msdf_edge {
    i32 kind;                     // BMF_TTF_EDGE_LINE or _QUAD
    i32 color;                    // channel bits
    i32 contour;
    i32 reserved;
    f64 x[3], y[3];               // bitmap pixels, y up
    f64 min_x, min_y, max_x, max_y;   // control-point box (contains the edge)
} msdf_edge;

// A candidate nearest edge: signed (pseudo-)distance, orthogonality for ties (|cos| of the angle
// between the edge's end direction and the way to the point; 0 inside the edge's span) and the
// nearest point's curve parameter (outside 0..1 beyond an end).
typedef struct msdf_distance {
    f64 distance;
    f64 dot;
    f64 param;
    i32 edge;
} msdf_distance;

static inline f64 msdf_abs(f64 x) { return x < 0.0 ? -x : x; }
static inline f64 msdf_sqrt(f64 x) { return __builtin_sqrt(x); }
static inline f64 msdf_sign(f64 x) { return x > 0.0 ? 1.0 : -1.0; }
static inline f64 msdf_cross(f64 ax, f64 ay, f64 bx, f64 by) { return ax * by - ay * bx; }

// Direction of the edge at its start (end = 0) or end (end = 1), not normalized. A quadratic whose
// control point sits on an end point falls back to its chord.
static void msdf_direction(const msdf_edge* e, i32 end, f64* dx, f64* dy) {
    if (e->kind == BMF_TTF_EDGE_LINE) {
        *dx = e->x[1] - e->x[0];
        *dy = e->y[1] - e->y[0];
        return;
    }
    *dx = end == 0 ? e->x[1] - e->x[0] : e->x[2] - e->x[1];
    *dy = end == 0 ? e->y[1] - e->y[0] : e->y[2] - e->y[1];
    if (*dx == 0.0 && *dy == 0.0) {
        *dx = e->x[2] - e->x[0];
        *dy = e->y[2] - e->y[0];
    }
}

static void msdf_end_point(const msdf_edge* e, i32 end, f64* x, f64* y) {
    i32 k = end == 0 ? 0 : e->kind == BMF_TTF_EDGE_LINE ? 1 : 2;
    *x = e->x[k];
    *y = e->y[k];
}

// The roots in (0, 1) of a t^3 + b t^2 + c t + d: [0, 1] is cut at the critical points into
// monotone intervals; each with a sign change holds one root, found by Newton steps kept inside
// the bracket (bisection when a step would leave it). Returns the count (at most 3).
static i32 msdf_cubic_roots(f64 a, f64 b, f64 c, f64 d, f64 roots[3]) {
    f64 cuts[4];
    i32 cut_count = 0;
    cuts[cut_count++] = 0.0;
    // f'(t) = 3a t^2 + 2b t + c
    f64 critical[2];
    i32 critical_count = 0;
    if (a == 0.0) {
        if (b != 0.0) critical[critical_count++] = -c / (2.0 * b);
    } else {
        f64 discriminant = 4.0 * b * b - 12.0 * a * c;
        if (discriminant >= 0.0) {
            f64 s = msdf_sqrt(discriminant);
            f64 t1 = (-2.0 * b - s) / (6.0 * a), t2 = (-2.0 * b + s) / (6.0 * a);
            critical[critical_count++] = t1 < t2 ? t1 : t2;
            critical[critical_count++] = t1 < t2 ? t2 : t1;
        }
    }
    for (i32 i = 0; i < critical_count; i++)
        if (critical[i] > cuts[cut_count - 1] && critical[i] < 1.0) cuts[cut_count++] = critical[i];
    cuts[cut_count++] = 1.0;
    i32 count = 0;
    for (i32 i = 0; i + 1 < cut_count; i++) {
        f64 low = cuts[i], high = cuts[i + 1];
        f64 f_low = ((a * low + b) * low + c) * low + d;
        f64 f_high = ((a * high + b) * high + c) * high + d;
        if (f_low == 0.0) {
            if (low > 0.0 && (count == 0 || roots[count - 1] != low)) roots[count++] = low;
            continue;
        }
        if ((f_low < 0.0) == (f_high < 0.0) || f_high == 0.0) continue;   // no sign change (a root at `high` is the next interval's)
        f64 t = (low + high) * 0.5;
        for (i32 iteration = 0; iteration < 60; iteration++) {
            f64 f = ((a * t + b) * t + c) * t + d;
            if (f == 0.0) break;
            if ((f < 0.0) == (f_low < 0.0)) low = t; else high = t;
            f64 slope = (3.0 * a * t + 2.0 * b) * t + c;
            f64 next = slope != 0.0 ? t - f / slope : (low + high) * 0.5;
            if (!(next > low && next < high)) next = (low + high) * 0.5;
            b32 done = msdf_abs(next - t) < 1e-13 || high - low < 1e-13;
            t = next;
            if (done) break;
        }
        if (t > 0.0 && t < 1.0) roots[count++] = t;
    }
    return count;
}

// Signed true distance from (px, py) to the edge (see msdf_distance).
static msdf_distance msdf_edge_distance(const msdf_edge* e, f64 px, f64 py) {
    msdf_distance r;
    r.edge = 0;
    if (e->kind == BMF_TTF_EDGE_LINE) {
        f64 ax = e->x[0], ay = e->y[0], abx = e->x[1] - ax, aby = e->y[1] - ay;
        f64 aqx = px - ax, aqy = py - ay;
        f64 length_sq = abx * abx + aby * aby;
        f64 param = (aqx * abx + aqy * aby) / length_sq;
        f64 eqx = (param > 0.5 ? e->x[1] : ax) - px, eqy = (param > 0.5 ? e->y[1] : ay) - py;
        f64 end_distance = msdf_sqrt(eqx * eqx + eqy * eqy);
        r.param = param;
        if (param > 0.0 && param < 1.0) {
            f64 ortho = msdf_cross(aqx, aqy, abx, aby) / msdf_sqrt(length_sq);
            if (msdf_abs(ortho) < end_distance) {
                r.distance = ortho;
                r.dot = 0.0;
                return r;
            }
        }
        r.distance = msdf_sign(msdf_cross(aqx, aqy, abx, aby)) * end_distance;
        r.dot = end_distance > 0.0 ? msdf_abs((abx * eqx + aby * eqy) / (msdf_sqrt(length_sq) * end_distance)) : 0.0;
        return r;
    }
    // Quadratic B(t) = p0 + 2t (p1 - p0) + t^2 (p2 - 2 p1 + p0). The nearest interior point
    // solves (B(t) - p) . B'(t) = 0, a cubic in t.
    f64 qax = e->x[0] - px, qay = e->y[0] - py;                       // p0 - p
    f64 abx = e->x[1] - e->x[0], aby = e->y[1] - e->y[0];
    f64 brx = e->x[2] - e->x[1] - abx, bry = e->y[2] - e->y[1] - aby;
    f64 ca = brx * brx + bry * bry;
    f64 cb = 3.0 * (abx * brx + aby * bry);
    f64 cc = 2.0 * (abx * abx + aby * aby) + (qax * brx + qay * bry);
    f64 cd = qax * abx + qay * aby;
    f64 d0x, d0y, d1x, d1y;
    msdf_direction(e, 0, &d0x, &d0y);
    msdf_direction(e, 1, &d1x, &d1y);
    // Start point: sign as for lines, cross(p - point, direction) = cross(direction, point - p).
    f64 best = msdf_sign(msdf_cross(d0x, d0y, qax, qay)) * msdf_sqrt(qax * qax + qay * qay);
    f64 param = -(qax * d0x + qay * d0y) / (d0x * d0x + d0y * d0y);
    f64 qbx = e->x[2] - px, qby = e->y[2] - py;
    f64 end_distance = msdf_sqrt(qbx * qbx + qby * qby);
    if (end_distance < msdf_abs(best)) {
        best = msdf_sign(msdf_cross(d1x, d1y, qbx, qby)) * end_distance;
        param = 1.0 - (qbx * d1x + qby * d1y) / (d1x * d1x + d1y * d1y);
    }
    f64 roots[3];
    i32 root_count = msdf_cubic_roots(ca, cb, cc, cd, roots);
    for (i32 i = 0; i < root_count; i++) {
        f64 t = roots[i];
        f64 qex = qax + 2.0 * t * abx + t * t * brx, qey = qay + 2.0 * t * aby + t * t * bry;   // B(t) - p
        f64 distance = msdf_sqrt(qex * qex + qey * qey);
        if (distance <= msdf_abs(best)) {
            best = msdf_sign(msdf_cross(abx + t * brx, aby + t * bry, qex, qey)) * distance;
            param = t;
        }
    }
    r.distance = best;
    r.param = param;
    if (param >= 0.0 && param <= 1.0) {
        r.dot = 0.0;
    } else {
        f64 dx = param < 0.5 ? d0x : d1x, dy = param < 0.5 ? d0y : d1y;
        f64 vx = param < 0.5 ? qax : qbx, vy = param < 0.5 ? qay : qby;
        f64 lengths = msdf_sqrt(dx * dx + dy * dy) * msdf_sqrt(vx * vx + vy * vy);
        r.dot = lengths > 0.0 ? msdf_abs((dx * vx + dy * vy) / lengths) : 0.0;
    }
    return r;
}

// a nearer than b: smaller |distance|, ties to the more orthogonal edge.
static inline b32 msdf_nearer(const msdf_distance* a, const msdf_distance* b) {
    f64 da = msdf_abs(a->distance), db = msdf_abs(b->distance);
    return da < db || (da == db && a->dot < b->dot);
}

// Beyond an end of its nearest edge, a point gets the distance to the line through that end
// along the edge's tangent (when that is not farther), so the channels of two edges meeting at a
// corner extend straight past it.
static f64 msdf_pseudo_distance(const msdf_edge* e, const msdf_distance* d, f64 px, f64 py) {
    if (d->param >= 0.0 && d->param <= 1.0) return d->distance;
    i32 end = d->param < 0.0 ? 0 : 1;
    f64 dx, dy, ex, ey;
    msdf_direction(e, end, &dx, &dy);
    msdf_end_point(e, end, &ex, &ey);
    f64 length = msdf_sqrt(dx * dx + dy * dy);
    dx /= length;
    dy /= length;
    f64 qx = px - ex, qy = py - ey;
    f64 along = qx * dx + qy * dy;
    if ((end == 0 && along < 0.0) || (end == 1 && along > 0.0)) {
        f64 pseudo = msdf_cross(qx, qy, dx, dy);
        if (msdf_abs(pseudo) <= msdf_abs(d->distance)) return pseudo;
    }
    return d->distance;
}

// Splits an edge into thirds (for a teardrop contour of fewer than three edges).
static void msdf_split_thirds(const msdf_edge* e, msdf_edge out[3]) {
    for (i32 k = 0; k < 3; k++) {
        out[k] = *e;
        f64 t0 = (f64)k / 3.0, t1 = (f64)(k + 1) / 3.0;
        if (e->kind == BMF_TTF_EDGE_LINE) {
            for (i32 i = 0; i < 2; i++) {
                f64 t = i == 0 ? t0 : t1;
                out[k].x[i] = e->x[0] + (e->x[1] - e->x[0]) * t;
                out[k].y[i] = e->y[0] + (e->y[1] - e->y[0]) * t;
            }
            continue;
        }
        // Sub-curve on [t0, t1]: ends B(t0), B(t1); control = B(t0) + (t1 - t0) / 2 B'(t0).
        f64 b0x, b0y, b1x, b1y;
        f64 u0 = 1.0 - t0, u1 = 1.0 - t1;
        b0x = u0 * u0 * e->x[0] + 2.0 * u0 * t0 * e->x[1] + t0 * t0 * e->x[2];
        b0y = u0 * u0 * e->y[0] + 2.0 * u0 * t0 * e->y[1] + t0 * t0 * e->y[2];
        b1x = u1 * u1 * e->x[0] + 2.0 * u1 * t1 * e->x[1] + t1 * t1 * e->x[2];
        b1y = u1 * u1 * e->y[0] + 2.0 * u1 * t1 * e->y[1] + t1 * t1 * e->y[2];
        f64 tangent_x = 2.0 * (u0 * (e->x[1] - e->x[0]) + t0 * (e->x[2] - e->x[1]));
        f64 tangent_y = 2.0 * (u0 * (e->y[1] - e->y[0]) + t0 * (e->y[2] - e->y[1]));
        out[k].x[0] = b0x; out[k].y[0] = b0y;
        out[k].x[1] = b0x + (t1 - t0) * 0.5 * tangent_x;
        out[k].y[1] = b0y + (t1 - t0) * 0.5 * tangent_y;
        out[k].x[2] = b1x; out[k].y[2] = b1y;
    }
}

static void msdf_edge_box(msdf_edge* e) {
    i32 n = e->kind == BMF_TTF_EDGE_LINE ? 2 : 3;
    e->min_x = e->max_x = e->x[0];
    e->min_y = e->max_y = e->y[0];
    for (i32 i = 1; i < n; i++) {
        e->min_x = e->x[i] < e->min_x ? e->x[i] : e->min_x;
        e->max_x = e->x[i] > e->max_x ? e->x[i] : e->max_x;
        e->min_y = e->y[i] < e->min_y ? e->y[i] : e->min_y;
        e->max_y = e->y[i] > e->max_y ? e->y[i] : e->max_y;
    }
}

// The next color of the cyan -> magenta -> yellow cycle, skipping `banned` (0: none).
static i32 msdf_next_color(i32 color, i32 banned) {
    for (i32 step = 0; step < 3; step++) {
        color = color == MSDF_CYAN ? MSDF_MAGENTA : color == MSDF_MAGENTA ? MSDF_YELLOW : MSDF_CYAN;
        if (color != banned) return color;
    }
    return color;
}

// Crossing of a row's scanline with a monotone piece of an edge (the nonzero rule's inside test).
typedef struct msdf_crossing { f64 x; i32 direction; i32 reserved; } msdf_crossing;

// Adds the crossing of y = scan_y with the monotone piece t in [t0, t1] of quadratic or line e
// (half-open in y: the lower end counts, the upper does not, so a vertex is counted once).
static void msdf_add_crossing(const msdf_edge* e, f64 t0, f64 t1, f64 scan_y, msdf_crossing* out, i32* count) {
    b32 line = e->kind == BMF_TTF_EDGE_LINE;
    f64 ay = line ? e->y[0] : e->y[0] - 2.0 * e->y[1] + e->y[2];   // quadratic: Y(t) = ay t^2 + by t + y0
    f64 by = line ? 0.0 : 2.0 * (e->y[1] - e->y[0]);
    f64 y0 = line ? e->y[0] + (e->y[1] - e->y[0]) * t0 : (ay * t0 + by) * t0 + e->y[0];
    f64 y1 = line ? e->y[0] + (e->y[1] - e->y[0]) * t1 : (ay * t1 + by) * t1 + e->y[0];
    b32 up = y1 > y0;
    if (!(up ? (y0 <= scan_y && scan_y < y1) : (y1 <= scan_y && scan_y < y0))) return;
    f64 t;
    if (line) {
        t = (scan_y - e->y[0]) / (e->y[1] - e->y[0]);
    } else {   // monotone on [t0, t1]: bracketed Newton on Y(t) - scan_y
        f64 low = t0, high = t1, f_low = y0 - scan_y;
        t = (t0 + t1) * 0.5;
        for (i32 iteration = 0; iteration < 60; iteration++) {
            f64 f = (ay * t + by) * t + e->y[0] - scan_y;
            if (f == 0.0) break;
            if ((f < 0.0) == (f_low < 0.0)) low = t; else high = t;
            f64 slope = 2.0 * ay * t + by;
            f64 next = slope != 0.0 ? t - f / slope : (low + high) * 0.5;
            if (!(next > low && next < high)) next = (low + high) * 0.5;
            b32 done = msdf_abs(next - t) < 1e-13 || high - low < 1e-13;
            t = next;
            if (done) break;
        }
    }
    f64 x = line ? e->x[0] + (e->x[1] - e->x[0]) * t
                 : (1.0 - t) * (1.0 - t) * e->x[0] + 2.0 * t * (1.0 - t) * e->x[1] + t * t * e->x[2];
    out[*count].x = x;
    out[*count].direction = up ? 1 : -1;
    (*count)++;
}

bmf_err bmf_msdf_generate(const bmf_msdf_desc* desc, bmf_arena* arena, u8* out, i64 stride, bmf_msdf_stats* stats) {
    BMF_ASSERT(desc && arena && out && stats && desc->scale > 0.0 && desc->range > 0.0);
    BMF_ASSERT(desc->width >= 1 && desc->height >= 1 && desc->width <= 4096 && desc->height <= 4096 && stride >= (i64)desc->width * 4);
    BMF_ASSERT(desc->edge_count >= 0 && (desc->edges || desc->edge_count == 0));
    bmf_memset(stats, 0, sizeof *stats);
    i32 capacity = desc->edge_count * 3 + 1;   // teardrop splits make at most 3 of each edge
    i64 need = (i64)capacity * ((i64)sizeof(msdf_edge) + 2 * (i64)sizeof(msdf_crossing) + 4) + 256;
    if (arena->reserved - arena->used < need) return BMF_ERR_RANGE;
    i64 mark = bmf_arena_mark(arena);
    msdf_edge* edges = (msdf_edge*)bmf_arena_push(arena, (i64)capacity * (i64)sizeof(msdf_edge));
    msdf_crossing* crossings = (msdf_crossing*)bmf_arena_push(arena, (i64)capacity * 2 * (i64)sizeof(msdf_crossing));
    i32* corners = (i32*)bmf_arena_push(arena, (i64)capacity * 4);   // one contour's corner edges

    // ---- 1 + 2: pixels, then colors per contour
    static const f64 corner_cross = 0.14112000805986721;   // sin(3), msdf.h
    i32 edge_count = 0;
    for (i32 first = 0; first < desc->edge_count;) {
        i32 last = first;
        while (last + 1 < desc->edge_count && desc->edges[last + 1].contour == desc->edges[first].contour) last++;
        i32 contour_start = edge_count;
        for (i32 i = first; i <= last; i++) {
            msdf_edge* e = &edges[edge_count++];
            bmf_memset(e, 0, sizeof *e);
            e->kind = desc->edges[i].kind;
            e->contour = desc->edges[i].contour;
            for (i32 k = 0; k < 3; k++) {
                e->x[k] = desc->origin_x + desc->scale * desc->edges[i].x[k];
                e->y[k] = desc->origin_y + desc->scale * desc->edges[i].y[k];
            }
        }
        i32 n = edge_count - contour_start;
        msdf_edge* contour = &edges[contour_start];
        // Corners: where the previous edge's end direction and this edge's start direction differ.
        i32 corner_count = 0;
        for (i32 i = 0; i < n; i++) {
            f64 ax, ay, bx, by;
            msdf_direction(&contour[(i + n - 1) % n], 1, &ax, &ay);
            msdf_direction(&contour[i], 0, &bx, &by);
            f64 la = msdf_sqrt(ax * ax + ay * ay), lb = msdf_sqrt(bx * bx + by * by);
            ax /= la; ay /= la; bx /= lb; by /= lb;
            if (ax * bx + ay * by <= 0.0 || msdf_abs(msdf_cross(ax, ay, bx, by)) > corner_cross) {
                corners[corner_count++] = i;
            }
        }
        stats->corners += corner_count;
        if (corner_count == 0) {
            for (i32 i = 0; i < n; i++) contour[i].color = MSDF_WHITE;
        } else if (corner_count == 1) {
            if (n < 3) {   // split every edge into thirds, keeping the corner at the contour's first edge
                msdf_edge original[2];
                for (i32 i = 0; i < n; i++) original[i] = contour[(corners[0] + i) % n];
                for (i32 i = 0; i < n; i++) msdf_split_thirds(&original[i], &contour[i * 3]);
                edge_count = contour_start + n * 3;
                n *= 3;
                corners[0] = 0;
            }
            static const i32 thirds[3] = { MSDF_MAGENTA, MSDF_WHITE, MSDF_YELLOW };
            for (i32 i = 0; i < n; i++) contour[(corners[0] + i) % n].color = thirds[i * 3 / n];
        } else {
            i32 color = MSDF_CYAN, initial = MSDF_CYAN, spline = 0;
            for (i32 i = 0; i < n; i++) {
                i32 index = (corners[0] + i) % n;
                if (spline + 1 < corner_count && corners[spline + 1] == index) {
                    spline++;
                    color = msdf_next_color(color, spline == corner_count - 1 ? initial : 0);
                }
                contour[index].color = color;
            }
        }
        first = last + 1;
    }
    for (i32 i = 0; i < edge_count; i++) msdf_edge_box(&edges[i]);
    stats->edges = edge_count;

    // ---- 3 + 4 + 5: per row, the scanline crossings; per texel, the channels
    for (i32 row = 0; row < desc->height; row++) {
        f64 py = (f64)(desc->height - row) - 0.5;
        i32 crossing_count = 0;
        for (i32 i = 0; i < edge_count; i++) {
            const msdf_edge* e = &edges[i];
            if (py < e->min_y || py > e->max_y) continue;
            if (e->kind == BMF_TTF_EDGE_LINE) { msdf_add_crossing(e, 0.0, 1.0, py, crossings, &crossing_count); continue; }
            f64 denominator = e->y[0] - 2.0 * e->y[1] + e->y[2];
            f64 extremum = denominator != 0.0 ? (e->y[0] - e->y[1]) / denominator : -1.0;
            if (extremum > 0.0 && extremum < 1.0) {
                msdf_add_crossing(e, 0.0, extremum, py, crossings, &crossing_count);
                msdf_add_crossing(e, extremum, 1.0, py, crossings, &crossing_count);
            } else {
                msdf_add_crossing(e, 0.0, 1.0, py, crossings, &crossing_count);
            }
        }
        u8* line = out + (i64)row * stride;
        for (i32 column = 0; column < desc->width; column++) {
            f64 px = (f64)column + 0.5;
            msdf_distance best[4];   // red, green, blue, any edge
            for (i32 c = 0; c < 4; c++) { best[c].distance = 1e300; best[c].dot = 1.0; best[c].param = 0.0; best[c].edge = -1; }
            for (i32 i = 0; i < edge_count; i++) {
                const msdf_edge* e = &edges[i];
                // The edge lies inside its control box: skip it when the box is farther than every
                // channel's current best that the edge could improve.
                f64 dx = e->min_x - px > 0.0 ? e->min_x - px : px - e->max_x > 0.0 ? px - e->max_x : 0.0;
                f64 dy = e->min_y - py > 0.0 ? e->min_y - py : py - e->max_y > 0.0 ? py - e->max_y : 0.0;
                f64 box_distance = msdf_sqrt(dx * dx + dy * dy);
                f64 worst = 0.0;
                for (i32 c = 0; c < 3; c++)
                    if ((e->color >> c) & 1) worst = msdf_abs(best[c].distance) > worst ? msdf_abs(best[c].distance) : worst;
                if (box_distance > worst && box_distance > msdf_abs(best[3].distance)) continue;
                msdf_distance d = msdf_edge_distance(e, px, py);
                d.edge = i;
                for (i32 c = 0; c < 3; c++)
                    if (((e->color >> c) & 1) && msdf_nearer(&d, &best[c])) best[c] = d;
                if (msdf_nearer(&d, &best[3])) best[3] = d;
            }
            f64 channel[3];
            for (i32 c = 0; c < 3; c++) {
                const msdf_distance* d = best[c].edge >= 0 ? &best[c] : &best[3];
                channel[c] = d->edge >= 0 ? msdf_pseudo_distance(&edges[d->edge], d, px, py) : -1e300;
            }
            i32 winding = 0;
            for (i32 k = 0; k < crossing_count; k++) if (crossings[k].x > px) winding += crossings[k].direction;
            b32 inside = winding != 0;
            f64 low = channel[0] < channel[1] ? channel[0] : channel[1], high = channel[0] < channel[1] ? channel[1] : channel[0];
            f64 median = channel[2] < low ? low : channel[2] > high ? high : channel[2];
            if ((median > 0.0) != inside) {
                f64 truth = best[3].edge >= 0 ? msdf_abs(best[3].distance) : 1e300;
                channel[0] = channel[1] = channel[2] = inside ? truth : -truth;
                stats->corrected++;
            }
            u8* texel = line + (i64)column * 4;
            for (i32 c = 0; c < 3; c++) {
                f64 v = 0.5 + channel[c] / desc->range;
                v = v < 0.0 ? 0.0 : v > 1.0 ? 1.0 : v;
                texel[c] = (u8)(i32)(v * 255.0 + 0.5);
            }
            texel[3] = 255;
        }
    }
    bmf_arena_pop_to(arena, mark);
    return BMF_OK;
}
