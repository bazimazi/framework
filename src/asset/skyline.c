// skyline.c: the skyline rectangle packer (task 1B-31). Contract in skyline.h.

void bmf_skyline_init(bmf_skyline* s, i32 width, i32 height) {
    BMF_ASSERT(s && width >= 1 && width <= 65536 && height >= 1 && height <= 65536);
    s->width = width;
    s->height = height;
    s->used_height = 0;
    s->count = 1;
    s->segments[0].x = 0;
    s->segments[0].y = 0;
    s->segments[0].width = width;
}

// Top edge for a w x h rectangle whose left side is at segment i's x, or -1 when it does not fit.
static i32 skyline_fit(const bmf_skyline* s, i32 i, i32 w, i32 h) {
    i32 x = s->segments[i].x;
    if (x + w > s->width) return -1;
    i32 y = 0;
    for (i32 remaining = w, j = i; remaining > 0; j++) {   // the segments cover the page width: j stays < count
        if (s->segments[j].y > y) y = s->segments[j].y;
        if (y + h > s->height) return -1;
        remaining -= s->segments[j].width;
    }
    return y;
}

b32 bmf_skyline_insert(bmf_skyline* s, i32 w, i32 h, i32* x, i32* y) {
    BMF_ASSERT(s && w >= 1 && h >= 1 && x && y);
    i32 best = -1, best_y = 0;
    for (i32 i = 0; i < s->count; i++) {
        i32 top = skyline_fit(s, i, w, h);
        if (top >= 0 && (best < 0 || top < best_y)) { best = i; best_y = top; }   // ties keep the leftmost
    }
    if (best < 0 || s->count + 1 > BMF_SKYLINE_MAX_SEGMENTS) return 0;
    *x = s->segments[best].x;
    *y = best_y;
    // Insert the new segment, then cut away what it covers on the right.
    for (i32 k = s->count; k > best; k--) s->segments[k] = s->segments[k - 1];
    s->segments[best].x = *x;
    s->segments[best].y = best_y + h;
    s->segments[best].width = w;
    s->count++;
    for (i32 k = best + 1; k < s->count;) {
        bmf_skyline_segment* previous = &s->segments[k - 1];
        bmf_skyline_segment* segment = &s->segments[k];
        i32 overlap = previous->x + previous->width - segment->x;
        if (overlap <= 0) break;
        segment->x += overlap;
        segment->width -= overlap;
        if (segment->width > 0) break;
        for (i32 m = k; m + 1 < s->count; m++) s->segments[m] = s->segments[m + 1];
        s->count--;
    }
    // Merge neighbors at the same height.
    for (i32 k = 0; k + 1 < s->count;) {
        if (s->segments[k].y == s->segments[k + 1].y) {
            s->segments[k].width += s->segments[k + 1].width;
            for (i32 m = k + 1; m + 1 < s->count; m++) s->segments[m] = s->segments[m + 1];
            s->count--;
        } else {
            k++;
        }
    }
    if (best_y + h > s->used_height) s->used_height = best_y + h;
    return 1;
}
