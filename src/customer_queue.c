#include "customer_queue.h"

#include <stdlib.h>
#include <string.h>

#define INITIAL_CAPACITY 128
#define NOT_FOUND        ((size_t)-1)

void queue_init(customer_queue_t *queue)
{
    queue->items    = NULL;
    queue->size     = 0;
    queue->capacity = 0;
}

void queue_destroy(customer_queue_t *queue)
{
    free(queue->items);
    queue_init(queue);
}

static int grow(customer_queue_t *queue)
{
    size_t new_capacity = queue->capacity ? queue->capacity * 2 : INITIAL_CAPACITY;
    customer_t *items = realloc(queue->items, new_capacity * sizeof *items);
    if (items == NULL)
        return -1;
    queue->items    = items;
    queue->capacity = new_capacity;
    return 0;
}

int queue_push(customer_queue_t *queue, const customer_t *customer)
{
    if (queue->size == queue->capacity && grow(queue) != 0)
        return -1;
    queue->items[queue->size++] = *customer;
    return 0;
}

size_t queue_size(const customer_queue_t *queue)
{
    return queue->size;
}

double customer_deadline(const customer_t *customer)
{
    return customer->arrival_ms + customer->patience_ms;
}

bool customer_is_satisfied(const customer_t *customer, double now_ms)
{
    return (now_ms - customer->arrival_ms) <= customer->patience_ms;
}

static void remove_at(customer_queue_t *queue, size_t index, customer_t *out)
{
    *out = queue->items[index];
    size_t trailing = queue->size - index - 1;
    memmove(&queue->items[index], &queue->items[index + 1], trailing * sizeof *queue->items);
    queue->size--;
}

static bool is_more_urgent(const customer_t *candidate, const customer_t *current_best)
{
    double candidate_deadline = customer_deadline(candidate);
    double best_deadline      = customer_deadline(current_best);
    if (candidate_deadline != best_deadline)
        return candidate_deadline < best_deadline;
    return candidate->arrival_ms < current_best->arrival_ms;
}

static size_t find_most_urgent_feasible(const customer_queue_t *queue, double now_ms)
{
    size_t best = NOT_FOUND;
    for (size_t i = 0; i < queue->size; i++) {
        const customer_t *candidate = &queue->items[i];
        if (customer_deadline(candidate) < now_ms)
            continue;
        if (best == NOT_FOUND || is_more_urgent(candidate, &queue->items[best]))
            best = i;
    }
    return best;
}

int queue_pop_front(customer_queue_t *queue, customer_t *out)
{
    if (queue->size == 0)
        return -1;
    remove_at(queue, 0, out);
    return 0;
}

int queue_pop_next(customer_queue_t *queue, double now_ms, customer_t *out)
{
    if (queue->size == 0)
        return -1;

    size_t index = find_most_urgent_feasible(queue, now_ms);
    if (index == NOT_FOUND)
        index = 0; /* everyone already expired: serve in arrival order */

    remove_at(queue, index, out);
    return 0;
}
