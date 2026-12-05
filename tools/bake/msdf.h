// msdf.h: the baker's multi-channel signed distance field generator (task 2-20), our own
// implementation of the method of V. Chlumsky's thesis "Shape Decomposition for Multi-channel
// Distance Fields" (2015): edges are colored so that the two edges at every corner share exactly
// one of the three channels; each channel stores the signed pseudo-distance to the nearest edge
// of its color; the renderer takes the median of the three, which keeps corners sharp where a
// single distance field would round them. Tools only.
//
// Steps per glyph:
// 1. Edges (bmf_ttf_edge, font units) are mapped to bitmap pixels: x' = origin_x + scale x,
//    y' = origin_y + scale y (y up from the bitmap's bottom edge; row 0 of the output is the top).
// 2. Edge coloring per contour. A corner is where the direction changes by more than about 8
//    degrees (dot <= 0 or |cross| > sin 3 rad of the unit directions). No corner: every edge is
//    white (all channels; the contour is a plain distance field). One corner ("teardrop"): the
//    edges from the corner on take magenta, white, yellow by thirds (a contour of fewer than three
//    edges is split into thirds first). More corners: each run between corners takes the next of
//    cyan, magenta, yellow; the last run avoids the first run's color.
// 3. Per texel center p, per channel: the edge of that channel's color with the smallest true
//    distance (ties: the edge seen more orthogonally), then its signed pseudo-distance (beyond an
//    end, the distance to the line through the end along its tangent). Sign: positive on the
//    right of the edge's direction (inside, for TrueType's clockwise outer contours). Quadratic
//    edges: the nearest point solves a cubic, here by safeguarded Newton steps in the monotone
//    intervals of [0, 1] (only + - * / sqrt; deterministic).
// 4. Error correction: the inside test of the nonzero fill rule (scanline crossings per row) is
//    compared with the sign of the median; a texel where they disagree gets the true signed
//    distance in all three channels (a plain distance field there: no artifact, corner slightly
//    rounded). This also renders fonts with reversed contours correctly, if less sharply.
// 5. Each channel = clamp(0.5 + distance / range, 0, 1) as an 8-bit value (round to nearest);
//    alpha 255. The renderer's coverage is saturate((median - 0.5) * screen_range + 0.5).
#ifndef BMF_TOOLS_MSDF_H
#define BMF_TOOLS_MSDF_H

#include "../../src/bmf.h"
#include "ttf.h"

typedef struct bmf_msdf_desc {
    const bmf_ttf_edge* edges;   // font units, contours consecutive (bmf_ttf_glyph_outline)
    i32 edge_count;
    f64 scale;                   // bitmap pixels per font unit, > 0
    f64 origin_x, origin_y;      // the font origin in bitmap pixels from the left and bottom edges
    f64 range;                   // pixels, > 0: distances -range/2 .. +range/2 map to 0..1
    i32 width, height;           // bitmap pixels, 1..4096
} bmf_msdf_desc;

typedef struct bmf_msdf_stats {
    i32 edges;                   // after splitting teardrop contours
    i32 corners;                 // corners found by the coloring
    i32 corrected;               // texels replaced by the true distance (step 4)
} bmf_msdf_stats;

// Writes the field as RGBA8 (rows top to bottom, `stride` bytes apart) to out. Temporaries (the
// colored edges, one row's crossings) go on `arena` and are popped. Errors: BMF_ERR_RANGE (the
// arena cannot hold the temporaries: checked before pushing). Pure: any thread that owns the
// arena. O(width * height * edges), with a bounding-box test skipping edges that cannot be nearer.
bmf_err bmf_msdf_generate(const bmf_msdf_desc* desc, bmf_arena* arena, u8* out, i64 stride, bmf_msdf_stats* stats);

#endif // BMF_TOOLS_MSDF_H
