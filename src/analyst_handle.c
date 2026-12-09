#define _GNU_SOURCE
#include "analyst_handle.h"
#include "shared_names.h"

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <sys/wait.h>
#include <unistd.h>

#define EXEC_FAILURE_EXIT_CODE 127

static pid_t blocking_waitpid(pid_t pid, int *status, int options)
{
    pid_t result;
    do {
        result = waitpid(pid, status, options);
    } while (result == -1 && errno == EINTR);
    return result;
}

static pid_t read_published_pid(void)
{
    FILE *file = fopen(ANALYST_PID_FILE, "r");
    if (file == NULL)
        return -1;
    int pid = -1;
    if (fscanf(file, "%d", &pid) != 1)
        pid = -1;
    fclose(file);
    return (pid_t)pid;
}

static void kill_and_reap(pid_t pid)
{
    kill(pid, SIGKILL);
    blocking_waitpid(pid, NULL, 0);
}

int analyst_spawn(analyst_handle_t *analyst, const char *executable_path)
{
    analyst->pid      = -1;
    analyst->asleep   = false;
    analyst->wake_ups = 0;
    unlink(ANALYST_PID_FILE);

    fflush(NULL);
    pid_t child = fork();
    if (child < 0) {
        perror("fork do analista");
        return -1;
    }
    if (child == 0) {
        execl(executable_path, "analyst", (char *)NULL);
        perror("exec do analista");
        _exit(EXEC_FAILURE_EXIT_CODE);
    }

    int status;
    if (blocking_waitpid(child, &status, WUNTRACED) != child || !WIFSTOPPED(status)) {
        fprintf(stderr, "o analista terminou antes de dormir\n");
        return -1;
    }

    if (read_published_pid() != child) {
        fprintf(stderr, "arquivo %s inválido\n", ANALYST_PID_FILE);
        kill_and_reap(child);
        return -1;
    }

    analyst->pid    = child;
    analyst->asleep = true;
    return 0;
}

void analyst_refresh_state(analyst_handle_t *analyst)
{
    if (analyst->pid <= 0 || analyst->asleep)
        return;

    int status;
    if (waitpid(analyst->pid, &status, WUNTRACED | WNOHANG) != analyst->pid)
        return;

    if (WIFSTOPPED(status)) {
        analyst->asleep = true;
    } else {
        fprintf(stderr, "o analista terminou inesperadamente\n");
        analyst->pid = -1;
    }
}

bool analyst_wake(analyst_handle_t *analyst)
{
    if (analyst->pid <= 0 || !analyst->asleep)
        return false;
    analyst->asleep = false;
    analyst->wake_ups++;
    kill(analyst->pid, SIGCONT);
    return true;
}

void analyst_terminate(analyst_handle_t *analyst)
{
    if (analyst->pid <= 0)
        return;

    int status;
    if (!analyst->asleep)
        blocking_waitpid(analyst->pid, &status, WUNTRACED);

    /* A stopped process only acts on SIGTERM after being continued. */
    kill(analyst->pid, SIGTERM);
    kill(analyst->pid, SIGCONT);
    blocking_waitpid(analyst->pid, &status, 0);
    analyst->pid = -1;
}
