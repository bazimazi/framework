// skyline.h: the skyline rectangle packer (task 1B-31), used by the baker for atlas pages and by
// the runtime's procedural textures (1B-33). Engine side, not in bmf.h.
//
// The skyline is the top edge of the packed area as segments {x, y, width} covering the page
// width from left to right (y grows downwards, so a segment's y is the first free row there).
// A rectangle goes where its top is lowest, and among equal heights furthest left
// (bottom-left rule). Deterministic: the same insert sequence gives the same positions on every
// target. No allocation: a fixed segment array.
#ifndef BMF_ASSET_SKYLINE_H
#define BMF_ASSET_SKYLINE_H

#include "../bmf.h"

enum { BMF_SKYLINE_MAX_SEGMENTS = 1024 };

typedef struct bmf_skyline_segment { i32 x, y, width; } bmf_skyline_segment;

typedef struct bmf_skyline {
    i32 width, height;          // the page
    i32 used_height;            // lowest bottom edge of any placed rectangle
    i32 count;                  // segments in use
    bmf_skyline_segment segments[BMF_SKYLINE_MAX_SEGMENTS];
} bmf_skyline;

// Starts an empty width x height page (each 1..65536). O(1).
void bmf_skyline_init(bmf_skyline* s, i32 width, i32 height);

// Places a w x h rectangle (each >= 1). Returns 1 and its top-left corner in *x, *y, or 0 when
// it does not fit (the skyline is unchanged then; also when the segment array is full).
// O(segments^2) worst case.
b32 bmf_skyline_insert(bmf_skyline* s, i32 w, i32 h, i32* x, i32* y);

#endif // BMF_ASSET_SKYLINE_H
