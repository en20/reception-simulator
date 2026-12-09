/*
 * Process-level tests for the Analyst executable.
 * Usage: test_analyst <path-to-analyst-binary>
 */
#define _GNU_SOURCE
#include "../src/lng_file.h"
#include "../src/shared_names.h"
#include "minitest.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <semaphore.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define OUTPUT_BUFFER_SIZE 4096

typedef struct {
    pid_t pid;
    int   output_fd; /* read end of the analyst's stdout */
} analyst_process_t;

static char analyst_binary[PATH_MAX];
static sem_t *lng_lock;

static void sleep_ms(long milliseconds)
{
    struct timespec pause = { milliseconds / 1000, (milliseconds % 1000) * 1000000L };
    nanosleep(&pause, NULL);
}

static analyst_process_t start_analyst(void)
{
    analyst_process_t analyst = { -1, -1 };
    int pipe_fds[2];
    if (pipe(pipe_fds) != 0)
        return analyst;

    pid_t pid = fork();
    if (pid == 0) {
        dup2(pipe_fds[1], STDOUT_FILENO);
        close(pipe_fds[0]);
        close(pipe_fds[1]);
        execl(analyst_binary, "analyst", (char *)NULL);
        _exit(127);
    }
    close(pipe_fds[1]);
    fcntl(pipe_fds[0], F_SETFL, O_NONBLOCK);
    analyst.pid       = pid;
    analyst.output_fd = pipe_fds[0];
    return analyst;
}

static int wait_until_stopped(pid_t pid)
{
    int status;
    if (waitpid(pid, &status, WUNTRACED) != pid)
        return 0;
    return WIFSTOPPED(status);
}

static void read_output(int fd, char *out, size_t size)
{
    size_t used = 0;
    ssize_t bytes;
    while (used < size - 1 && (bytes = read(fd, out + used, size - 1 - used)) > 0)
        used += (size_t)bytes;
    out[used] = '\0';
}

static int count_numbers_in_line(const char *line)
{
    const char *cursor = strchr(line, ':');
    if (cursor == NULL)
        return -1;
    int count = 0;
    long value;
    int consumed;
    cursor++;
    while (sscanf(cursor, "%ld%n", &value, &consumed) == 1) {
        count++;
        cursor += consumed;
    }
    return count;
}

static void stop_analyst(analyst_process_t *analyst)
{
    kill(analyst->pid, SIGTERM);
    kill(analyst->pid, SIGCONT);
    waitpid(analyst->pid, NULL, 0);
    close(analyst->output_fd);
}

static void fill_lng(long count)
{
    lng_reset(LNG_FILE);
    for (long value = 1; value <= count; value++)
        lng_append(LNG_FILE, 1000 + value);
}

static void wake_and_collect(analyst_process_t *analyst, char *output)
{
    kill(analyst->pid, SIGCONT);
    CHECK(wait_until_stopped(analyst->pid));
    read_output(analyst->output_fd, output, OUTPUT_BUFFER_SIZE);
}

/* ------------------------------------------------------------------ */

static void test_starts_asleep_and_publishes_pid(void)
{
    analyst_process_t analyst = start_analyst();
    CHECK(analyst.pid > 0);
    CHECK(wait_until_stopped(analyst.pid));

    FILE *file = fopen(ANALYST_PID_FILE, "r");
    int published = -1;
    CHECK(file != NULL);
    if (file) {
        CHECK_EQ(fscanf(file, "%d", &published), 1);
        fclose(file);
    }
    CHECK_EQ(published, analyst.pid);

    char output[OUTPUT_BUFFER_SIZE];
    read_output(analyst.output_fd, output, sizeof output);
    CHECK_EQ(strlen(output), 0); /* prints nothing until woken */
    stop_analyst(&analyst);
}

static void test_prints_at_most_ten_per_wake(void)
{
    fill_lng(25);
    analyst_process_t analyst = start_analyst();
    CHECK(wait_until_stopped(analyst.pid));
    char output[OUTPUT_BUFFER_SIZE];

    wake_and_collect(&analyst, output);
    CHECK(strstr(output, "1001 1002 1003 1004 1005 1006 1007 1008 1009 1010\n") != NULL);
    CHECK_EQ(count_numbers_in_line(output), 10);
    CHECK_EQ(lng_count(LNG_FILE), 15);

    wake_and_collect(&analyst, output);
    CHECK(strstr(output, " 1011 ") != NULL);
    CHECK_EQ(count_numbers_in_line(output), 10);
    CHECK_EQ(lng_count(LNG_FILE), 5);

    wake_and_collect(&analyst, output);
    CHECK(strstr(output, "1021 1022 1023 1024 1025\n") != NULL);
    CHECK_EQ(count_numbers_in_line(output), 5);
    CHECK_EQ(lng_count(LNG_FILE), 0);

    wake_and_collect(&analyst, output); /* empty LNG: prints nothing */
    CHECK_EQ(strlen(output), 0);
    stop_analyst(&analyst);
}

static void test_respects_lng_lock(void)
{
    fill_lng(3);
    analyst_process_t analyst = start_analyst();
    CHECK(wait_until_stopped(analyst.pid));

    sem_wait(lng_lock); /* hold the LNG lock */
    kill(analyst.pid, SIGCONT);
    sleep_ms(150);

    int status;
    CHECK_EQ(waitpid(analyst.pid, &status, WUNTRACED | WNOHANG), 0); /* still blocked */
    CHECK_EQ(lng_count(LNG_FILE), 3);

    sem_post(lng_lock);
    CHECK(wait_until_stopped(analyst.pid));
    CHECK_EQ(lng_count(LNG_FILE), 0);

    char output[OUTPUT_BUFFER_SIZE];
    read_output(analyst.output_fd, output, sizeof output);
    CHECK(strstr(output, "1001 1002 1003\n") != NULL);
    stop_analyst(&analyst);
}

static void test_terminates_on_sigterm(void)
{
    analyst_process_t analyst = start_analyst();
    CHECK(wait_until_stopped(analyst.pid));
    kill(analyst.pid, SIGTERM);
    kill(analyst.pid, SIGCONT);
    int status;
    CHECK_EQ(waitpid(analyst.pid, &status, 0), analyst.pid);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM);
    close(analyst.output_fd);
}

/* ------------------------------------------------------------------ */

static int enter_scratch_directory(char *directory)
{
    strcpy(directory, "/tmp/test_analyst_XXXXXX");
    return mkdtemp(directory) != NULL && chdir(directory) == 0 ? 0 : -1;
}

int main(int argc, char **argv)
{
    if (argc != 2 || realpath(argv[1], analyst_binary) == NULL) {
        fprintf(stderr, "usage: %s <analyst-binary>\n", argv[0]);
        return 2;
    }

    char directory[64];
    if (enter_scratch_directory(directory) != 0) {
        perror("scratch directory");
        return 2;
    }

    sem_unlink(LNG_LOCK_SEMAPHORE_NAME);
    lng_lock = sem_open(LNG_LOCK_SEMAPHORE_NAME, O_CREAT | O_EXCL, 0644, 1);
    if (lng_lock == SEM_FAILED) {
        perror("sem_open");
        return 2;
    }

    printf("== test_analyst ==\n");
    RUN_TEST(test_starts_asleep_and_publishes_pid);
    RUN_TEST(test_prints_at_most_ten_per_wake);
    RUN_TEST(test_respects_lng_lock);
    RUN_TEST(test_terminates_on_sigterm);

    sem_close(lng_lock);
    sem_unlink(LNG_LOCK_SEMAPHORE_NAME);
    unlink(LNG_FILE);
    unlink(ANALYST_PID_FILE);
    if (chdir("/") == 0)
        rmdir(directory);
    return MINITEST_SUMMARY("test_analyst");
}
