#include "lng_file.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>

#define INITIAL_CAPACITY 64

int lng_reset(const char *path)
{
    return lng_write_all(path, NULL, 0);
}

int lng_append(const char *path, long value)
{
    FILE *file = fopen(path, "a");
    if (file == NULL)
        return -1;
    fprintf(file, "%ld\n", value);
    return fclose(file) == 0 ? 0 : -1;
}

long lng_count(const char *path)
{
    FILE *file = fopen(path, "r");
    if (file == NULL)
        return errno == ENOENT ? 0 : -1;

    long count = 0, value;
    while (fscanf(file, "%ld", &value) == 1)
        count++;
    fclose(file);
    return count;
}

static int append_value(long **values, size_t *count, size_t *capacity, long value)
{
    if (*count == *capacity) {
        size_t new_capacity = *capacity ? *capacity * 2 : INITIAL_CAPACITY;
        long *grown = realloc(*values, new_capacity * sizeof *grown);
        if (grown == NULL)
            return -1;
        *values   = grown;
        *capacity = new_capacity;
    }
    (*values)[(*count)++] = value;
    return 0;
}

int lng_read_all(const char *path, long **values, size_t *count)
{
    *values = NULL;
    *count  = 0;

    FILE *file = fopen(path, "r");
    if (file == NULL)
        return errno == ENOENT ? 0 : -1;

    size_t capacity = 0;
    long value;
    int status = 0;
    while (status == 0 && fscanf(file, "%ld", &value) == 1)
        status = append_value(values, count, &capacity, value);
    fclose(file);

    if (status != 0) {
        free(*values);
        *values = NULL;
        *count  = 0;
    }
    return status;
}

int lng_write_all(const char *path, const long *values, size_t count)
{
    FILE *file = fopen(path, "w");
    if (file == NULL)
        return -1;
    for (size_t i = 0; i < count; i++)
        fprintf(file, "%ld\n", values[i]);
    return fclose(file) == 0 ? 0 : -1;
}
