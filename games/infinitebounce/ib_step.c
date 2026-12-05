// games/infinitebounce/ib_step.c: one fixed step of the simulation, run creation, upgrade and
// fork choices and the autopilot (port of sim/step.ts, sim/create.ts, sim/choices.ts and
// sim/autopilot.ts, task 1B-51 stage A). Included by game.c after ib_gen.c.
//
// Left out of the step on purpose (presentation, noted for later stages): hitstop (Game.ts drains
// it with the real frame time) and the ghost samples (meta: the personal-best ghost). The event
// list is reduced to the bits in `events` (the camera's trauma) and the last banner (the HUD).
// bmf-lint: sim

// ---------------------------------------------------------------- materials (step.ts:25-44)
typedef struct ib_material { f32 bounce, min, max, keep; } ib_material;

static ib_material ib_material_of(i32 kind) {
    switch (kind) {
    case IB_PLAT_SUPER: return (ib_material){ 1.16f, 1.08f, 1.12f, 0.996f };
    case IB_PLAT_WEAK: return (ib_material){ 0.58f, 0.66f, 0.75f, 0.98f };
    case IB_PLAT_STICKY: return (ib_material){ 0.4f, 0.45f, 0.55f, 0.62f };
    case IB_PLAT_ICE: return (ib_material){ 0.9f, 0.92f, 1.0f, 1.0f };
    case IB_PLAT_CLOUD: return (ib_material){ 0.84f, 0.88f, 0.96f, 0.99f };
    case IB_PLAT_LAUNCH: return (ib_material){ 1.0f, 1.18f, 1.22f, 1.0f };
    case IB_PLAT_BUMPER: return (ib_material){ 0.72f, 0.85f, 1.0f, 0.95f };
    default: return (ib_material){ 1.0f, 1.0f, 1.0f, 0.993f };
    }
}

static f32 ib_mult(const ib_sim* s) { return bmf_fminf(3.0f, 1.0f + s->chain * 0.05f) * s->mods.score; }

// A skilled action feeds the flow chain (step.ts:46-48 and skill()).
static void ib_skill(ib_sim* s) {
    s->chain += 1.0f;
    s->flow_idle = 0.0f;
    s->flow = bmf_fminf(100.0f, s->flow + 15.0f);
    if (s->chain > s->stats.max_chain) s->stats.max_chain = s->chain;
    static const i32 marks[4] = { 8, 16, 28, 42 };
    for (i32 i = 0; i < 4; i++) {
        if (s->chain >= (f32)marks[i] && s->milestone_chain < marks[i]) {
            s->milestone_chain = marks[i];
            ib_banner(s, IB_BANNER_FLOW, bmf_f32_to_i32(bmf_floorf(s->chain)));
            s->events |= IB_EVENT_FLOW;
        }
    }
}

static i32 ib_flavor(const ib_sim* s, i32 id) {
    if (id != IB_DEATH_FALLEN) return id;
    f32 speed = bmf_fabsf(s->ball.vx);
    f32 max_v = IB_MAX_VX * s->mods.max_vx;
    if (speed > max_v * 0.8f) return IB_DEATH_OVERSPEED;
    if (speed < 140.0f && s->low_speed_time > 0.45f) return IB_DEATH_LOST;
    return IB_DEATH_FALLEN;
}

static f32 ib_g_sign_of(f32 g) { return g >= 0.0f ? 1.0f : -1.0f; }

static void ib_respawn(ib_sim* s) {
    f32 floor = s->chunk_count > 0 ? s->chunk_floor_y[0] : 0.0f;
    s->ball.x = s->start_x + 40.0f;
    s->ball.y = floor - 78.0f;
    s->ball.vx = 180.0f;
    s->ball.vy = -360.0f;
    s->invuln = 0.7f;
    s->stuck = 0.0f;
    s->respawns++;
    s->events |= IB_EVENT_RESPAWN;
}

static void ib_lethal(ib_sim* s, i32 id, f32 g_sign) {
    if (s->dead || s->grace > 0.0f || s->invuln > 0.0f) return;
    b32 hazard = id == IB_DEATH_SPIKES || id == IB_DEATH_COLLISION || id == IB_DEATH_CRUSHED || id == IB_DEATH_LASER ||
                 id == IB_DEATH_LAVA || id == IB_DEATH_SWEEP;
    if (hazard && s->shield > 0) {
        s->shield -= 1;
        s->invuln = 0.95f;
        s->ball.vy = -g_sign * IB_MIN_BOUNCE * 0.85f;
        s->ball.vx *= 0.45f;
        ib_banner(s, IB_BANNER_SHIELD, 0);
        s->events |= IB_EVENT_SHIELD;
        return;
    }
    if (s->config.practice) {
        ib_respawn(s);
        return;
    }
    s->dead = 1;
    s->death = ib_flavor(s, id);
    s->events |= IB_EVENT_DEATH;
}

static void ib_try_dash(ib_sim* s, const ib_input* controls, f32 g_sign) {
    if (s->dash_charges <= 0 || s->dash_cd > 0.0f) return;
    ib_ball* b = &s->ball;
    s->dash_charges -= 1;
    s->dash_cd = IB_DASH_CD * s->mods.dash_cd;
    f32 dir_x = bmf_fabsf(controls->x) > 0.16f ? ib_sign(controls->x) : ib_sign(b->vx != 0.0f ? b->vx : 1.0f);
    f32 dir_y = controls->y < -0.45f ? -1.0f : 0.0f;
    f32 impulse = IB_DASH_IMPULSE * s->mods.dash_impulse;
    b->vx += dir_x * impulse;
    if (dir_y < 0.0f) b->vy += -g_sign * (IB_DASH_UP + impulse * 0.25f);
    if (s->config.core == IB_CORE_VOLATILE) b->vy += -g_sign * 140.0f;
    f32 cap = IB_MAX_VX * s->mods.max_vx * 1.12f;
    if (bmf_fabsf(b->vx) > cap) b->vx = ib_sign(b->vx) * cap;
    s->dash_timer = IB_DASH_TIME;
    s->stats.dashes += 1;
    s->events |= IB_EVENT_DASH;
}

static void ib_try_grav(ib_sim* s) {
    if (!s->config.gravity_ability) return;
    if (s->grav_cd > 0.0f || s->grav_timer > 0.0f) return;
    s->grav_timer = 3.1f;
    s->grav_cd = 7.4f;
    ib_banner(s, IB_BANNER_GRAVITY, 0);
}

static void ib_place_enemy(ib_sim* s, i32 e, f32 time) {
    f32 origin_x = s->enemy_origin_x[e], origin_y = s->enemy_origin_y[e];
    f32 phase = s->enemy_phase[e], freq = s->enemy_freq[e], amp = s->enemy_amp[e];
    if (s->enemy_kind[e] == IB_ENEMY_HOPPER) {
        s->enemy_x[e] = origin_x + bmf_sinf(time * freq + phase) * amp;
        s->enemy_y[e] = origin_y + bmf_fabsf(bmf_sinf(time * 6.0f + phase)) * -3.0f;
    } else if (s->enemy_kind[e] == IB_ENEMY_WISP) {
        s->enemy_x[e] = origin_x + bmf_sinf(time * freq + phase) * amp;
        s->enemy_y[e] = origin_y + bmf_sinf(time * freq * 1.4f + phase) * 18.0f;
    } else {
        s->enemy_x[e] = origin_x + bmf_sinf(time * 0.7f + phase) * amp;
        s->enemy_y[e] = origin_y;
    }
}

// True when chunk c lies outside [x - behind, x + ahead] (the original's per-chunk range skips).
static b32 ib_chunk_out(const ib_sim* s, i32 c, f32 x, f32 behind, f32 ahead) {
    return s->chunk_x[c] > x + ahead || s->chunk_x[c] + s->chunk_w[c] < x - behind;
}

static f32 ib_gravity_at(const ib_sim* s) {
    f32 g = IB_GRAVITY * s->mods.gravity;
    const ib_ball* b = &s->ball;
    for (i32 c = 0; c < s->chunk_count; c++) {
        if (ib_chunk_out(s, c, b->x, 200.0f, 200.0f)) continue;
        i32 end = s->chunk_zone_first[c] + s->chunk_zone_count[c];
        for (i32 z = s->chunk_zone_first[c]; z < end; z++) {
            if (b->x < s->zone_x[z] || b->x > s->zone_x[z] + s->zone_w[z] || b->y < s->zone_y[z] || b->y > s->zone_y[z] + s->zone_h[z]) continue;
            if (s->zone_kind[z] == IB_ZONE_LOWGRAV) g *= s->zone_grav_mul[z];
            if (s->zone_kind[z] == IB_ZONE_FLIPGRAV) g *= -1.0f;
        }
    }
    if (s->grav_timer > 0.0f) g *= -1.0f;
    return g;
}

static bmf_v2 ib_zone_accel(const ib_sim* s) {
    f32 x = s->config.mutator == IB_MUTATOR_TAILWIND ? 78.0f : 0.0f;
    f32 y = 0.0f;
    const ib_ball* b = &s->ball;
    for (i32 c = 0; c < s->chunk_count; c++) {
        if (ib_chunk_out(s, c, b->x, 240.0f, 240.0f)) continue;
        i32 end = s->chunk_zone_first[c] + s->chunk_zone_count[c];
        for (i32 z = s->chunk_zone_first[c]; z < end; z++) {
            if (b->x < s->zone_x[z] || b->x > s->zone_x[z] + s->zone_w[z] || b->y < s->zone_y[z] || b->y > s->zone_y[z] + s->zone_h[z]) continue;
            if (s->zone_kind[z] == IB_ZONE_WIND) x += s->zone_vx[z];
            if (s->zone_kind[z] == IB_ZONE_UPDRAFT) y += s->zone_vy[z];
            if (s->zone_kind[z] == IB_ZONE_GLIDE && bmf_fabsf(b->vx) > 300.0f) x += (280.0f * ib_sign(b->vx) - b->vx) * 1.6f;
        }
        i32 pend = s->chunk_platform_first[c] + s->chunk_platform_count[c];
        for (i32 p = s->chunk_platform_first[c]; p < pend; p++) {
            if (s->platform_kind[p] != IB_PLAT_MAGNETIC) continue;
            ib_rect rect = ib_platform_rect(s, p, s->time);
            f32 dx = rect.x + rect.w / 2.0f - b->x;
            f32 dy = rect.y - b->y;
            f32 d = ib_hypot(dx, dy);
            if (d < 160.0f && d > 10.0f) {
                f32 pull = 480.0f * (0.4f + s->mods.magnet);
                x += (dx / d) * pull;
                y += (dy / d) * pull;
            }
        }
    }
    return bmf_v2_make(x, y);
}

static void ib_apply_floor(ib_sim* s, const ib_contact* c, const ib_input* controls, f32 g_sign, f32 dt) {
    ib_ball* b = &s->ball;
    i32 p = c->platform;
    i32 kind = s->platform_kind[p];
    ib_rect rect = c->rect;
    b->y = g_sign > 0.0f ? rect.y - b->r - 0.2f : rect.y + rect.h + b->r + 0.2f;
    f32 impact = bmf_fabsf(b->vy);
    ib_material mat = ib_material_of(kind);
    f32 min_b = IB_MIN_BOUNCE * mat.min * s->mods.min_bounce;
    f32 max_b = IB_MAX_BOUNCE * mat.max * s->mods.max_bounce;
    f32 out = impact * IB_RESTITUTION * mat.bounce * s->mods.bounce;
    if (controls->brake && kind != IB_PLAT_LAUNCH) out *= 0.86f;
    if (kind == IB_PLAT_LAUNCH) out = max_b;
    out = ib_clamp(out, min_b, max_b);
    b->vy = -g_sign * out;
    bmf_v2 pv = ib_platform_velocity(s, p, s->time, dt);
    b->vx += ib_clamp(pv.x, -360.0f, 360.0f);
    b->vy += ib_clamp(pv.y, -280.0f, 280.0f) * 0.25f;
    if (kind == IB_PLAT_CONVEYOR) b->vx += s->platform_conveyor[p];
    if (kind == IB_PLAT_BUMPER) {
        b->vx += bmf_cosf(s->platform_bumper_angle[p]) * 560.0f;
        b->vy += bmf_sinf(s->platform_bumper_angle[p]) * 640.0f;
    }
    b->vx *= mat.keep * s->mods.friction_keep;
    if (kind == IB_PLAT_STICKY) b->vx *= 0.55f;
    f32 kick = kind == IB_PLAT_ICE ? IB_BOUNCE_KICK * 0.32f : IB_BOUNCE_KICK;
    if (!controls->brake) b->vx += controls->x * kick * s->mods.accel;
    f32 cap = IB_MAX_VX * s->mods.max_vx;
    if (bmf_fabsf(b->vx) > cap) b->vx = ib_sign(b->vx) * cap;
    if (bmf_fabsf(b->vy) > max_b * 1.25f) b->vy = ib_sign(b->vy) * max_b * 1.25f;

    if (kind == IB_PLAT_COLLAPSING && s->platform_touched_at[p] <= 0.0f) {
        s->platform_touched_at[p] = s->time;
        s->platform_fall_y[p] = s->platform_y[p];
    }
    s->platform_flash[p] = 1.0f;
    b->squash = 1.0f;
    b->last_bounce = s->time;
    b->surface = kind;
    s->stats.bounces += 1;

    f32 center = rect.x + rect.w / 2.0f;
    f32 window = ib_clamp(rect.w * 0.16f, 18.0f, 44.0f);
    b32 centered = bmf_fabsf(b->x - center) <= window;
    b32 expert = s->platform_route[p] == IB_ROUTE_EXPERT;
    b32 perfect = centered && impact > 360.0f && impact < 1600.0f && !controls->brake && kind != IB_PLAT_STICKY && kind != IB_PLAT_WEAK && !expert;
    b32 fast = bmf_fabsf(b->vx) > 620.0f && centered;
    s->events |= IB_EVENT_BOUNCE | (perfect ? IB_EVENT_PERFECT : 0u) | (fast ? IB_EVENT_FAST : 0u) |
                 (kind == IB_PLAT_SUPER || kind == IB_PLAT_LAUNCH ? IB_EVENT_SPRING : 0u);
    if (perfect) {
        s->stats.perfects += 1;
        s->score += 28.0f * ib_mult(s);
        ib_skill(s);
    } else if (expert || fast) {
        if (fast && s->mods.heavy_landing) s->score += 36.0f * ib_mult(s);
        ib_skill(s);
    }
}

static void ib_apply_wall(ib_sim* s, const ib_contact* c, const ib_input* controls, f32 g_sign) {
    ib_ball* b = &s->ball;
    f32 incoming = b->vx;
    b->x += c->nx * (bmf_fabsf(c->pen) + 0.75f);
    b32 skirt = s->platform_kind[c->platform] != IB_PLAT_WALL && s->platform_h[c->platform] < 48.0f &&
                ((g_sign > 0.0f && b->y > c->rect.y + 8.0f) || (g_sign < 0.0f && b->y < c->rect.y + c->rect.h - 8.0f));
    if (skirt) {
        b->vx = c->nx * 36.0f;
        return;
    }
    b32 into_wall = c->nx != 0.0f && ib_sign(incoming) == -ib_sign(c->nx);
    if (!into_wall) return;
    b32 skilled = bmf_fabsf(incoming) > 220.0f && controls->x != 0.0f && ib_sign(controls->x) == ib_sign(incoming);
    f32 rest = IB_WALL_RESTITUTION * s->mods.wall * (skilled ? 1.07f : 1.0f);
    b->vx = -incoming * rest + c->nx * (skilled ? IB_WALL_SKILL + s->mods.wall_pop * 0.15f : 16.0f);
    if (skilled) {
        b->vy += -g_sign * (IB_WALL_POP * 0.45f + s->mods.wall_pop * 0.15f);
        s->stats.walls += 1;
        ib_skill(s);
    }
    b->squash = 0.7f;
    b->state = IB_STATE_WALL;
    s->events |= IB_EVENT_WALL | (skilled ? IB_EVENT_WALL_SKILL : 0u);
    s->platform_flash[c->platform] = 1.0f;
}

static void ib_apply_ceil(ib_sim* s, const ib_contact* c) {
    ib_ball* b = &s->ball;
    b->y += c->ny * (bmf_fabsf(c->pen) + 0.5f);
    b->vy *= -0.28f;
}

// The deepest floor, wall and ceiling contacts, resolved separately (step.ts:475-497).
static void ib_collide(ib_sim* s, const ib_input* controls, f32 g_sign, f32 dt) {
    const ib_ball* b = &s->ball;
    ib_contact floor = { 0 }, wall = { 0 }, ceil = { 0 };
    b32 has_floor = 0, has_wall = 0, has_ceil = 0;
    for (i32 c = 0; c < s->chunk_count; c++) {
        if (ib_chunk_out(s, c, b->x, 360.0f, 360.0f)) continue;
        i32 end = s->chunk_platform_first[c] + s->chunk_platform_count[c];
        for (i32 p = s->chunk_platform_first[c]; p < end; p++) {
            if (s->platform_collapsed[p] && s->platform_fall_y[p] > s->platform_y[p] + 240.0f) continue;
            ib_rect rect = ib_platform_rect(s, p, s->time);
            ib_contact hit;
            if (!ib_detect_contact(s, b->x, b->y, b->px, b->py, b->r, b->vy, p, rect, g_sign, &hit)) continue;
            if (hit.face == IB_FACE_FLOOR) {
                if (!has_floor || hit.pen > floor.pen) { floor = hit; has_floor = 1; }
            } else if (hit.face == IB_FACE_WALL) {
                if (!has_wall || hit.pen > wall.pen) { wall = hit; has_wall = 1; }
            } else if (!has_ceil || hit.pen > ceil.pen) {
                ceil = hit;
                has_ceil = 1;
            }
        }
    }
    if (has_floor) ib_apply_floor(s, &floor, controls, g_sign, dt);
    else if (has_ceil) ib_apply_ceil(s, &ceil);
    if (has_wall && (!has_floor || wall.platform != floor.platform)) ib_apply_wall(s, &wall, controls, g_sign);
}

static void ib_enemies(ib_sim* s, const ib_input* controls, f32 g_sign) {
    ib_ball* b = &s->ball;
    for (i32 c = 0; c < s->chunk_count; c++) {
        if (ib_chunk_out(s, c, b->x, 300.0f, 300.0f)) continue;
        i32 end = s->chunk_enemy_first[c] + s->chunk_enemy_count[c];
        for (i32 e = s->chunk_enemy_first[c]; e < end; e++) {
            s->enemy_flash[e] = bmf_fmaxf(0.0f, s->enemy_flash[e] - IB_FIXED_DT * 3.0f);
            s->enemy_cooldown[e] = bmf_fmaxf(0.0f, s->enemy_cooldown[e] - IB_FIXED_DT);
            ib_place_enemy(s, e, s->time);
            f32 dx = b->x - s->enemy_x[e];
            f32 dy = b->y - s->enemy_y[e];
            f32 dist = ib_hypot(dx, dy);
            if (dist == 0.0f) dist = 0.0001f;
            if (dist > b->r + s->enemy_r[e] || s->enemy_cooldown[e] > 0.0f) continue;
            if (s->enemy_kind[e] == IB_ENEMY_SHARD) {
                if (s->dash_timer > 0.0f && s->mods.phase) continue;
                ib_lethal(s, IB_DEATH_COLLISION, g_sign);
                return;
            }
            f32 nx = dx / dist;
            f32 ny = dy / dist;
            if (g_sign > 0.0f) ny = bmf_fminf(ny, -0.82f);
            else ny = bmf_fmaxf(ny, 0.82f);
            f32 len = ib_hypot(nx, ny);
            if (len == 0.0f) len = 1.0f;
            nx /= len;
            ny /= len;
            f32 launch = IB_MIN_BOUNCE * 0.92f * s->mods.enemy_bounce;
            b->x = s->enemy_x[e] + nx * (b->r + s->enemy_r[e] + 1.0f);
            b->y = s->enemy_y[e] + ny * (b->r + s->enemy_r[e] + 1.0f);
            b->vx = nx * bmf_fmaxf(200.0f, bmf_fabsf(b->vx) * 0.85f) + controls->x * 140.0f;
            b->vy = ny * launch;
            s->enemy_cooldown[e] = 0.26f;
            s->enemy_flash[e] = 1.0f;
            b->squash = 0.85f;
            b->last_bounce = s->time;
            s->stats.enemies += 1;
            s->events |= IB_EVENT_ENEMY;
            s->score += 20.0f * ib_mult(s);
            ib_skill(s);
            if (s->mods.enemy_dash && s->dash_cd > 0.0f) s->dash_cd = bmf_fmaxf(0.0f, s->dash_cd - 0.18f);
        }
    }
}

static void ib_hazards(ib_sim* s, f32 g_sign) {
    ib_ball* b = &s->ball;
    b32 phased = s->dash_timer > 0.0f && s->mods.phase;
    for (i32 c = 0; c < s->chunk_count; c++) {
        if (ib_chunk_out(s, c, b->x, 200.0f, 420.0f)) continue;
        i32 end = s->chunk_hazard_first[c] + s->chunk_hazard_count[c];
        for (i32 h = s->chunk_hazard_first[c]; h < end; h++) {
            if (s->hazard_kind[h] == IB_HAZ_SWEEP && s->hazard_phase[h] < 0.0f && b->x > s->chunk_x[c] + 20.0f) s->hazard_phase[h] = s->time + 1.2f;
            b32 hot = 0;
            ib_rect rect = ib_hazard_rect(s, h, s->time, &hot);
            if (s->hazard_kind[h] == IB_HAZ_SWEEP) {
                if (!hot || phased || s->invuln > 0.0f) continue;
                if (b->x < rect.x && b->x > s->hazard_x[h] && b->x < s->hazard_x[h] + s->hazard_amp[h]) {
                    ib_lethal(s, IB_DEATH_SWEEP, g_sign);
                    return;
                }
                continue;
            }
            if (!hot) continue;
            f32 near = ib_dist_point_rect(b->x, b->y, rect);
            if (near < IB_NEAR_DIST && near > 0.5f && !s->hazard_close_call[h] && !s->hazard_resolved[h]) s->hazard_close_call[h] = 1;
            if (b->x > rect.x + rect.w + 20.0f && !s->hazard_resolved[h]) {
                if (s->hazard_close_call[h]) {
                    s->stats.nears += 1;
                    s->events |= IB_EVENT_NEAR;
                    s->score += 32.0f * s->mods.near * ib_mult(s);
                    ib_skill(s);
                }
                s->hazard_resolved[h] = 1;
            }
            if (phased || s->invuln > 0.0f || s->grace > 0.0f) continue;
            if (near <= b->r) {
                i32 kind = s->hazard_kind[h];
                i32 id = kind == IB_HAZ_LASER ? IB_DEATH_LASER : kind == IB_HAZ_CRUSHER ? IB_DEATH_CRUSHED : kind == IB_HAZ_LAVA ? IB_DEATH_LAVA : IB_DEATH_SPIKES;
                ib_lethal(s, id, g_sign);
                return;
            }
        }
    }
}

static void ib_collect(ib_sim* s) {
    ib_ball* b = &s->ball;
    f32 reach = IB_PICKUP_RADIUS + s->mods.magnet * 22.0f;
    for (i32 k = 0; k < s->pickup_count; k++) {   // every chunk, no range test (as the original)
        if (s->pickup_taken[k]) continue;
        if (s->mods.magnet > 0.0f) {
            f32 dx = b->x - s->pickup_x[k];
            f32 dy = b->y - s->pickup_y[k];
            f32 d = ib_hypot(dx, dy);
            f32 pull_r = 80.0f + s->mods.magnet * 70.0f;
            if (d < pull_r && d > 1.0f) {
                f32 step = bmf_fminf(d, 90.0f * IB_FIXED_DT * s->mods.magnet * 3.0f);
                s->pickup_x[k] += (dx / d) * step;
                s->pickup_y[k] += (dy / d) * step;
            }
        }
        if (ib_hypot(b->x - s->pickup_x[k], b->y - s->pickup_y[k]) > reach) continue;
        s->pickup_taken[k] = 1;
        s->stats.pickups += 1;
        s->events |= IB_EVENT_PICKUP;
        s->last_pickup_kind = s->pickup_kind[k];
        s->last_pickup_value = s->pickup_value[k];
        i32 kind = s->pickup_kind[k];
        if (kind == IB_PICK_GEM) s->score += s->pickup_value[k] * ib_mult(s);
        else if (kind == IB_PICK_ECHO) s->echoes += bmf_f32_to_i32(s->pickup_value[k]);
        else if (kind == IB_PICK_SHIELD) s->shield = bmf_min_i32(3, s->shield + 1);
        else if (kind == IB_PICK_DASH) {
            if (s->dash_charges < s->mods.dash_charges) s->dash_charges += 1;
            else s->dash_cd = 0.0f;
        } else if (kind == IB_PICK_FRAGMENT) {
            i32 id = s->config.fragments + s->fragments_found;
            if (id < IB_FRAGMENT_COUNT) {
                s->fragments_found++;
                ib_banner(s, IB_BANNER_FRAGMENT, id);
            } else {
                s->echoes += 3;
            }
        } else if (kind == IB_PICK_LOOP) {
            ib_respawn(s);
        }
    }
}

// Lessons: the first time the ball enters a chunk with an untaught tag (step.ts lessons()).
static void ib_lessons(ib_sim* s) {
    i32 c = ib_chunk_under(s, s->ball.x);
    if (c < 0 || s->chunk_index[c] == s->inside_chunk) return;
    s->inside_chunk = s->chunk_index[c];
    for (i32 i = 0; i < s->chunk_tag_count[c]; i++) {
        i32 t = s->chunk_tags[c * IB_CHUNK_TAGS + i];
        if (t == IB_TAG_SPLIT) s->stats.saw_split = 1;
        if ((s->seen >> t) & 1u) continue;
        s->seen |= 1u << t;
        if (IB_LESSONS[t]) ib_banner(s, IB_BANNER_LESSON, t);
    }
}

// ---------------------------------------------------------------- choices (sim/choices.ts)
static void ib_roll_upgrade_choice(ib_sim* s) {
    i32 bag[IB_UP_COUNT];
    i32 bag_count = 0;
    for (i32 i = 0; i < IB_UP_COUNT; i++) {
        if ((s->run_upgrades >> i) & 1u) continue;
        if (s->config.mutator == IB_MUTATOR_NODASH && (i == IB_UP_DASH2 || i == IB_UP_DASHFAST || i == IB_UP_PHASE)) continue;
        if (s->config.mutator == IB_MUTATOR_GLASS && i == IB_UP_BARRIER) continue;
        bag[bag_count++] = i;
    }
    s->choice_kind = IB_CHOICE_UPGRADE;
    s->choice_count = 0;
    while (s->choice_count < 3 && bag_count > 0) {
        i32 at = ib_rng_index(&s->run_rng, bag_count);
        s->choice_cards[s->choice_count++] = bag[at];
        for (i32 i = at + 1; i < bag_count; i++) bag[i - 1] = bag[i];
        bag_count--;
    }
}

static void ib_biome_choice(ib_sim* s) {
    s->choice_kind = IB_CHOICE_BIOME;
    s->choice_count = s->pending_fork_count;
    for (i32 i = 0; i < s->pending_fork_count; i++) s->choice_cards[i] = s->pending_fork[i];
}

static void ib_offers(ib_sim* s) {
    if (s->choice_kind != IB_CHOICE_NONE || s->config.practice) return;
    if (s->pending_fork_count > 0 && s->ball.x >= s->fork_x) {
        ib_biome_choice(s);
        return;
    }
    if (s->distance >= s->next_upgrade_at && s->time - s->ball.last_bounce < IB_FIXED_DT * 1.5f && s->distance > 240.0f) {
        s->next_upgrade_at += 680.0f;
        ib_roll_upgrade_choice(s);
    }
}

// Picks card `card` (0..choice_count-1) of the open choice (choices.ts resolveChoice).
static void ib_resolve_choice(ib_sim* s, i32 card) {
    if (s->choice_kind == IB_CHOICE_NONE || card < 0 || card >= s->choice_count) return;
    i32 id = s->choice_cards[card];
    if (s->choice_kind == IB_CHOICE_UPGRADE) {
        s->run_upgrades |= 1u << id;
        if (id == IB_UP_BARRIER) s->shield = bmf_min_i32(3, s->shield + 1);
        if (id == IB_UP_ECHO) s->echoes += 4;
        if (id == IB_UP_BREATH) s->relief += 3;
        s->mods = ib_compute_mods(&s->config, s->run_upgrades);
        if (s->dash_charges > s->mods.dash_charges) s->dash_charges = s->mods.dash_charges;
        else if (id == IB_UP_DASH2) s->dash_charges = bmf_min_i32(s->mods.dash_charges, s->dash_charges + 1);
        s->choice_kind = IB_CHOICE_NONE;
        s->choice_count = 0;
        return;
    }
    s->biome = id;
    s->visited |= 1u << id;
    s->pending_fork_count = 0;
    s->choice_kind = IB_CHOICE_NONE;
    s->choice_count = 0;
    ib_banner(s, IB_BANNER_BIOME, id);
    s->events |= IB_EVENT_BIOME;
    ib_ensure_chunks(s, 2400.0f);
}

// ---------------------------------------------------------------- one fixed step (step.ts:656-798)
static void ib_fixed_step(ib_sim* s, const ib_input* controls) {
    if (s->dead || s->choice_kind != IB_CHOICE_NONE) return;
    f32 dt = IB_FIXED_DT;
    ib_ensure_chunks(s, 2400.0f);
    s->steps++;
    s->time = (f32)s->steps * IB_FIXED_DT;
    s->stats.time = s->time;
    s->grace = bmf_fmaxf(0.0f, s->grace - dt);
    s->invuln = bmf_fmaxf(0.0f, s->invuln - dt);
    s->dash_timer = bmf_fmaxf(0.0f, s->dash_timer - dt);
    s->grav_timer = bmf_fmaxf(0.0f, s->grav_timer - dt);
    if (s->grav_cd > 0.0f) s->grav_cd = bmf_fmaxf(0.0f, s->grav_cd - dt);
    if (s->dash_cd > 0.0f) {
        s->dash_cd = bmf_fmaxf(0.0f, s->dash_cd - dt);
        if (s->dash_cd == 0.0f && s->dash_charges < s->mods.dash_charges) {
            s->dash_charges += 1;
            if (s->dash_charges < s->mods.dash_charges) s->dash_cd = IB_DASH_CD * s->mods.dash_cd;
        }
    }

    ib_ball* b = &s->ball;
    b->px = b->x;
    b->py = b->y;
    b->squash = bmf_fmaxf(0.0f, b->squash - dt * 6.5f);
    b->spin += b->vx * dt * 0.012f;
    b->state = IB_STATE_AIR;

    for (i32 p = 0; p < s->platform_count; p++) {
        if (s->platform_flash[p] > 0.0f) s->platform_flash[p] = bmf_fmaxf(0.0f, s->platform_flash[p] - dt * 3.2f);
        if (s->platform_touched_at[p] > 0.0f && !s->platform_collapsed[p] && s->time >= s->platform_touched_at[p] + s->platform_collapse_delay[p]) {
            s->platform_collapsed[p] = 1;
            s->platform_fall_y[p] = s->platform_y[p];
            s->platform_fall_v[p] = 40.0f;
        }
        if (s->platform_collapsed[p]) {
            s->platform_fall_v[p] += 1700.0f * dt;
            s->platform_fall_y[p] += s->platform_fall_v[p] * dt;
        }
    }

    f32 g = ib_gravity_at(s);
    f32 g_sign = ib_g_sign_of(g);
    if (controls->dash && !s->dash_held) ib_try_dash(s, controls, g_sign);
    s->dash_held = controls->dash;
    if (controls->grav && !s->grav_held) ib_try_grav(s);
    s->grav_held = controls->grav;
    if (controls->brake) s->stats.braked = 1;
    if (bmf_fabsf(controls->x) > 0.18f) s->stats.steered = 1;

    f32 max_v = IB_MAX_VX * s->mods.max_vx;
    f32 speed_norm = ib_clamp(bmf_fabsf(b->vx) / max_v, 0.0f, 1.0f);
    b32 recent = s->time - b->last_bounce < 0.11f;
    f32 accel = (recent ? IB_GROUND_ACCEL : IB_AIR_ACCEL) * s->mods.accel;
    if (!recent) accel *= s->mods.air;
    accel *= (1.0f - speed_norm * 0.42f) * s->mods.control;
    if (controls->x != 0.0f && b->vx != 0.0f && ib_sign(controls->x) != ib_sign(b->vx)) accel *= 1.22f;
    b32 icy = b->surface == IB_PLAT_ICE && s->time - b->last_bounce < 0.22f;
    f32 ax = 0.0f;
    f32 ay = g;
    if (controls->brake) {
        f32 brake = (IB_BRAKE + IB_BRAKE_V * bmf_fabsf(b->vx)) * s->mods.brake * (recent ? 1.0f : IB_AIR_BRAKE) * (icy ? 0.42f : 1.0f);
        ax += -ib_sign(b->vx != 0.0f ? b->vx : 1.0f) * brake;
    } else if (controls->x != 0.0f) {
        ax += controls->x * accel;
    }
    bmf_v2 z = ib_zone_accel(s);
    ax += z.x;
    ay += z.y;
    f32 drag = recent ? IB_DRAG : IB_AIR_DRAG;
    b->vx = (b->vx + ax * dt) * bmf_expf(-drag * dt);
    b->vy += ay * dt;
    if (g_sign > 0.0f && b->vy > IB_MAX_FALL) b->vy = IB_MAX_FALL;
    if (g_sign < 0.0f && b->vy < -IB_MAX_FALL) b->vy = -IB_MAX_FALL;
    if (bmf_fabsf(b->vx) > max_v) b->vx = ib_sign(b->vx) * max_v;
    b->x += b->vx * dt;
    b->y += b->vy * dt;

    if (bmf_fabsf(b->vx) < 14.0f && bmf_fabsf(b->vy) < 14.0f) s->stuck += dt;
    else s->stuck = 0.0f;
    if (s->stuck > 0.45f) {
        b->vy = -g_sign * IB_MIN_BOUNCE;
        s->stuck = 0.0f;
    }

    ib_collide(s, controls, g_sign, dt);
    if (!s->dead) ib_enemies(s, controls, g_sign);
    if (!s->dead) ib_hazards(s, g_sign);
    if (!s->dead) ib_collect(s);

    if (!s->dead && s->grace <= 0.0f && s->invuln <= 0.0f) {
        i32 c = ib_chunk_under(s, b->x);
        f32 floor = c >= 0 ? s->chunk_floor_y[c] : 0.0f;
        if (b->y > floor + IB_KILL_DROP || b->y < floor - 980.0f) ib_lethal(s, IB_DEATH_FALLEN, g_sign);
    }
    if (!ib_finite(b->x) || !ib_finite(b->y)) {
        // Keep NaN and Inf out of the state (R2): the original only flags the death.
        ib_lethal(s, IB_DEATH_FALLEN, g_sign);
        b->x = b->px;
        b->y = b->py;
        b->vx = 0.0f;
        b->vy = 0.0f;
    }

    f32 forward = bmf_fmaxf(0.0f, (b->x - s->start_x) / IB_PX_PER_METER);
    f32 gained = forward - s->distance;
    if (gained > 0.0f) {
        s->score += gained * 10.0f * ib_mult(s);
        s->distance = forward;
        s->stats.distance = forward;
    }
    f32 mps = bmf_fabsf(b->vx) / IB_PX_PER_METER;
    if (mps > s->stats.max_speed) s->stats.max_speed = mps;
    if (mps < 3.0f) s->low_speed_time += dt;
    else s->low_speed_time = 0.0f;
    if (s->distance > s->personal_best && s->personal_best > 40.0f && !s->announced_record) {
        s->announced_record = 1;
        ib_banner(s, IB_BANNER_RECORD, 0);
        s->events |= IB_EVENT_RECORD;
    }

    s->flow_idle += dt;
    f32 grace = IB_CHAIN_GRACE / s->mods.flow_decay;
    if (s->flow_idle > grace && s->chain > 0.0f) {
        s->chain = bmf_fmaxf(0.0f, s->chain - dt * (0.7f + s->chain * 0.12f));
        s->flow = bmf_fmaxf(0.0f, s->flow - dt * 22.0f);
    }

    b32 walled = b->state == IB_STATE_WALL;
    if (s->dash_timer > 0.0f) b->state = IB_STATE_DASH;
    else if (walled) b->state = IB_STATE_WALL;
    else if (controls->brake) b->state = IB_STATE_BRAKE;
    else if (speed_norm > 0.82f) b->state = IB_STATE_CRITICAL;
    else if (speed_norm > 0.56f) b->state = IB_STATE_HIGH;
    else if (bmf_fabsf(controls->x) > 0.2f) b->state = IB_STATE_ACCEL;
    else if (recent) b->state = IB_STATE_STABLE;
    else b->state = IB_STATE_AIR;

    s->ghost_acc += dt;
    if (s->ghost_acc >= 0.1f) {
        s->ghost_acc = 0.0f;
        if (s->ghost_count < IB_GHOST_SAMPLES) {
            s->ghost_t[s->ghost_count] = s->stats.time;
            s->ghost_x[s->ghost_count] = b->x;
            s->ghost_y[s->ghost_count] = b->y;
            s->ghost_count++;
        }
    }

    if (!s->dead) {
        ib_lessons(s);
        ib_offers(s);
    }
}

// ---------------------------------------------------------------- a new run (sim/create.ts)
// Every run starts with the ball here, in the meadow (the presentation snaps its camera to it).
static const f32 IB_START_X = 150.0f;
static const f32 IB_START_Y = -86.0f;

static void ib_create_run(ib_sim* s, const ib_config* config) {
    __builtin_memset(s, 0, sizeof *s);
    s->config = *config;
    s->mods = ib_compute_mods(&s->config, 0);
    s->ball.x = IB_START_X;
    s->ball.y = IB_START_Y;
    s->ball.px = IB_START_X;
    s->ball.py = IB_START_Y;
    s->ball.vx = 210.0f;
    s->ball.vy = 60.0f;
    s->ball.r = IB_RADIUS;
    s->ball.last_bounce = -10.0f;
    s->ball.state = IB_STATE_AIR;
    s->ball.surface = IB_PLAT_NORMAL;
    s->grace = IB_GRACE;
    s->dash_charges = s->mods.dash_charges;
    s->run_rng = config->seed ^ 0x9e3779b9u;
    s->world_rng = config->seed ? config->seed : 1u;
    s->next_id = 1;
    s->death = IB_DEATH_NONE;
    s->biome = IB_BIOME_MEADOW;
    s->visited = (1u << IB_BIOME_MEADOW) | config->visited;
    s->seen = config->seen;
    s->next_upgrade_at = 560.0f;
    s->fork_x = 1e9f;
    s->start_x = s->ball.x;
    s->personal_best = config->personal_best;
    s->inside_chunk = -1;
    ib_ensure_chunks(s, 2800.0f);
}

// ---------------------------------------------------------------- the autopilot (sim/autopilot.ts)
// Cruises the safe route at a readable speed. It does not dash.
enum { IB_AUTOPILOT_PADS = 128 };

static ib_input ib_autopilot(const ib_sim* s) {
    const ib_ball* b = &s->ball;
    ib_rect pads[IB_AUTOPILOT_PADS];
    i32 n = 0;
    for (i32 c = 0; c < s->chunk_count; c++) {
        if (ib_chunk_out(s, c, b->x, 60.0f, 800.0f)) continue;
        i32 end = s->chunk_platform_first[c] + s->chunk_platform_count[c];
        for (i32 p = s->chunk_platform_first[c]; p < end && n < IB_AUTOPILOT_PADS; p++) {
            if (s->platform_route[p] != IB_ROUTE_SAFE || s->platform_kind[p] == IB_PLAT_WALL) continue;
            ib_rect rect = ib_platform_rect(s, p, s->time);
            if (rect.x + rect.w < b->x - 8.0f) continue;
            // Stable insertion by (x, y), like the original's sort.
            i32 j = n++;
            while (j > 0 && (pads[j - 1].x > rect.x || (pads[j - 1].x == rect.x && pads[j - 1].y > rect.y))) {
                pads[j] = pads[j - 1];
                j--;
            }
            pads[j] = rect;
        }
    }
    // upcoming: pads ending past the ball; over: the first upcoming pad the ball is above.
    i32 upcoming[IB_AUTOPILOT_PADS];
    i32 m = 0;
    for (i32 i = 0; i < n; i++) if (pads[i].x + pads[i].w > b->x + 4.0f) upcoming[m++] = i;
    i32 over = -1;
    for (i32 i = 0; i < m && over < 0; i++) {
        ib_rect p = pads[upcoming[i]];
        if (b->x >= p.x - 6.0f && b->x <= p.x + p.w + 6.0f && b->y < p.y + 30.0f) over = upcoming[i];
    }
    i32 next = -1;
    if (over >= 0) {
        for (i32 i = 0; i < m && next < 0; i++) if (pads[upcoming[i]].x > pads[over].x + 6.0f) next = upcoming[i];
    }
    if (next < 0 && m > 0) next = upcoming[0];
    ib_input out = { 0 };
    if (next < 0) {
        out.x = 1.0f;
        return out;
    }

    b32 rising = over >= 0 && pads[next].y < pads[over].y - 18.0f;
    f32 desired = rising ? 340.0f : 300.0f;
    f32 steer = 0.0f;
    b32 brake = 0;
    if (rising && b->x < pads[over].x + pads[over].w * 0.58f) {
        steer = b->vx < 260.0f ? 1.0f : 0.0f;
    } else if (b->vx < desired - 30.0f) {
        steer = 1.0f;
    } else if (b->vx > desired + 45.0f) {
        brake = 1;
    }

    if (b->vy > 240.0f) {
        f32 dy = pads[next].y - (b->y + b->r);
        if (dy > 0.0f && dy < 200.0f) {
            f32 t = ib_clamp(dy / b->vy, 0.04f, 0.55f);
            f32 predict = b->x + b->vx * t;
            if (predict > pads[next].x + pads[next].w - 6.0f) {
                brake = 1;
                steer = 0.0f;
            } else if (predict < pads[next].x + 8.0f) {
                steer = 1.0f;
                brake = 0;
            }
        }
    }
    out.x = steer;
    out.brake = brake;
    return out;
}
