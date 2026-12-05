// test_job.c: the job system (task 1B-12): parallel-for covers every index exactly once at any
// worker count (also when the chunks overflow the queue), workers keep getting chunks after the
// ring wraps, and physics gives the same state hash with 0, 1, 3 and 7 workers over 10 000 ticks
// (SPEC §6 rule 6, D-29).

static u8 job_test_marks[200000];
static i32 job_test_worker_chunks;   // chunks run on worker threads (not the caller)

static void job_test_mark(void* user, i32 begin, i32 end) {
    (void)user;
    for (i32 i = begin; i < end; i++) job_test_marks[i]++;
    if (!bmf_platform_is_main_thread()) bmf_atomic_add_i32(&job_test_worker_chunks, 1);
}

// ---------------------------------------------------------------- job.parallel_for
static void test_job_parallel_for(bmf_test* t) {
    static const i32 workers[4] = { 0, 1, 3, 7 };
    i32 wrong = 0, rounds = 0, idle_worker_counts = 0;
    for (i32 k = 0; k < 4; k++) {
        bmf_job_init(workers[k]);
        bmf_check_eq_i64(t, bmf_job_worker_count(), workers[k], __FILE__, __LINE__, "worker count");
        // Many small and a few large runs, chunk sizes that do and do not divide the count.
        for (i32 round = 0; round < 300; round++, rounds++) {
            i32 count = round % 10 == 0 ? 200000 : 1 + (round * 7919) % 5000;
            i32 chunk = 1 + (round * 31) % 97;
            if (round % 10 == 0) chunk = 37;   // 5 406 chunks: more than the queue holds
            bmf_memset(job_test_marks, 0, (i64)count);
            bmf_job_parallel_for(count, chunk, job_test_mark, 0);
            for (i32 i = 0; i < count; i++) wrong += job_test_marks[i] != 1;
            if (round == 0) bmf_atomic_store_i32(&job_test_worker_chunks, 0);
        }
        // Round 0 pushes 5 406 chunks, so the ring has wrapped: workers must still get chunks after
        // that (a ring that stops reusing its cells looks full forever and runs everything inline).
        if (workers[k] > 0 && bmf_atomic_load_i32(&job_test_worker_chunks) == 0) idle_worker_counts++;
        bmf_job_shutdown();
        bmf_check_eq_i64(t, bmf_job_worker_count(), 0, __FILE__, __LINE__, "inline after shutdown");
    }
    char note[120];
    bmf_fmt_buf(note, (i32)sizeof note, "%i parallel-fors at 0, 1, 3 and 7 workers: %i indices not covered exactly once", rounds, wrong);
    bmf_check(t, wrong == 0, __FILE__, __LINE__, note);
    bmf_check(t, idle_worker_counts == 0, __FILE__, __LINE__, "workers ran no chunk after the ring wrapped");
    bmf_test_note(t, note);
}

// ---------------------------------------------------------------- physics.jobs.deterministic
// 80 discs and 16 boxes in a walled pit, kicked awake every 500 ticks; the narrowphase runs in
// parallel from 32 pairs here (phys_narrow_parallel_min), so it splits a few hundred pairs into
// chunks of 64 every tick. The state hash every 1 000 ticks must be the same at every worker count.
// (Timings in the note are debug-build wall clock on a shared machine: run-to-run noise.)
static void job_test_physics(i32 workers, u64* hashes, i32* largest_pairs) {
    bmf_job_init(workers);
    phys_narrow_parallel_min = 32;
    bmf_phys_world* w = solver_test_init();
    solver_test_box(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(0.0f, -1.0f), 0.0f, 8.0f, 1.0f, 0.6f, 0.0f);
    solver_test_box(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(-8.0f, 8.0f), 0.0f, 1.0f, 9.0f, 0.6f, 0.0f);
    solver_test_box(w, BMF_PHYS_BODY_STATIC, bmf_v2_make(8.0f, 8.0f), 0.0f, 1.0f, 9.0f, 0.6f, 0.0f);
    bmf_phys_body_desc bd = bmf_phys_body_desc_default();
    bmf_phys_shape_desc sd = bmf_phys_shape_desc_default();
    sd.geometry = bmf_phys_geometry_circle(bmf_v2_make(0.0f, 0.0f), 0.25f);
    sd.restitution = 0.3f;
    for (i32 i = 0; i < 80; i++) {
        bd.position = bmf_v2_make(-6.5f + (f32)(i % 20) * 0.65f, 0.5f + (f32)(i / 20) * 0.6f);
        bmf_phys_shape_create(w, bmf_phys_body_create(w, &bd), &sd);
    }
    for (i32 i = 0; i < 16; i++) solver_test_box(w, BMF_PHYS_BODY_DYNAMIC, bmf_v2_make(-6.0f + (f32)(i % 8) * 1.5f, 4.0f + (f32)(i / 8) * 0.8f), 0.2f * (f32)i, 0.3f, 0.2f, 0.5f, 0.1f);
    for (i32 tick = 0; tick < 10000; tick++) {
        if (tick % 500 == 250) {
            bmf_handle b = bmf_phys_body_at(w, 3 + (tick / 500) % 96);
            bmf_phys_body_apply_impulse(w, b, bmf_v2_make(0.5f, 4.0f), bmf_phys_body_world_center(w, b));
        }
        bmf_phys_step(w, 1.0f / 60.0f);
        if ((tick + 1) % 1000 == 0) hashes[(tick + 1) / 1000 - 1] = bmf_hash(&solver_test_world, sizeof solver_test_world, 0);
        if (tick == 5000) *largest_pairs = w->contact_count;
    }
    phys_narrow_parallel_min = 512;
    bmf_job_shutdown();
}

static void test_physics_jobs_deterministic(bmf_test* t) {
    static const i32 workers[4] = { 0, 1, 3, 7 };
    static u64 hashes[4][10];
    i64 ns[4];
    i32 pairs = 0;
    for (i32 k = 0; k < 4; k++) {
        i64 start = bmf_platform_time_ns();
        job_test_physics(workers[k], hashes[k], &pairs);
        ns[k] = bmf_platform_time_ns() - start;
    }
    i32 different = 0;
    for (i32 k = 1; k < 4; k++)
        for (i32 h = 0; h < 10; h++) different += hashes[k][h] != hashes[0][h];
    char note[260];
    bmf_fmt_buf(note, (i32)sizeof note, "10 000 ticks of 96 bodies (%i contacts at tick 5000): final hash %016lx; %i of 30 checkpoint hashes differ from inline; "
                "this build: %li ms inline, %li ms at 1, %li at 3, %li at 7 workers", pairs, hashes[0][9], different,
                ns[0] / 1000000, ns[1] / 1000000, ns[2] / 1000000, ns[3] / 1000000);
    bmf_check(t, different == 0, __FILE__, __LINE__, note);
    bmf_test_note(t, note);
}
