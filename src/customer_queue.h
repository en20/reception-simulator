#ifndef CUSTOMER_QUEUE_H
#define CUSTOMER_QUEUE_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

typedef enum { PRIORITY_HIGH = 0, PRIORITY_LOW = 1 } priority_t;

/* Customer record kept in the queue (as in the assignment diagram). */
typedef struct {
    pid_t      pid;
    double     arrival_ms;   /* ms between program start and customer creation */
    priority_t priority;
    int        service_time; /* value the client wrote to the demand file */
    double     patience_ms;  /* X/2 for high priority, X for low priority */
} customer_t;

typedef struct {
    customer_t *items;    /* kept in arrival order */
    size_t      size;
    size_t      capacity;
} customer_queue_t;

void   queue_init(customer_queue_t *queue);
void   queue_destroy(customer_queue_t *queue);
int    queue_push(customer_queue_t *queue, const customer_t *customer); /* 0 ok, -1 out of memory */
size_t queue_size(const customer_queue_t *queue);

/* Latest completion time for which the customer is still satisfied. */
double customer_deadline(const customer_t *customer);

/* Satisfied when (now - arrival) <= patience. */
bool   customer_is_satisfied(const customer_t *customer, double now_ms);

/*
 * Removes the next customer to serve:
 *   1) among customers that can still be satisfied (deadline >= now), the one
 *      with the earliest deadline (EDF); ties go to the earliest arrival;
 *   2) when none can be satisfied anymore, the earliest arrival (FIFO).
 * Returns 0 on success, -1 when the queue is empty.
 */
int    queue_pop_next(customer_queue_t *queue, double now_ms, customer_t *out);

/* Removes the earliest arrival. Returns 0 on success, -1 when empty. */
int    queue_pop_front(customer_queue_t *queue, customer_t *out);

#endif
