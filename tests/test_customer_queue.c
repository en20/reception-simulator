#include "../src/customer_queue.h"
#include "minitest.h"

static customer_t make_customer(pid_t pid, double arrival_ms, priority_t priority, double patience_ms)
{
    customer_t customer = { pid, arrival_ms, priority, 1, patience_ms };
    return customer;
}

static void push(customer_queue_t *queue, customer_t customer)
{
    CHECK_EQ(queue_push(queue, &customer), 0);
}

static void test_empty_queue(void)
{
    customer_queue_t queue;
    customer_t out;
    queue_init(&queue);
    CHECK_EQ(queue_size(&queue), 0);
    CHECK_EQ(queue_pop_next(&queue, 0.0, &out), -1);
    CHECK_EQ(queue_pop_front(&queue, &out), -1);
    queue_destroy(&queue);
}

static void test_pop_front_is_fifo(void)
{
    customer_queue_t queue;
    customer_t out;
    queue_init(&queue);
    for (int i = 0; i < 5; i++)
        push(&queue, make_customer(100 + i, i, PRIORITY_LOW, 10));
    CHECK_EQ(queue_size(&queue), 5);
    for (int i = 0; i < 5; i++) {
        CHECK_EQ(queue_pop_front(&queue, &out), 0);
        CHECK_EQ(out.pid, 100 + i);
    }
    CHECK_EQ(queue_size(&queue), 0);
    queue_destroy(&queue);
}

static void test_grows_beyond_initial_capacity(void)
{
    enum { COUNT = 10000 };
    customer_queue_t queue;
    customer_t out;
    queue_init(&queue);
    for (int i = 0; i < COUNT; i++)
        push(&queue, make_customer(i, i, PRIORITY_LOW, 1e9));
    CHECK_EQ(queue_size(&queue), COUNT);

    int in_order = 1;
    for (int i = 0; i < COUNT; i++) {
        queue_pop_next(&queue, 0.0, &out);
        if (out.pid != i)
            in_order = 0;
    }
    CHECK(in_order); /* equal patience -> deadlines follow arrival order */
    queue_destroy(&queue);
}

static void test_satisfaction_boundaries(void)
{
    customer_t customer = make_customer(1, 10.0, PRIORITY_HIGH, 5.0);
    CHECK(customer_is_satisfied(&customer, 10.0));
    CHECK(customer_is_satisfied(&customer, 15.0)); /* exactly the patience */
    CHECK(!customer_is_satisfied(&customer, 15.0001));
    CHECK(customer_deadline(&customer) == 15.0);

    customer_t no_patience = make_customer(2, 3.0, PRIORITY_LOW, 0.0);
    CHECK(customer_is_satisfied(&no_patience, 3.0));
    CHECK(!customer_is_satisfied(&no_patience, 3.001));
}

static void test_earliest_deadline_first(void)
{
    customer_queue_t queue;
    customer_t out;
    queue_init(&queue);
    push(&queue, make_customer(1, 0.0, PRIORITY_LOW, 100.0)); /* deadline 100 */
    push(&queue, make_customer(2, 10.0, PRIORITY_HIGH, 50.0)); /* deadline 60 */
    queue_pop_next(&queue, 20.0, &out);
    CHECK_EQ(out.pid, 2);
    queue_pop_next(&queue, 20.0, &out);
    CHECK_EQ(out.pid, 1);
    queue_destroy(&queue);
}

static void test_expired_customers_go_last(void)
{
    customer_queue_t queue;
    customer_t out;
    queue_init(&queue);
    push(&queue, make_customer(1, 0.0, PRIORITY_HIGH, 5.0));  /* deadline 5  */
    push(&queue, make_customer(2, 1.0, PRIORITY_LOW, 6.0));   /* deadline 7  */
    push(&queue, make_customer(3, 2.0, PRIORITY_LOW, 50.0));  /* deadline 52 */
    push(&queue, make_customer(4, 3.0, PRIORITY_HIGH, 25.0)); /* deadline 28 */

    const double now = 10.0; /* customers 1 and 2 already expired */
    queue_pop_next(&queue, now, &out);
    CHECK_EQ(out.pid, 4);
    queue_pop_next(&queue, now, &out);
    CHECK_EQ(out.pid, 3);
    queue_pop_next(&queue, now, &out); /* only expired left: FIFO */
    CHECK_EQ(out.pid, 1);
    queue_pop_next(&queue, now, &out);
    CHECK_EQ(out.pid, 2);
    CHECK_EQ(queue_pop_next(&queue, now, &out), -1);
    queue_destroy(&queue);
}

static void test_deadline_equal_to_now_is_still_feasible(void)
{
    customer_queue_t queue;
    customer_t out;
    queue_init(&queue);
    push(&queue, make_customer(1, 0.0, PRIORITY_LOW, 100.0));
    push(&queue, make_customer(2, 0.0, PRIORITY_HIGH, 10.0));
    queue_pop_next(&queue, 10.0, &out);
    CHECK_EQ(out.pid, 2);
    queue_destroy(&queue);
}

static void test_deadline_tie_prefers_earlier_arrival(void)
{
    customer_queue_t queue;
    customer_t out;
    queue_init(&queue);
    push(&queue, make_customer(1, 5.0, PRIORITY_HIGH, 10.0)); /* deadline 15 */
    push(&queue, make_customer(2, 0.0, PRIORITY_LOW, 15.0));  /* deadline 15 */
    queue_pop_next(&queue, 1.0, &out);
    CHECK_EQ(out.pid, 2);
    queue_destroy(&queue);
}

static void test_removing_from_middle_keeps_order(void)
{
    customer_queue_t queue;
    customer_t out;
    queue_init(&queue);
    for (int i = 0; i < 5; i++)
        push(&queue, make_customer(10 + i, i, PRIORITY_LOW, 100.0));
    push(&queue, make_customer(99, 2.5, PRIORITY_HIGH, 1.0)); /* deadline 3.5 */

    queue_pop_next(&queue, 3.0, &out);
    CHECK_EQ(out.pid, 99);
    for (int i = 0; i < 5; i++) {
        queue_pop_front(&queue, &out);
        CHECK_EQ(out.pid, 10 + i);
    }
    queue_destroy(&queue);
}

static void test_record_fields_preserved(void)
{
    customer_queue_t queue;
    customer_t out;
    queue_init(&queue);
    customer_t original = { 4242, 12.5, PRIORITY_HIGH, 15, 7.5 };
    push(&queue, original);
    queue_pop_next(&queue, 0.0, &out);
    CHECK_EQ(out.pid, 4242);
    CHECK(out.arrival_ms == 12.5);
    CHECK_EQ(out.priority, PRIORITY_HIGH);
    CHECK_EQ(out.service_time, 15);
    CHECK(out.patience_ms == 7.5);
    queue_destroy(&queue);
}

int main(void)
{
    printf("== test_customer_queue ==\n");
    RUN_TEST(test_empty_queue);
    RUN_TEST(test_pop_front_is_fifo);
    RUN_TEST(test_grows_beyond_initial_capacity);
    RUN_TEST(test_satisfaction_boundaries);
    RUN_TEST(test_earliest_deadline_first);
    RUN_TEST(test_expired_customers_go_last);
    RUN_TEST(test_deadline_equal_to_now_is_still_feasible);
    RUN_TEST(test_deadline_tie_prefers_earlier_arrival);
    RUN_TEST(test_removing_from_middle_keeps_order);
    RUN_TEST(test_record_fields_preserved);
    return MINITEST_SUMMARY("test_customer_queue");
}
