// job.c: the job system (task 1B-12). Contract in job.h.
//
// Queue: a bounded MPMC ring of BMF_JOB_QUEUE_CAPACITY cells, Vyukov's algorithm: each cell
// carries a sequence number; a producer may fill cell pos & mask when its sequence equals pos and
// publishes it with sequence pos + 1; a consumer may take it when its sequence equals pos + 1 and
// frees it with sequence pos + capacity. The enqueue and dequeue counters are claimed with CAS
// and sit on their own cache lines. Workers sleep on a futex semaphore that parallel-for signals
// once per chunk (capped at the worker count); a worker drains the queue each time it wakes.
// A parallel-for counts its chunks down with an atomic counter; the caller runs queued chunks
// until it reaches zero (spinning with `pause` only while the last chunks finish on workers).

typedef struct job_record {
    bmf_job_range_fn fn;
    void* user;
    i32 begin, end;
    i32* remaining;   // the parallel-for's chunks not finished yet
} job_record;

typedef struct job_cell {
    i64 sequence;
    job_record record;
} job_cell;

static struct {
    __attribute__((aligned(64))) i64 enqueue_position;
    __attribute__((aligned(64))) i64 dequeue_position;
    __attribute__((aligned(64))) job_cell cells[BMF_JOB_QUEUE_CAPACITY];
    bmf_thread threads[BMF_JOB_MAX_WORKERS];
    i32 worker_count;
    i32 stop;
    bmf_semaphore work;
} job;

static b32 job_push(const job_record* record) {
    i64 mask = BMF_JOB_QUEUE_CAPACITY - 1;
    i64 position = bmf_atomic_load_i64(&job.enqueue_position);
    for (;;) {
        job_cell* cell = &job.cells[position & mask];
        i64 difference = bmf_atomic_load_i64(&cell->sequence) - position;
        if (difference == 0) {
            if (bmf_atomic_cas_i64(&job.enqueue_position, position, position + 1)) {
                cell->record = *record;
                bmf_atomic_store_i64(&cell->sequence, position + 1);
                return 1;
            }
            position = bmf_atomic_load_i64(&job.enqueue_position);
        } else if (difference < 0) {
            return 0;   // full
        } else {
            position = bmf_atomic_load_i64(&job.enqueue_position);
        }
    }
}

static b32 job_pop(job_record* out) {
    i64 mask = BMF_JOB_QUEUE_CAPACITY - 1;
    i64 position = bmf_atomic_load_i64(&job.dequeue_position);
    for (;;) {
        job_cell* cell = &job.cells[position & mask];
        i64 difference = bmf_atomic_load_i64(&cell->sequence) - (position + 1);
        if (difference == 0) {
            if (bmf_atomic_cas_i64(&job.dequeue_position, position, position + 1)) {
                *out = cell->record;
                bmf_atomic_store_i64(&cell->sequence, position + mask + 1);
                return 1;
            }
            position = bmf_atomic_load_i64(&job.dequeue_position);
        } else if (difference < 0) {
            return 0;   // empty
        } else {
            position = bmf_atomic_load_i64(&job.dequeue_position);
        }
    }
}

static void job_run(const job_record* r) {
    r->fn(r->user, r->begin, r->end);
    bmf_atomic_add_i32(r->remaining, -1);
}

static void job_worker(void* user) {
    (void)user;
    for (;;) {
        bmf_semaphore_wait(&job.work);
        if (bmf_atomic_load_i32(&job.stop)) return;
        job_record r;
        while (job_pop(&r)) job_run(&r);
    }
}

void bmf_job_init(i32 workers) {
    BMF_ASSERT(bmf_platform_is_main_thread() && job.worker_count == 0 && "bmf_job_init: main thread, not running (bmf_job_shutdown first)");
    if (workers < 0) workers = bmf_platform_cpu_count() - 1;
    if (workers > BMF_JOB_MAX_WORKERS) workers = BMF_JOB_MAX_WORKERS;
    if (workers < 0) workers = 0;
    job.enqueue_position = 0;
    job.dequeue_position = 0;
    for (i32 i = 0; i < BMF_JOB_QUEUE_CAPACITY; i++) job.cells[i].sequence = i;
    job.stop = 0;
    job.work.count = 0;
    job.work.waiters = 0;
    for (i32 i = 0; i < workers; i++) {
        char name[32];
        bmf_fmt_buf(name, (i32)sizeof name, "bmf job worker %i", i + 1);
        job.threads[i] = bmf_platform_thread_start(job_worker, 0, 256 * 1024, name);
    }
    bmf_atomic_store_i32(&job.worker_count, workers);
}

void bmf_job_shutdown(void) {
    BMF_ASSERT(bmf_platform_is_main_thread() && "bmf_job_shutdown: main thread");
    i32 workers = job.worker_count;
    if (workers == 0) return;
    bmf_atomic_store_i32(&job.stop, 1);
    bmf_semaphore_signal(&job.work, workers);
    for (i32 i = 0; i < workers; i++) bmf_platform_thread_join(&job.threads[i]);
    bmf_atomic_store_i32(&job.worker_count, 0);
}

i32 bmf_job_worker_count(void) { return bmf_atomic_load_i32(&job.worker_count); }

void bmf_job_parallel_for(i32 count, i32 chunk, bmf_job_range_fn fn, void* user) {
    BMF_ASSERT(count >= 0 && chunk >= 1 && fn && "bmf_job_parallel_for: count >= 0, chunk >= 1, fn");
    if (count == 0) return;
    i32 chunks = (count - 1) / chunk + 1;
    if (job.worker_count == 0 || chunks == 1) {
        fn(user, 0, count);
        return;
    }
    BMF_ASSERT(bmf_platform_is_main_thread() && "bmf_job_parallel_for: main thread only");
    i32 remaining = chunks;
    i32 queued = 0;
    for (i32 c = 0; c < chunks; c++) {
        job_record r = { fn, user, c * chunk, c * chunk + chunk < count ? c * chunk + chunk : count, &remaining };
        if (job_push(&r)) queued++;
        else job_run(&r);   // the queue is full: the caller does it now
    }
    if (queued > 0) bmf_semaphore_signal(&job.work, queued < job.worker_count ? queued : job.worker_count);
    job_record r;
    while (bmf_atomic_load_i32(&remaining) > 0) {
        if (job_pop(&r)) job_run(&r);
        else bmf_cpu_pause();
    }
}
