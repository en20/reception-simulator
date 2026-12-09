/* Performance tests for the customer queue selection policy. */
#include "../src/customer_queue.h"
#include "../src/shared_names.h"
#include "perf.h"

enum {
    STEADY_STATE_OPERATIONS = 1000000,
    BULK_SIZE               = 5000
};

static customer_t make_customer(pid_t pid, double arrival_ms)
{
    customer_t customer;
    customer.pid          = pid;
    customer.arrival_ms   = arrival_ms;
    customer.priority     = (pid % 2) ? PRIORITY_LOW : PRIORITY_HIGH;
    customer.service_time = 1;
    customer.patience_ms  = customer.priority == PRIORITY_HIGH ? 50.0 : 100.0;
    return customer;
}

/* Queue kept full (the reception limit), one pop + one push per operation:
 * this is the attendant's hot path in infinite mode. */
static void measure_steady_state_full_queue(void)
{
    customer_queue_t queue;
    queue_init(&queue);
    for (int i = 0; i < MAX_WAITING_CUSTOMERS; i++) {
        customer_t customer = make_customer(i, i * 0.1);
        queue_push(&queue, &customer);
    }

    customer_t out;
    double start = perf_now_ns();
    for (int op = 0; op < STEADY_STATE_OPERATIONS; op++) {
        double now_ms = op * 0.1;
        queue_pop_next(&queue, now_ms, &out);
        customer_t customer = make_customer(MAX_WAITING_CUSTOMERS + op, now_ms);
        queue_push(&queue, &customer);
    }
    double elapsed = perf_now_ns() - start;
    queue_destroy(&queue);

    perf_expect_at_most("pop_next + push with 100 waiting", elapsed / STEADY_STATE_OPERATIONS,
                        "ns/op", "PERF_MAX_NS_PER_QUEUE_OP", 5000.0);
}

/* Selection is a linear scan + memmove, so draining n customers is O(n^2).
 * Irrelevant while MAX_WAITING_CUSTOMERS is 100; this guards the cost in
 * case that limit is ever raised. */
static void measure_bulk_drain(void)
{
    customer_queue_t queue;
    queue_init(&queue);

    double start = perf_now_ns();
    for (int i = 0; i < BULK_SIZE; i++) {
        customer_t customer = make_customer(i, i * 0.01);
        queue_push(&queue, &customer);
    }
    customer_t out;
    while (queue_pop_next(&queue, 0.0, &out) == 0)
        ;
    double elapsed_ms = (perf_now_ns() - start) / 1e6;
    queue_destroy(&queue);

    perf_expect_at_most("push + drain 5000 customers", elapsed_ms, "ms",
                        "PERF_MAX_MS_BULK_DRAIN", 1000.0);
}

int main(void)
{
    printf("== perf_customer_queue ==\n");
    measure_steady_state_full_queue();
    measure_bulk_drain();
    return PERF_SUMMARY("perf_customer_queue");
}
