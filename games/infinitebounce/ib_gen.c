// games/infinitebounce/ib_gen.c: the chunk generator (port of sim/generator.ts, task 1B-51 stage
// A). Included by game.c after ib_world.c.
//
// A chunk is authored into a builder on the stack (not state), checked by ib_validate_chunk and,
// when it fails, rebuilt as 'straight' (the original's fallback). The finished chunk is appended to
// the state's pools. The builder shares the run's world RNG and id counter, so a refused build
// consumes draws and ids exactly as in the original.
// bmf-lint: sim

// ---------------------------------------------------------------- the builder (generator.ts:20-41)
typedef struct ib_bplat {
    i32 id, kind, route, axis;
    f32 x, y, w, h, phase, amp, freq, conveyor, collapse_delay, bumper_angle;
} ib_bplat;
typedef struct ib_bhaz { i32 id, kind; f32 x, y, w, h, phase, freq, amp, speed; } ib_bhaz;
typedef struct ib_benemy { i32 id, kind; f32 x, y, r, amp, freq, phase; } ib_benemy;
typedef struct ib_bpickup { i32 id, kind; f32 x, y, value, bob; } ib_bpickup;
typedef struct ib_bzone { i32 id, kind; f32 x, y, w, h, vx, vy, grav_mul; } ib_bzone;
typedef struct ib_bsign { f32 x, y; i32 text; } ib_bsign;

typedef struct ib_builder {
    ib_bplat platforms[IB_CHUNK_PLATFORMS];
    ib_bhaz hazards[IB_CHUNK_HAZARDS];
    ib_benemy enemies[IB_CHUNK_ENEMIES];
    ib_bpickup pickups[IB_CHUNK_PICKUPS];
    ib_bzone zones[IB_CHUNK_ZONES];
    ib_bsign signs[IB_CHUNK_SIGNS];
    u8 tags[IB_CHUNK_TAGS];
    i32 platform_count, hazard_count, enemy_count, pickup_count, zone_count, sign_count, tag_count;
    f32 origin_x, floor_y, cursor, last_y;
    i32 last_kind;
    f32 last_amp;
    i32 safe_count;
    f32 difficulty;
    i32 pace, mutator;
    u32* rng;       // the run's world RNG (local pointer: the builder is never in the state)
    i32* ids;       // the run's id counter
} ib_builder;

// The optional fields of the original's `extra?: Partial<Platform>`.
typedef struct ib_extra {
    b32 has_h, has_amp, has_freq, has_axis, has_conveyor, has_bumper_angle;
    f32 h, amp, freq, conveyor, bumper_angle;
    i32 axis;
} ib_extra;

static ib_extra ib_extra_moving(f32 amp, f32 freq, i32 axis) {
    ib_extra e = { 0 };
    e.has_amp = 1; e.amp = amp;
    e.has_freq = 1; e.freq = freq;
    e.has_axis = 1; e.axis = axis;
    return e;
}

static void ib_tag(ib_builder* b, i32 tag) {
    for (i32 i = 0; i < b->tag_count; i++) if (b->tags[i] == tag) return;
    BMF_ASSERT(b->tag_count < IB_CHUNK_TAGS);
    b->tags[b->tag_count++] = (u8)tag;
}

static i32 ib_nid(ib_builder* b) { return (*b->ids)++; }

static ib_bplat* ib_make_platform(ib_builder* b, f32 x, f32 y, f32 w, i32 kind, i32 route, const ib_extra* extra) {
    BMF_ASSERT(b->platform_count < IB_CHUNK_PLATFORMS);   // provable, see IB_CHUNK_PLATFORMS
    ib_bplat* p = &b->platforms[b->platform_count++];
    p->id = ib_nid(b);
    p->x = x;
    p->y = y;
    p->w = w;
    p->h = extra && extra->has_h ? extra->h : (kind == IB_PLAT_WALL ? 240.0f : 26.0f);
    p->kind = kind;
    p->route = route;
    p->phase = ib_rng_next(b->rng) * BMF_PI * 2.0f;   // no module passes a phase
    p->amp = extra && extra->has_amp ? extra->amp : 0.0f;
    p->freq = extra && extra->has_freq ? extra->freq : 1.1f;
    p->axis = extra && extra->has_axis ? extra->axis : IB_AXIS_X;
    p->conveyor = extra && extra->has_conveyor ? extra->conveyor : (kind == IB_PLAT_CONVEYOR ? 170.0f : 0.0f);
    p->collapse_delay = ib_lerp(0.95f, 0.52f, b->difficulty);
    p->bumper_angle = extra && extra->has_bumper_angle ? extra->bumper_angle : -BMF_PI / 2.0f;
    return p;
}

static f32 ib_gap_limit(const ib_builder* b, i32 prev_kind, f32 amp) {
    f32 limit = ib_safe_gap_limit(b->pace);
    if (prev_kind == IB_PLAT_LAUNCH) limit *= 1.32f;
    else if (prev_kind == IB_PLAT_SUPER) limit *= 1.12f;
    limit -= amp;
    return bmf_fmaxf(36.0f, limit);
}

// The next pad of the safe route (generator.ts:88-123): its gap and rise are clamped to what the
// pace promises is clearable.
static ib_bplat* ib_safe(ib_builder* b, f32 base_w, f32 gap_before, f32 y_off, i32 kind, const ib_extra* extra) {
    f32 yy = b->floor_y + y_off;
    f32 gap = 0.0f;
    i32 axis = extra && extra->has_axis ? extra->axis : IB_AXIS_X;
    f32 amp = extra && extra->has_amp ? extra->amp : 0.0f;
    if (kind == IB_PLAT_MOVING && amp == 0.0f) amp = 46.0f;
    if (b->safe_count == 0) {
        yy = b->floor_y;
        gap = 0.0f;
        b->cursor = 0.0f;
    } else {
        f32 rise = b->last_y - yy;
        f32 max_rise = ib_safe_rise_limit(b->last_kind, b->pace);
        if (rise > max_rise) yy = b->last_y - max_rise;
        if (yy - b->last_y > 200.0f) yy = b->last_y + 200.0f;
        gap = bmf_fmaxf(28.0f, gap_before * ib_lerp(0.84f, 1.0f, b->difficulty));
        f32 travel = axis == IB_AXIS_X ? amp : 0.0f;
        f32 limit = ib_gap_limit(b, b->last_kind, travel + b->last_amp);
        gap = bmf_fminf(bmf_fminf(gap, limit), 102.0f);
        b->cursor += gap;
    }
    f32 w = base_w * ib_lerp(1.14f, 0.86f, b->difficulty);
    w = bmf_fmaxf(96.0f, w);
    ib_extra moving;
    if (kind == IB_PLAT_MOVING) {
        moving = extra ? *extra : (ib_extra){ 0 };
        moving.has_amp = 1; moving.amp = amp;
        moving.freq = extra && extra->has_freq ? extra->freq : 1.15f;
        moving.has_freq = 1;
        moving.has_axis = 1; moving.axis = axis;
        extra = &moving;
        w = bmf_fmaxf(w, 120.0f);
    }
    ib_bplat* p = ib_make_platform(b, b->origin_x + b->cursor, yy, w, kind, IB_ROUTE_SAFE, extra);
    b->cursor += w;
    b->last_y = yy;
    b->last_kind = kind;
    b->last_amp = kind == IB_PLAT_MOVING && axis == IB_AXIS_X ? amp : 0.0f;
    b->safe_count++;
    return p;
}

static ib_bplat* ib_safe_normal(ib_builder* b, f32 base_w, f32 gap_before, f32 y_off) {
    return ib_safe(b, base_w, gap_before, y_off, IB_PLAT_NORMAL, 0);
}

// Brings the route back to the chunk's floor height and ends it with a wide pad.
static void ib_close(ib_builder* b) {
    i32 guard = 0;
    while (b->last_y < b->floor_y - 20.0f && guard++ < 8) {
        f32 next = bmf_fminf(b->floor_y, b->last_y + 170.0f);
        ib_safe_normal(b, 150.0f, 58.0f, next - b->floor_y);
    }
    guard = 0;
    while (b->last_y > b->floor_y + 20.0f && guard++ < 8) {
        f32 max_rise = bmf_fmaxf(48.0f, ib_safe_rise_limit(b->last_kind, b->pace));
        f32 next = bmf_fmaxf(b->floor_y, b->last_y - max_rise);
        ib_safe(b, 160.0f, 54.0f, next - b->floor_y, next < b->last_y - 8.0f ? IB_PLAT_SUPER : IB_PLAT_NORMAL, 0);
    }
    ib_safe_normal(b, 230.0f, 42.0f, 0.0f);
}

// An off-route pad above `anchor` (the route stays 'expert' in every call of the original).
static ib_bplat* ib_above(ib_builder* b, const ib_bplat* anchor, f32 y_off, f32 x_frac, f32 base_w, i32 kind) {
    f32 w = base_w * ib_lerp(1.0f, 0.72f, b->difficulty);
    w = bmf_fmaxf(64.0f, w);
    f32 x = anchor->x + anchor->w * x_frac - w / 2.0f;
    f32 cap = ib_expert_gap_limit(b->pace);
    return ib_make_platform(b, x, anchor->y + y_off, bmf_fminf(w, cap), kind, IB_ROUTE_EXPERT, 0);
}

static void ib_wall(ib_builder* b, f32 x, f32 y, f32 h) {
    ib_extra e = { 0 };
    e.has_h = 1; e.h = h;
    ib_make_platform(b, x, y, 30.0f, IB_PLAT_WALL, IB_ROUTE_EXPERT, &e);
    ib_tag(b, IB_TAG_WALL);
}

// A hazard; without `has_phase` the phase is drawn from the RNG (as the original).
static ib_bhaz* ib_hazard(ib_builder* b, i32 kind, f32 x, f32 y, f32 w, f32 h, b32 has_phase, f32 phase, f32 freq, f32 amp, f32 speed) {
    BMF_ASSERT(b->hazard_count < IB_CHUNK_HAZARDS);   // provable, see IB_CHUNK_HAZARDS
    ib_bhaz* z = &b->hazards[b->hazard_count++];
    z->id = ib_nid(b);
    z->kind = kind;
    z->x = x;
    z->y = y;
    z->w = w;
    z->h = h;
    z->phase = has_phase ? phase : ib_rng_next(b->rng) * BMF_PI * 2.0f;
    z->freq = freq;
    z->amp = amp;
    z->speed = speed;
    return z;
}

static void ib_zone(ib_builder* b, i32 kind, f32 x, f32 y, f32 w, f32 h, f32 vx, f32 vy, f32 grav_mul) {
    BMF_ASSERT(b->zone_count < IB_CHUNK_ZONES);
    ib_bzone* z = &b->zones[b->zone_count++];
    z->id = ib_nid(b);
    z->kind = kind;
    z->x = x;
    z->y = y;
    z->w = w;
    z->h = h;
    z->vx = vx;
    z->vy = vy;
    z->grav_mul = grav_mul;
}

static void ib_enemy(ib_builder* b, i32 kind, f32 x, f32 y, f32 amp) {
    BMF_ASSERT(b->enemy_count < IB_CHUNK_ENEMIES);
    ib_benemy* e = &b->enemies[b->enemy_count++];
    e->id = ib_nid(b);
    e->kind = kind;
    e->x = x;
    e->y = y;
    e->r = kind == IB_ENEMY_SHARD ? 13.0f : kind == IB_ENEMY_WISP ? 14.0f : 15.0f;
    e->amp = amp;
    e->freq = kind == IB_ENEMY_WISP ? 1.3f : 0.85f;
    e->phase = ib_rng_next(b->rng) * 6.0f;
    ib_tag(b, IB_TAG_ENEMY);
}

static void ib_pickup(ib_builder* b, i32 kind, f32 x, f32 y, f32 value) {
    if (kind == IB_PICK_SHIELD && b->mutator == IB_MUTATOR_GLASS) kind = IB_PICK_GEM;
    BMF_ASSERT(b->pickup_count < IB_CHUNK_PICKUPS);
    ib_bpickup* p = &b->pickups[b->pickup_count++];
    p->id = ib_nid(b);
    p->kind = kind;
    p->x = x;
    p->y = y;
    p->value = value;
    p->bob = ib_rng_next(b->rng) * 6.0f;
}

static void ib_place_sign(ib_builder* b, f32 x, f32 y, i32 text) {
    BMF_ASSERT(b->sign_count < IB_CHUNK_SIGNS);
    ib_bsign* s = &b->signs[b->sign_count++];
    s->x = x;
    s->y = y;
    s->text = text;
}

// Indices of the safe-route pads that are not walls, stably sorted by x (and y when `by_y`).
// Insertion sort: stable like the original's Array.prototype.sort.
static i32 ib_sorted_safe_pads(const ib_builder* b, b32 by_y, i32* out) {
    i32 n = 0;
    for (i32 i = 0; i < b->platform_count; i++) {
        const ib_bplat* p = &b->platforms[i];
        if (p->route != IB_ROUTE_SAFE || p->kind == IB_PLAT_WALL) continue;
        i32 j = n++;
        while (j > 0) {
            const ib_bplat* q = &b->platforms[out[j - 1]];
            b32 after = q->x > p->x || (by_y && q->x == p->x && q->y > p->y);
            if (!after) break;
            out[j] = out[j - 1];
            j--;
        }
        out[j] = i;
    }
    return n;
}

// Spikes in the gaps of the safe route (generator.ts:204-216).
static void ib_pits(ib_builder* b) {
    i32 pads[IB_CHUNK_PLATFORMS];
    i32 n = ib_sorted_safe_pads(b, 0, pads);
    for (i32 i = 0; i < n - 1; i++) {
        ib_bplat a = b->platforms[pads[i]];
        ib_bplat c = b->platforms[pads[i + 1]];
        f32 gap_start = a.x + a.w;
        f32 gap = c.x - gap_start;
        f32 inset = 30.0f;
        if (gap > inset * 2.0f + 18.0f && bmf_fabsf(a.y - c.y) < 36.0f && a.kind != IB_PLAT_LAUNCH)
            ib_hazard(b, IB_HAZ_SPIKES, gap_start + inset, bmf_fmaxf(a.y, c.y) + 40.0f, gap - inset * 2.0f, 20.0f, 0, 0.0f, 2.0f, 140.0f, 0.0f);
    }
}

// The hand-authored modules (generator.ts:266-608).
static void ib_author(i32 id, ib_builder* b) {
    switch (id) {
    case IB_MOD_TUTORIAL0: {
        ib_tag(b, IB_TAG_STEER);
        ib_bplat* a = ib_safe_normal(b, 340, 0, 0);
        ib_safe_normal(b, 300, 36, 0);
        ib_safe_normal(b, 300, 48, 0);
        ib_place_sign(b, a->x + 40.0f, a->y - 78.0f, IB_SIGN_STEER);
        break;
    }
    case IB_MOD_TUTORIAL1: {
        ib_tag(b, IB_TAG_LAND);
        ib_safe_normal(b, 220, 0, 0);
        ib_safe_normal(b, 170, 72, -48);
        ib_safe_normal(b, 200, 80, 0);
        ib_place_sign(b, b->origin_x + 80.0f, b->floor_y - 78.0f, IB_SIGN_LAND_CENTER);
        break;
    }
    case IB_MOD_TUTORIAL2: {
        ib_tag(b, IB_TAG_BRAKE);
        ib_tag(b, IB_TAG_DASH);
        ib_tag(b, IB_TAG_SPLIT);
        ib_bplat* a = ib_safe_normal(b, 220, 0, 0);
        ib_bplat* mid = ib_safe_normal(b, 200, 130, 0);
        ib_safe_normal(b, 260, 150, 0);
        ib_bplat* high = ib_above(b, mid, -150, 0.5f, 110, IB_PLAT_SUPER);
        ib_pickup(b, IB_PICK_GEM, high->x + high->w / 2.0f, high->y - 36.0f, 80);
        ib_place_sign(b, a->x, a->y - 78.0f, IB_SIGN_BRAKE_DASH);
        break;
    }
    case IB_MOD_BRIDGE: {
        ib_safe_normal(b, 280, 0, 0);
        ib_safe_normal(b, 260, 48, 0);
        ib_safe_normal(b, 260, 48, 0);
        ib_bplat* p = ib_safe_normal(b, 300, 48, 0);
        ib_place_sign(b, p->x, p->y - 84.0f, IB_SIGN_ROAD_CHANGES);
        break;
    }
    case IB_MOD_STRAIGHT: {
        ib_safe_normal(b, 240, 0, 0);
        ib_safe_normal(b, 220, 70, 0);
        ib_safe_normal(b, 220, 80, 0);
        ib_safe_normal(b, 240, 70, 0);
        break;
    }
    case IB_MOD_GAPS: {
        ib_safe_normal(b, 200, 0, 0);
        ib_safe_normal(b, 170, 120, 0);
        ib_safe_normal(b, 160, 140, -40);
        ib_safe_normal(b, 180, 120, 0);
        break;
    }
    case IB_MOD_STAIRS: {
        ib_safe_normal(b, 170, 0, 0);
        ib_safe_normal(b, 130, 46, -58);
        ib_safe_normal(b, 130, 46, -108);
        ib_safe_normal(b, 140, 46, -48);
        ib_safe_normal(b, 180, 50, 0);
        break;
    }
    case IB_MOD_SPLIT: {
        ib_tag(b, IB_TAG_SPLIT);
        ib_safe_normal(b, 200, 0, 0);
        ib_bplat* a = ib_safe_normal(b, 180, 100, 20);
        ib_safe_normal(b, 180, 110, 30);
        ib_safe_normal(b, 200, 100, 0);
        ib_bplat* e1 = ib_above(b, a, -160, 0.2f, 100, IB_PLAT_NORMAL);
        ib_bplat* e2 = ib_above(b, a, -170, 1.15f, 100, IB_PLAT_SUPER);
        ib_pickup(b, IB_PICK_GEM, e1->x + e1->w / 2.0f, e1->y - 34.0f, 100);
        ib_pickup(b, IB_PICK_ECHO, e2->x + e2->w / 2.0f, e2->y - 34.0f, 1);
        break;
    }
    case IB_MOD_PADS: {
        ib_safe_normal(b, 150, 0, 0);
        ib_safe_normal(b, 120, 68, 0);
        ib_safe_normal(b, 110, 62, 0);
        ib_safe_normal(b, 110, 62, 0);
        ib_safe_normal(b, 160, 58, 0);
        break;
    }
    case IB_MOD_ICE: {
        ib_tag(b, IB_TAG_ICE);
        ib_safe_normal(b, 200, 0, 0);
        ib_safe(b, 340, 70, 0, IB_PLAT_ICE, 0);
        ib_safe_normal(b, 300, 40, 0);
        ib_safe_normal(b, 200, 130, 0);
        break;
    }
    case IB_MOD_SUPER: {
        ib_safe(b, 200, 0, 0, IB_PLAT_SUPER, 0);
        ib_safe_normal(b, 180, 120, -90);
        ib_safe_normal(b, 200, 100, 0);
        break;
    }
    case IB_MOD_HOP: {
        ib_bplat* a = ib_safe_normal(b, 220, 0, 0);
        ib_bplat* pad = ib_safe_normal(b, 360, 90, 0);
        ib_safe_normal(b, 200, 100, 0);
        ib_enemy(b, IB_ENEMY_HOPPER, pad->x + pad->w / 2.0f, pad->y - 18.0f, bmf_fminf(48.0f, pad->w * 0.16f));
        ib_pickup(b, IB_PICK_GEM, a->x + a->w * 0.7f, a->y - 40.0f, 40);
        break;
    }
    case IB_MOD_WISP: {
        ib_bplat* a = ib_safe_normal(b, 200, 0, 0);
        ib_bplat* c = ib_safe_normal(b, 200, 90, 0);
        ib_safe_normal(b, 200, 80, 0);
        f32 gx = (a->x + a->w + c->x) / 2.0f;
        ib_enemy(b, IB_ENEMY_WISP, gx, a->y - 120.0f, 36);
        break;
    }
    case IB_MOD_CHASM: {
        ib_safe_normal(b, 200, 0, 0);
        ib_bplat* a = ib_safe_normal(b, 160, 90, 0);
        ib_safe_normal(b, 150, 100, 10);
        ib_safe_normal(b, 150, 90, 0);
        ib_safe_normal(b, 200, 80, 0);
        ib_bplat* e = ib_above(b, a, -180, 0.8f, 90, IB_PLAT_SUPER);
        ib_above(b, a, -200, 1.8f, 90, IB_PLAT_NORMAL);
        ib_pickup(b, IB_PICK_GEM, e->x + 20.0f, e->y - 36.0f, 120);
        break;
    }
    case IB_MOD_SHRINE: {
        ib_bplat* a = ib_safe_normal(b, 260, 0, 0);
        ib_bplat* pad = ib_safe_normal(b, 280, 60, 0);
        ib_safe_normal(b, 220, 60, 0);
        ib_pickup(b, IB_PICK_FRAGMENT, pad->x + pad->w / 2.0f, pad->y - 48.0f, 1);
        ib_place_sign(b, a->x + 20.0f, a->y - 92.0f, IB_SIGN_ECHO_LEFT);
        break;
    }
    case IB_MOD_BELT: {
        ib_tag(b, IB_TAG_CONVEYOR);
        ib_safe_normal(b, 180, 0, 0);
        ib_extra e = { 0 };
        e.has_conveyor = 1; e.conveyor = 180.0f;
        ib_safe(b, 280, 70, 0, IB_PLAT_CONVEYOR, &e);
        ib_safe_normal(b, 300, 50, 0);
        ib_safe_normal(b, 200, 120, 0);
        break;
    }
    case IB_MOD_CRUSHER: {
        ib_tag(b, IB_TAG_CRUSHER);
        ib_safe_normal(b, 180, 0, 0);
        ib_bplat* pad = ib_safe_normal(b, 460, 70, 0);
        ib_safe_normal(b, 200, 80, 0);
        ib_hazard(b, IB_HAZ_CRUSHER, pad->x + pad->w * 0.48f, pad->y - 210.0f, 130, 36, 1, 0.1f, 0.42f, 168, 0);
        ib_place_sign(b, pad->x + 16.0f, pad->y - 78.0f, IB_SIGN_WAIT_CROSS);
        break;
    }
    case IB_MOD_PIPES: {
        ib_tag(b, IB_TAG_WALL);
        ib_bplat* a = ib_safe_normal(b, 200, 0, 0);
        ib_safe_normal(b, 180, 90, 0);
        ib_bplat* c = ib_safe_normal(b, 200, 100, 0);
        ib_wall(b, a->x + a->w + 20.0f, a->y - 200.0f, 200);
        ib_wall(b, c->x - 10.0f, c->y - 180.0f, 180);
        ib_bplat* bonus = ib_above(b, a, -150, 1.1f, 80, IB_PLAT_NORMAL);
        ib_pickup(b, IB_PICK_ECHO, bonus->x + bonus->w / 2.0f, bonus->y - 30.0f, 1);
        break;
    }
    case IB_MOD_PISTONS: {
        ib_safe_normal(b, 180, 0, 0);
        ib_extra e1 = ib_extra_moving(42, 1.05f, IB_AXIS_Y);
        ib_safe(b, 160, 80, 0, IB_PLAT_MOVING, &e1);
        ib_extra e2 = ib_extra_moving(36, 1.2f, IB_AXIS_X);
        ib_safe(b, 160, 70, 0, IB_PLAT_MOVING, &e2);
        ib_safe_normal(b, 200, 70, 0);
        break;
    }
    case IB_MOD_PURSUIT: {
        ib_tag(b, IB_TAG_PURSUIT);
        ib_bplat* a = ib_safe_normal(b, 240, 0, 0);
        ib_safe_normal(b, 220, 70, 0);
        ib_safe_normal(b, 220, 70, 0);
        ib_safe_normal(b, 240, 70, 0);
        f32 span = b->cursor;
        ib_hazard(b, IB_HAZ_SWEEP, b->origin_x - 40.0f, b->floor_y - 800.0f, 36, 1200, 1, 0.0f, 2.0f, span, 210);
        ib_place_sign(b, a->x + 10.0f, a->y - 86.0f, IB_SIGN_KEEP_MOVING);
        break;
    }
    case IB_MOD_CLOUDS: {
        ib_safe(b, 200, 0, 0, IB_PLAT_CLOUD, 0);
        ib_safe(b, 180, 110, -30, IB_PLAT_CLOUD, 0);
        ib_safe(b, 180, 100, 0, IB_PLAT_CLOUD, 0);
        ib_safe_normal(b, 200, 80, 0);
        break;
    }
    case IB_MOD_UPDRAFT: {
        ib_bplat* a = ib_safe_normal(b, 200, 0, 0);
        ib_safe_normal(b, 180, 120, 0);
        ib_safe_normal(b, 200, 80, 0);
        ib_zone(b, IB_ZONE_UPDRAFT, a->x + a->w, a->y - 260.0f, 140, 250, 0, -900, 1);
        ib_bplat* e = ib_above(b, a, -190, 1.05f, 90, IB_PLAT_CLOUD);
        ib_pickup(b, IB_PICK_GEM, e->x + e->w / 2.0f, e->y - 30.0f, 90);
        ib_tag(b, IB_TAG_WIND);
        break;
    }
    case IB_MOD_WIND: {
        ib_tag(b, IB_TAG_WIND);
        ib_bplat* a = ib_safe_normal(b, 180, 0, 0);
        ib_bplat* wide = ib_safe_normal(b, 420, 60, 0);
        ib_safe_normal(b, 200, 80, 0);
        ib_zone(b, IB_ZONE_WIND, wide->x, wide->y - 200.0f, wide->w, 220, -220, 0, 1);
        ib_place_sign(b, a->x, a->y - 74.0f, IB_SIGN_HEADWIND);
        break;
    }
    case IB_MOD_ISLANDS: {
        ib_safe(b, 170, 0, 0, IB_PLAT_CLOUD, 0);
        ib_safe(b, 140, 130, -60, IB_PLAT_CLOUD, 0);
        ib_safe(b, 140, 120, 20, IB_PLAT_CLOUD, 0);
        ib_safe_normal(b, 180, 100, 0);
        break;
    }
    case IB_MOD_LASERS: {
        ib_tag(b, IB_TAG_LASER);
        ib_bplat* a = ib_safe_normal(b, 210, 0, 0);
        ib_safe_normal(b, 210, 150, 0);
        ib_safe_normal(b, 200, 70, 0);
        ib_hazard(b, IB_HAZ_LASER, a->x + a->w + 42.0f, a->y - 280.0f, 16, 270, 1, 0.0f, 1.7f, 140, 0);
        ib_place_sign(b, a->x + 20.0f, a->y - 74.0f, IB_SIGN_CROSS_QUIET);
        break;
    }
    case IB_MOD_TRAFFIC: {
        ib_safe_normal(b, 160, 0, 0);
        ib_extra e1 = ib_extra_moving(40, 1.1f, IB_AXIS_X);
        ib_safe(b, 150, 70, 0, IB_PLAT_MOVING, &e1);
        ib_extra e2 = ib_extra_moving(34, 1.35f, IB_AXIS_Y);
        ib_safe(b, 150, 60, 0, IB_PLAT_MOVING, &e2);
        ib_safe_normal(b, 190, 70, 0);
        break;
    }
    case IB_MOD_RAILS: {
        ib_tag(b, IB_TAG_CONVEYOR);
        ib_extra e = { 0 };
        e.has_conveyor = 1; e.conveyor = 220.0f;
        ib_safe(b, 160, 0, 0, IB_PLAT_CONVEYOR, &e);
        ib_safe(b, 200, 60, 0, IB_PLAT_ICE, 0);
        ib_safe_normal(b, 280, 40, 0);
        ib_safe_normal(b, 180, 120, 0);
        break;
    }
    case IB_MOD_SHARD: {
        ib_safe_normal(b, 200, 0, 0);
        ib_bplat* a = ib_safe_normal(b, 180, 110, 0);
        ib_safe_normal(b, 200, 100, 0);
        ib_bplat* e = ib_above(b, a, -150, 1.2f, 120, IB_PLAT_NORMAL);
        ib_enemy(b, IB_ENEMY_SHARD, e->x + e->w - 16.0f, e->y - 20.0f, 0);
        ib_pickup(b, IB_PICK_GEM, e->x + 24.0f, e->y - 32.0f, 110);
        break;
    }
    case IB_MOD_WALLS: {
        ib_tag(b, IB_TAG_WALL);
        ib_bplat* a = ib_safe_normal(b, 180, 0, 0);
        ib_safe_normal(b, 160, 80, 0);
        ib_bplat* c = ib_safe_normal(b, 180, 90, 0);
        ib_wall(b, a->x + a->w + 8.0f, a->y - 230.0f, 250);
        ib_wall(b, c->x - 36.0f, c->y - 210.0f, 230);
        ib_above(b, a, -160, 0.9f, 70, IB_PLAT_NORMAL);
        break;
    }
    case IB_MOD_ZIGZAG: {
        ib_tag(b, IB_TAG_WALL);
        ib_bplat* a = ib_safe_normal(b, 170, 0, 0);
        ib_bplat* c = ib_safe_normal(b, 170, 100, 0);
        ib_safe_normal(b, 180, 90, 0);
        ib_wall(b, a->x + a->w + 30.0f, a->y - 160.0f, 160);
        ib_wall(b, c->x + c->w + 20.0f, c->y - 150.0f, 150);
        break;
    }
    case IB_MOD_COLLAPSE: {
        ib_tag(b, IB_TAG_COLLAPSE);
        ib_safe_normal(b, 180, 0, 0);
        ib_safe(b, 240, 80, 0, IB_PLAT_COLLAPSING, 0);
        ib_safe_normal(b, 200, 90, 0);
        ib_safe_normal(b, 180, 70, 0);
        break;
    }
    case IB_MOD_LAVA: {
        ib_safe_normal(b, 180, 0, 0);
        ib_bplat* a = ib_safe_normal(b, 160, 120, 0);
        ib_bplat* c = ib_safe_normal(b, 170, 130, 0);
        ib_safe_normal(b, 190, 70, 0);
        ib_hazard(b, IB_HAZ_LAVA, a->x + a->w, a->y + 48.0f, bmf_fmaxf(20.0f, c->x - (a->x + a->w)), 28, 0, 0.0f, 2.0f, 140, 0);
        break;
    }
    case IB_MOD_LAUNCH: {
        ib_tag(b, IB_TAG_LAUNCH);
        ib_safe(b, 200, 0, 0, IB_PLAT_LAUNCH, 0);
        ib_safe_normal(b, 280, 150, 0);
        ib_safe_normal(b, 200, 70, 0);
        break;
    }
    case IB_MOD_GRAV: {
        ib_tag(b, IB_TAG_GRAVITY);
        ib_bplat* a = ib_safe_normal(b, 200, 0, 0);
        ib_bplat* wide = ib_safe_normal(b, 360, 70, 0);
        ib_safe_normal(b, 200, 70, 0);
        ib_zone(b, IB_ZONE_LOWGRAV, wide->x, wide->y - 240.0f, wide->w, 260, 0, 0, 0.62f);
        ib_place_sign(b, a->x, a->y - 74.0f, IB_SIGN_LIGHT_GRAVITY);
        break;
    }
    case IB_MOD_FLIP: {
        ib_tag(b, IB_TAG_GRAVITY);
        ib_bplat* a = ib_safe_normal(b, 200, 0, 0);
        ib_safe_normal(b, 180, 90, 0);
        ib_safe_normal(b, 200, 80, 0);
        ib_bplat* ceil = ib_above(b, a, -250, 1.3f, 160, IB_PLAT_NORMAL);
        ib_zone(b, IB_ZONE_FLIPGRAV, ceil->x - 20.0f, ceil->y - 20.0f, ceil->w + 80.0f, 230, 0, 0, 1);
        ib_pickup(b, IB_PICK_ECHO, ceil->x + ceil->w / 2.0f, ceil->y + 46.0f, 1);
        ib_place_sign(b, a->x, a->y - 74.0f, IB_SIGN_VIOLET_BAND);
        break;
    }
    case IB_MOD_LOWGRAV: {
        ib_tag(b, IB_TAG_GRAVITY);
        ib_safe_normal(b, 180, 0, 0);
        ib_bplat* a = ib_safe_normal(b, 200, 80, 0);
        ib_safe_normal(b, 180, 140, -40);
        ib_safe_normal(b, 200, 80, 0);
        ib_zone(b, IB_ZONE_LOWGRAV, a->x, a->y - 300.0f, 520, 320, 0, 0, 0.7f);
        break;
    }
    case IB_MOD_BUMPER: {
        ib_safe_normal(b, 180, 0, 0);
        ib_extra e = { 0 };
        e.has_bumper_angle = 1; e.bumper_angle = -1.05f;
        ib_safe(b, 110, 70, 0, IB_PLAT_BUMPER, &e);
        ib_safe_normal(b, 240, 80, -20);
        ib_safe_normal(b, 200, 80, 0);
        break;
    }
    default: {
        ib_safe_normal(b, 220, 0, 0);
        ib_safe_normal(b, 200, 80, 0);
        ib_safe_normal(b, 220, 80, 0);
    }
    }
    ib_close(b);
    if (id == IB_MOD_PURSUIT) {
        // The sweep is armed (phase = the world's time) when the player enters the chunk.
        for (i32 i = 0; i < b->hazard_count; i++) {
            if (b->hazards[i].kind != IB_HAZ_SWEEP) continue;
            b->hazards[i].x = b->origin_x - 36.0f;
            b->hazards[i].amp = b->cursor + 80.0f;
            b->hazards[i].phase = -1.0f;
            b->hazards[i].speed = 200.0f;
            b->hazards[i].y = b->floor_y - 900.0f;
            b->hazards[i].h = 1400.0f;
            break;
        }
    }
    b32 no_pits = id == IB_MOD_TUTORIAL0 || id == IB_MOD_TUTORIAL1 || id == IB_MOD_TUTORIAL2 || id == IB_MOD_BRIDGE || id == IB_MOD_SHRINE || id == IB_MOD_PURSUIT;
    if (!no_pits) ib_pits(b);
}

// The safe route must cover the chunk, enter and leave at the floor height, and keep every gap and
// rise inside the pace's promise (generator.ts:610-641). Returns 0 when valid, else a code 1..6.
static i32 ib_validate_chunk(const ib_builder* b, f32 chunk_x, f32 chunk_w, f32 floor_y, f32 exit_y, i32 pace) {
    i32 pads[IB_CHUNK_PLATFORMS];
    i32 n = ib_sorted_safe_pads(b, 1, pads);
    if (n < 2) return 1;   // safe chain too short
    const ib_bplat* first = &b->platforms[pads[0]];
    if (first->x > chunk_x + 8.0f) return 2;   // does not cover the entrance
    if (bmf_fabsf(first->y - floor_y) > 8.0f) return 3;   // entrance height broken
    const ib_bplat* last = &b->platforms[pads[n - 1]];
    if (last->x + last->w < chunk_x + chunk_w - 8.0f) return 4;   // does not cover the exit
    if (bmf_fabsf(last->y - floor_y) > 28.0f && bmf_fabsf(last->y - exit_y) > 8.0f) return 5;   // exit height broken
    for (i32 i = 0; i < n - 1; i++) {
        const ib_bplat* a = &b->platforms[pads[i]];
        const ib_bplat* c = &b->platforms[pads[i + 1]];
        f32 travel = a->kind == IB_PLAT_MOVING && a->axis == IB_AXIS_X ? a->amp : 0.0f;
        f32 travel_b = c->kind == IB_PLAT_MOVING && c->axis == IB_AXIS_X ? c->amp : 0.0f;
        f32 gap = c->x - (a->x + a->w) + travel + travel_b;
        f32 limit = ib_safe_gap_limit(pace);   // gapLimitFrom ignores the travel (as the original)
        if (a->kind == IB_PLAT_LAUNCH) limit *= 1.32f;
        else if (a->kind == IB_PLAT_SUPER) limit *= 1.12f;
        limit = bmf_fmaxf(36.0f, limit);
        if (gap > limit + 1.5f) return 6;
        f32 rise = a->y - c->y;
        f32 rise_max = ib_safe_rise_limit(a->kind, pace) + 1.5f;
        if (rise > rise_max) return 7;
    }
    return 0;
}

static void ib_builder_start(ib_sim* s, ib_builder* b, f32 origin_x, f32 floor_y, f32 difficulty) {
    __builtin_memset(b, 0, sizeof *b);
    b->origin_x = origin_x;
    b->floor_y = floor_y;
    b->last_y = floor_y;
    b->last_kind = IB_PLAT_NORMAL;
    b->difficulty = difficulty;
    b->pace = s->config.pace;
    b->mutator = s->config.mutator;
    b->rng = &s->world_rng;
    b->ids = &s->next_id;
}

static f32 ib_builder_width(const ib_builder* b) { return bmf_fmaxf(180.0f, b->cursor); }

static f32 ib_builder_exit_y(const ib_builder* b) {
    f32 exit_y = b->floor_y;
    for (i32 i = 0; i < b->platform_count; i++) if (b->platforms[i].route == IB_ROUTE_SAFE) exit_y = b->platforms[i].y;
    return exit_y;
}

// Authors `module` (generator.ts build): a chunk that fails validation is rebuilt as 'straight' at
// difficulty 0 and tagged 'recovered'. Returns the module actually built; *difficulty is updated.
static i32 ib_build(ib_sim* s, ib_builder* b, i32 module, f32 origin_x, f32 floor_y, f32* difficulty) {
    ib_builder_start(s, b, origin_x, floor_y, *difficulty);
    ib_author(module, b);
    i32 problem = ib_validate_chunk(b, origin_x, ib_builder_width(b), floor_y, ib_builder_exit_y(b), s->config.pace);
    if (problem && module != IB_MOD_STRAIGHT) {
        s->fallbacks++;
        ib_builder_start(s, b, origin_x, floor_y, 0.0f);
        ib_author(IB_MOD_STRAIGHT, b);
        b->tag_count = 0;
        ib_tag(b, IB_TAG_RECOVERED);
        *difficulty = 0.0f;
        return IB_MOD_STRAIGHT;
    }
    return module;
}

// Appends a built chunk to the state's pools (the pools never overflow, see the capacities).
static void ib_commit_chunk(ib_sim* s, const ib_builder* b, i32 index, i32 biome, i32 module, f32 difficulty) {
    i32 c = s->chunk_count++;
    s->chunk_index[c] = index;
    s->chunk_x[c] = b->origin_x;
    s->chunk_w[c] = ib_builder_width(b);
    s->chunk_floor_y[c] = b->floor_y;
    s->chunk_exit_y[c] = ib_builder_exit_y(b);
    s->chunk_biome[c] = biome;
    s->chunk_module[c] = module;
    s->chunk_difficulty[c] = difficulty;
    s->chunk_tag_count[c] = b->tag_count;
    for (i32 i = 0; i < IB_CHUNK_TAGS; i++) s->chunk_tags[c * IB_CHUNK_TAGS + i] = i < b->tag_count ? b->tags[i] : 0;

    s->chunk_platform_first[c] = s->platform_count;
    s->chunk_platform_count[c] = b->platform_count;
    for (i32 i = 0; i < b->platform_count; i++) {
        const ib_bplat* p = &b->platforms[i];
        i32 k = s->platform_count++;
        s->platform_id[k] = p->id;
        s->platform_x[k] = p->x;
        s->platform_y[k] = p->y;
        s->platform_w[k] = p->w;
        s->platform_h[k] = p->h;
        s->platform_kind[k] = p->kind;
        s->platform_route[k] = p->route;
        s->platform_axis[k] = p->axis;
        s->platform_phase[k] = p->phase;
        s->platform_amp[k] = p->amp;
        s->platform_freq[k] = p->freq;
        s->platform_conveyor[k] = p->conveyor;
        s->platform_collapse_delay[k] = p->collapse_delay;
        s->platform_collapsed[k] = 0;
        s->platform_fall_y[k] = p->y;
        s->platform_fall_v[k] = 0.0f;
        s->platform_touched_at[k] = 0.0f;
        s->platform_bumper_angle[k] = p->bumper_angle;
        s->platform_flash[k] = 0.0f;
    }
    s->chunk_hazard_first[c] = s->hazard_count;
    s->chunk_hazard_count[c] = b->hazard_count;
    for (i32 i = 0; i < b->hazard_count; i++) {
        const ib_bhaz* h = &b->hazards[i];
        i32 k = s->hazard_count++;
        s->hazard_id[k] = h->id;
        s->hazard_kind[k] = h->kind;
        s->hazard_x[k] = h->x;
        s->hazard_y[k] = h->y;
        s->hazard_w[k] = h->w;
        s->hazard_h[k] = h->h;
        s->hazard_phase[k] = h->phase;
        s->hazard_freq[k] = h->freq;
        s->hazard_amp[k] = h->amp;
        s->hazard_speed[k] = h->speed;
        s->hazard_close_call[k] = 0;
        s->hazard_resolved[k] = 0;
    }
    s->chunk_enemy_first[c] = s->enemy_count;
    s->chunk_enemy_count[c] = b->enemy_count;
    for (i32 i = 0; i < b->enemy_count; i++) {
        const ib_benemy* e = &b->enemies[i];
        i32 k = s->enemy_count++;
        s->enemy_id[k] = e->id;
        s->enemy_kind[k] = e->kind;
        s->enemy_x[k] = e->x;
        s->enemy_y[k] = e->y;
        s->enemy_r[k] = e->r;
        s->enemy_origin_x[k] = e->x;
        s->enemy_origin_y[k] = e->y;
        s->enemy_amp[k] = e->amp;
        s->enemy_freq[k] = e->freq;
        s->enemy_phase[k] = e->phase;
        s->enemy_flash[k] = 0.0f;
        s->enemy_cooldown[k] = 0.0f;
    }
    s->chunk_pickup_first[c] = s->pickup_count;
    s->chunk_pickup_count[c] = b->pickup_count;
    for (i32 i = 0; i < b->pickup_count; i++) {
        const ib_bpickup* p = &b->pickups[i];
        i32 k = s->pickup_count++;
        s->pickup_id[k] = p->id;
        s->pickup_kind[k] = p->kind;
        s->pickup_x[k] = p->x;
        s->pickup_y[k] = p->y;
        s->pickup_taken[k] = 0;
        s->pickup_value[k] = p->value;
        s->pickup_bob[k] = p->bob;
    }
    s->chunk_zone_first[c] = s->zone_count;
    s->chunk_zone_count[c] = b->zone_count;
    for (i32 i = 0; i < b->zone_count; i++) {
        const ib_bzone* z = &b->zones[i];
        i32 k = s->zone_count++;
        s->zone_id[k] = z->id;
        s->zone_kind[k] = z->kind;
        s->zone_x[k] = z->x;
        s->zone_y[k] = z->y;
        s->zone_w[k] = z->w;
        s->zone_h[k] = z->h;
        s->zone_vx[k] = z->vx;
        s->zone_vy[k] = z->vy;
        s->zone_grav_mul[k] = z->grav_mul;
    }
    s->chunk_sign_first[c] = s->sign_count;
    s->chunk_sign_count[c] = b->sign_count;
    for (i32 i = 0; i < b->sign_count; i++) {
        i32 k = s->sign_count++;
        s->sign_x[k] = b->signs[i].x;
        s->sign_y[k] = b->signs[i].y;
        s->sign_text[k] = b->signs[i].text;
    }
}

static void ib_shift_f32(f32* a, i32 count, i32 by) { for (i32 i = by; i < count; i++) a[i - by] = a[i]; }
static void ib_shift_i32(i32* a, i32 count, i32 by) { for (i32 i = by; i < count; i++) a[i - by] = a[i]; }

// Drops the first `drop` chunks and their pool entries (the pools are ordered by chunk, so this is
// a prefix of every pool).
static void ib_cull_chunks(ib_sim* s, i32 drop) {
    if (drop <= 0) return;
    i32 last = drop - 1;
    i32 pd = s->chunk_platform_first[last] + s->chunk_platform_count[last];
    i32 hd = s->chunk_hazard_first[last] + s->chunk_hazard_count[last];
    i32 ed = s->chunk_enemy_first[last] + s->chunk_enemy_count[last];
    i32 kd = s->chunk_pickup_first[last] + s->chunk_pickup_count[last];
    i32 zd = s->chunk_zone_first[last] + s->chunk_zone_count[last];
    i32 sd = s->chunk_sign_first[last] + s->chunk_sign_count[last];

    i32 n = s->platform_count;
    ib_shift_i32(s->platform_id, n, pd); ib_shift_f32(s->platform_x, n, pd); ib_shift_f32(s->platform_y, n, pd);
    ib_shift_f32(s->platform_w, n, pd); ib_shift_f32(s->platform_h, n, pd); ib_shift_i32(s->platform_kind, n, pd);
    ib_shift_i32(s->platform_route, n, pd); ib_shift_i32(s->platform_axis, n, pd); ib_shift_f32(s->platform_phase, n, pd);
    ib_shift_f32(s->platform_amp, n, pd); ib_shift_f32(s->platform_freq, n, pd); ib_shift_f32(s->platform_conveyor, n, pd);
    ib_shift_f32(s->platform_collapse_delay, n, pd); ib_shift_i32(s->platform_collapsed, n, pd); ib_shift_f32(s->platform_fall_y, n, pd);
    ib_shift_f32(s->platform_fall_v, n, pd); ib_shift_f32(s->platform_touched_at, n, pd); ib_shift_f32(s->platform_bumper_angle, n, pd);
    ib_shift_f32(s->platform_flash, n, pd);
    s->platform_count -= pd;

    n = s->hazard_count;
    ib_shift_i32(s->hazard_id, n, hd); ib_shift_i32(s->hazard_kind, n, hd); ib_shift_f32(s->hazard_x, n, hd);
    ib_shift_f32(s->hazard_y, n, hd); ib_shift_f32(s->hazard_w, n, hd); ib_shift_f32(s->hazard_h, n, hd);
    ib_shift_f32(s->hazard_phase, n, hd); ib_shift_f32(s->hazard_freq, n, hd); ib_shift_f32(s->hazard_amp, n, hd);
    ib_shift_f32(s->hazard_speed, n, hd); ib_shift_i32(s->hazard_close_call, n, hd); ib_shift_i32(s->hazard_resolved, n, hd);
    s->hazard_count -= hd;

    n = s->enemy_count;
    ib_shift_i32(s->enemy_id, n, ed); ib_shift_i32(s->enemy_kind, n, ed); ib_shift_f32(s->enemy_x, n, ed);
    ib_shift_f32(s->enemy_y, n, ed); ib_shift_f32(s->enemy_r, n, ed); ib_shift_f32(s->enemy_origin_x, n, ed);
    ib_shift_f32(s->enemy_origin_y, n, ed); ib_shift_f32(s->enemy_amp, n, ed); ib_shift_f32(s->enemy_freq, n, ed);
    ib_shift_f32(s->enemy_phase, n, ed); ib_shift_f32(s->enemy_flash, n, ed); ib_shift_f32(s->enemy_cooldown, n, ed);
    s->enemy_count -= ed;

    n = s->pickup_count;
    ib_shift_i32(s->pickup_id, n, kd); ib_shift_i32(s->pickup_kind, n, kd); ib_shift_f32(s->pickup_x, n, kd);
    ib_shift_f32(s->pickup_y, n, kd); ib_shift_i32(s->pickup_taken, n, kd); ib_shift_f32(s->pickup_value, n, kd);
    ib_shift_f32(s->pickup_bob, n, kd);
    s->pickup_count -= kd;

    n = s->zone_count;
    ib_shift_i32(s->zone_id, n, zd); ib_shift_i32(s->zone_kind, n, zd); ib_shift_f32(s->zone_x, n, zd);
    ib_shift_f32(s->zone_y, n, zd); ib_shift_f32(s->zone_w, n, zd); ib_shift_f32(s->zone_h, n, zd);
    ib_shift_f32(s->zone_vx, n, zd); ib_shift_f32(s->zone_vy, n, zd); ib_shift_f32(s->zone_grav_mul, n, zd);
    s->zone_count -= zd;

    n = s->sign_count;
    ib_shift_f32(s->sign_x, n, sd); ib_shift_f32(s->sign_y, n, sd); ib_shift_i32(s->sign_text, n, sd);
    s->sign_count -= sd;

    n = s->chunk_count;
    ib_shift_i32(s->chunk_index, n, drop); ib_shift_f32(s->chunk_x, n, drop); ib_shift_f32(s->chunk_w, n, drop);
    ib_shift_f32(s->chunk_floor_y, n, drop); ib_shift_f32(s->chunk_exit_y, n, drop); ib_shift_i32(s->chunk_biome, n, drop);
    ib_shift_i32(s->chunk_module, n, drop); ib_shift_f32(s->chunk_difficulty, n, drop); ib_shift_i32(s->chunk_tag_count, n, drop);
    for (i32 i = drop * IB_CHUNK_TAGS; i < n * IB_CHUNK_TAGS; i++) s->chunk_tags[i - drop * IB_CHUNK_TAGS] = s->chunk_tags[i];
    ib_shift_i32(s->chunk_platform_first, n, drop); ib_shift_i32(s->chunk_platform_count, n, drop);
    ib_shift_i32(s->chunk_hazard_first, n, drop); ib_shift_i32(s->chunk_hazard_count, n, drop);
    ib_shift_i32(s->chunk_enemy_first, n, drop); ib_shift_i32(s->chunk_enemy_count, n, drop);
    ib_shift_i32(s->chunk_pickup_first, n, drop); ib_shift_i32(s->chunk_pickup_count, n, drop);
    ib_shift_i32(s->chunk_zone_first, n, drop); ib_shift_i32(s->chunk_zone_count, n, drop);
    ib_shift_i32(s->chunk_sign_first, n, drop); ib_shift_i32(s->chunk_sign_count, n, drop);
    s->chunk_count -= drop;
    for (i32 c = 0; c < s->chunk_count; c++) {
        s->chunk_platform_first[c] -= pd;
        s->chunk_hazard_first[c] -= hd;
        s->chunk_enemy_first[c] -= ed;
        s->chunk_pickup_first[c] -= kd;
        s->chunk_zone_first[c] -= zd;
        s->chunk_sign_first[c] -= sd;
    }
    // The tail of every pool is left as it was: entries past a count are never read, and the
    // state hash still covers them deterministically.
}

// ---------------------------------------------------------------- choosing chunks
static f32 ib_difficulty_for(const ib_sim* s, f32 meter, i32 index) {
    if (s->config.tutorial && index < 3) return 0.0f;
    f32 base = bmf_fminf(1.0f, meter / 4600.0f);
    f32 wave = 0.5f + 0.5f * bmf_sinf((f32)index * 0.85f);
    f32 d = (base * 0.72f + wave * 0.38f) * IB_PACES[s->config.pace].diff;
    if (index % 6 == 4) d *= 0.34f;
    i32 open = ib_bit_count(ib_live_unlocks(s));
    if (open <= 1) d = bmf_fminf(d, 0.4f);
    if (s->relief > 0) d *= 0.38f;
    return bmf_fmaxf(0.0f, bmf_fminf(1.0f, d));
}

static b32 ib_recent_has(const ib_sim* s, i32 module) {
    for (i32 i = 0; i < s->recent_count; i++) if (s->recent_modules[i] == module) return 1;
    return 0;
}

static b32 ib_allowed(i32 id, f32 meter, i32 index) {
    b32 opener = id == IB_MOD_STRAIGHT || id == IB_MOD_GAPS || id == IB_MOD_TUTORIAL0 || id == IB_MOD_TUTORIAL1 || id == IB_MOD_TUTORIAL2;
    if (index < 4 && !opener) return 0;
    b32 late = id == IB_MOD_ICE || id == IB_MOD_WALLS || id == IB_MOD_ZIGZAG || id == IB_MOD_CHASM || id == IB_MOD_PURSUIT ||
               id == IB_MOD_CRUSHER || id == IB_MOD_LASERS || id == IB_MOD_COLLAPSE || id == IB_MOD_FLIP;
    if (meter < 220.0f && late) return 0;
    return 1;
}

static i32 ib_pick_module(ib_sim* s, f32 meter, i32 index, i32 biome) {
    if (s->config.tutorial && biome == IB_BIOME_MEADOW && index == 0) return IB_MOD_TUTORIAL0;
    if (s->config.tutorial && biome == IB_BIOME_MEADOW && index == 1) return IB_MOD_TUTORIAL1;
    if (s->config.tutorial && biome == IB_BIOME_MEADOW && index == 2) return IB_MOD_TUTORIAL2;
    i32 pool[IB_POOL_MAX];
    i32 n = 0;
    for (i32 i = 0; i < IB_POOL_SIZE[biome]; i++) {
        i32 id = IB_POOLS[biome][i];
        if (!ib_recent_has(s, id) && ib_allowed(id, meter, index)) pool[n++] = id;
    }
    if (n == 0) {
        pool[0] = IB_MOD_STRAIGHT;
        pool[1] = IB_MOD_GAPS;
        n = 2;
    }
    // chance(0.055): next() < 0.055 exactly, as u32 < 0.055 * 2^32 = 236223201.28.
    if (meter > 280.0f && ib_rng_next_u32(&s->world_rng) < 236223202u && !ib_recent_has(s, IB_MOD_SHRINE) && biome != IB_BIOME_INFERNO)
        return IB_MOD_SHRINE;
    return pool[ib_rng_index(&s->world_rng, n)];
}

static void ib_push_recent(ib_sim* s, i32 module) {
    if (s->recent_count == IB_RECENT_MODULES) {
        for (i32 i = 1; i < IB_RECENT_MODULES; i++) s->recent_modules[i - 1] = s->recent_modules[i];
        s->recent_count--;
    }
    s->recent_modules[s->recent_count++] = module;
}

static void ib_enter_biome(ib_sim* s, i32 biome) {
    if (s->biome == biome) return;
    s->biome = biome;
    s->visited |= 1u << biome;
    ib_banner(s, IB_BANNER_BIOME, biome);
    s->events |= IB_EVENT_BIOME;
}

// The practice yard (generator.ts buildPractice): one chunk with every basic lesson, a loop pickup
// at the end; falls return the ball to the start (ib_lethal). Validated at the Relaxed pace.
static void ib_build_practice(ib_sim* s, ib_builder* b) {
    ib_builder_start(s, b, 0.0f, 0.0f, 0.0f);
    ib_tag(b, IB_TAG_STEER);
    ib_bplat* a = ib_safe_normal(b, 280, 0, 0);
    ib_place_sign(b, a->x + 20.0f, a->y - 80.0f, IB_SIGN_PRACTICE);
    ib_safe_normal(b, 180, 100, -70);
    ib_safe_normal(b, 180, 90, 0);
    ib_bplat* ice = ib_safe(b, 260, 70, 0, IB_PLAT_ICE, 0);
    ib_place_sign(b, ice->x, ice->y - 70.0f, IB_SIGN_ICE);
    ib_safe_normal(b, 240, 40, 0);
    ib_bplat* pad = ib_safe_normal(b, 320, 80, 0);
    ib_enemy(b, IB_ENEMY_HOPPER, pad->x + pad->w / 2.0f, pad->y - 18.0f, 40);
    ib_place_sign(b, pad->x, pad->y - 70.0f, IB_SIGN_HOPPER);
    ib_bplat* w1 = ib_safe_normal(b, 180, 80, 0);
    ib_wall(b, w1->x + w1->w + 16.0f, w1->y - 200.0f, 210);
    ib_safe_normal(b, 180, 70, 0);
    ib_safe(b, 160, 80, 0, IB_PLAT_SUPER, 0);
    ib_safe_normal(b, 200, 100, -60);
    ib_bplat* end = ib_safe_normal(b, 240, 80, 0);
    ib_pickup(b, IB_PICK_LOOP, end->x + end->w / 2.0f, end->y - 40.0f, 1);
    ib_place_sign(b, end->x, end->y - 70.0f, IB_SIGN_LOOP);
    ib_close(b);
    if (ib_validate_chunk(b, 0.0f, ib_builder_width(b), 0.0f, ib_builder_exit_y(b), IB_PACE_RELAXED)) {
        ib_builder_start(s, b, 0.0f, 0.0f, 0.0f);
        ib_author(IB_MOD_STRAIGHT, b);
    }
}

// generator.ts appendChunk: the next chunk after the last one. Every 820 m segment past 480 m
// brings a biome change (a 'bridge' chunk) or a fork the player picks at forkX. Returns 0 when
// nothing was appended.
static b32 ib_append_chunk(ib_sim* s) {
    if (s->config.practice) {
        if (s->chunk_count > 0) return 0;
        ib_builder yard;
        ib_build_practice(s, &yard);
        ib_commit_chunk(s, &yard, 0, IB_BIOME_MEADOW, IB_MOD_PRACTICE, 0.0f);
        s->serial++;
        return 1;
    }
    if (s->pending_fork_count > 0 || s->choice_kind != IB_CHOICE_NONE) return 0;
    if (s->chunk_count == IB_MAX_CHUNKS) {
        s->chunk_overflows++;
        return 0;
    }
    b32 has_prev = s->chunk_count > 0;
    i32 prev = s->chunk_count - 1;
    f32 origin_x = has_prev ? s->chunk_x[prev] + s->chunk_w[prev] - 22.0f : 0.0f;
    f32 floor_y = has_prev ? s->chunk_exit_y[prev] : 0.0f;
    i32 index = s->serial++;
    f32 meter = bmf_fmaxf(0.0f, (origin_x - s->start_x) / IB_PX_PER_METER);
    i32 seg = bmf_f32_to_i32(bmf_floorf(meter / IB_SEGMENT));
    ib_builder b;

    if (has_prev && seg > s->segment && meter > 480.0f && !(s->config.tutorial && index < 3)) {
        s->segment = seg;
        // planTransition (generator.ts:685-701).
        if (meter >= 500.0f) {
            u32 open = ib_live_unlocks(s);
            u32 fresh = open & ~(1u << IB_BIOME_MEADOW) & ~s->visited;
            if (fresh) {
                i32 biome = __builtin_ctz(fresh);
                f32 difficulty = 0.08f;
                i32 module = ib_build(s, &b, IB_MOD_BRIDGE, origin_x, floor_y, &difficulty);
                ib_commit_chunk(s, &b, index, s->biome, module, difficulty);
                ib_enter_biome(s, biome);
                ib_push_recent(s, IB_MOD_BRIDGE);
                return 1;
            }
            if (ib_bit_count(open) >= 3 && s->segment % 2 == 0) {
                i32 bag[IB_BIOME_COUNT];
                i32 bag_count = 0;
                for (i32 i = 0; i < IB_BIOME_COUNT; i++) if (((open >> i) & 1u) && i != s->biome) bag[bag_count++] = i;
                i32 pick[3];
                i32 pick_count = 0;
                pick[pick_count++] = s->biome;
                while (pick_count < 3 && bag_count > 0) {
                    i32 at = ib_rng_index(&s->world_rng, bag_count);
                    pick[pick_count++] = bag[at];
                    for (i32 i = at + 1; i < bag_count; i++) bag[i - 1] = bag[i];
                    bag_count--;
                }
                if (pick_count >= 2) {
                    f32 difficulty = 0.08f;
                    i32 module = ib_build(s, &b, IB_MOD_BRIDGE, origin_x, floor_y, &difficulty);
                    ib_commit_chunk(s, &b, index, s->biome, module, difficulty);
                    s->pending_fork_count = pick_count;
                    for (i32 i = 0; i < pick_count; i++) s->pending_fork[i] = pick[i];
                    s->fork_x = origin_x + 160.0f;
                    ib_push_recent(s, IB_MOD_BRIDGE);
                    return 1;
                }
            }
        }
    }

    f32 difficulty = ib_difficulty_for(s, meter, index);
    i32 module = ib_pick_module(s, meter, index, s->biome);
    if (s->relief > 0 && index > 2) {
        module = IB_MOD_STRAIGHT;
        s->relief--;
    }
    if (s->relief > 0) difficulty = bmf_fminf(difficulty, 0.2f);
    module = ib_build(s, &b, module, origin_x, floor_y, &difficulty);
    ib_commit_chunk(s, &b, index, s->biome, module, difficulty);
    ib_push_recent(s, module);
    return 1;
}

// Keeps the world built `ahead` px in front of the ball and culls chunks 900 px behind it
// (generator.ts:817-830).
static void ib_ensure_chunks(ib_sim* s, f32 ahead) {
    i32 guard = 0;
    while (guard++ < 8) {
        f32 cover = s->chunk_count > 0 ? s->chunk_x[s->chunk_count - 1] + s->chunk_w[s->chunk_count - 1] : 0.0f;
        if (cover > s->ball.x + ahead) break;
        if (s->pending_fork_count > 0 || s->choice_kind != IB_CHOICE_NONE) break;
        if (!ib_append_chunk(s)) break;
    }
    f32 keep = s->ball.x - 900.0f;
    if (s->chunk_count > 3 && s->chunk_x[0] + s->chunk_w[0] < keep) {
        i32 drop = 0;
        while (drop < s->chunk_count && s->chunk_x[drop] + s->chunk_w[drop] < keep) drop++;
        ib_cull_chunks(s, drop);
    }
}
