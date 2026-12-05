// ttf.h: the baker's TrueType reader (task 2-20), written from the OpenType specification
// (tables head, maxp, hhea, hmtx, cmap, loca, glyf, kern). Tools only (the baker, the test
// runner): the runtime never parses fonts; the baker turns glyph outlines into MSDF atlas pages
// (msdf.h) and metrics in the pak.
//
// Accepted: TrueType outlines ('glyf', sfnt version 0x00010000 or 'true'): simple glyphs with
// quadratic contours (implied on-curve midpoints between two off-curve points, contours that
// start off-curve or have no on-curve point at all, repeated flags, short and long coordinates)
// and composite glyphs (byte or word offsets, a scale, x and y scales or a 2x2 matrix, nested up
// to BMF_TTF_MAX_COMPONENT_DEPTH); loca in both formats; cmap subtables of format 12 (Unicode
// full, preferred) and 4 (BMP) from platform 3 (encodings 1 and 10) or platform 0; hmtx with a
// shorter advance list (later glyphs repeat the last advance); the classic 'kern' table version 0,
// the first horizontal format-0 subtable (pairs must be sorted). Hinting instructions and every
// other table are ignored.
//
// Hostile input is an error, never a crash: every read is bounds-checked against the table and
// the file; table directory entries must lie inside the file; loca offsets are checked when a
// glyph is read. Errors come with a static one-line `detail` naming the table and the rule.
#ifndef BMF_TOOLS_TTF_H
#define BMF_TOOLS_TTF_H

#include "../../src/bmf.h"

enum {
    BMF_TTF_MAX_EDGES = 8192,           // per glyph outline, composites included
    BMF_TTF_MAX_COMPONENT_DEPTH = 8,    // nesting of composite glyphs
    BMF_TTF_MAX_COMPONENTS = 1024,      // components visited for one outline (bounds the work of a hostile font)
};

typedef struct bmf_ttf_font {
    const u8* data;           // the whole file (the caller keeps it alive)
    i64 size;
    i32 glyph_count;          // maxp numGlyphs, 1..65535
    i32 units_per_em;         // head, 16..16384
    i32 ascender, descender, line_gap;   // hhea, font units (descender usually negative)
    i32 hmetric_count;        // hhea numberOfHMetrics, 1..glyph_count
    b32 loca_long;            // head indexToLocFormat 1 (u32 offsets) or 0 (u16 offsets / 2)
    i64 loca_offset, hmtx_offset, glyf_offset, glyf_size;
    i32 cmap_format;          // 4 or 12: the chosen subtable
    i64 cmap_offset, cmap_size;
    i64 kern_offset;          // the first pair of the kern subtable (6 bytes each), 0 without
    i32 kern_count;
} bmf_ttf_font;

// Edge of a glyph outline, in font units (y up). Contours are closed; their edges are
// consecutive in the outline and carry the contour's index. TrueType draws ink on the right of
// the direction of travel (outer contours clockwise), with the nonzero fill rule.
typedef enum bmf_ttf_edge_kind {
    BMF_TTF_EDGE_LINE = 1,    // x[0], y[0] -> x[1], y[1]
    BMF_TTF_EDGE_QUAD = 2,    // x[0], y[0] -> x[2], y[2] with control point x[1], y[1]
} bmf_ttf_edge_kind;

typedef struct bmf_ttf_edge {
    i32 kind;                 // bmf_ttf_edge_kind
    i32 contour;              // 0.. in outline order
    f64 x[3], y[3];
} bmf_ttf_edge;

typedef struct bmf_ttf_outline {
    bmf_ttf_edge* edges;      // on the caller's arena
    i32 edge_count;
    i32 contour_count;
    f64 x_min, y_min, x_max, y_max;   // bounds of every edge point (control points included); 0 when empty
} bmf_ttf_outline;

// Reads the table directory and checks the tables the reader uses (head, maxp, hhea, hmtx,
// cmap, loca and glyf required; kern optional) and picks the cmap subtable. Keeps pointers into
// data[0..size), copies nothing. Errors (with *detail, a static string): BMF_ERR_INVALID (not a
// font, a table outside the file or too short, a value out of range, unsorted kern pairs or
// cmap groups), BMF_ERR_UNSUPPORTED (CFF outlines ('OTTO'), a font collection, no Unicode cmap
// subtable of format 4 or 12). On an error *out is zeroed. O(tables + cmap groups + kern pairs).
bmf_err bmf_ttf_open(const u8* data, i64 size, bmf_ttf_font* out, const char** detail);

// The glyph of `codepoint` through the chosen cmap subtable; 0 (.notdef) when it has none or the
// table names a glyph past glyph_count. O(log groups) for format 12, O(segments) for format 4.
i32 bmf_ttf_glyph_index(const bmf_ttf_font* font, u32 codepoint);

// The advance width of `glyph` (0..glyph_count-1) in font units (hmtx; glyphs past
// hmetric_count take the last listed advance). O(1).
i32 bmf_ttf_advance(const bmf_ttf_font* font, i32 glyph);

// The kern table's value for the pair (left, right) in font units, 0 without one. O(log pairs).
i32 bmf_ttf_kerning(const bmf_ttf_font* font, i32 left, i32 right);

// The outline of `glyph` (composites resolved) as edges pushed on `arena`. The glyph is read
// twice: a first pass counts the edges and finds every error, the second writes exactly that many
// edges; temporaries (flags and coordinates of a simple glyph) are popped in both, so the arena
// keeps exactly the edges. A glyph without contours (a space) has no edges. Zero-length edges are dropped; a
// contour of one point has none. On an error the arena is back where it was, *out is zeroed and
// *detail says why. Errors: BMF_ERR_INVALID (loca or glyph data out of range, a broken header,
// flags or coordinates running past the glyph, a component glyph past glyph_count, nesting
// deeper than BMF_TTF_MAX_COMPONENT_DEPTH, more than BMF_TTF_MAX_COMPONENTS), BMF_ERR_UNSUPPORTED (point-matched components, more
// than BMF_TTF_MAX_EDGES edges), BMF_ERR_RANGE (the arena cannot hold them: checked before
// pushing). O(points of the glyph and its components).
bmf_err bmf_ttf_glyph_outline(const bmf_ttf_font* font, i32 glyph, bmf_arena* arena, bmf_ttf_outline* out, const char** detail);

#endif // BMF_TOOLS_TTF_H
