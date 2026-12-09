#ifndef MINITEST_H
#define MINITEST_H

/* Minimal unit-test helpers (header-only, no external dependency). */

#include <stdio.h>

static int minitest_failures = 0;
static int minitest_checks   = 0;

#define CHECK(condition)                                                        \
    do {                                                                        \
        minitest_checks++;                                                      \
        if (!(condition)) {                                                     \
            minitest_failures++;                                                \
            fprintf(stderr, "  FAILED %s:%d: %s\n", __FILE__, __LINE__, #condition); \
        }                                                                       \
    } while (0)

#define CHECK_EQ(actual, expected)                                              \
    do {                                                                        \
        long long actual_ = (long long)(actual), expected_ = (long long)(expected); \
        minitest_checks++;                                                      \
        if (actual_ != expected_) {                                             \
            minitest_failures++;                                                \
            fprintf(stderr, "  FAILED %s:%d: %s == %s (got %lld, expected %lld)\n", \
                    __FILE__, __LINE__, #actual, #expected, actual_, expected_); \
        }                                                                       \
    } while (0)

#define RUN_TEST(test_function)                                                 \
    do {                                                                        \
        int failures_before_ = minitest_failures;                               \
        test_function();                                                        \
        printf("  [%s] %s\n", minitest_failures == failures_before_ ? " OK " : "FAIL", \
               #test_function);                                                 \
    } while (0)

#define MINITEST_SUMMARY(suite_name)                                            \
    (printf("%s: %d checks, %d failures\n", suite_name, minitest_checks, minitest_failures), \
     minitest_failures == 0 ? 0 : 1)

#endif
