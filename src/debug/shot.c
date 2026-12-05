// shot.c: screenshots and image comparison (task 1A-32). Contracts in shot.h.

// The shot in flight between bmf_shot_begin and the bmf_shot_finish that completes it. Its pixels
// and PNG buffer live on the shot's own arena (never the game's budget, D-39: a game sized for
// its own use must still take shots), reserved on first use and grown (a new range) when a larger
// shot needs it; nothing else pushes there.
static struct {
    b32 pending;
    i64 mark;
    u8* pixels;
    i32 width, height;
    i64 pixel_bytes, png_bytes;
    char path[BMF_PLATFORM_PATH_MAX];
} shot_pending;

static bmf_arena shot_arena;

// The shot arena with room for `needed` bytes, or 0 when the address space is exhausted.
static bmf_arena* shot_arena_get(i64 needed) {
    if (shot_arena.reserved >= needed) return &shot_arena;
    i64 size = needed > (16ll << 20) ? needed : (16ll << 20);
    size = (size + BMF_PAGE_GRANULE - 1) / BMF_PAGE_GRANULE * BMF_PAGE_GRANULE;
    u8* base = (u8*)bmf_platform_reserve(size + BMF_PAGE_GRANULE);   // plus a guard granule; an older, smaller range stays unused
    if (!base) return 0;
    bmf_arena_init(&shot_arena, "shot", base, size);
    return &shot_arena;
}

bmf_err bmf_shot_begin(const char* path, i32 width, i32 height, char* error, i32 error_capacity) {
    BMF_ASSERT(path && error && error_capacity > 0 && !shot_pending.pending);
    error[0] = 0;
    bmf_str name = bmf_str_from_cstr(path);
    if (name.len < 5 || !bmf_str_ends_with(name, bmf_str_from_cstr(".png"))) {
        bmf_fmt_buf(error, error_capacity, "'%s': the file name must end in .png", path);
        return BMF_ERR_INVALID;
    }
    if (name.len >= BMF_PLATFORM_PATH_MAX) {
        bmf_fmt_buf(error, error_capacity, "the path is longer than %i bytes", (i32)BMF_PLATFORM_PATH_MAX - 1);
        return BMF_ERR_INVALID;
    }
    if (!bmf_core_display_is_open()) {
        bmf_fmt_buf(error, error_capacity, "no display is open (shots need the runtime's renderer)");
        return BMF_ERR_UNSUPPORTED;
    }
    if (width == 0 && height == 0) {
        bmf_draw2d_view view = bmf_core_view();
        width = view.width;
        height = view.height;
    }
    if (width < 1 || height < 1 || width > BMF_SHOT_MAX_DIMENSION || height > BMF_SHOT_MAX_DIMENSION) {
        bmf_fmt_buf(error, error_capacity, "size %ix%i out of range 1..%i", width, height, (i32)BMF_SHOT_MAX_DIMENSION);
        return BMF_ERR_INVALID;
    }
    i64 pixel_bytes = (i64)width * height * 4;
    i64 png_bytes = bmf_png_write_size(width, height);
    i64 needed = pixel_bytes + png_bytes + 64;
    bmf_arena* arena = shot_arena_get(needed);
    if (!arena) {
        bmf_fmt_buf(error, error_capacity, "a %ix%i shot needs %li MiB of address space, which is not available", width, height, (needed + (1 << 20) - 1) >> 20);
        return BMF_ERR_RANGE;
    }
    i64 mark = bmf_arena_mark(arena);
    u8* pixels = (u8*)bmf_arena_push_aligned(arena, pixel_bytes, 16);
    bmf_err err = bmf_core_capture_begin(width, height);
    if (err != BMF_OK) {
        bmf_arena_pop_to(arena, mark);
        bmf_fmt_buf(error, error_capacity, err == BMF_ERR_UNSUPPORTED ? "the null GPU backend renders nothing (started with --no-gpu?)"
                                                                       : "the GPU readback failed");
        return err;
    }
    shot_pending.pending = 1;
    shot_pending.mark = mark;
    shot_pending.pixels = pixels;
    shot_pending.width = width;
    shot_pending.height = height;
    shot_pending.pixel_bytes = pixel_bytes;
    shot_pending.png_bytes = png_bytes;
    bmf_memcpy(shot_pending.path, path, name.len + 1);
    return BMF_OK;
}

bmf_err bmf_shot_finish(i32* out_width, i32* out_height, i64* out_bytes, char* error, i32 error_capacity) {
    BMF_ASSERT(shot_pending.pending && error && error_capacity > 0);
    error[0] = 0;
    bmf_err err = bmf_core_capture_end(shot_pending.pixels, shot_pending.pixel_bytes);
    if (err == BMF_ERR_PENDING) return err;
    bmf_arena* arena = &shot_arena;
    shot_pending.pending = 0;
    if (err != BMF_OK) {
        bmf_arena_pop_to(arena, shot_pending.mark);
        bmf_fmt_buf(error, error_capacity, "the GPU readback failed");
        return err;
    }
    u8* png = (u8*)bmf_arena_push_aligned(arena, shot_pending.png_bytes, 16);
    i64 written = bmf_png_write_fast(shot_pending.pixels, shot_pending.width, shot_pending.height, png, shot_pending.png_bytes);   // golden recordings re-encode with bmf_png_write
    err = bmf_platform_file_write_atomic(shot_pending.path, png, written);
    bmf_arena_pop_to(arena, shot_pending.mark);
    if (err != BMF_OK) {
        bmf_fmt_buf(error, error_capacity, "cannot write '%s' (folder missing, or the file is locked)", shot_pending.path);
        return BMF_ERR_IO;
    }
    *out_width = shot_pending.width;
    *out_height = shot_pending.height;
    *out_bytes = written;
    return BMF_OK;
}

const char* bmf_shot_pending_path(void) { return shot_pending.pending ? shot_pending.path : 0; }

bmf_err bmf_shot_save(const char* path, i32 width, i32 height, i32* out_width, i32* out_height, i64* out_bytes,
                      char* error, i32 error_capacity) {
    BMF_ASSERT(!BMF_OS_WEB && "bmf_shot_save: the web reads back asynchronously (bmf_shot_begin/_finish)");
    bmf_err err = bmf_shot_begin(path, width, height, error, error_capacity);
    if (err != BMF_OK) return err;
    do { err = bmf_shot_finish(out_width, out_height, out_bytes, error, error_capacity); } while (err == BMF_ERR_PENDING);
    return err;
}

bmf_image_diff_result bmf_image_diff(const u8* a, const u8* b, i32 width, i32 height, i32 tolerance, u8* diff_rgba) {
    BMF_ASSERT(a && b && width >= 0 && height >= 0 && tolerance >= 0 && tolerance <= 255);
    bmf_image_diff_result r;
    bmf_memset(&r, 0, sizeof r);
    r.pixels = (i64)width * height;
    r.first_x = -1;
    r.first_y = -1;
    for (i64 p = 0; p < r.pixels; p++) {
        i32 worst = 0;
        for (i32 c = 0; c < 4; c++) {
            i32 d = (i32)a[p * 4 + c] - (i32)b[p * 4 + c];
            if (d < 0) d = -d;
            if (d > worst) worst = d;
        }
        if (worst > r.max_channel_diff) r.max_channel_diff = worst;
        b32 differs = worst > tolerance;
        if (differs) {
            if (r.differing == 0) {
                r.first_x = (i32)(p % width);
                r.first_y = (i32)(p / width);
            }
            r.differing++;
        }
        if (!diff_rgba) continue;
        u8* d = diff_rgba + p * 4;
        if (differs) {
            d[0] = 255; d[1] = 0; d[2] = 0; d[3] = 255;
        } else {
            // Integer luma (BT.601 weights in 1/256), then a third of it.
            u32 luma = (77u * a[p * 4] + 150u * a[p * 4 + 1] + 29u * a[p * 4 + 2]) >> 8;
            u8 gray = (u8)(luma / 3u);
            d[0] = gray; d[1] = gray; d[2] = gray; d[3] = 255;
        }
    }
    r.differing_fraction = r.pixels ? (f64)r.differing / (f64)r.pixels : 0.0;
    return r;
}
