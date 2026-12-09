#ifndef SHARED_NAMES_H
#define SHARED_NAMES_H

/* Names shared by the Attendance, Client and Analyst processes. */

/* Fixed by the provided client.c -- must not change. */
#define SERVICE_SEMAPHORE_NAME "/sem_atend"
#define DEMAND_FILE            "demanda.txt"

/* Lock protecting the LNG file ("Lista de Numeros Gerados"). */
#define LNG_LOCK_SEMAPHORE_NAME "/sem_block"
#define LNG_FILE                "lng.txt"

/* Where the Analyst publishes its own PID before going to sleep. */
#define ANALYST_PID_FILE "analyst.pid"

/* The Analyst prints at most this many PIDs each time it wakes up. */
#define ANALYST_BATCH_SIZE 10

/* Reception pauses creating customers while this many are waiting. */
#define MAX_WAITING_CUSTOMERS 100

#endif
