// games/infinitebounce/ib_ui.c: the in-game screens (task 1B-51 stage D; the original's DOM sheets
// in ui/shell.ts). Included by game.c after the state and the run flow.
//
// Every screen is a list of rows (text, section heads, buttons, sliders, toggles, cycles) built
// from the state alone by ib_build_rows, so tick (navigation, taps) and draw see the same layout.
// Rows sit in the touch field (640 x 360 units, the pointer camera): the list starts at
// IB_LIST_TOP, IB_ROW_H per row, IB_LIST_ROWS visible; `menu_scroll` keeps the focused row in view
// and taps on the right edge scroll a page. Keyboard and gamepad: up/down move the focus,
// left/right change sliders and cycles, confirm (Enter, Space, pad A) activates, back (Esc,
// Backspace, pad B) returns.
// bmf-lint: sim

enum { IB_SCREEN_TITLE, IB_SCREEN_PAUSE, IB_SCREEN_RESULTS, IB_SCREEN_WORKSHOP, IB_SCREEN_PROGRESS, IB_SCREEN_PATHS, IB_SCREEN_SETTINGS, IB_SCREEN_COUNT };
enum { IB_ROW_TEXT, IB_ROW_HEAD, IB_ROW_BUTTON, IB_ROW_SLIDER, IB_ROW_TOGGLE, IB_ROW_CYCLE };
enum {
    IB_ACT_NONE, IB_ACT_PLAY, IB_ACT_DAILY, IB_ACT_PRACTICE, IB_ACT_WORKSHOP, IB_ACT_PROGRESS, IB_ACT_PATHS, IB_ACT_SETTINGS,
    IB_ACT_BACK, IB_ACT_RESUME, IB_ACT_RESTART, IB_ACT_END_RUN, IB_ACT_AGAIN, IB_ACT_TITLE, IB_ACT_PACE, IB_ACT_MUTATOR,
    IB_ACT_CORE, IB_ACT_MODULE, IB_ACT_TUNE, IB_ACT_SLOT, IB_ACT_GRAVITY, IB_ACT_TRAIL, IB_ACT_SETTING,
};
enum {
    IB_SET_MUSIC, IB_SET_SFX, IB_SET_SHAKE, IB_SET_FLASH, IB_SET_UI_SCALE, IB_SET_REDUCED_MOTION, IB_SET_COLORBLIND,
    IB_SET_HAPTICS, IB_SET_GHOST, IB_SET_TOUCH, IB_SET_POINTER, IB_SET_COUNT
};
enum { IB_MAX_ROWS = 72, IB_LIST_ROWS = 14 };
static const f32 IB_LIST_TOP = 64.0f, IB_ROW_H = 20.0f, IB_LIST_LEFT = 44.0f, IB_LIST_RIGHT = 596.0f, IB_SCROLL_X = 604.0f;

typedef struct ib_row {
    i32 kind, action, arg;
    b32 dim;                // not affordable or not available
    f32 slider;             // 0..1 for sliders
    char text[100];
    char value[52];
} ib_row;

typedef struct ib_rows {
    i32 count;
    i32 first_focus;        // the row focused when the screen opens
    b32 scroll_all;         // every row takes the focus (long read-only screens scroll with it)
    char title[64];
    char subtitle[120];
    ib_row row[IB_MAX_ROWS];
} ib_rows;

static ib_row* ib_add_row(ib_rows* r, i32 kind, i32 action, i32 arg) {
    if (r->count >= IB_MAX_ROWS) return &r->row[IB_MAX_ROWS - 1];   // never: the longest screen has about 50 rows
    ib_row* row = &r->row[r->count++];
    __builtin_memset(row, 0, sizeof *row);
    row->kind = kind;
    row->action = action;
    row->arg = arg;
    return row;
}

static void ib_add_text(ib_rows* r, const char* text) {
    ib_row* row = ib_add_row(r, IB_ROW_TEXT, IB_ACT_NONE, 0);
    bmf_fmt_buf(row->text, (i32)sizeof row->text, "%s", text);
}

static void ib_add_head(ib_rows* r, const char* text) {
    ib_row* row = ib_add_row(r, IB_ROW_HEAD, IB_ACT_NONE, 0);
    bmf_fmt_buf(row->text, (i32)sizeof row->text, "%s", text);
}

static ib_row* ib_add_button(ib_rows* r, i32 action, i32 arg, const char* text, const char* value) {
    ib_row* row = ib_add_row(r, IB_ROW_BUTTON, action, arg);
    bmf_fmt_buf(row->text, (i32)sizeof row->text, "%s", text);
    bmf_fmt_buf(row->value, (i32)sizeof row->value, "%s", value ? value : "");
    return row;
}

static b32 ib_row_selectable(const ib_rows* r, i32 i) {
    i32 kind = r->row[i].kind;
    return kind >= IB_ROW_BUTTON || (r->scroll_all && kind == IB_ROW_TEXT);
}

// "Rank 3 - Bouncer - 40/230 XP".
static void ib_rank_line(i32 xp, char* out, i32 capacity) {
    ib_rank_info r = ib_rank_of(xp);
    bmf_fmt_buf(out, capacity, "Rank %i - %s - %i/%i XP", r.rank, ib_rank_title(r.rank), r.into, r.need);
}

static void ib_contract_line(const ib_meta* m, i32 k, char* out, i32 capacity) {
    char goal[24], title[96];
    ib_count_text(bmf_f32_to_i32(m->contract_goal[k]), goal, (i32)sizeof goal);
    bmf_fmt_buf(title, (i32)sizeof title, IB_CONTRACTS[m->contract_id[k]].title, goal);
    i32 progress = bmf_f32_to_i32(bmf_floorf(bmf_fminf(m->contract_progress[k], m->contract_goal[k])));
    if (m->contract_done[k]) bmf_fmt_buf(out, capacity, "[x] %s", title);
    else bmf_fmt_buf(out, capacity, "[ ] %s - %i/%i", title, progress, bmf_f32_to_i32(m->contract_goal[k]));
}

static void ib_add_contracts(ib_rows* r, const ib_meta* m, u32 today) {
    char line[100];
    if (today == 0u) {
        ib_add_text(r, "Contracts need today's date (--utc-day in headless runs).");
    } else if (m->contract_day != today || m->contract_count == 0) {
        ib_add_text(r, ib_rank_of(m->xp).rank < IB_CONTRACTS_RANK ? "Daily contracts open at rank 2." : "Today's contracts are dealt at the next run.");
    } else {
        for (i32 k = 0; k < m->contract_count; k++) {
            ib_contract_line(m, k, line, (i32)sizeof line);
            ib_add_text(r, line);
        }
        i32 streak = ib_live_streak(m, today);
        if (streak > 0) {
            bmf_fmt_buf(line, (i32)sizeof line, "Full-board streak: %i day%s", streak, streak == 1 ? "" : "s");
            ib_add_text(r, line);
        }
    }
}

// Challenge `c` at tier `tier`: "Horizon II" and its body with the goal.
static void ib_tier_name(i32 c, i32 tier, char* out, i32 capacity) {
    const ib_challenge_def* def = &IB_CHALLENGES[c];
    if (def->tier_count > 1) bmf_fmt_buf(out, capacity, "%s %s", def->title, IB_NUMERALS[bmf_min_i32(tier, 7)]);
    else bmf_fmt_buf(out, capacity, "%s", def->title);
}

static void ib_challenge_body(i32 c, i32 tier, char* out, i32 capacity) {
    const ib_challenge_def* def = &IB_CHALLENGES[c];
    char goal[24];
    ib_count_text(def->goals[bmf_min_i32(tier, def->tier_count - 1)], goal, (i32)sizeof goal);
    bmf_fmt_buf(out, capacity, def->body, goal);
}

// save.ts goals: up to three next targets for the results screen.
static void ib_add_goals(ib_rows* r, const ib_meta* m, u32 today) {
    static const char* const hints[IB_BIOME_COUNT] = {
        "", "Travel 650m to open the Industrial reach", "Land 10 perfects, or travel 1,600m, to open the Sky",
        "Bank 12 wall bounces, or travel 2,200m, to open Neon", "A single run of 6 wall bounces opens the Caverns",
        "Reach 1,700m after the works to open Inferno", "Travel 2,800m, or learn gravity, to open the Void",
        "A chain of 18 and 2,300m opens the Machine Core", "Find 2 fragments, or travel 3,400m, to open the Cosmic",
        "Travel 4,300m to open the Infinite",
    };
    char line[120];
    i32 count = 0;
    u32 open = ib_unlocked_biomes(m->best_distance, m->life_perfects, m->life_walls, 0, m->best_chain, ib_bit_count(m->fragments), m->visited, m->gravity);
    for (i32 b = 1; b < IB_BIOME_COUNT; b++) {
        if ((open >> b) & 1u) continue;
        bmf_fmt_buf(line, (i32)sizeof line, "- %s", hints[b]);
        ib_add_text(r, line);
        count++;
        break;
    }
    if (today != 0u && m->contract_day == today) {
        for (i32 k = 0; k < m->contract_count; k++) {
            if (m->contract_done[k]) continue;
            char goal[24], title[96];
            ib_count_text(bmf_f32_to_i32(m->contract_goal[k]), goal, (i32)sizeof goal);
            bmf_fmt_buf(title, (i32)sizeof title, IB_CONTRACTS[m->contract_id[k]].title, goal);
            bmf_fmt_buf(line, (i32)sizeof line, "- Contract - %s", title);
            ib_add_text(r, line);
            count++;
            break;
        }
    }
    i32 best = -1;
    f32 best_share = -1.0f;
    for (i32 c = 0; c < IB_CHALLENGE_COUNT; c++) {
        i32 tier = m->challenge_tier[c];
        if (tier >= IB_CHALLENGES[c].tier_count) continue;
        f32 share = m->challenge_progress[c] / (f32)IB_CHALLENGES[c].goals[tier];
        if (share > best_share) {
            best_share = share;
            best = c;
        }
    }
    if (best >= 0 && count < 3) {
        char name[48], body[96], p[24], goal[24];
        i32 tier = m->challenge_tier[best];
        ib_tier_name(best, tier, name, (i32)sizeof name);
        ib_challenge_body(best, tier, body, (i32)sizeof body);
        i32 length = bmf_cstr_len(body);
        if (length > 0 && body[length - 1] == '.') body[length - 1] = 0;
        ib_count_text(bmf_min_i32(bmf_f32_to_i32(bmf_floorf(m->challenge_progress[best])), IB_CHALLENGES[best].goals[tier]), p, (i32)sizeof p);
        ib_count_text(IB_CHALLENGES[best].goals[tier], goal, (i32)sizeof goal);
        bmf_fmt_buf(line, (i32)sizeof line, "- %s - %s - %s/%s", name, body, p, goal);
        ib_add_text(r, line);
        count++;
    }
    // The cheapest core or module not owned yet (cores first on a tie, as the original's stable sort).
    i32 cheapest_cost = 1 << 30, cheapest_kind = -1, cheapest = -1;
    for (i32 c = 0; c < IB_CORE_COUNT; c++)
        if (!((m->cores >> c) & 1u) && IB_CORE_COSTS[c] < cheapest_cost) { cheapest_cost = IB_CORE_COSTS[c]; cheapest_kind = 0; cheapest = c; }
    for (i32 k = 0; k < IB_MODULE_COUNT; k++)
        if (!((m->modules >> k) & 1u) && IB_MODULE_COSTS[k] < cheapest_cost) { cheapest_cost = IB_MODULE_COSTS[k]; cheapest_kind = 1; cheapest = k; }
    if (cheapest >= 0 && count < 3) {
        const char* name = cheapest_kind == 0 ? IB_CORE_NAMES[cheapest] : IB_MODULE_TITLES[cheapest];
        i32 need = bmf_max_i32(0, cheapest_cost - m->echoes);
        if (need == 0) bmf_fmt_buf(line, (i32)sizeof line, "- %s is ready in the workshop", name);
        else bmf_fmt_buf(line, (i32)sizeof line, "- %s needs %i more echoes", name, need);
        ib_add_text(r, line);
        count++;
    }
    i32 reward = ib_next_rank_reward(ib_rank_of(m->xp).rank);
    if (reward >= 0 && count < 3) {
        bmf_fmt_buf(line, (i32)sizeof line, "- Rank %i brings: %s", IB_RANK_REWARDS[reward].rank, IB_RANK_REWARDS[reward].label);
        ib_add_text(r, line);
        count++;
    }
    if (count == 0) ib_add_text(r, "- Take a mutator. The safe habits are the ones to break.");
}

static f32 ib_setting_value(const ib_settings* s, i32 id) {
    switch (id) {
    case IB_SET_MUSIC: return s->music;
    case IB_SET_SFX: return s->sfx;
    case IB_SET_SHAKE: return s->shake;
    case IB_SET_FLASH: return s->flash;
    case IB_SET_UI_SCALE: return (s->ui_scale - 0.85f) / 0.5f;
    default: return 0.0f;
    }
}

// The rows of the open screen (shell.ts show*). `count_up` (0..1 per stat) animates the results.
static void ib_build_rows(const ib_state* g, f32 results_time, ib_rows* r) {
    __builtin_memset(r, 0, sizeof(ib_rows) - sizeof r->row);
    r->count = 0;
    const ib_meta* m = &g->meta;
    char line[120], value[52];
    switch (g->screen) {
    case IB_SCREEN_TITLE: {
        bmf_fmt_buf(r->title, (i32)sizeof r->title, "Infinite Bounce");
        bmf_fmt_buf(r->subtitle, (i32)sizeof r->subtitle, "%i echoes - %s, %s", m->echoes, IB_CORE_NAMES[m->equipped_core], IB_CORE_EPITHETS[m->equipped_core]);
        ib_rank_line(m->xp, line, (i32)sizeof line);
        ib_add_text(r, line);
        ib_add_contracts(r, m, g->today);
        ib_row* pace = ib_add_row(r, IB_ROW_CYCLE, IB_ACT_PACE, 0);
        bmf_fmt_buf(pace->text, (i32)sizeof pace->text, "Pace");
        bmf_fmt_buf(pace->value, (i32)sizeof pace->value, "< %s >", IB_PACE_NAMES[m->last_pace]);
        if (ib_mutators_unlocked(m)) {
            ib_row* mutator = ib_add_row(r, IB_ROW_CYCLE, IB_ACT_MUTATOR, 0);
            bmf_fmt_buf(mutator->text, (i32)sizeof mutator->text, "Mutator");
            bmf_fmt_buf(mutator->value, (i32)sizeof mutator->value, "< %s >", IB_MUTATOR_NAMES[m->last_mutator]);
        }
        r->first_focus = r->count;
        ib_add_button(r, IB_ACT_PLAY, 0, "Play", "Space");
        if (g->today != 0u) {
            char key[16];
            ib_day_text(g->today, key, (i32)sizeof key);
            ib_add_button(r, IB_ACT_DAILY, 0, "Today's course", key);
        } else {
            ib_add_button(r, IB_ACT_DAILY, 0, "Today's course", "no date")->dim = 1;
        }
        ib_add_button(r, IB_ACT_PRACTICE, 0, "Practice", "");
        ib_add_button(r, IB_ACT_WORKSHOP, 0, "Workshop", "");
        ib_add_button(r, IB_ACT_PROGRESS, 0, "Progress", "");
        ib_add_button(r, IB_ACT_PATHS, 0, "Paths", "");
        ib_add_button(r, IB_ACT_SETTINGS, 0, "Settings", "");
        ib_add_text(r, "A D steer - S brake - Space dash - drag to lean");
        break;
    }
    case IB_SCREEN_PAUSE: {
        bmf_fmt_buf(r->title, (i32)sizeof r->title, "Paused");
        bmf_fmt_buf(r->subtitle, (i32)sizeof r->subtitle, "The ball is waiting.");
        r->first_focus = 0;
        ib_add_button(r, IB_ACT_RESUME, 0, "Resume", "Esc");
        ib_add_button(r, IB_ACT_RESTART, 0, "Restart", "");
        ib_add_button(r, IB_ACT_SETTINGS, 0, "Settings", "");
        ib_add_button(r, IB_ACT_END_RUN, 0, "End run", "");
        break;
    }
    case IB_SCREEN_RESULTS: {
        const ib_summary* s = &g->summary;
        // The count-up (shell.ts countUp): each stat eases in over 0.9 s, 90 ms after the previous.
        f32 k[5];
        for (i32 i = 0; i < 5; i++) {
            f32 t = m->settings.reduced_motion ? 1.0f : ib_clamp((results_time - 0.18f - 0.09f * (f32)i) / 0.9f, 0.0f, 1.0f);
            f32 u = 1.0f - t;
            k[i] = 1.0f - u * u * u;
        }
        bmf_fmt_buf(r->title, (i32)sizeof r->title, "%s", s->death < 0 ? "Left the road" : IB_DEATH_TITLES[s->death]);
        bmf_fmt_buf(r->subtitle, (i32)sizeof r->subtitle, "%s", s->death < 0 ? "The bounce is still there." : IB_DEATH_LINES[s->death]);
        r->scroll_all = 1;
        if (s->record) ib_add_head(r, "New distance record");
        bmf_fmt_buf(line, (i32)sizeof line, "Distance %i m   Score %i   Flow %i   Speed %.1f   Echoes +%i",
                    bmf_f32_to_i32(bmf_floorf(bmf_floorf(s->distance) * k[0])), bmf_f32_to_i32(bmf_floorf((f32)s->score * k[1])),
                    bmf_f32_to_i32(bmf_floorf((f32)s->chain * k[2])), s->speed * k[3], bmf_f32_to_i32(bmf_floorf((f32)s->echoes * k[4])));
        ib_add_text(r, line);
        i32 at = bmf_fmt_buf(line, (i32)sizeof line, "Echoes:");
        for (i32 i = 0; i < IB_ECHO_PARTS; i++)
            if (s->echo_parts[i] > 0) at += bmf_fmt_buf(line + at, (i32)sizeof line - at, " %s +%i", IB_ECHO_PART_NAMES[i], s->echo_parts[i]);
        ib_add_text(r, line);
        bmf_fmt_buf(line, (i32)sizeof line, "Rank %i - %s - %i/%i XP", s->rank_after, ib_rank_title(s->rank_after), s->into_after, s->need_after);
        ib_add_text(r, line);
        at = bmf_fmt_buf(line, (i32)sizeof line, "+%i XP", s->xp);
        for (i32 i = 0; i < IB_XP_PARTS; i++)
            if (s->xp_parts[i] > 0) at += bmf_fmt_buf(line + at, (i32)sizeof line - at, " - %s %i", IB_XP_PART_NAMES[i], s->xp_parts[i]);
        if (s->xp_challenges > 0) at += bmf_fmt_buf(line + at, (i32)sizeof line - at, " - Challenges %i", s->xp_challenges);
        if (s->xp_contracts > 0) bmf_fmt_buf(line + at, (i32)sizeof line - at, " - Contracts %i", s->xp_contracts);
        ib_add_text(r, line);
        for (i32 i = 0; i < s->rank_count; i++) {
            i32 rank = s->rank_first + i;
            at = bmf_fmt_buf(line, (i32)sizeof line, "Rank %i - %s - +%i echoes", rank, ib_rank_title(rank), 4 + rank);
            for (i32 w = 0; w < IB_RANK_REWARD_COUNT; w++)
                if (IB_RANK_REWARDS[w].rank == rank) at += bmf_fmt_buf(line + at, (i32)sizeof line - at, " - %s", IB_RANK_REWARDS[w].label);
            ib_add_text(r, line);
        }
        bmf_fmt_buf(line, (i32)sizeof line, "%s mastery %i%s - %i m", IB_CORE_NAMES[s->mastery_core], s->mastery_level, s->mastery_leveled ? " - level up" : "",
                    bmf_f32_to_i32(s->mastery_meters));
        ib_add_text(r, line);
        if (s->gift) ib_add_text(r, "Ember trail is in the workshop.");
        for (i32 i = 0; i < s->challenges.count; i++) {
            char name[48];
            ib_tier_name(s->challenges.what[i] / 8, s->challenges.what[i] % 8, name, (i32)sizeof name);
            bmf_fmt_buf(line, (i32)sizeof line, "Challenge - %s", name);
            ib_add_text(r, line);
        }
        for (i32 i = 0; i < s->contracts.count; i++) {
            i32 slot = s->contracts.what[i];
            char goal[24], title[96];
            ib_count_text(bmf_f32_to_i32(m->contract_goal[slot]), goal, (i32)sizeof goal);
            bmf_fmt_buf(title, (i32)sizeof title, IB_CONTRACTS[m->contract_id[slot]].title, goal);
            bmf_fmt_buf(line, (i32)sizeof line, "Contract - %s", title);
            ib_add_text(r, line);
        }
        if (s->sweep_bonus > 0) {
            bmf_fmt_buf(line, (i32)sizeof line, "Full board - day %i streak - +%i echoes", s->streak, s->sweep_bonus);
            ib_add_text(r, line);
        }
        ib_add_goals(r, m, g->today);
        r->first_focus = r->count;
        ib_add_button(r, IB_ACT_AGAIN, 0, "Play again", "Space");
        ib_add_button(r, IB_ACT_WORKSHOP, 0, "Workshop", "");
        ib_add_button(r, IB_ACT_TITLE, 0, "Title", "Esc");
        break;
    }
    case IB_SCREEN_WORKSHOP: {
        i32 rank = ib_rank_of(m->xp).rank;
        bmf_fmt_buf(r->title, (i32)sizeof r->title, "Workshop - %i echoes", m->echoes);
        bmf_fmt_buf(r->subtitle, (i32)sizeof r->subtitle, "Cores and modules change the line. Trails do not.");
        ib_add_head(r, "Cores");
        r->first_focus = r->count;
        for (i32 c = 0; c < IB_CORE_COUNT; c++) {
            b32 owned = (m->cores >> c) & 1u;
            bmf_fmt_buf(line, (i32)sizeof line, "%s - %s", IB_CORE_NAMES[c], IB_CORE_EPITHETS[c]);
            if (owned) {
                i32 level = ib_mastery_level((f32)m->core_meters[c]);
                bmf_fmt_buf(value, (i32)sizeof value, "%s - mastery %i", m->equipped_core == c ? "Equipped" : "Equip", level);
            } else {
                bmf_fmt_buf(value, (i32)sizeof value, "%i echoes", IB_CORE_COSTS[c]);
            }
            ib_add_button(r, IB_ACT_CORE, c, line, value)->dim = !owned && m->echoes < IB_CORE_COSTS[c];
        }
        bmf_fmt_buf(line, (i32)sizeof line, "Modules - %i/%i", m->equipped_count, m->slots);
        ib_add_head(r, line);
        if (rank >= IB_TUNING_RANK[2]) ib_add_text(r, rank >= IB_TUNING_RANK[3] ? "Owned modules tune up to Mk III. Tuning sharpens the upside only." : "Owned modules tune up to Mk II. Tuning sharpens the upside only.");
        else ib_add_text(r, "The tuning bench opens at rank 5.");
        for (i32 k = 0; k < IB_MODULE_COUNT; k++) {
            b32 owned = (m->modules >> k) & 1u;
            i32 level = ib_module_level(m, k);
            if (owned) bmf_fmt_buf(line, (i32)sizeof line, "%s %s", IB_MODULE_TITLES[k], IB_MK[level]);
            else bmf_fmt_buf(line, (i32)sizeof line, "%s", IB_MODULE_TITLES[k]);
            if (owned) bmf_fmt_buf(value, (i32)sizeof value, "%s", ib_module_equipped(m, k) ? "Slotted - remove" : "Slot");
            else bmf_fmt_buf(value, (i32)sizeof value, "%i echoes", IB_MODULE_COSTS[k]);
            ib_add_button(r, IB_ACT_MODULE, k, line, value)->dim = !owned && m->echoes < IB_MODULE_COSTS[k];
            if (owned && level < IB_MAX_MODULE_LEVEL) {
                i32 block = ib_tune_block(m, k);
                bmf_fmt_buf(line, (i32)sizeof line, "   Tune to %s", IB_MK[level + 1]);
                if (block == IB_TUNE_RANK) bmf_fmt_buf(value, (i32)sizeof value, "at rank %i", IB_TUNING_RANK[level + 1]);
                else bmf_fmt_buf(value, (i32)sizeof value, "%i echoes", IB_MODULE_COSTS[k] * (level == 1 ? 2 : 4));
                ib_add_button(r, IB_ACT_TUNE, k, line, value)->dim = block != IB_TUNE_OK;
            }
        }
        i32 cost, slot_rank;
        static const char* const ordinal[4] = { "", "First", "Second", "Third" };
        if (!ib_next_slot(m, &cost, &slot_rank)) {
            ib_add_text(r, "Every module slot is built.");
        } else if (rank < slot_rank) {
            bmf_fmt_buf(line, (i32)sizeof line, "The third slot can be built at rank %i.", slot_rank);
            ib_add_text(r, line);
        } else {
            bmf_fmt_buf(line, (i32)sizeof line, "%s slot", ordinal[m->slots + 1]);
            bmf_fmt_buf(value, (i32)sizeof value, "%i echoes", cost);
            ib_add_button(r, IB_ACT_SLOT, 0, line, value)->dim = m->echoes < cost;
        }
        ib_add_head(r, "Gravity");
        if (m->gravity) ib_add_text(r, "Gravity pulse is learned. Press F.");
        else ib_add_button(r, IB_ACT_GRAVITY, 0, "Learn the gravity pulse", "36 echoes")->dim = m->echoes < IB_GRAVITY_COST;
        ib_add_head(r, "Trails");
        for (i32 t = 0; t < IB_TRAIL_COUNT; t++) {
            b32 owned = (m->trails >> t) & 1u;
            if (owned) bmf_fmt_buf(value, (i32)sizeof value, "%s", m->equipped_trail == t ? "Equipped" : "Equip");
            else if (IB_TRAIL_RANKS[t]) bmf_fmt_buf(value, (i32)sizeof value, "rank %i", IB_TRAIL_RANKS[t]);
            else bmf_fmt_buf(value, (i32)sizeof value, "%i echoes", IB_TRAIL_COSTS[t]);
            ib_add_button(r, IB_ACT_TRAIL, t, IB_TRAIL_NAMES[t], value)->dim = !owned && (IB_TRAIL_RANKS[t] || m->echoes < IB_TRAIL_COSTS[t]);
        }
        ib_add_button(r, IB_ACT_BACK, 0, "Back", "Esc");
        break;
    }
    case IB_SCREEN_PROGRESS: {
        bmf_fmt_buf(r->title, (i32)sizeof r->title, "Progress - %i echoes", m->echoes);
        bmf_fmt_buf(r->subtitle, (i32)sizeof r->subtitle, "Unfinished on purpose.");
        r->scroll_all = 1;
        ib_rank_line(m->xp, line, (i32)sizeof line);
        ib_add_text(r, line);
        ib_add_head(r, "Today's contracts");
        ib_add_contracts(r, m, g->today);
        i32 cleared = 0, total = 0;
        for (i32 c = 0; c < IB_CHALLENGE_COUNT; c++) {
            cleared += bmf_min_i32(IB_CHALLENGES[c].tier_count, m->challenge_tier[c]);
            total += IB_CHALLENGES[c].tier_count;
        }
        bmf_fmt_buf(line, (i32)sizeof line, "Challenges - %i/%i tiers", cleared, total);
        ib_add_head(r, line);
        for (i32 c = 0; c < IB_CHALLENGE_COUNT; c++) {
            const ib_challenge_def* def = &IB_CHALLENGES[c];
            b32 done = m->challenge_tier[c] >= def->tier_count;
            i32 index = bmf_min_i32(m->challenge_tier[c], def->tier_count - 1);
            char name[48], body[96];
            ib_tier_name(c, index, name, (i32)sizeof name);
            ib_challenge_body(c, index, body, (i32)sizeof body);
            i32 progress = bmf_min_i32(def->goals[index], bmf_f32_to_i32(bmf_floorf(m->challenge_progress[c])));
            if (done) bmf_fmt_buf(line, (i32)sizeof line, "%s - %s - complete", def->title, body);
            else bmf_fmt_buf(line, (i32)sizeof line, "%s - %s - %i/%i - %i echoes", name, body, progress, def->goals[index], def->rewards[index]);
            ib_add_text(r, line);
        }
        ib_add_head(r, "Core mastery");
        for (i32 c = 0; c < IB_CORE_COUNT; c++) {
            if (!((m->cores >> c) & 1u)) continue;
            i32 level = ib_mastery_level((f32)m->core_meters[c]);
            bmf_fmt_buf(line, (i32)sizeof line, "%s - mastery %i - %i m%s", IB_CORE_NAMES[c], level, m->core_meters[c], level > 1 ? " - more echoes" : "");
            ib_add_text(r, line);
        }
        ib_add_head(r, "Rank rewards");
        i32 rank = ib_rank_of(m->xp).rank;
        for (i32 i = 0; i < IB_RANK_REWARD_COUNT; i++) {
            bmf_fmt_buf(line, (i32)sizeof line, "%s Rank %i - %s", IB_RANK_REWARDS[i].rank <= rank ? "[x]" : "[ ]", IB_RANK_REWARDS[i].rank, IB_RANK_REWARDS[i].label);
            ib_add_text(r, line);
        }
        ib_add_head(r, "On this device");
        if (m->daily_day != 0u) {
            char key[16];
            ib_day_text(m->daily_day, key, (i32)sizeof key);
            bmf_fmt_buf(line, (i32)sizeof line, "Daily best %s - %i m", key, bmf_f32_to_i32(m->daily_distance));
            ib_add_text(r, line);
        }
        if (m->record_count == 0) ib_add_text(r, "Records appear after a run.");
        for (i32 i = 0; i < m->record_count; i++) {
            const ib_record* rec = &m->records[i];
            bmf_fmt_buf(line, (i32)sizeof line, "%i m - %i - %s - %s", bmf_f32_to_i32(bmf_floorf(rec->distance)), rec->score, IB_PACE_NAMES[rec->pace], IB_CORE_NAMES[rec->core]);
            ib_add_text(r, line);
        }
        if (m->fragments) {
            ib_add_head(r, "Fragments");
            for (i32 f = 0; f < IB_FRAGMENT_COUNT; f++) if ((m->fragments >> f) & 1u) ib_add_text(r, IB_FRAGMENT_TEXTS[f]);
        }
        r->first_focus = r->count;
        ib_add_button(r, IB_ACT_BACK, 0, "Back", "Esc");
        break;
    }
    case IB_SCREEN_PATHS: {
        bmf_fmt_buf(r->title, (i32)sizeof r->title, "Paths");
        bmf_fmt_buf(r->subtitle, (i32)sizeof r->subtitle, "Strengths can diverge.");
        r->scroll_all = 1;
        u32 open = ib_unlocked_biomes(m->best_distance, m->life_perfects, m->life_walls, 0, m->best_chain, ib_bit_count(m->fragments), m->visited, m->gravity);
        static const char* const names[8] = { "Steering", "Landings", "Momentum", "Dash", "Walls", "Enemies", "Gravity", "Flow" };
        static const char* const notes[8] = {
            "Always yours", "Perfects live in the middle", "Speed is a risk", "A burst, not a walk",
            "A rebound is a route", "Steps, until they are not", "Down becomes optional", "Skilled actions, chained",
        };
        b32 on[8] = {
            1, m->life_perfects > 0, m->best_distance >= 200.0f, m->life_dashes >= 8,
            m->life_walls >= 6, m->life_enemies >= 4, m->gravity || ((open >> IB_BIOME_VOID) & 1u), m->best_chain >= 12.0f,
        };
        ib_add_head(r, "Hands and lines");
        for (i32 i = 0; i < 8; i++) {
            bmf_fmt_buf(line, (i32)sizeof line, "%s %s - %s", on[i] ? "[x]" : "[ ]", names[i], notes[i]);
            ib_add_text(r, line);
        }
        ib_add_head(r, "Reaches");
        for (i32 b = 0; b < IB_BIOME_COUNT; b++) {
            const char* state = (m->visited >> b) & 1u ? "Visited" : (open >> b) & 1u ? "Open" : "Closed";
            bmf_fmt_buf(line, (i32)sizeof line, "%s - %s - %s", IB_BIOME_NAMES[b], state, IB_BIOME_LINES[b]);
            ib_add_text(r, line);
        }
        r->first_focus = r->count;
        ib_add_button(r, IB_ACT_BACK, 0, "Back", "Esc");
        break;
    }
    case IB_SCREEN_SETTINGS: {
        const ib_settings* s = &m->settings;
        bmf_fmt_buf(r->title, (i32)sizeof r->title, "Settings");
        bmf_fmt_buf(r->subtitle, (i32)sizeof r->subtitle, "Make it readable.");
        r->first_focus = 0;
        static const char* const slider_names[5] = { "Music", "Effects", "Shake", "Flash", "Interface size" };
        for (i32 i = IB_SET_MUSIC; i <= IB_SET_UI_SCALE; i++) {
            ib_row* row = ib_add_row(r, IB_ROW_SLIDER, IB_ACT_SETTING, i);
            bmf_fmt_buf(row->text, (i32)sizeof row->text, "%s", slider_names[i]);
            row->slider = ib_setting_value(s, i);
            if (i == IB_SET_UI_SCALE) bmf_fmt_buf(row->value, (i32)sizeof row->value, "%.2f", s->ui_scale);
            else bmf_fmt_buf(row->value, (i32)sizeof row->value, "%i%%", ib_round(row->slider * 100.0f));
        }
        static const char* const toggle_names[4] = { "Reduced motion", "Colorblind-safe hazards", "Haptics", "Personal-best ghost on the same seed" };
        b32 toggles[4] = { s->reduced_motion, s->colorblind, s->haptics, s->ghost };
        for (i32 i = 0; i < 4; i++) {
            ib_row* row = ib_add_row(r, IB_ROW_TOGGLE, IB_ACT_SETTING, IB_SET_REDUCED_MOTION + i);
            bmf_fmt_buf(row->text, (i32)sizeof row->text, "%s", toggle_names[i]);
            bmf_fmt_buf(row->value, (i32)sizeof row->value, "%s", toggles[i] ? "On" : "Off");
        }
        static const char* const touch_names[3] = { "Automatic", "Always", "Hidden" };
        ib_row* touch = ib_add_row(r, IB_ROW_CYCLE, IB_ACT_SETTING, IB_SET_TOUCH);
        bmf_fmt_buf(touch->text, (i32)sizeof touch->text, "Touch controls");
        bmf_fmt_buf(touch->value, (i32)sizeof touch->value, "< %s >", touch_names[s->touch]);
        ib_row* pointer = ib_add_row(r, IB_ROW_CYCLE, IB_ACT_SETTING, IB_SET_POINTER);
        bmf_fmt_buf(pointer->text, (i32)sizeof pointer->text, "Pointer");
        bmf_fmt_buf(pointer->value, (i32)sizeof pointer->value, "< %s >", s->pointer == 0 ? "Drag to steer" : "Left and right zones");
        ib_add_text(r, "Settings stay on this device. Nothing is sent.");
        ib_add_button(r, IB_ACT_BACK, 0, "Back", "Esc");
        break;
    }
    default: break;
    }
}

// The menu panel in the touch field (draw only).
static void ib_draw_menu(const ib_state* g, const ib_rows* r, i32 layer, i32 text_layer) {
    b32 colorblind = g->meta.settings.colorblind;
    bmf_draw_rect_rounded(layer, bmf_v2_make(IB_FIELD_W * 0.5f, IB_FIELD_H * 0.5f), bmf_v2_make(600.0f, 352.0f), 0.0f, 14.0f, 0x100E18E0u);
    ib_text(text_layer, IB_LIST_LEFT, 12.0f, 24.0f, 0xFFFFFFFFu, BMF_TEXT_ALIGN_LEFT, r->title);
    ib_text(text_layer, IB_LIST_LEFT, 40.0f, 11.0f, 0xC8D0E0FFu, BMF_TEXT_ALIGN_LEFT, r->subtitle);
    i32 first = g->menu_scroll, last = bmf_min_i32(r->count, first + IB_LIST_ROWS);
    for (i32 i = first; i < last; i++) {
        const ib_row* row = &r->row[i];
        f32 y = IB_LIST_TOP + (f32)(i - first) * IB_ROW_H;
        b32 focused = i == g->menu_focus;
        bmf_color text_color = row->dim ? 0x8A8FA0FFu : 0xF2F0FFFFu;
        if (row->kind == IB_ROW_HEAD) {
            ib_text(text_layer, IB_LIST_LEFT, y + 5.0f, 12.0f, 0xFFE08AFFu, BMF_TEXT_ALIGN_LEFT, row->text);
            continue;
        }
        if (row->kind != IB_ROW_TEXT) {
            bmf_color fill = focused ? 0xFFB70360u : 0xFFFFFF14u;
            bmf_draw_rect_rounded(layer, bmf_v2_make((IB_LIST_LEFT + IB_LIST_RIGHT) * 0.5f, y + IB_ROW_H * 0.5f), bmf_v2_make(IB_LIST_RIGHT - IB_LIST_LEFT + 8.0f, IB_ROW_H - 3.0f), 0.0f, 6.0f, fill);
        } else if (focused) {
            bmf_draw_rect(layer, bmf_v2_make(IB_LIST_LEFT - 8.0f, y + IB_ROW_H * 0.5f), bmf_v2_make(3.0f, IB_ROW_H - 6.0f), 0.0f, 0xFFB703FFu);
        }
        f32 size = row->kind == IB_ROW_TEXT ? 10.0f : 12.0f;
        ib_text(text_layer, IB_LIST_LEFT + 4.0f, y + (IB_ROW_H - size) * 0.5f, size, row->kind == IB_ROW_TEXT ? 0xC8D0E0FFu : text_color, BMF_TEXT_ALIGN_LEFT, row->text);
        if (row->kind == IB_ROW_SLIDER) {
            f32 x0 = 400.0f, x1 = 540.0f, cy = y + IB_ROW_H * 0.5f;
            bmf_draw_rect(layer, bmf_v2_make((x0 + x1) * 0.5f, cy), bmf_v2_make(x1 - x0, 3.0f), 0.0f, 0xFFFFFF40u);
            bmf_draw_rect(layer, bmf_v2_make(x0 + (x1 - x0) * row->slider * 0.5f, cy), bmf_v2_make((x1 - x0) * row->slider, 3.0f), 0.0f, colorblind ? 0x3D8BFDFFu : 0xFFB703FFu);
            bmf_draw_circle(layer, bmf_v2_make(x0 + (x1 - x0) * row->slider, cy), 5.0f, 0xFFFFFFFFu);
        }
        if (row->value[0])
            ib_text(text_layer, IB_LIST_RIGHT - 4.0f, y + (IB_ROW_H - 11.0f) * 0.5f, 11.0f, focused ? 0xFFFFFFFFu : 0xC8D0E0FFu, BMF_TEXT_ALIGN_RIGHT, row->value);
    }
    // Scroll marks: taps on the right edge page up (upper half) and down (lower half).
    if (first > 0) ib_text(text_layer, IB_SCROLL_X + 6.0f, IB_LIST_TOP, 14.0f, 0xFFFFFFC0u, BMF_TEXT_ALIGN_CENTER, "^");
    if (last < r->count) ib_text(text_layer, IB_SCROLL_X + 6.0f, IB_LIST_TOP + IB_ROW_H * (f32)(IB_LIST_ROWS - 1), 14.0f, 0xFFFFFFC0u, BMF_TEXT_ALIGN_CENTER, "v");
}
