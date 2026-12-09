#ifndef LNG_FILE_H
#define LNG_FILE_H

#include <stddef.h>

/*
 * Access to the LNG file ("Lista de Numeros Gerados"): one served-customer
 * PID per line. Callers are responsible for holding the LNG lock semaphore.
 */

int  lng_reset(const char *path);                                /* create/truncate */
int  lng_append(const char *path, long value);
long lng_count(const char *path);                                /* -1 on error */
int  lng_read_all(const char *path, long **values, size_t *count); /* caller frees */
int  lng_write_all(const char *path, const long *values, size_t count);

#endif
