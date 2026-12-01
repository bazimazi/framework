# src/job

The job system (SPEC §13, D-29). **Done: 1B-12** (`job.h`, `job.c`). Engine side only: games do not call it. The runtime starts the workers for the whole run (`bmf_core_run`, flag `--jobs N`, 0..7; default min(cores - 1, 7)); unit tests and code before any `bmf_job_init` run inline.

## Invariants (to keep)
- One API on every platform (D-29). With no workers (`--jobs 0`, web Phase 1) a parallel-for is one call `fn(user, 0, count)` on the caller; with workers the same chunks run anywhere. Because jobs write disjoint outputs by index (SPEC §6 rule 6), results never depend on the worker count: physics hashes are identical at 0, 1, 3 and 7 workers (`physics.jobs.deterministic`, 10 000 ticks; the circles2k and bullets1k replays verify at every count).
- Parallel-for splits [0, count) into fixed-size chunks (the caller's choice), never "one chunk per worker".
- Workers get the main thread's FPU state (`bmf_platform_thread_start` runs `bmf_fpu_setup`, D-37 rule 10). They must not use main-thread-only facilities: scratch arenas, profiler zones, the protocol, draw, GPU. So a job function only reads shared data and writes its own indices.
- Waiting participates: the caller runs queued chunks until its count reaches zero, then spins with `pause` only while the last chunks finish on workers. Not nested, main thread only.

## Data layout
- `job.cells[4096]`: the bounded MPMC ring (Vyukov's algorithm from its published description): per cell a sequence number and a job record (function, user pointer, range, pointer to the parallel-for's remaining-chunk counter). Enqueue and dequeue counters on their own cache lines, claimed with CAS. A full ring makes the caller run the chunk itself.
- Workers sleep on a futex semaphore; a parallel-for signals min(queued chunks, workers) units and a woken worker drains the ring.

## Hot paths
- Physics narrowphase (`phys_update_contacts`): manifolds of the broadphase pairs computed over the pair array in chunks of 64 into an array indexed by pair, then the sequential contact merge uses them. Below 512 pairs it runs on the caller (`phys_narrow_parallel_min`; waking workers costs more than they save).
- Measured (win64 -O2 LTO, this 8-thread machine): circles-2k-pile awake tick p50 1.24..1.26 ms inline, 1.19..1.25 ms with 7 workers (3..5 %; about 7 700 pairs, but disc pairs are cheap: the narrowphase is a small part of a step); bullets-1k unchanged (0.19 ms; too few pairs). 1 200 parallel-fors of up to 200 000 indices cover every index exactly once at 0, 1, 3 and 7 workers, also when the chunks overflow the ring; after the ring has wrapped, workers still get chunks (`job.parallel_for`).

## Limits
- At most 7 workers, 4 096 queued chunks (more run on the caller). One parallel-for at a time, from the main thread.
- Only the narrowphase is parallel so far; the solver, broadphase and contact merge run on the main thread.
