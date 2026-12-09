#!/usr/bin/env bash
# End-to-end tests for the Attendance program.
# Usage: tests/integration_test.sh <bin-directory>
set -u

BIN_DIR="$(cd "${1:?usage: $0 <bin-directory>}" && pwd)"
ATTENDANCE="$BIN_DIR/attendance"
RUN_TIMEOUT=60

passed=0
failed=0
current_test=""
work_dir=""
output_file=""
exit_code=0

# ---------------------------------------------------------------- helpers

fail() {
    echo "    FAILED: $*"
    test_ok=0
}

begin_test() {
    current_test="$1"
    test_ok=1
    work_dir="$(mktemp -d /tmp/attendance_it_XXXXXX)"
    output_file="$work_dir/output.txt"
}

end_test() {
    if [ "$test_ok" -eq 1 ]; then
        echo "  [ OK ] $current_test"
        passed=$((passed + 1))
    else
        echo "  [FAIL] $current_test"
        echo "    --- output ---"
        sed 's/^/    | /' "$output_file" 2>/dev/null | tail -n 25
        failed=$((failed + 1))
    fi
    rm -rf "$work_dir"
}

# run_attendance N X [stdin-source]
run_attendance() {
    local input="${3:-/dev/null}"
    (cd "$work_dir" && timeout "$RUN_TIMEOUT" "$ATTENDANCE" "$1" "$2" <"$input" >"$output_file" 2>&1)
    exit_code=$?
}

report_value() { # report_value "Clientes atendidos"
    grep -E "^$1:" "$output_file" | head -n1 | awk -F: '{print $2}' | awk '{print $1}'
}

analyst_pids() {
    grep '^\[Analista\] PIDs:' "$output_file" | sed 's/^\[Analista\] PIDs://' | tr ' ' '\n' | grep -E '^[0-9]+$'
}

expect_equal() { # expect_equal actual expected description
    [ "$1" == "$2" ] || fail "$3: got '$1', expected '$2'"
}

expect_exit_code() {
    expect_equal "$exit_code" "$1" "exit code"
}

expect_report_present() {
    grep -q '^Taxa de satisfação:' "$output_file" || fail "missing satisfaction rate"
    grep -q '^Tempo total de execução:' "$output_file" || fail "missing total execution time"
}

expect_rate_in_range() {
    local rate
    rate="$(report_value 'Taxa de satisfação')"
    awk -v r="$rate" 'BEGIN { exit !(r >= 0 && r <= 1) }' || fail "rate '$rate' outside [0,1]"
}

expect_rate_consistent() {
    local served satisfied rate
    served="$(report_value 'Clientes atendidos')"
    satisfied="$(report_value 'Clientes satisfeitos')"
    rate="$(report_value 'Taxa de satisfação')"
    awk -v s="$served" -v k="$satisfied" -v r="$rate" \
        'BEGIN { e = (s > 0) ? k / s : 0; d = e - r; if (d < 0) d = -d; exit !(d < 1e-5) }' ||
        fail "rate $rate != $satisfied/$served"
    [ "$satisfied" -le "$served" ] || fail "satisfied ($satisfied) > served ($served)"
}

expect_analyst_printed_every_served_pid() {
    local served printed unique oversized
    served="$(report_value 'Clientes atendidos')"
    printed="$(analyst_pids | wc -l)"
    unique="$(analyst_pids | sort -u | wc -l)"
    expect_equal "$printed" "$served" "PIDs printed by analyst"
    expect_equal "$unique" "$printed" "distinct PIDs printed"
    oversized="$(grep '^\[Analista\] PIDs:' "$output_file" | awk '{ if (NF - 2 > 10) n++ } END { print n + 0 }')"
    expect_equal "$oversized" "0" "analyst lines with more than 10 PIDs"
}

expect_no_leftovers() {
    for f in lng.txt demanda.txt analyst.pid; do
        [ -e "$work_dir/$f" ] && fail "file '$f' left behind"
    done
    for s in sem.sem_atend sem.sem_block; do
        [ -e "/dev/shm/$s" ] && fail "semaphore '$s' not unlinked"
    done
    local pid
    for pid in $(analyst_pids); do
        kill -0 "$pid" 2>/dev/null && fail "client process $pid still alive"
    done
    return 0
}

expect_no_orphan_processes() { # expect_no_orphan_processes clients_before analysts_before
    local clients analysts
    clients="$(pgrep -x client | wc -l)"
    analysts="$(pgrep -x analyst | wc -l)"
    [ "$clients" -le "$1" ] || fail "orphan client processes ($1 -> $clients)"
    [ "$analysts" -le "$2" ] || fail "orphan analyst processes ($2 -> $analysts)"
}

# Feeds the given key after a delay, then keeps stdin open for a while.
key_after_delay() { # key_after_delay seconds key fifo
    (sleep "$1"; printf '%s' "$2"; sleep 5) >"$3" &
}

# ---------------------------------------------------------------- tests

test_rejects_invalid_arguments() {
    begin_test "rejects invalid arguments"
    local args
    for args in "" "5" "5 10 15" "abc 10" "10 xyz" "-1 10" "10 -5" "1.5 10"; do
        # shellcheck disable=SC2086
        (cd "$work_dir" && "$ATTENDANCE" $args >"$output_file" 2>&1)
        exit_code=$?
        expect_equal "$exit_code" "2" "exit code for args '$args'"
        grep -q '^Uso:' "$output_file" || fail "no usage message for args '$args'"
    done
    end_test
}

test_single_customer() {
    begin_test "N=1 serves exactly one customer"
    run_attendance 1 1000
    expect_exit_code 0
    expect_report_present
    expect_equal "$(report_value 'Clientes criados')" "1" "created"
    expect_equal "$(report_value 'Clientes atendidos')" "1" "served"
    expect_analyst_printed_every_served_pid
    expect_no_leftovers
    end_test
}

test_generous_patience_satisfies_everyone() {
    begin_test "N=25 X=100000 -> rate 1.0 and analyst prints 10/10/5"
    run_attendance 25 100000
    expect_exit_code 0
    expect_equal "$(report_value 'Clientes atendidos')" "25" "served"
    expect_equal "$(report_value 'Clientes satisfeitos')" "25" "satisfied"
    expect_equal "$(report_value 'Taxa de satisfação')" "1.000000" "rate"
    expect_equal "$(grep -c '^\[Analista\] PIDs:' "$output_file")" "3" "analyst batches"
    expect_analyst_printed_every_served_pid
    expect_no_leftovers
    end_test
}

test_zero_patience_satisfies_nobody() {
    begin_test "N=30 X=0 -> rate 0.0"
    run_attendance 30 0
    expect_exit_code 0
    expect_equal "$(report_value 'Clientes atendidos')" "30" "served"
    expect_equal "$(report_value 'Clientes satisfeitos')" "0" "satisfied"
    expect_equal "$(report_value 'Taxa de satisfação')" "0.000000" "rate"
    expect_analyst_printed_every_served_pid
    expect_no_leftovers
    end_test
}

test_many_customers() {
    begin_test "N=300 X=50 serves all customers consistently"
    run_attendance 300 50
    expect_exit_code 0
    expect_equal "$(report_value 'Clientes criados')" "300" "created"
    expect_equal "$(report_value 'Clientes atendidos')" "300" "served"
    expect_equal "$(report_value 'Clientes não atendidos')" "0" "not served"
    expect_rate_in_range
    expect_rate_consistent
    expect_analyst_printed_every_served_pid
    expect_no_leftovers
    end_test
}

test_infinite_mode_stops_on_s_key() {
    begin_test "N=0 stops on 's' and prints every served PID"
    local fifo="$work_dir/stdin.fifo"
    mkfifo "$fifo"
    key_after_delay 1 s "$fifo"
    local start end
    start=$(date +%s)
    run_attendance 0 100 "$fifo"
    end=$(date +%s)
    expect_exit_code 0
    expect_report_present
    grep -q "pressione 's' para encerrar" "$output_file" || fail "missing infinite-mode hint"
    local served created not_served
    served="$(report_value 'Clientes atendidos')"
    created="$(report_value 'Clientes criados')"
    not_served="$(report_value 'Clientes não atendidos')"
    [ "$served" -gt 0 ] || fail "no customers served in 1 second"
    expect_equal "$((served + not_served))" "$created" "served + not served == created"
    [ "$not_served" -le 100 ] || fail "more than 100 customers waiting ($not_served)"
    [ $((end - start)) -lt 5 ] || fail "took too long to stop after 's'"
    expect_rate_consistent
    expect_analyst_printed_every_served_pid
    expect_no_leftovers
    end_test
}

test_infinite_mode_accepts_uppercase_s() {
    begin_test "N=0 also stops on 'S'"
    local fifo="$work_dir/stdin.fifo"
    mkfifo "$fifo"
    key_after_delay 0.5 S "$fifo"
    run_attendance 0 100 "$fifo"
    expect_exit_code 0
    expect_report_present
    expect_analyst_printed_every_served_pid
    expect_no_leftovers
    end_test
}

test_infinite_mode_ignores_other_keys() {
    begin_test "N=0 ignores keys other than 's'"
    local fifo="$work_dir/stdin.fifo"
    mkfifo "$fifo"
    (sleep 0.3; printf 'abcxyz\n'; sleep 0.7; printf 's'; sleep 5) >"$fifo" &
    local start end
    start=$(date +%s%N)
    run_attendance 0 100 "$fifo"
    end=$(date +%s%N)
    expect_exit_code 0
    [ $(((end - start) / 1000000)) -ge 900 ] || fail "stopped before 's' was pressed"
    expect_analyst_printed_every_served_pid
    expect_no_leftovers
    end_test
}

test_infinite_mode_immediate_stop() {
    begin_test "N=0 with immediate 's' ends cleanly"
    run_attendance 0 100 <(printf 's'; sleep 5)
    expect_exit_code 0
    expect_report_present
    expect_rate_in_range
    expect_analyst_printed_every_served_pid
    expect_no_leftovers
    end_test
}

test_sigterm_stops_gracefully() {
    begin_test "SIGTERM in infinite mode ends with a report"
    local fifo="$work_dir/stdin.fifo"
    mkfifo "$fifo"
    (sleep 10) >"$fifo" &
    (cd "$work_dir" && exec "$ATTENDANCE" 0 100 <"$fifo" >"$output_file" 2>&1) &
    local pid=$!
    sleep 1
    kill -TERM "$pid"
    wait "$pid"
    exit_code=$?
    expect_exit_code 0
    expect_report_present
    expect_analyst_printed_every_served_pid
    expect_no_leftovers
    end_test
}

test_runs_from_any_directory() {
    begin_test "works when started from another directory via relative path"
    local relative
    relative="$(realpath --relative-to="$work_dir" "$ATTENDANCE")"
    (cd "$work_dir" && timeout "$RUN_TIMEOUT" "$relative" 5 1000 </dev/null >"$output_file" 2>&1)
    exit_code=$?
    expect_exit_code 0
    expect_equal "$(report_value 'Clientes atendidos')" "5" "served"
    expect_no_leftovers
    end_test
}

test_recovers_from_stale_semaphores() {
    begin_test "recovers from semaphores left by a killed run"
    local fifo="$work_dir/stdin.fifo"
    mkfifo "$fifo"
    (sleep 10) >"$fifo" &
    (cd "$work_dir" && exec "$ATTENDANCE" 0 100 <"$fifo" >/dev/null 2>&1) &
    local pid=$!
    sleep 0.5
    kill -STOP "$pid" # freeze it so no new child is forked meanwhile
    local children child
    children="$(pgrep -P "$pid" | tr '\n' ' ')"
    kill -KILL "$pid"
    wait "$pid" 2>/dev/null
    # shellcheck disable=SC2086
    [ -n "$children" ] && kill -KILL $children 2>/dev/null
    for child in $children; do
        while kill -0 "$child" 2>/dev/null; do sleep 0.05; done
    done
    [ -e /dev/shm/sem.sem_atend ] || fail "precondition: stale semaphore expected"
    rm -f "$work_dir"/lng.txt "$work_dir"/demanda.txt "$work_dir"/analyst.pid
    run_attendance 10 1000
    expect_exit_code 0
    expect_equal "$(report_value 'Clientes atendidos')" "10" "served"
    expect_analyst_printed_every_served_pid
    expect_no_leftovers
    end_test
}

test_tight_patience_keeps_counters_consistent() {
    begin_test "N=100 X=5 keeps report counters consistent"
    run_attendance 100 5
    expect_exit_code 0
    expect_equal "$(report_value 'Clientes atendidos')" "100" "served"
    expect_rate_in_range
    expect_rate_consistent
    expect_analyst_printed_every_served_pid
    expect_no_leftovers
    end_test
}

# ---------------------------------------------------------------- main

[ -x "$ATTENDANCE" ] || { echo "attendance binary not found in $BIN_DIR"; exit 2; }

clients_before="$(pgrep -x client | wc -l)"
analysts_before="$(pgrep -x analyst | wc -l)"

echo "== integration tests =="
test_rejects_invalid_arguments
test_single_customer
test_generous_patience_satisfies_everyone
test_zero_patience_satisfies_nobody
test_many_customers
test_infinite_mode_stops_on_s_key
test_infinite_mode_accepts_uppercase_s
test_infinite_mode_ignores_other_keys
test_infinite_mode_immediate_stop
test_sigterm_stops_gracefully
test_runs_from_any_directory
test_recovers_from_stale_semaphores
test_tight_patience_keeps_counters_consistent

begin_test "no orphan client/analyst processes after all runs"
sleep 0.2
expect_no_orphan_processes "$clients_before" "$analysts_before"
end_test

echo "integration tests: $passed passed, $failed failed"
[ "$failed" -eq 0 ]
