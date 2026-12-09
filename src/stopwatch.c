#define _GNU_SOURCE
#include "stopwatch.h"

#include <time.h>

#define MS_PER_SECOND     1000.0
#define NS_PER_MS         1e6

static struct timespec start_time;

void stopwatch_start(void)
{
    clock_gettime(CLOCK_MONOTONIC, &start_time);
}

double stopwatch_elapsed_ms(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)(now.tv_sec - start_time.tv_sec) * MS_PER_SECOND +
           (double)(now.tv_nsec - start_time.tv_nsec) / NS_PER_MS;
}
