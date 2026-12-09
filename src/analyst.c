/*
 * Process 2 - "Analyst"
 *
 *  - Writes its PID to a file and goes to sleep (SIGSTOP to itself).
 *  - Every time it is woken up (SIGCONT):
 *      locks the LNG, prints at most its first 10 values, removes the printed
 *      values from the file, unlocks the LNG and goes back to sleep.
 *  - Ends when it receives SIGTERM/SIGKILL.
 */
#define _GNU_SOURCE
#include "lng_file.h"
#include "shared_names.h"

#include <errno.h>
#include <fcntl.h>
#include <semaphore.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static void sleep_until_woken(void)
{
    fflush(stdout);
    raise(SIGSTOP);
}

static int publish_own_pid(void)
{
    FILE *file = fopen(ANALYST_PID_FILE, "w");
    if (file == NULL)
        return -1;
    fprintf(file, "%d\n", (int)getpid());
    return fclose(file) == 0 ? 0 : -1;
}

static void print_values(const long *values, size_t count)
{
    printf("[Analista] PIDs:");
    for (size_t i = 0; i < count; i++)
        printf(" %ld", values[i]);
    printf("\n");
}

static void print_and_remove_next_batch(void)
{
    long  *values;
    size_t count;
    if (lng_read_all(LNG_FILE, &values, &count) != 0) {
        perror("analista: leitura de " LNG_FILE);
        return;
    }

    size_t batch = count < ANALYST_BATCH_SIZE ? count : ANALYST_BATCH_SIZE;
    if (batch > 0) {
        print_values(values, batch);
        if (lng_write_all(LNG_FILE, values + batch, count - batch) != 0)
            perror("analista: escrita de " LNG_FILE);
    }
    free(values);
}

static sem_t *open_lng_lock(void)
{
    sem_t *lock = sem_open(LNG_LOCK_SEMAPHORE_NAME, O_RDWR);
    if (lock == SEM_FAILED)
        perror("analista: sem_open " LNG_LOCK_SEMAPHORE_NAME);
    return lock;
}

static void lock(sem_t *semaphore)
{
    while (sem_wait(semaphore) == -1 && errno == EINTR)
        ;
}

int main(void)
{
    if (publish_own_pid() != 0) {
        perror("analista: " ANALYST_PID_FILE);
        return EXIT_FAILURE;
    }

    sem_t *lng_lock = SEM_FAILED;
    for (;;) {
        sleep_until_woken(); /* created asleep; sleeps again after each batch */

        if (lng_lock == SEM_FAILED && (lng_lock = open_lng_lock()) == SEM_FAILED)
            continue;

        lock(lng_lock);
        print_and_remove_next_batch();
        sem_post(lng_lock);
    }
}
