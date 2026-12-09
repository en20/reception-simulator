#ifndef UTHREAD_H
#define UTHREAD_H

/*
 * User-level threads built on context switching (ucontext) with our own
 * cooperative round-robin scheduler. No threading library is used.
 *
 * All threads share a single kernel execution flow, so a thread must never
 * make a blocking call: waits are done by polling (WNOHANG, sem_trywait,
 * zero-timeout select) followed by a yield.
 */

typedef void (*uthread_entry_t)(void *arg);

#define UTHREAD_MAX_THREADS 16
#define UTHREAD_STACK_SIZE  (128 * 1024)

/* Creates a ready-to-run thread. Returns its id (>= 0) or -1 on failure. */
int uthread_create(uthread_entry_t entry, void *arg);

/* Gives the CPU back to the scheduler, reporting that work was done. */
void uthread_yield(void);

/* Gives the CPU back while only waiting for something (polling). When every
 * thread in a round is just waiting, the scheduler yields the CPU to the OS
 * so it does not compete with the child processes. */
void uthread_yield_idle(void);

/* Id of the running thread, or -1 when called outside any thread. */
int uthread_self(void);

/* Runs the scheduler until every thread finishes. Afterwards the module is
 * back to its initial state and can be reused. */
void uthread_run(void);

/* Number of context switches performed by the last uthread_run(). */
unsigned long uthread_context_switches(void);

#endif
