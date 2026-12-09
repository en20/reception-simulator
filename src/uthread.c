#define _GNU_SOURCE
#include "uthread.h"

#include <sched.h>
#include <stdbool.h>
#include <stdlib.h>
#include <time.h>
#include <ucontext.h>

#define NO_THREAD                     (-1)
#define BUSY_IDLE_ROUNDS_BEFORE_SLEEP 2000
#define IDLE_SLEEP_NANOSECONDS        (100 * 1000)

typedef enum { THREAD_UNUSED = 0, THREAD_READY, THREAD_FINISHED } thread_state_t;

typedef struct {
    ucontext_t      context;
    void           *stack;
    thread_state_t  state;
    uthread_entry_t entry;
    void           *arg;
} uthread_t;

static uthread_t     threads[UTHREAD_MAX_THREADS];
static int           thread_count;
static int           running_thread = NO_THREAD;
static ucontext_t    scheduler_context;
static bool          progress_in_round;
static unsigned long context_switches;

/* Entry point of every thread. When the user function returns, uc_link
 * transfers control back to the scheduler. */
static void thread_trampoline(void)
{
    uthread_t *self = &threads[running_thread];
    self->entry(self->arg);
    self->state = THREAD_FINISHED;
    progress_in_round = true;
}

int uthread_create(uthread_entry_t entry, void *arg)
{
    if (entry == NULL || thread_count >= UTHREAD_MAX_THREADS)
        return -1;

    uthread_t *thread = &threads[thread_count];
    thread->stack = malloc(UTHREAD_STACK_SIZE);
    if (thread->stack == NULL)
        return -1;

    if (getcontext(&thread->context) == -1) {
        free(thread->stack);
        thread->stack = NULL;
        return -1;
    }
    thread->context.uc_stack.ss_sp   = thread->stack;
    thread->context.uc_stack.ss_size = UTHREAD_STACK_SIZE;
    thread->context.uc_link          = &scheduler_context;
    makecontext(&thread->context, thread_trampoline, 0);

    thread->entry = entry;
    thread->arg   = arg;
    thread->state = THREAD_READY;
    return thread_count++;
}

static void switch_to_scheduler(void)
{
    if (running_thread == NO_THREAD)
        return;
    context_switches++;
    swapcontext(&threads[running_thread].context, &scheduler_context);
}

void uthread_yield(void)
{
    progress_in_round = true;
    switch_to_scheduler();
}

void uthread_yield_idle(void)
{
    switch_to_scheduler();
}

int uthread_self(void)
{
    return running_thread;
}

unsigned long uthread_context_switches(void)
{
    return context_switches;
}

/* A round with no progress: give the CPU away. After many idle rounds in a
 * row, sleep briefly so a long wait (e.g. for a key press) does not burn a
 * whole core. */
static void back_off(unsigned long consecutive_idle_rounds)
{
    if (consecutive_idle_rounds < BUSY_IDLE_ROUNDS_BEFORE_SLEEP) {
        sched_yield();
        return;
    }
    struct timespec pause = { 0, IDLE_SLEEP_NANOSECONDS };
    nanosleep(&pause, NULL);
}

static void dispatch(int id)
{
    running_thread = id;
    context_switches++;
    swapcontext(&scheduler_context, &threads[id].context);
    running_thread = NO_THREAD;

    if (threads[id].state == THREAD_FINISHED) {
        free(threads[id].stack);
        threads[id].stack = NULL;
    }
}

/* Runs every ready thread once. Returns how many are still alive. */
static int run_one_round(void)
{
    int alive = 0;
    for (int id = 0; id < thread_count; id++) {
        if (threads[id].state != THREAD_READY)
            continue;
        dispatch(id);
        if (threads[id].state == THREAD_READY)
            alive++;
    }
    return alive;
}

static void reset_scheduler(void)
{
    for (int id = 0; id < thread_count; id++)
        threads[id].state = THREAD_UNUSED;
    thread_count = 0;
}

void uthread_run(void)
{
    unsigned long consecutive_idle_rounds = 0;
    context_switches = 0;

    for (;;) {
        progress_in_round = false;
        if (run_one_round() == 0)
            break;

        if (progress_in_round)
            consecutive_idle_rounds = 0;
        else
            back_off(consecutive_idle_rounds++);
    }

    reset_scheduler();
}
