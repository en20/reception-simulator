#ifndef STOPWATCH_H
#define STOPWATCH_H

/* Monotonic clock relative to program start. */
void   stopwatch_start(void);
double stopwatch_elapsed_ms(void);

#endif
