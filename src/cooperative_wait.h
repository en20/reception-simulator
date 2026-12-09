#ifndef COOPERATIVE_WAIT_H
#define COOPERATIVE_WAIT_H

#include <semaphore.h>
#include <sys/types.h>

/*
 * Waiting primitives for user-level threads: they poll without blocking the
 * process and yield to the scheduler between attempts.
 */

/* Like waitpid(); WNOHANG is added internally. */
pid_t cooperative_waitpid(pid_t pid, int *status, int options);

/* Like sem_wait(). */
void cooperative_sem_wait(sem_t *semaphore);

#endif
