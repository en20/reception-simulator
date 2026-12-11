# Attendance / Client / Analyst -- OS assignment
#
#   make                  build everything into bin/
#   make run N=20 X=100   build and run ./bin/attendance N X
#   make test             unit tests + integration tests
#   make unit-test        unit tests only
#   make integration-test integration tests only
#   make perf-test        performance tests (slower; not part of `make test`)
#   make check-env        check that this machine has every requirement
#   make example SCENARIO=01_small   run one example scenario
#   make examples         run every example scenario non-interactively
#   make clean            remove every generated file

CC      ?= gcc
CFLAGS  ?= -std=gnu11 -O2 -Wall -Wextra -Wpedantic -Wshadow -Wno-unused-result
LDFLAGS ?=
LDLIBS  ?=

SRC_DIR   := src
TEST_DIR  := tests
BUILD_DIR := build
BIN_DIR   := bin

N ?= 20
X ?= 100

ATTENDANCE_OBJS := attendance.o analyst_handle.o cooperative_wait.o \
                   customer_queue.o lng_file.o stopwatch.o uthread.o
ANALYST_OBJS    := analyst.o lng_file.o
CLIENT_OBJS     := client.o

PROGRAMS   := $(BIN_DIR)/attendance $(BIN_DIR)/analyst $(BIN_DIR)/client
UNIT_TESTS := $(BUILD_DIR)/tests/test_uthread \
              $(BUILD_DIR)/tests/test_customer_queue \
              $(BUILD_DIR)/tests/test_lng_file
PROCESS_TESTS := $(BUILD_DIR)/tests/test_analyst
PERF_TESTS    := $(BUILD_DIR)/tests/perf_uthread \
                 $(BUILD_DIR)/tests/perf_customer_queue

SCENARIO ?= 01_small

.PHONY: all run test unit-test integration-test perf-test check-env example examples clean

all: $(PROGRAMS)

# ------------------------------------------------------------- programs

$(BIN_DIR)/attendance: $(addprefix $(BUILD_DIR)/,$(ATTENDANCE_OBJS)) | $(BIN_DIR)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

$(BIN_DIR)/analyst: $(addprefix $(BUILD_DIR)/,$(ANALYST_OBJS)) | $(BIN_DIR)
	$(CC) $(LDFLAGS) -o $@ $^ $(LDLIBS)

# The provided client is compiled exactly as given (no extra warnings).
# Performance: it is linked statically, so each exec skips the dynamic loader
# (loading and relocating libc), which is a large part of creating a client.
# The source is unchanged. Falls back to a normal link if static libc is missing.
$(BIN_DIR)/client: $(SRC_DIR)/client.c | $(BIN_DIR)
	$(CC) -std=gnu11 -O2 -static $(LDFLAGS) -o $@ $< $(LDLIBS) 2>/dev/null || \
	$(CC) -std=gnu11 -O2 $(LDFLAGS) -o $@ $< $(LDLIBS)

$(BUILD_DIR)/%.o: $(SRC_DIR)/%.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -MMD -MP -c -o $@ $<

# ---------------------------------------------------------------- tests

$(BUILD_DIR)/tests/test_uthread: $(TEST_DIR)/test_uthread.c $(BUILD_DIR)/uthread.o | $(BUILD_DIR)/tests
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

$(BUILD_DIR)/tests/test_customer_queue: $(TEST_DIR)/test_customer_queue.c $(BUILD_DIR)/customer_queue.o | $(BUILD_DIR)/tests
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

$(BUILD_DIR)/tests/test_lng_file: $(TEST_DIR)/test_lng_file.c $(BUILD_DIR)/lng_file.o | $(BUILD_DIR)/tests
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

$(BUILD_DIR)/tests/test_analyst: $(TEST_DIR)/test_analyst.c $(BUILD_DIR)/lng_file.o | $(BUILD_DIR)/tests
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

# Performance tests use the same flags as the programs they measure.
$(BUILD_DIR)/tests/perf_uthread: $(TEST_DIR)/perf_uthread.c $(BUILD_DIR)/uthread.o | $(BUILD_DIR)/tests
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

$(BUILD_DIR)/tests/perf_customer_queue: $(TEST_DIR)/perf_customer_queue.c $(BUILD_DIR)/customer_queue.o | $(BUILD_DIR)/tests
	$(CC) $(CFLAGS) -o $@ $^ $(LDLIBS)

unit-test: $(UNIT_TESTS) $(PROCESS_TESTS) $(BIN_DIR)/analyst
	@status=0; \
	for t in $(UNIT_TESTS); do ./$$t || status=1; done; \
	./$(BUILD_DIR)/tests/test_analyst $(BIN_DIR)/analyst || status=1; \
	exit $$status

integration-test: $(PROGRAMS)
	@bash $(TEST_DIR)/integration_test.sh $(BIN_DIR)

test: unit-test integration-test
	@echo "All tests passed."

perf-test: $(PERF_TESTS) $(PROGRAMS)
	@status=0; \
	for t in $(PERF_TESTS); do ./$$t || status=1; done; \
	bash $(TEST_DIR)/perf_attendance.sh $(BIN_DIR) $(BUILD_DIR)/perf || status=1; \
	if [ $$status -eq 0 ]; then echo "All performance limits respected."; fi; \
	exit $$status

# ------------------------------------------------------------------ run

run: $(PROGRAMS)
	./$(BIN_DIR)/attendance $(N) $(X)

check-env:
	@bash scripts/check_environment.sh

example: $(PROGRAMS)
	@bash examples/run_example.sh $(SCENARIO)

examples: $(PROGRAMS)
	@bash examples/run_example.sh --auto all

# ---------------------------------------------------------- directories

$(BIN_DIR) $(BUILD_DIR) $(BUILD_DIR)/tests:
	mkdir -p $@

# ---------------------------------------------------------------- clean

clean:
	rm -rf $(BUILD_DIR) $(BIN_DIR)
	rm -f lng.txt demanda.txt analyst.pid

-include $(wildcard $(BUILD_DIR)/*.d)
