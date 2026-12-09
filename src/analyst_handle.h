#ifndef ANALYST_HANDLE_H
#define ANALYST_HANDLE_H

#include <stdbool.h>
#include <sys/types.h>

/* Attendance-side view of the Analyst process. */
typedef struct {
    pid_t pid;          /* -1 when not running */
    bool  asleep;
    long  wake_ups;
} analyst_handle_t;

/* Starts the Analyst, waits until it is asleep and reads its PID file.
 * Blocking: call it before the scheduler starts. Returns 0 on success. */
int  analyst_spawn(analyst_handle_t *analyst, const char *executable_path);

/* Non-blocking: notices when an awake Analyst has gone back to sleep. */
void analyst_refresh_state(analyst_handle_t *analyst);

/* Wakes a sleeping Analyst. Returns true if it was woken. */
bool analyst_wake(analyst_handle_t *analyst);

/* Stops the Analyst for good. Blocking: call it after the scheduler ends. */
void analyst_terminate(analyst_handle_t *analyst);

#endif
