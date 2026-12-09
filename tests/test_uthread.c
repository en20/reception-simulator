#include "../src/uthread.h"
#include "minitest.h"

#include <stdbool.h>
#include <string.h>

static char trace[256];
static int  trace_length;

static void trace_append(char symbol)
{
    if (trace_length < (int)sizeof trace - 1)
        trace[trace_length++] = symbol;
    trace[trace_length] = '\0';
}

static void trace_reset(void)
{
    trace_length = 0;
    trace[0] = '\0';
}

/* ---------- round robin ---------- */

static void letter_thread(void *arg)
{
    char letter = *(char *)arg;
    for (int i = 0; i < 3; i++) {
        trace_append(letter);
        uthread_yield();
    }
}

static void test_round_robin_order(void)
{
    static char a = 'A', b = 'B', c = 'C';
    trace_reset();
    CHECK_EQ(uthread_create(letter_thread, &a), 0);
    CHECK_EQ(uthread_create(letter_thread, &b), 1);
    CHECK_EQ(uthread_create(letter_thread, &c), 2);
    uthread_run();
    CHECK(strcmp(trace, "ABCABCABC") == 0);
}

/* ---------- threads of different lengths ---------- */

static void counted_thread(void *arg)
{
    int iterations = *(int *)arg;
    for (int i = 0; i < iterations; i++) {
        trace_append((char)('0' + iterations));
        uthread_yield();
    }
}

static void test_threads_with_different_lengths(void)
{
    static int one = 1, three = 3, two = 2;
    trace_reset();
    uthread_create(counted_thread, &one);
    uthread_create(counted_thread, &three);
    uthread_create(counted_thread, &two);
    uthread_run();
    CHECK(strcmp(trace, "132323") == 0);
}

/* ---------- a thread that never yields runs to completion ---------- */

static void non_yielding_thread(void *arg)
{
    (void)arg;
    trace_append('x');
    trace_append('y');
}

static void test_thread_without_yield(void)
{
    trace_reset();
    uthread_create(non_yielding_thread, NULL);
    uthread_create(non_yielding_thread, NULL);
    uthread_run();
    CHECK(strcmp(trace, "xyxy") == 0);
}

/* ---------- cooperative producer / consumer ---------- */

enum { BUFFER_CAPACITY = 8, ITEMS_TO_PRODUCE = 1000 };

static int  buffer[BUFFER_CAPACITY];
static int  buffered, produced, consumed, consumed_sum;
static bool producer_done;

static void producer_thread(void *arg)
{
    (void)arg;
    for (int item = 1; item <= ITEMS_TO_PRODUCE; item++) {
        while (buffered == BUFFER_CAPACITY)
            uthread_yield_idle();
        buffer[buffered++] = item;
        produced++;
        uthread_yield();
    }
    producer_done = true;
}

static void consumer_thread(void *arg)
{
    (void)arg;
    for (;;) {
        if (buffered > 0) {
            consumed_sum += buffer[--buffered];
            consumed++;
            uthread_yield();
        } else if (producer_done) {
            return;
        } else {
            uthread_yield_idle();
        }
    }
}

static void test_producer_consumer(void)
{
    buffered = produced = consumed = consumed_sum = 0;
    producer_done = false;
    uthread_create(consumer_thread, NULL); /* starts out waiting */
    uthread_create(producer_thread, NULL);
    uthread_run();
    CHECK_EQ(produced, ITEMS_TO_PRODUCE);
    CHECK_EQ(consumed, ITEMS_TO_PRODUCE);
    CHECK_EQ(consumed_sum, ITEMS_TO_PRODUCE * (ITEMS_TO_PRODUCE + 1) / 2);
}

/* ---------- uthread_self ---------- */

static int observed_ids[3];

static void self_reporting_thread(void *arg)
{
    int index = *(int *)arg;
    observed_ids[index] = uthread_self();
    uthread_yield();
    CHECK_EQ(uthread_self(), index);
}

static void test_self_id(void)
{
    static int first = 0, second = 1, third = 2;
    CHECK_EQ(uthread_self(), -1);
    uthread_create(self_reporting_thread, &first);
    uthread_create(self_reporting_thread, &second);
    uthread_create(self_reporting_thread, &third);
    uthread_run();
    CHECK_EQ(observed_ids[0], 0);
    CHECK_EQ(observed_ids[1], 1);
    CHECK_EQ(observed_ids[2], 2);
    CHECK_EQ(uthread_self(), -1);
}

/* ---------- limits and reuse ---------- */

static void empty_thread(void *arg) { (void)arg; }

static void test_thread_limit_and_reuse(void)
{
    int ids_in_sequence = 1;
    for (int i = 0; i < UTHREAD_MAX_THREADS; i++)
        if (uthread_create(empty_thread, NULL) != i)
            ids_in_sequence = 0;
    CHECK(ids_in_sequence);
    CHECK_EQ(uthread_create(empty_thread, NULL), -1); /* over the limit */
    CHECK_EQ(uthread_create(NULL, NULL), -1);
    uthread_run();

    CHECK_EQ(uthread_create(empty_thread, NULL), 0); /* reset after run */
    uthread_run();
}

static void test_run_without_threads_returns(void)
{
    uthread_run();
    CHECK(1);
}

static void test_yield_outside_thread_is_harmless(void)
{
    uthread_yield();
    uthread_yield_idle();
    CHECK_EQ(uthread_self(), -1);
}

/* ---------- each thread has its own stack ---------- */

static int recurse(int depth)
{
    volatile char frame[256];
    frame[0] = (char)depth;
    if (depth == 0)
        return 0;
    if (depth % 50 == 0)
        uthread_yield(); /* switch while deep in the stack */
    return 1 + recurse(depth - 1) + frame[0] - (char)depth;
}

static int recursion_results[2];

static void recursive_thread(void *arg)
{
    int index = *(int *)arg;
    recursion_results[index] = recurse(200);
}

static void test_independent_stacks(void)
{
    static int first = 0, second = 1;
    uthread_create(recursive_thread, &first);
    uthread_create(recursive_thread, &second);
    uthread_run();
    CHECK_EQ(recursion_results[0], 200);
    CHECK_EQ(recursion_results[1], 200);
}

/* ---------- idle waiting does not stall the scheduler ---------- */

static bool released;

static void waiting_thread(void *arg)
{
    (void)arg;
    while (!released)
        uthread_yield_idle();
    trace_append('W');
}

static void releasing_thread(void *arg)
{
    (void)arg;
    for (int i = 0; i < 5; i++)
        uthread_yield_idle();
    released = true;
    trace_append('R');
}

static void test_idle_wait_completes(void)
{
    trace_reset();
    released = false;
    uthread_create(waiting_thread, NULL);
    uthread_create(releasing_thread, NULL);
    uthread_run();
    CHECK(strcmp(trace, "RW") == 0);
    CHECK(uthread_context_switches() > 0);
}

int main(void)
{
    printf("== test_uthread ==\n");
    RUN_TEST(test_round_robin_order);
    RUN_TEST(test_threads_with_different_lengths);
    RUN_TEST(test_thread_without_yield);
    RUN_TEST(test_producer_consumer);
    RUN_TEST(test_self_id);
    RUN_TEST(test_thread_limit_and_reuse);
    RUN_TEST(test_run_without_threads_returns);
    RUN_TEST(test_yield_outside_thread_is_harmless);
    RUN_TEST(test_independent_stacks);
    RUN_TEST(test_idle_wait_completes);
    return MINITEST_SUMMARY("test_uthread");
}
