#define _GNU_SOURCE
#include "cooperative_wait.h"
#include "uthread.h"

#include <errno.h>
#include <sys/wait.h>

pid_t cooperative_waitpid(pid_t pid, int *status, int options)
{
    for (;;) {
        pid_t result = waitpid(pid, status, options | WNOHANG);
        if (result == -1 && errno == EINTR)
            continue;
        if (result != 0)
            return result;
        uthread_yield_idle();
    }
}

void cooperative_sem_wait(sem_t *semaphore)
{
    while (sem_trywait(semaphore) == -1)
        uthread_yield_idle();
}
