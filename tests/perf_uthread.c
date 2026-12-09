/* Performance tests for the user-level thread scheduler. */
#include "../src/uthread.h"
#include "perf.h"

enum {
    YIELDS_PER_THREAD   = 500000,
    CREATE_RUN_CYCLES   = 2000,
    /* Kept below the scheduler's back-off threshold (2000 idle rounds), so
     * this measures the latency-critical path, not the deliberate sleep. */
    IDLE_POLLS_PER_RUN  = 1000,
    IDLE_RUNS           = 200
};

static void yielding_thread(void *arg)
{
    (void)arg;
    for (int i = 0; i < YIELDS_PER_THREAD; i++)
        uthread_yield();
}

static void measure_context_switch(void)
{
    uthread_create(yielding_thread, NULL);
    uthread_create(yielding_thread, NULL);

    double start = perf_now_ns();
    uthread_run();
    double elapsed = perf_now_ns() - start;

    double switches = (double)uthread_context_switches();
    perf_expect_at_most("context switch (thread <-> scheduler)", elapsed / switches, "ns/switch",
                        "PERF_MAX_NS_PER_SWITCH", 2000.0);
}

static void empty_thread(void *arg) { (void)arg; }

static void measure_create_and_run(void)
{
    double start = perf_now_ns();
    for (int cycle = 0; cycle < CREATE_RUN_CYCLES; cycle++) {
        for (int i = 0; i < UTHREAD_MAX_THREADS; i++)
            uthread_create(empty_thread, NULL);
        uthread_run();
    }
    double elapsed = perf_now_ns() - start;
    double per_thread = elapsed / ((double)CREATE_RUN_CYCLES * UTHREAD_MAX_THREADS);
    perf_expect_at_most("create + run + finish one thread", per_thread, "ns/thread",
                        "PERF_MAX_NS_PER_THREAD", 20000.0);
}

static int polls_done;

static void idle_polling_thread(void *arg)
{
    (void)arg;
    while (polls_done < IDLE_POLLS_PER_RUN) {
        polls_done++;
        uthread_yield_idle();
    }
}

/* Cost of one all-idle round (poll + sched_yield): bounds how fast a waiting
 * thread notices that a child process changed state. */
static void measure_idle_round(void)
{
    double elapsed = 0.0;
    for (int run = 0; run < IDLE_RUNS; run++) {
        polls_done = 0;
        uthread_create(idle_polling_thread, NULL);
        double start = perf_now_ns();
        uthread_run();
        elapsed += perf_now_ns() - start;
    }
    perf_expect_at_most("idle polling round (before back-off)",
                        elapsed / ((double)IDLE_RUNS * IDLE_POLLS_PER_RUN),
                        "ns/round", "PERF_MAX_NS_PER_IDLE_ROUND", 50000.0);
}

int main(void)
{
    printf("== perf_uthread ==\n");
    measure_context_switch();
    measure_create_and_run();
    measure_idle_round();
    return PERF_SUMMARY("perf_uthread");
}
