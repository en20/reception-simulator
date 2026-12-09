#ifndef PERF_H
#define PERF_H

/*
 * Tiny helpers for performance tests.
 *
 * Every limit can be overridden through an environment variable, so slower
 * machines can relax them without editing code. Setting PERF_REPORT_ONLY=1
 * prints the measurements without failing on any limit.
 */

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static int perf_failures = 0;

static double perf_now_ns(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec * 1e9 + (double)now.tv_nsec;
}

static double perf_limit(const char *env_name, double default_value)
{
    const char *text = getenv(env_name);
    if (text == NULL || *text == '\0')
        return default_value;
    char *end;
    double value = strtod(text, &end);
    return (*end == '\0') ? value : default_value;
}

static int perf_report_only(void)
{
    const char *text = getenv("PERF_REPORT_ONLY");
    return text != NULL && text[0] == '1';
}

/* Reports a measurement that must stay at or below a limit. */
static void perf_expect_at_most(const char *name, double measured, const char *unit,
                                const char *limit_env, double default_limit)
{
    double limit = perf_limit(limit_env, default_limit);
    int within = measured <= limit;
    if (!within && !perf_report_only())
        perf_failures++;
    printf("  [%s] %-44s %12.1f %-12s (limit %.1f, %s)\n",
           within ? " OK " : (perf_report_only() ? "WARN" : "FAIL"),
           name, measured, unit, limit, limit_env);
}

#define PERF_SUMMARY(suite_name)                                                \
    (printf("%s: %d limit(s) exceeded\n", suite_name, perf_failures),            \
     perf_failures == 0 ? 0 : 1)

#endif
