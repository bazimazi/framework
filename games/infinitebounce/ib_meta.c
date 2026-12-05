// games/infinitebounce/ib_meta.c: meta progression and the save (task 1B-51 stage D). Port of
// game/save.ts, game/progress.ts, content/progression.ts and the meta tables of content/catalog.ts.
// Included by game.c after ib_step.c.
//
// The meta record (ib_meta) lives in the state block: it feeds every run's loadout (ib_config),
// and the save is read in init, so replays carry it. Days are u32 YYYYMMDD (UTC); 0 means "no
// day" (headless runs without --utc-day): no contracts are dealt and Today's course is closed.
// The save is the ib_meta struct as bytes: u32 magic, u32 version and u32 size first (only 4-byte
// fields, no pointers, little-endian on every target), so a save from win64 loads on the web and
// a version or size mismatch starts fresh (no migration: the TS JSON v1/v2 saves are not read).
// Left out: telemetry. The personal-best ghost (2000 samples) is in the save since version 2.
// bmf-lint: sim

// ---------------------------------------------------------------- catalog (catalog.ts, progression.ts)
static const char* const IB_CORE_NAMES[IB_CORE_COUNT] = { "Balanced", "Agile", "Heavy", "Elastic", "Magnetic", "Volatile" };
static const char* const IB_CORE_EPITHETS[IB_CORE_COUNT] = { "The first rhythm", "The carver", "The keeper", "The loft", "The gatherer", "The spark" };
static const i32 IB_CORE_COSTS[IB_CORE_COUNT] = { 0, 14, 16, 16, 28, 32 };
static const char* const IB_MODULE_TITLES[IB_MODULE_COUNT] = {
    "Momentum Keeper", "Bounce Master", "Speed Demon", "Emergency Brake", "Combo Collector", "Risk Taker", "Wall Runner", "Echo Magnet",
};
static const i32 IB_MODULE_COSTS[IB_MODULE_COUNT] = { 12, 12, 14, 12, 14, 14, 16, 10 };
static const char* const IB_MK[4] = { "", "Mk I", "Mk II", "Mk III" };
enum { IB_MAX_MODULE_LEVEL = 3, IB_MAX_SLOTS = 3, IB_THIRD_SLOT_RANK = 8, IB_CONTRACTS_RANK = 2, IB_GRAVITY_COST = 36 };
static const i32 IB_TUNING_RANK[4] = { 0, 0, 5, 10 };
static const i32 IB_SLOT_COST[4] = { 0, 0, 18, 60 };

enum { IB_TRAIL_NONE, IB_TRAIL_DUSK, IB_TRAIL_EMBER, IB_TRAIL_ION, IB_TRAIL_PETAL, IB_TRAIL_VOID, IB_TRAIL_AURORA, IB_TRAIL_NOVA, IB_TRAIL_SOLAR, IB_TRAIL_HALO, IB_TRAIL_COUNT };
static const char* const IB_TRAIL_NAMES[IB_TRAIL_COUNT] = { "Bare", "Dusk Ribbon", "Ember", "Ion", "Petal", "Void Thread", "Aurora", "Nova", "Solar", "Halo" };
static const i32 IB_TRAIL_COSTS[IB_TRAIL_COUNT] = { 0, 0, 8, 8, 10, 18, 0, 0, 0, 0 };
static const i32 IB_TRAIL_RANKS[IB_TRAIL_COUNT] = { 0, 0, 0, 0, 0, 0, 3, 7, 12, 20 };   // granted at that rank instead of bought
static const bmf_color IB_TRAIL_COLORS[IB_TRAIL_COUNT] = {
    0xFFFFFFFFu, 0xFFB703FFu, 0xFF6B3DFFu, 0x7EE0FFFFu, 0xFF9EC8FFu, 0xC4B5FDFFu, 0x5EF2B5FFu, 0xFF4D6DFFu, 0xFFF27AFFu, 0xF0E6FFFFu,
};

static const char* const IB_MUTATOR_NAMES[IB_MUTATOR_COUNT] = { "Open sky", "Tailwind", "Heavy World", "No Dash", "Glass" };
static const f32 IB_PACE_UNLOCK_DISTANCE[IB_PACE_COUNT] = { 0, 0, 0, 1500, 3000 };
static const f32 IB_PACE_UNLOCK_CHAIN[IB_PACE_COUNT] = { 0, 0, 0, 0, 24 };
static const f32 IB_PACE_XP[IB_PACE_COUNT] = { 0.8f, 1.0f, 1.2f, 1.45f, 1.75f };
static const f32 IB_MUTATOR_XP[IB_MUTATOR_COUNT] = { 1.0f, 1.1f, 1.15f, 1.2f, 1.2f };

static const char* const IB_FRAGMENT_TEXTS[IB_FRAGMENT_COUNT] = {
    "The ground remembers every landing.", "Something below is counting the bounces.",
    "The machines were built to keep a rhythm. You are the rhythm.", "A wall is just a floor that refused to lie down.",
    "Speed is a promise you have to be able to break.", "Beyond the last gate, the ball was already moving.",
};

// Pilot rank (progression.ts).
static const char* const IB_RANK_TITLES[10] = { "Rookie", "Roller", "Bouncer", "Carver", "Arc Reader", "Line Keeper", "Skyrunner", "Rhythm", "Momentum", "Infinite" };
typedef struct ib_rank_reward { i32 rank; const char* label; i32 echoes; i32 trail; } ib_rank_reward;
enum { IB_RANK_REWARD_COUNT = 9 };
static const ib_rank_reward IB_RANK_REWARDS[IB_RANK_REWARD_COUNT] = {
    { 2, "Daily contracts open", 0, -1 }, { 3, "Aurora trail", 0, IB_TRAIL_AURORA }, { 5, "Tuning bench: Mk II modules", 0, -1 },
    { 7, "Nova trail", 0, IB_TRAIL_NOVA }, { 8, "Third module slot can be built", 0, -1 }, { 10, "Tuning bench: Mk III modules", 0, -1 },
    { 12, "Solar trail", 0, IB_TRAIL_SOLAR }, { 15, "A purse of 60 echoes", 60, -1 }, { 20, "Halo trail", 0, IB_TRAIL_HALO },
};
enum { IB_MASTERY_LEVELS = 5 };
static const f32 IB_MASTERY_METERS[IB_MASTERY_LEVELS] = { 0, 1500, 5000, 12000, 25000 };
static const f32 IB_MASTERY_ECHO_BONUS = 0.04f;

// Challenges (progression.ts CHALLENGES): `body` has one %s for the tier's goal.
enum {
    IB_METRIC_RUN_DISTANCE, IB_METRIC_LIFE_PERFECTS, IB_METRIC_RUN_WALLS, IB_METRIC_LIFE_ENEMIES, IB_METRIC_MAX_SPEED,
    IB_METRIC_BEST_CHAIN, IB_METRIC_BIOMES, IB_METRIC_RUN_NEARS, IB_METRIC_DAILY, IB_METRIC_LIFE_DASHES, IB_METRIC_RUNS,
    IB_METRIC_FRAGMENTS, IB_METRIC_LIFE_DISTANCE, IB_METRIC_HARD_DISTANCE, IB_METRIC_RUN_PERFECTS, IB_METRIC_CORES,
};
typedef struct ib_challenge_def { const char* title; const char* body; i32 metric; i32 tier_count; i32 goals[5]; i32 rewards[5]; } ib_challenge_def;
enum { IB_CHALLENGE_COUNT = 16 };
static const ib_challenge_def IB_CHALLENGES[IB_CHALLENGE_COUNT] = {
    { "Horizon", "Travel %sm in a single run.", IB_METRIC_RUN_DISTANCE, 5, { 500, 1000, 2000, 3500, 5000 }, { 8, 12, 16, 24, 36 } },
    { "Clean Landings", "Land %s perfect bounces across your career.", IB_METRIC_LIFE_PERFECTS, 5, { 25, 100, 250, 600, 1500 }, { 12, 16, 22, 30, 44 } },
    { "Rebound", "Wall-bounce %s times in one run.", IB_METRIC_RUN_WALLS, 3, { 10, 18, 30 }, { 12, 18, 28 } },
    { "Living Steps", "Bounce off %s enemies.", IB_METRIC_LIFE_ENEMIES, 4, { 15, 60, 150, 400 }, { 10, 14, 20, 30 } },
    { "Critical", "Reach momentum %s.", IB_METRIC_MAX_SPEED, 3, { 18, 21, 24 }, { 10, 16, 24 } },
    { "In Phrase", "Build a flow chain of %s.", IB_METRIC_BEST_CHAIN, 4, { 20, 35, 50, 80 }, { 12, 18, 26, 40 } },
    { "Cartographer", "Enter %s different reaches.", IB_METRIC_BIOMES, 5, { 2, 4, 6, 8, 10 }, { 10, 14, 18, 24, 36 } },
    { "Thread", "Earn %s near misses in one run.", IB_METRIC_RUN_NEARS, 3, { 8, 15, 25 }, { 10, 16, 24 } },
    { "Today's Course", "Travel %sm on a day's shared seed.", IB_METRIC_DAILY, 3, { 800, 1500, 2500 }, { 14, 20, 28 } },
    { "Burst Habit", "Dash %s times across your career.", IB_METRIC_LIFE_DASHES, 4, { 50, 200, 600, 1500 }, { 8, 12, 18, 28 } },
    { "Returning", "Finish %s runs.", IB_METRIC_RUNS, 4, { 10, 40, 100, 250 }, { 8, 14, 22, 36 } },
    { "Archivist", "Recover %s fragments.", IB_METRIC_FRAGMENTS, 3, { 1, 3, 6 }, { 10, 18, 30 } },
    { "Odometer", "Travel %sm across your career.", IB_METRIC_LIFE_DISTANCE, 4, { 5000, 25000, 80000, 200000 }, { 10, 18, 28, 44 } },
    { "Under Pressure", "Travel %sm in one run on Hard or above.", IB_METRIC_HARD_DISTANCE, 3, { 800, 2000, 3500 }, { 14, 22, 34 } },
    { "Composure", "Land %s perfects in one run.", IB_METRIC_RUN_PERFECTS, 3, { 10, 20, 35 }, { 10, 16, 26 } },
    { "Collector", "Own %s cores.", IB_METRIC_CORES, 2, { 3, 6 }, { 10, 20 } },
};
static const char* const IB_NUMERALS[8] = { "I", "II", "III", "IV", "V", "VI", "VII", "VIII" };

// Contracts (progression.ts CONTRACTS): `title` has one %s for the goal.
enum {
    IB_CMETRIC_RUN_DISTANCE, IB_CMETRIC_RUN_PERFECTS, IB_CMETRIC_RUN_WALLS, IB_CMETRIC_RUN_NEARS, IB_CMETRIC_RUN_CHAIN,
    IB_CMETRIC_RUN_DASHES, IB_CMETRIC_RUN_ENEMIES, IB_CMETRIC_RUN_SPEED, IB_CMETRIC_HARD_DISTANCE, IB_CMETRIC_OFF_CORE,
    IB_CMETRIC_MUTATOR, IB_CMETRIC_NO_DASH, IB_CMETRIC_DAILY,
};
enum { IB_NEEDS_NONE, IB_NEEDS_ALT_CORE, IB_NEEDS_MUTATORS };
typedef struct ib_contract_def { const char* title; i32 metric; f32 base; b32 scales; i32 needs; } ib_contract_def;
enum { IB_CONTRACT_DEF_COUNT = 13, IB_CONTRACTS_PER_DAY = 3, IB_CONTRACT_ECHOES = 10, IB_CONTRACT_XP = 60, IB_CONTRACT_SWEEP_ECHOES = 15 };
static const ib_contract_def IB_CONTRACTS[IB_CONTRACT_DEF_COUNT] = {
    { "Travel %sm in one run", IB_CMETRIC_RUN_DISTANCE, 900, 1, IB_NEEDS_NONE },
    { "Land %s perfects in one run", IB_CMETRIC_RUN_PERFECTS, 8, 1, IB_NEEDS_NONE },
    { "Wall-bounce %s times in one run", IB_CMETRIC_RUN_WALLS, 5, 1, IB_NEEDS_NONE },
    { "Earn %s near misses in one run", IB_CMETRIC_RUN_NEARS, 5, 1, IB_NEEDS_NONE },
    { "Reach a flow chain of %s", IB_CMETRIC_RUN_CHAIN, 14, 1, IB_NEEDS_NONE },
    { "Dash %s times in one run", IB_CMETRIC_RUN_DASHES, 10, 1, IB_NEEDS_NONE },
    { "Step on %s enemies in one run", IB_CMETRIC_RUN_ENEMIES, 4, 1, IB_NEEDS_NONE },
    { "Hit momentum %s", IB_CMETRIC_RUN_SPEED, 17, 0, IB_NEEDS_NONE },
    { "Travel %sm on Hard or above", IB_CMETRIC_HARD_DISTANCE, 700, 1, IB_NEEDS_NONE },
    { "Travel %sm with a core other than Balanced", IB_CMETRIC_OFF_CORE, 700, 1, IB_NEEDS_ALT_CORE },
    { "Travel %sm under a mutator", IB_CMETRIC_MUTATOR, 600, 1, IB_NEEDS_MUTATORS },
    { "Travel %sm without dashing", IB_CMETRIC_NO_DASH, 450, 1, IB_NEEDS_NONE },
    { "Travel %sm on today's course", IB_CMETRIC_DAILY, 700, 1, IB_NEEDS_NONE },
};

// ---------------------------------------------------------------- the meta record (save.ts Meta)
enum { IB_SAVE_MAGIC = 0x56534249u /* "IBSV" */, IB_SAVE_VERSION = 2, IB_RECORDS = 8, IB_BEST_GHOST = 2000 };

typedef struct ib_settings {
    f32 music, sfx, shake, flash, ui_scale;
    b32 reduced_motion, colorblind, haptics, ghost;
    i32 touch;              // IB_TOUCH_* (game.c): auto, on, off
    i32 pointer;            // IB_POINTER_* (game.c): drag, zones
} ib_settings;

typedef struct ib_record {
    f32 distance;
    i32 score, chain, speed;
    u32 seed;
    i32 pace, core;
    u32 day;
} ib_record;

typedef struct ib_meta {
    u32 magic, version, size;   // first: the save header
    i32 echoes;
    i32 xp;                 // total pilot XP; the rank derives from it
    i32 rank_claimed;       // highest rank whose rewards were paid
    i32 runs;
    f32 best_distance, best_score, best_chain, best_speed;
    f32 life_distance, life_time;
    i32 life_perfects, life_bounces, life_walls, life_enemies, life_dashes, life_nears;
    u32 visited;            // bit per biome
    u32 cores;              // bit per IB_CORE_*
    u32 modules;            // bit per IB_MODULE_*
    i32 module_levels[IB_MODULE_COUNT];   // 1..3 (0 = 1)
    i32 core_meters[IB_CORE_COUNT];
    i32 slots;
    i32 equipped_core;
    i32 equipped_count;
    i32 equipped_modules[IB_MAX_SLOTS];   // in slot order
    i32 equipped_trail;
    u32 trails;             // bit per IB_TRAIL_*
    b32 gravity;
    f32 challenge_progress[IB_CHALLENGE_COUNT];
    i32 challenge_tier[IB_CHALLENGE_COUNT];   // tiers cleared and paid
    u32 contract_day;       // the day the board was dealt (0 = never)
    i32 contract_count;
    i32 contract_id[IB_CONTRACTS_PER_DAY];
    f32 contract_goal[IB_CONTRACTS_PER_DAY], contract_progress[IB_CONTRACTS_PER_DAY];
    b32 contract_done[IB_CONTRACTS_PER_DAY];
    i32 streak;
    u32 last_sweep;         // last day every contract was cleared
    u32 fragments;          // bit per lore fragment found
    u32 seen;               // bit per lesson tag
    ib_settings settings;
    u32 daily_day;
    f32 daily_distance, daily_score;
    b32 tutorial_done, gifted;
    i32 record_count;
    ib_record records[IB_RECORDS];   // newest first
    i32 last_pace, last_mutator;
    // The personal-best ghost (save.ts bestGhost, ghostSeed): the first 2000 samples of the
    // longest run and its seed (version 2).
    u32 ghost_seed;
    i32 ghost_count;
    f32 ghost_t[IB_BEST_GHOST], ghost_x[IB_BEST_GHOST], ghost_y[IB_BEST_GHOST];
} ib_meta;
BMF_STATIC_ASSERT(sizeof(ib_meta) <= BMF_SAVE_MAX_SIZE, "the save must fit");

static void ib_meta_defaults(ib_meta* m) {
    __builtin_memset(m, 0, sizeof *m);
    m->magic = IB_SAVE_MAGIC;
    m->version = IB_SAVE_VERSION;
    m->size = (u32)sizeof(ib_meta);
    m->rank_claimed = 1;
    m->visited = 1u << IB_BIOME_MEADOW;
    m->cores = 1u << IB_CORE_BALANCED;
    m->slots = 1;
    m->equipped_core = IB_CORE_BALANCED;
    m->equipped_trail = IB_TRAIL_DUSK;
    m->trails = (1u << IB_TRAIL_NONE) | (1u << IB_TRAIL_DUSK);
    m->settings.music = 0.7f;
    m->settings.sfx = 0.85f;
    m->settings.shake = 0.55f;
    m->settings.flash = 0.45f;
    m->settings.ui_scale = 1.0f;
    m->settings.haptics = 1;
    m->settings.ghost = 1;
    m->last_pace = IB_PACE_NORMAL;
    m->last_mutator = IB_MUTATOR_NONE;
}

// save.ts loadMeta: a save with another magic, version or size starts fresh; the loaded record is
// then checked like the original's (slots 1..3, equipped items owned).
static void ib_meta_load(ib_meta* m, const void* data, i32 size) {
    const ib_meta* in = (const ib_meta*)data;
    if (size != (i32)sizeof(ib_meta) || in->magic != IB_SAVE_MAGIC || in->version != IB_SAVE_VERSION || in->size != (u32)sizeof(ib_meta)) {
        ib_meta_defaults(m);
        return;
    }
    __builtin_memcpy(m, data, sizeof *m);
    m->slots = bmf_clamp_i32(m->slots, 1, IB_MAX_SLOTS);
    i32 kept = 0;
    for (i32 i = 0; i < m->equipped_count && i < IB_MAX_SLOTS; i++) {
        i32 id = m->equipped_modules[i];
        if (id >= 0 && id < IB_MODULE_COUNT && ((m->modules >> id) & 1u) && kept < m->slots) m->equipped_modules[kept++] = id;
    }
    m->equipped_count = kept;
    if (m->equipped_core < 0 || m->equipped_core >= IB_CORE_COUNT || !((m->cores >> m->equipped_core) & 1u)) m->equipped_core = IB_CORE_BALANCED;
    if (m->equipped_trail < 0 || m->equipped_trail >= IB_TRAIL_COUNT || !((m->trails >> m->equipped_trail) & 1u)) m->equipped_trail = IB_TRAIL_DUSK;
    m->last_pace = bmf_clamp_i32(m->last_pace, 0, IB_PACE_COUNT - 1);
    m->last_mutator = bmf_clamp_i32(m->last_mutator, 0, IB_MUTATOR_COUNT - 1);
    m->record_count = bmf_clamp_i32(m->record_count, 0, IB_RECORDS);
    m->contract_count = bmf_clamp_i32(m->contract_count, 0, IB_CONTRACTS_PER_DAY);
    m->settings.touch = bmf_clamp_i32(m->settings.touch, 0, 2);
    m->settings.pointer = bmf_clamp_i32(m->settings.pointer, 0, 1);
    m->ghost_count = bmf_clamp_i32(m->ghost_count, 0, IB_BEST_GHOST);
}

// ---------------------------------------------------------------- days (UTC, YYYYMMDD)
// Days since 1970-01-01 of a civil date and back (proleptic Gregorian; H. Hinnant's algorithm).
static i32 ib_days_from_day(u32 day) {
    i32 y = (i32)(day / 10000u);
    u32 m = day / 100u % 100u, d = day % 100u;
    y -= m <= 2u ? 1 : 0;
    i32 era = (y >= 0 ? y : y - 399) / 400;
    u32 yoe = (u32)(y - era * 400);
    u32 doy = (153u * (m > 2u ? m - 3u : m + 9u) + 2u) / 5u + d - 1u;
    u32 doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097 + (i32)doe - 719468;
}

static u32 ib_day_from_days(i32 z) {
    z += 719468;
    i32 era = (z >= 0 ? z : z - 146096) / 146097;
    u32 doe = (u32)(z - era * 146097);
    u32 yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    i32 y = (i32)yoe + era * 400;
    u32 doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    u32 mp = (5u * doy + 2u) / 153u;
    u32 d = doy - (153u * mp + 2u) / 5u + 1u;
    u32 m = mp < 10u ? mp + 3u : mp - 9u;
    if (m <= 2u) y++;
    return (u32)y * 10000u + m * 100u + d;
}

static u32 ib_previous_day(u32 day) { return day ? ib_day_from_days(ib_days_from_day(day) - 1) : 0u; }

static b32 ib_day_valid(u32 day) {
    u32 year = day / 10000u, month = day / 100u % 100u, date = day % 100u;
    return year >= 1970u && year <= 9999u && month >= 1u && month <= 12u && date >= 1u && date <= 31u;
}

// "YYYY-MM-DD" (todayKey) into text; returns its length.
static i32 ib_day_text(u32 day, char* text, i32 capacity) {
    return bmf_fmt_buf(text, capacity, "%04u-%02u-%02u", day / 10000u, day / 100u % 100u, day % 100u);
}

// save.ts dailySeed: fnv1a("infinite-bounce:YYYY-MM-DD") || 1.
static u32 ib_daily_seed(u32 day) {
    char text[48];
    char key[16];
    ib_day_text(day, key, (i32)sizeof key);
    i32 length = bmf_fmt_buf(text, (i32)sizeof text, "infinite-bounce:%s", key);
    u32 h = ib_fnv1a(text, length);
    return h ? h : 1u;
}

// "1,500" (toLocaleString('en-US') of a non-negative integer).
static i32 ib_count_text(i32 value, char* out, i32 capacity) {
    char digits[16];
    i32 n = bmf_fmt_buf(digits, (i32)sizeof digits, "%i", value < 0 ? 0 : value);
    i32 at = 0;
    for (i32 i = 0; i < n && at < capacity - 1; i++) {
        if (i > 0 && (n - i) % 3 == 0 && at < capacity - 1) out[at++] = ',';
        if (at < capacity - 1) out[at++] = digits[i];
    }
    out[at] = 0;
    return at;
}

// ---------------------------------------------------------------- rank (progress.ts)
static i32 ib_round(f32 x) { return bmf_f32_to_i32(bmf_floorf(x + 0.5f)); }   // Math.round

static i32 ib_xp_to_next(i32 rank) {
    i32 r = bmf_max_i32(0, rank - 1);
    return ib_round(140.0f + 45.0f * (f32)r + 6.0f * bmf_powf((f32)r, 1.5f));
}

typedef struct ib_rank_info { i32 rank, into, need; } ib_rank_info;

static ib_rank_info ib_rank_of(i32 xp) {
    i32 rank = 1;
    i32 left = bmf_max_i32(0, xp);
    while (left >= ib_xp_to_next(rank)) {
        left -= ib_xp_to_next(rank);
        rank++;
    }
    ib_rank_info out = { rank, left, ib_xp_to_next(rank) };
    return out;
}

static const char* ib_rank_title(i32 rank) { return IB_RANK_TITLES[bmf_min_i32(9, (bmf_max_i32(1, rank) - 1) / 5)]; }

static b32 ib_pace_unlocked(const ib_meta* m, i32 pace) {
    return m->best_distance >= IB_PACE_UNLOCK_DISTANCE[pace] || (IB_PACE_UNLOCK_CHAIN[pace] > 0.0f && m->best_chain >= IB_PACE_UNLOCK_CHAIN[pace]);
}

static b32 ib_mutators_unlocked(const ib_meta* m) { return m->best_distance >= 2500.0f || m->runs >= 12; }

// What a finished run contributes (progress.ts RunFacts).
typedef struct ib_run_facts {
    f32 distance;
    i32 perfects, walls, nears, enemies, dashes;
    f32 max_chain, max_speed;
    i32 fragments, pace, mutator, core;
    b32 daily;
} ib_run_facts;

// XP of a run, its parts (Distance, Landings, Lines, Flow, Fragments) rounded after the pace and
// mutator multiplier (progress.ts runXp).
enum { IB_XP_PARTS = 5 };
static const char* const IB_XP_PART_NAMES[IB_XP_PARTS] = { "Distance", "Landings", "Lines", "Flow", "Fragments" };
static i32 ib_run_xp(const ib_run_facts* run, i32* parts) {
    f32 raw[IB_XP_PARTS] = {
        run->distance / 8.0f, (f32)(run->perfects * 4), (f32)(run->walls * 3 + run->enemies * 3 + run->nears * 5),
        bmf_floorf(run->max_chain / 2.0f) * 2.0f, (f32)(run->fragments * 25),
    };
    f32 mul = IB_PACE_XP[run->pace] * IB_MUTATOR_XP[run->mutator];
    i32 total = 0;
    for (i32 i = 0; i < IB_XP_PARTS; i++) {
        parts[i] = bmf_max_i32(0, ib_round(raw[i] * mul));
        total += parts[i];
    }
    return total;
}

// Pays every rank reached but not yet rewarded (progress.ts grantRanks). Returns the ranks paid;
// `first` gets the first of them.
static i32 ib_grant_ranks(ib_meta* m, i32* first) {
    i32 rank = ib_rank_of(m->xp).rank;
    i32 paid = 0;
    *first = m->rank_claimed + 1;
    while (m->rank_claimed < rank) {
        i32 r = ++m->rank_claimed;
        m->echoes += 4 + r;   // rankPurse
        for (i32 i = 0; i < IB_RANK_REWARD_COUNT; i++) {
            if (IB_RANK_REWARDS[i].rank != r) continue;
            if (IB_RANK_REWARDS[i].trail >= 0) m->trails |= 1u << IB_RANK_REWARDS[i].trail;
            m->echoes += IB_RANK_REWARDS[i].echoes;
        }
        paid++;
    }
    return paid;
}

static i32 ib_next_rank_reward(i32 rank) {
    for (i32 i = 0; i < IB_RANK_REWARD_COUNT; i++) if (IB_RANK_REWARDS[i].rank > rank) return i;
    return -1;
}

// ---------------------------------------------------------------- mastery
static i32 ib_mastery_level(f32 meters) {
    i32 level = 1;
    for (i32 i = 1; i < IB_MASTERY_LEVELS; i++) if (meters >= IB_MASTERY_METERS[i]) level = i + 1;
    return level;
}

static f32 ib_mastery_share(f32 meters) {
    i32 level = ib_mastery_level(meters);
    if (level >= IB_MASTERY_LEVELS) return 1.0f;
    f32 from = IB_MASTERY_METERS[level - 1], next = IB_MASTERY_METERS[level];
    return (meters - from) / (next - from);
}

static f32 ib_mastery_echo_mul(i32 level) { return 1.0f + (f32)(level - 1) * IB_MASTERY_ECHO_BONUS; }

// ---------------------------------------------------------------- challenges
static f32 ib_challenge_value(const ib_meta* m, i32 metric, const ib_run_facts* run) {
    switch (metric) {
    case IB_METRIC_RUN_DISTANCE: return run ? run->distance : 0.0f;
    case IB_METRIC_LIFE_PERFECTS: return (f32)m->life_perfects;
    case IB_METRIC_RUN_WALLS: return run ? (f32)run->walls : 0.0f;
    case IB_METRIC_LIFE_ENEMIES: return (f32)m->life_enemies;
    case IB_METRIC_MAX_SPEED: return m->best_speed;
    case IB_METRIC_BEST_CHAIN: return m->best_chain;
    case IB_METRIC_BIOMES: return (f32)ib_bit_count(m->visited);
    case IB_METRIC_RUN_NEARS: return run ? (f32)run->nears : 0.0f;
    case IB_METRIC_DAILY: return run && run->daily ? run->distance : 0.0f;
    case IB_METRIC_LIFE_DASHES: return (f32)m->life_dashes;
    case IB_METRIC_RUNS: return (f32)m->runs;
    case IB_METRIC_FRAGMENTS: return (f32)ib_bit_count(m->fragments);
    case IB_METRIC_LIFE_DISTANCE: return m->life_distance;
    case IB_METRIC_HARD_DISTANCE: return run && run->pace >= IB_PACE_HARD ? run->distance : 0.0f;
    case IB_METRIC_RUN_PERFECTS: return run ? (f32)run->perfects : 0.0f;
    case IB_METRIC_CORES: return (f32)ib_bit_count(m->cores);
    default: return 0.0f;
    }
}

// A payout: echoes, XP and the tiers or contracts it cleared (for the results screen).
enum { IB_PAYOUT_LINES = 40 };
typedef struct ib_payout {
    i32 echoes, xp;
    i32 count;
    i32 what[IB_PAYOUT_LINES];   // challenge index * 8 + tier, or contract index
} ib_payout;

// Advances every challenge and pays each tier crossed; `run` 0 outside a run (progress.ts
// settleChallenges).
static void ib_settle_challenges(ib_meta* m, const ib_run_facts* run, ib_payout* out) {
    __builtin_memset(out, 0, sizeof *out);
    for (i32 c = 0; c < IB_CHALLENGE_COUNT; c++) {
        const ib_challenge_def* def = &IB_CHALLENGES[c];
        m->challenge_progress[c] = bmf_fmaxf(m->challenge_progress[c], ib_challenge_value(m, def->metric, run));
        while (m->challenge_tier[c] < def->tier_count && m->challenge_progress[c] >= (f32)def->goals[m->challenge_tier[c]]) {
            out->echoes += def->rewards[m->challenge_tier[c]];
            out->xp += 30 + m->challenge_tier[c] * 25;   // challengeXp
            if (out->count < IB_PAYOUT_LINES) out->what[out->count++] = c * 8 + m->challenge_tier[c];
            m->challenge_tier[c]++;
        }
    }
    m->echoes += out->echoes;
    m->xp += out->xp;
}

// ---------------------------------------------------------------- contracts
static f32 ib_contract_goal(const ib_contract_def* def, i32 rank) {
    if (!def->scales) return def->base;
    f32 k = 1.0f + bmf_fminf(1.2f, (f32)(rank - 1) * 0.06f);
    f32 raw = def->base * k;
    f32 step = raw >= 200.0f ? 50.0f : 1.0f;
    return bmf_floorf(raw / step + 0.5f) * step;
}

// Deals the day's contracts if the board is stale: the same day and pool always deal the same hand
// (progress.ts ensureContracts). Returns whether it dealt.
static b32 ib_ensure_contracts(ib_meta* m, u32 day) {
    if (day == 0u) return 0;
    i32 rank = ib_rank_of(m->xp).rank;
    if (rank < IB_CONTRACTS_RANK || m->contract_day == day) return 0;
    b32 mutators_open = ib_mutators_unlocked(m);
    i32 pool[IB_CONTRACT_DEF_COUNT];
    i32 n = 0;
    for (i32 i = 0; i < IB_CONTRACT_DEF_COUNT; i++) {
        i32 needs = IB_CONTRACTS[i].needs;
        if (needs == IB_NEEDS_ALT_CORE && !(m->cores & ~(1u << IB_CORE_BALANCED))) continue;
        if (needs == IB_NEEDS_MUTATORS && !mutators_open) continue;
        pool[n++] = i;
    }
    char key[16], text[40];
    ib_day_text(day, key, (i32)sizeof key);
    i32 length = bmf_fmt_buf(text, (i32)sizeof text, "contracts:%s", key);
    u32 rng = ib_fnv1a(text, length);
    if (rng == 0u) rng = 1u;
    m->contract_day = day;
    m->contract_count = 0;
    while (m->contract_count < IB_CONTRACTS_PER_DAY && n > 0) {
        i32 at = ib_rng_index(&rng, n);
        i32 id = pool[at];
        for (i32 i = at + 1; i < n; i++) pool[i - 1] = pool[i];
        n--;
        i32 k = m->contract_count++;
        m->contract_id[k] = id;
        m->contract_goal[k] = ib_contract_goal(&IB_CONTRACTS[id], rank);
        m->contract_progress[k] = 0.0f;
        m->contract_done[k] = 0;
    }
    return 1;
}

// The streak as it stands on `day`: it lapses once a whole day passes without a sweep.
static i32 ib_live_streak(const ib_meta* m, u32 day) {
    return m->last_sweep != 0u && (m->last_sweep == day || m->last_sweep == ib_previous_day(day)) ? m->streak : 0;
}

static f32 ib_contract_value(i32 metric, const ib_run_facts* run) {
    switch (metric) {
    case IB_CMETRIC_RUN_DISTANCE: return run->distance;
    case IB_CMETRIC_RUN_PERFECTS: return (f32)run->perfects;
    case IB_CMETRIC_RUN_WALLS: return (f32)run->walls;
    case IB_CMETRIC_RUN_NEARS: return (f32)run->nears;
    case IB_CMETRIC_RUN_CHAIN: return run->max_chain;
    case IB_CMETRIC_RUN_DASHES: return (f32)run->dashes;
    case IB_CMETRIC_RUN_ENEMIES: return (f32)run->enemies;
    case IB_CMETRIC_RUN_SPEED: return run->max_speed;
    case IB_CMETRIC_HARD_DISTANCE: return run->pace >= IB_PACE_HARD ? run->distance : 0.0f;
    case IB_CMETRIC_OFF_CORE: return run->core != IB_CORE_BALANCED ? run->distance : 0.0f;
    case IB_CMETRIC_MUTATOR: return run->mutator != IB_MUTATOR_NONE ? run->distance : 0.0f;
    case IB_CMETRIC_NO_DASH: return run->dashes == 0 ? run->distance : 0.0f;
    case IB_CMETRIC_DAILY: return run->daily ? run->distance : 0.0f;
    default: return 0.0f;
    }
}

// Pays each contract the run meets, once; a full board pays the sweep plus the streak bonus
// (progress.ts settleContracts). *sweep_bonus gets the sweep's echoes (0 without one).
static void ib_settle_contracts(ib_meta* m, const ib_run_facts* run, u32 day, ib_payout* out, i32* sweep_bonus) {
    __builtin_memset(out, 0, sizeof *out);
    *sweep_bonus = 0;
    if (day == 0u || m->contract_day != day || m->contract_count == 0) return;
    for (i32 k = 0; k < m->contract_count; k++) {
        if (m->contract_done[k]) continue;
        m->contract_progress[k] = bmf_fmaxf(m->contract_progress[k], ib_contract_value(IB_CONTRACTS[m->contract_id[k]].metric, run));
        if (m->contract_progress[k] >= m->contract_goal[k]) {
            m->contract_done[k] = 1;
            out->echoes += IB_CONTRACT_ECHOES;
            out->xp += IB_CONTRACT_XP;
            out->what[out->count++] = k;
        }
    }
    b32 all = 1;
    for (i32 k = 0; k < m->contract_count; k++) all = all && m->contract_done[k];
    if (out->count > 0 && all && m->last_sweep != day) {
        m->streak = m->last_sweep != 0u && m->last_sweep == ib_previous_day(day) ? m->streak + 1 : 1;
        m->last_sweep = day;
        *sweep_bonus = IB_CONTRACT_SWEEP_ECHOES + bmf_min_i32(7, bmf_max_i32(0, m->streak)) * 3;
        out->echoes += *sweep_bonus;
    }
    m->echoes += out->echoes;
    m->xp += out->xp;
}

// ---------------------------------------------------------------- workshop (save.ts buy/equip, progress.ts tune)
static i32 ib_module_level(const ib_meta* m, i32 id) { return m->module_levels[id] > 0 ? m->module_levels[id] : 1; }

enum { IB_TUNE_OK, IB_TUNE_NOT_OWNED, IB_TUNE_FULL, IB_TUNE_RANK, IB_TUNE_ECHOES };
static i32 ib_tune_block(const ib_meta* m, i32 id) {
    if (!((m->modules >> id) & 1u)) return IB_TUNE_NOT_OWNED;
    i32 level = ib_module_level(m, id);
    if (level >= IB_MAX_MODULE_LEVEL) return IB_TUNE_FULL;
    if (ib_rank_of(m->xp).rank < IB_TUNING_RANK[level + 1]) return IB_TUNE_RANK;
    if (m->echoes < IB_MODULE_COSTS[id] * (level == 1 ? 2 : 4)) return IB_TUNE_ECHOES;
    return IB_TUNE_OK;
}

static b32 ib_tune_module(ib_meta* m, i32 id) {
    if (ib_tune_block(m, id) != IB_TUNE_OK) return 0;
    i32 level = ib_module_level(m, id);
    m->echoes -= IB_MODULE_COSTS[id] * (level == 1 ? 2 : 4);
    m->module_levels[id] = level + 1;
    return 1;
}

// Cost and rank gate of the next module slot; 0 when every slot is built.
static b32 ib_next_slot(const ib_meta* m, i32* cost, i32* rank) {
    i32 n = m->slots + 1;
    if (n > IB_MAX_SLOTS) return 0;
    *cost = IB_SLOT_COST[n];
    *rank = n >= 3 ? IB_THIRD_SLOT_RANK : 0;
    return 1;
}

enum { IB_BUY_CORE, IB_BUY_MODULE, IB_BUY_TRAIL, IB_BUY_SLOT, IB_BUY_GRAVITY };
static b32 ib_buy(ib_meta* m, i32 kind, i32 id) {
    if (kind == IB_BUY_CORE) {
        if (((m->cores >> id) & 1u) || m->echoes < IB_CORE_COSTS[id]) return 0;
        m->echoes -= IB_CORE_COSTS[id];
        m->cores |= 1u << id;
        // Owning cores is itself a challenge: settle it now rather than after the next run.
        ib_payout payout;
        ib_settle_challenges(m, 0, &payout);
        i32 first;
        ib_grant_ranks(m, &first);
        return 1;
    }
    if (kind == IB_BUY_MODULE) {
        if (((m->modules >> id) & 1u) || m->echoes < IB_MODULE_COSTS[id]) return 0;
        m->echoes -= IB_MODULE_COSTS[id];
        m->modules |= 1u << id;
        return 1;
    }
    if (kind == IB_BUY_TRAIL) {
        if (IB_TRAIL_RANKS[id] || ((m->trails >> id) & 1u) || m->echoes < IB_TRAIL_COSTS[id]) return 0;
        m->echoes -= IB_TRAIL_COSTS[id];
        m->trails |= 1u << id;
        return 1;
    }
    if (kind == IB_BUY_SLOT) {
        i32 cost, rank;
        if (!ib_next_slot(m, &cost, &rank) || m->echoes < cost || ib_rank_of(m->xp).rank < rank) return 0;
        m->echoes -= cost;
        m->slots += 1;
        return 1;
    }
    if (kind == IB_BUY_GRAVITY) {
        if (m->gravity || m->echoes < IB_GRAVITY_COST) return 0;
        m->echoes -= IB_GRAVITY_COST;
        m->gravity = 1;
        return 1;
    }
    return 0;
}

static b32 ib_module_equipped(const ib_meta* m, i32 id) {
    for (i32 i = 0; i < m->equipped_count; i++) if (m->equipped_modules[i] == id) return 1;
    return 0;
}

// save.ts toggleModule: slot or remove; a full set drops the oldest.
static void ib_toggle_module(ib_meta* m, i32 id) {
    if (!((m->modules >> id) & 1u)) return;
    if (ib_module_equipped(m, id)) {
        i32 kept = 0;
        for (i32 i = 0; i < m->equipped_count; i++) if (m->equipped_modules[i] != id) m->equipped_modules[kept++] = m->equipped_modules[i];
        m->equipped_count = kept;
    } else if (m->equipped_count < m->slots) {
        m->equipped_modules[m->equipped_count++] = id;
    } else if (m->slots == 1) {
        m->equipped_modules[0] = id;
        m->equipped_count = 1;
    } else {
        for (i32 i = 1; i < m->equipped_count; i++) m->equipped_modules[i - 1] = m->equipped_modules[i];
        m->equipped_modules[m->equipped_count - 1] = id;
    }
}

static u32 ib_equipped_mask(const ib_meta* m) {
    u32 mask = 0;
    for (i32 i = 0; i < m->equipped_count; i++) mask |= 1u << m->equipped_modules[i];
    return mask;
}

// ---------------------------------------------------------------- committing a run (save.ts commitRun)
enum { IB_ECHO_PARTS = 7 };
static const char* const IB_ECHO_PART_NAMES[IB_ECHO_PARTS] = { "Road", "Pickups", "Style", "Mastery", "Challenges", "Contracts", "Rank" };

// The results screen's numbers (save.ts Summary).
typedef struct ib_summary {
    f32 distance;
    i32 score, chain;
    f32 speed;
    i32 death;              // IB_DEATH_*, or -1: the run was ended from the pause menu
    i32 echoes;
    i32 echo_parts[IB_ECHO_PARTS];
    b32 record, gift;
    i32 xp;
    i32 xp_parts[IB_XP_PARTS];
    i32 xp_challenges, xp_contracts;
    i32 rank_before, into_before, need_before;
    i32 rank_after, into_after, need_after;
    i32 rank_first, rank_count;   // ranks paid: rank_first .. rank_first + rank_count - 1
    i32 mastery_core, mastery_level;
    b32 mastery_leveled;
    f32 mastery_share, mastery_meters;
    ib_payout challenges;   // what: challenge * 8 + tier
    ib_payout contracts;    // what: board slot
    i32 sweep_bonus, streak;
} ib_summary;

static ib_run_facts ib_facts_of(const ib_sim* s, b32 daily) {
    ib_run_facts r;
    r.distance = s->distance;
    r.perfects = s->stats.perfects;
    r.walls = s->stats.walls;
    r.nears = s->stats.nears;
    r.enemies = s->stats.enemies;
    r.dashes = s->stats.dashes;
    r.max_chain = s->stats.max_chain;
    r.max_speed = s->stats.max_speed;
    r.fragments = s->fragments_found;
    r.pace = s->config.pace;
    r.mutator = s->config.mutator;
    r.core = s->config.core;
    r.daily = daily;
    return r;
}

static void ib_commit_run(ib_meta* m, const ib_sim* s, b32 daily, u32 day, b32 ended, ib_summary* out) {
    __builtin_memset(out, 0, sizeof *out);
    f32 distance = s->distance;
    f32 chain = s->stats.max_chain;
    f32 speed = s->stats.max_speed;
    out->record = distance > m->best_distance && distance > 30.0f;
    ib_rank_info before = ib_rank_of(m->xp);
    ib_run_facts run = ib_facts_of(s, daily);
    m->runs += 1;
    m->life_distance += distance;
    m->life_perfects += s->stats.perfects;
    m->life_bounces += s->stats.bounces;
    m->life_walls += s->stats.walls;
    m->life_enemies += s->stats.enemies;
    m->life_dashes += s->stats.dashes;
    m->life_nears += s->stats.nears;
    m->life_time += s->stats.time;
    if (distance > m->best_distance) {
        m->best_distance = distance;
        m->ghost_count = bmf_min_i32(s->ghost_count, IB_BEST_GHOST);
        for (i32 i = 0; i < m->ghost_count; i++) {
            m->ghost_t[i] = s->ghost_t[i];
            m->ghost_x[i] = s->ghost_x[i];
            m->ghost_y[i] = s->ghost_y[i];
        }
        m->ghost_seed = s->config.seed;
    }
    if (s->score > m->best_score) m->best_score = s->score;
    if (chain > m->best_chain) m->best_chain = chain;
    if (speed > m->best_speed) m->best_speed = speed;
    m->visited |= s->visited;
    m->seen |= s->seen;
    for (i32 i = 0; i < s->fragments_found; i++) m->fragments |= 1u << bmf_min_i32(IB_FRAGMENT_COUNT - 1, s->config.fragments + i);
    if (daily && (m->daily_day != day || distance > m->daily_distance)) {
        m->daily_distance = bmf_fmaxf(m->daily_day == day ? m->daily_distance : 0.0f, distance);
        m->daily_day = day;
        m->daily_score = s->score;
    }

    // Mastery pays at the level the core had going in; the run then feeds the next level.
    i32 core_id = s->config.core;
    i32 level_before = ib_mastery_level((f32)m->core_meters[core_id]);
    m->core_meters[core_id] += bmf_f32_to_i32(bmf_floorf(distance));
    i32 level_after = ib_mastery_level((f32)m->core_meters[core_id]);

    i32 style = s->stats.perfects * 2 + s->stats.nears + bmf_f32_to_i32(bmf_floorf(chain / 4.0f)) + s->fragments_found * 6;
    i32 road = bmf_f32_to_i32(bmf_floorf(distance / 75.0f));
    i32 base = road + s->echoes + style;
    i32 mastery = bmf_f32_to_i32(bmf_floorf((f32)base * (ib_mastery_echo_mul(level_before) - 1.0f)));
    m->echoes += base + mastery;

    // Deal before this run's XP lands, so a run that unlocks contracts doesn't also clear them.
    ib_ensure_contracts(m, day);
    i32 xp = ib_run_xp(&run, out->xp_parts);
    m->xp += xp;
    ib_settle_challenges(m, &run, &out->challenges);
    ib_settle_contracts(m, &run, day, &out->contracts, &out->sweep_bonus);
    out->streak = m->streak;
    i32 purse_from = m->echoes;
    out->rank_count = ib_grant_ranks(m, &out->rank_first);
    i32 ranks = m->echoes - purse_from;
    out->echoes = base + mastery + out->challenges.echoes + out->contracts.echoes + ranks;
    out->echo_parts[0] = road;
    out->echo_parts[1] = s->echoes;
    out->echo_parts[2] = style;
    out->echo_parts[3] = mastery;
    out->echo_parts[4] = out->challenges.echoes;
    out->echo_parts[5] = out->contracts.echoes;
    out->echo_parts[6] = ranks;

    if (!m->gifted) {
        m->gifted = 1;
        m->trails |= 1u << IB_TRAIL_EMBER;
        out->gift = 1;
    }
    m->tutorial_done = 1;
    for (i32 i = IB_RECORDS - 1; i > 0; i--) m->records[i] = m->records[i - 1];
    ib_record* rec = &m->records[0];
    rec->distance = distance;
    rec->score = bmf_f32_to_i32(bmf_floorf(s->score));
    rec->chain = bmf_f32_to_i32(bmf_floorf(chain));
    rec->speed = ib_round(speed);
    rec->seed = s->config.seed;
    rec->pace = s->config.pace;
    rec->core = core_id;
    rec->day = day;
    m->record_count = bmf_min_i32(IB_RECORDS, m->record_count + 1);

    ib_rank_info after = ib_rank_of(m->xp);
    out->distance = distance;
    out->score = bmf_f32_to_i32(bmf_floorf(s->score));
    out->chain = bmf_f32_to_i32(bmf_floorf(chain));
    out->speed = bmf_floorf(speed * 10.0f + 0.5f) / 10.0f;
    out->death = ended && !s->dead ? -1 : s->death;
    out->xp_challenges = out->challenges.xp;
    out->xp_contracts = out->contracts.xp;
    out->xp = xp + out->challenges.xp + out->contracts.xp;
    out->rank_before = before.rank;
    out->into_before = before.into;
    out->need_before = before.need;
    out->rank_after = after.rank;
    out->into_after = after.into;
    out->need_after = after.need;
    out->mastery_core = core_id;
    out->mastery_level = level_after;
    out->mastery_leveled = level_after > level_before;
    out->mastery_meters = (f32)m->core_meters[core_id];
    out->mastery_share = ib_mastery_share(out->mastery_meters);
}

// The loadout of a run from the meta record (Game.ts makeRun).
static void ib_meta_config(const ib_meta* m, ib_config* c, b32 tutorial) {
    c->pace = m->last_pace;
    c->core = m->equipped_core;
    c->mutator = m->last_mutator;
    c->gravity_ability = m->gravity;
    c->modules = ib_equipped_mask(m);
    for (i32 i = 0; i < IB_MODULE_COUNT; i++) c->module_levels[i] = ib_module_level(m, i);
    c->seen = m->seen;
    c->visited = m->visited;
    c->tutorial = tutorial;
    c->lifetime_perfects = m->life_perfects;
    c->lifetime_walls = m->life_walls;
    c->fragments = ib_bit_count(m->fragments);
    c->best_chain = m->best_chain;
    c->best_distance = m->best_distance;
    c->personal_best = m->best_distance;
}
