#define _GNU_SOURCE
#include "../src/lng_file.h"
#include "minitest.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static char path[256];

static void use_fresh_path(void)
{
    snprintf(path, sizeof path, "/tmp/test_lng_%d.txt", (int)getpid());
    unlink(path);
}

static void test_missing_file_counts_as_empty(void)
{
    use_fresh_path();
    long *values;
    size_t count;
    CHECK_EQ(lng_count(path), 0);
    CHECK_EQ(lng_read_all(path, &values, &count), 0);
    CHECK_EQ(count, 0);
    CHECK(values == NULL);
}

static void test_reset_creates_empty_file(void)
{
    use_fresh_path();
    CHECK_EQ(lng_append(path, 7), 0);
    CHECK_EQ(lng_reset(path), 0);
    CHECK(access(path, F_OK) == 0);
    CHECK_EQ(lng_count(path), 0);
    unlink(path);
}

static void test_append_preserves_order(void)
{
    use_fresh_path();
    lng_reset(path);
    for (long value = 1; value <= 25; value++)
        CHECK_EQ(lng_append(path, value * 100), 0);
    CHECK_EQ(lng_count(path), 25);

    long *values;
    size_t count;
    CHECK_EQ(lng_read_all(path, &values, &count), 0);
    CHECK_EQ(count, 25);
    int in_order = 1;
    for (size_t i = 0; i < count; i++)
        if (values[i] != (long)(i + 1) * 100)
            in_order = 0;
    CHECK(in_order);
    free(values);
    unlink(path);
}

static void test_write_all_replaces_content(void)
{
    use_fresh_path();
    long first[] = { 1, 2, 3, 4 };
    long second[] = { 9, 8 };
    CHECK_EQ(lng_write_all(path, first, 4), 0);
    CHECK_EQ(lng_write_all(path, second, 2), 0);

    long *values;
    size_t count;
    lng_read_all(path, &values, &count);
    CHECK_EQ(count, 2);
    CHECK_EQ(values[0], 9);
    CHECK_EQ(values[1], 8);
    free(values);
    unlink(path);
}

static void test_large_file(void)
{
    use_fresh_path();
    lng_reset(path);
    for (long value = 0; value < 5000; value++)
        lng_append(path, value);
    long *values;
    size_t count;
    CHECK_EQ(lng_read_all(path, &values, &count), 0);
    CHECK_EQ(count, 5000);
    CHECK_EQ(values[4999], 4999);
    free(values);
    unlink(path);
}

static void test_unwritable_path_fails(void)
{
    CHECK_EQ(lng_append("/nonexistent-dir/lng.txt", 1), -1);
    CHECK_EQ(lng_write_all("/nonexistent-dir/lng.txt", NULL, 0), -1);
}

int main(void)
{
    printf("== test_lng_file ==\n");
    RUN_TEST(test_missing_file_counts_as_empty);
    RUN_TEST(test_reset_creates_empty_file);
    RUN_TEST(test_append_preserves_order);
    RUN_TEST(test_write_all_replaces_content);
    RUN_TEST(test_large_file);
    RUN_TEST(test_unwritable_path_fails);
    return MINITEST_SUMMARY("test_lng_file");
}
