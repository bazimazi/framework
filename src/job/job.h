// job.h: the job system (SPEC §13, D-29, task 1B-12). Engine side: games do not call it.
//
// A fixed pool of worker threads (min(cores - 1, 7) by default; 0 = inline, the web Phase 1 mode)
// takes job records from one bounded MPMC ring (Vyukov's algorithm, written from its published
// description). The only entry is a parallel-for over [0, count) in fixed-size chunks: the caller
// pushes the chunks, wakes workers and runs chunks itself until all are done (wait with
// participation). Because jobs write disjoint outputs by index (SPEC §6 rule 6), results never
// depend on the worker count or the scheduling, so it is allowed from simulation code.
// Workers run with the main thread's FPU state (bmf_platform_thread_start) and must not call
// main-thread-only functions (scratch arenas, profiler zones, logging to the protocol, draw, GPU).
#ifndef BMF_JOB_H
#define BMF_JOB_H

enum {
    BMF_JOB_MAX_WORKERS = 7,
    BMF_JOB_QUEUE_CAPACITY = 4096,   // chunks queued at once (power of two); more run on the caller
};

// Processes the indices [begin, end) of a parallel-for; writes only outputs owned by those indices.
typedef void (*bmf_job_range_fn)(void* user, i32 begin, i32 end);

// Starts `workers` worker threads (< 0: min(cpu_count - 1, BMF_JOB_MAX_WORKERS); clamped to
// 0..BMF_JOB_MAX_WORKERS; 0 = inline: parallel-for runs on the caller). Main thread; call
// bmf_job_shutdown before starting again. Before any init the system is inline. O(workers) thread starts.
void bmf_job_init(i32 workers);
// Stops and joins the workers; back to inline. Main thread, no parallel-for running. O(workers).
void bmf_job_shutdown(void);
// The running worker count (0 when inline). Any thread. O(1).
i32 bmf_job_worker_count(void);
// Runs fn over [0, count) in chunks of `chunk` indices (>= 1; the last may be shorter), on the
// workers and the calling thread; returns when every chunk is done. Inline (no workers, or a single
// chunk): one call fn(user, 0, count). Main thread only, not nested. O(count / chunk) queue operations.
void bmf_job_parallel_for(i32 count, i32 chunk, bmf_job_range_fn fn, void* user);

#endif // BMF_JOB_H
