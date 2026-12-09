#!/usr/bin/env bash
# End-to-end performance tests for bin/attendance.
#
# Usage: tests/perf_attendance.sh <bin-directory> [results-directory]
#
# Each scenario runs PERF_RUNS times (default 3) and reports min/mean/max of the
# total execution time, throughput (served customers per second) and
# satisfaction rate, as measured by the program's own report.
#
# Limits are deliberately generous (they catch regressions such as a blocking
# call stalling every thread, not small fluctuations) and can be overridden:
#   PERF_RUNS                 repetitions per scenario          (default 3)
#   PERF_MIN_THROUGHPUT       min mean customers/s, finite runs (default 100)
#   PERF_MAX_MS_PER_CUSTOMER  max mean total ms per customer    (default 10)
#   PERF_INFINITE_SECONDS     duration of the infinite-mode run (default 3)
#   PERF_REPORT_ONLY=1        print results without failing
# Results are also appended as CSV to <results-directory>/attendance.csv.
set -u

BIN_DIR="$(cd "${1:?usage: $0 <bin-directory> [results-directory]}" && pwd)"
RESULTS_DIR="${2:-$BIN_DIR/../build/perf}"
ATTENDANCE="$BIN_DIR/attendance"

RUNS="${PERF_RUNS:-3}"
MIN_THROUGHPUT="${PERF_MIN_THROUGHPUT:-100}"
MAX_MS_PER_CUSTOMER="${PERF_MAX_MS_PER_CUSTOMER:-10}"
INFINITE_SECONDS="${PERF_INFINITE_SECONDS:-3}"
REPORT_ONLY="${PERF_REPORT_ONLY:-0}"
RUN_TIMEOUT=300

mkdir -p "$RESULTS_DIR"
CSV="$RESULTS_DIR/attendance.csv"
[ -f "$CSV" ] || echo "timestamp,scenario,n,x,run,served,satisfied,rate,total_ms,throughput" >"$CSV"
TIMESTAMP="$(date -u +%Y-%m-%dT%H:%M:%SZ)"

violations=0

# ---------------------------------------------------------------- helpers

report_value() { # report_value output-file "Field name"
    grep -E "^$2:" "$1" | head -n1 | awk -F: '{print $2}' | awk '{print $1}'
}

# Prints "min mean max" of the numbers given on stdin (one per line).
summarize() {
    awk 'NR == 1 { min = max = $1 }
         { sum += $1; if ($1 < min) min = $1; if ($1 > max) max = $1 }
         END { if (NR == 0) print "0 0 0"; else printf "%.3f %.3f %.3f\n", min, sum / NR, max }'
}

check_limit() { # check_limit description ok(0/1) detail
    if [ "$2" -eq 1 ]; then
        printf '    [ OK ] %s (%s)\n' "$1" "$3"
    elif [ "$REPORT_ONLY" = "1" ]; then
        printf '    [WARN] %s (%s)\n' "$1" "$3"
    else
        printf '    [FAIL] %s (%s)\n' "$1" "$3"
        violations=$((violations + 1))
    fi
}

awk_true() { awk "BEGIN { exit !($1) }"; }

# run_once scenario n x run-number [stop-after-seconds] -> prints "served satisfied rate total_ms"
run_once() {
    local work_dir output
    work_dir="$(mktemp -d /tmp/attendance_perf_XXXXXX)"
    output="$work_dir/output.txt"
    if [ "$2" -eq 0 ]; then
        (cd "$work_dir" && (sleep "$5"; printf 's'; sleep 2) |
            timeout "$RUN_TIMEOUT" "$ATTENDANCE" 0 "$3" >"$output" 2>&1)
    else
        (cd "$work_dir" && timeout "$RUN_TIMEOUT" "$ATTENDANCE" "$2" "$3" </dev/null >"$output" 2>&1)
    fi
    local status=$?
    local served satisfied rate total
    served="$(report_value "$output" 'Clientes atendidos')"
    satisfied="$(report_value "$output" 'Clientes satisfeitos')"
    rate="$(report_value "$output" 'Taxa de satisfação')"
    total="$(report_value "$output" 'Tempo total de execução')"
    rm -rf "$work_dir"
    if [ "$status" -ne 0 ] || [ -z "$total" ]; then
        echo "ERROR"
        return
    fi
    local throughput
    throughput="$(awk -v s="$served" -v t="$total" 'BEGIN { printf "%.1f", (t > 0) ? s / (t / 1000) : 0 }')"
    echo "$TIMESTAMP,$1,$2,$3,$4,$served,$satisfied,$rate,$total,$throughput" >>"$CSV"
    echo "$served $satisfied $rate $total $throughput"
}

# benchmark name n x [stop-after] -> fills the globals below
benchmark() {
    local name="$1" n="$2" x="$3" stop_after="${4:-0}"
    local results="" run line
    printf '  %s: N=%s X=%s, %s run(s)\n' "$name" "$n" "$x" "$RUNS"
    for run in $(seq 1 "$RUNS"); do
        line="$(run_once "$name" "$n" "$x" "$run" "$stop_after")"
        if [ "$line" = "ERROR" ]; then
            check_limit "run $run finished with a valid report" 0 "program failed or timed out"
            continue
        fi
        results+="$line"$'\n'
    done
    bench_runs_ok="$(printf '%s' "$results" | grep -c . || true)"
    read -r time_min time_mean time_max < <(printf '%s' "$results" | awk 'NF { print $4 }' | summarize)
    read -r tput_min tput_mean tput_max < <(printf '%s' "$results" | awk 'NF { print $5 }' | summarize)
    read -r rate_min rate_mean rate_max < <(printf '%s' "$results" | awk 'NF { print $3 }' | summarize)
    read -r served_min served_mean served_max < <(printf '%s' "$results" | awk 'NF { print $1 }' | summarize)
    printf '    total time (ms)   min %10s  mean %10s  max %10s\n' "$time_min" "$time_mean" "$time_max"
    printf '    throughput (c/s)  min %10s  mean %10s  max %10s\n' "$tput_min" "$tput_mean" "$tput_max"
    printf '    satisfaction      min %10s  mean %10s  max %10s\n' "$rate_min" "$rate_mean" "$rate_max"
    printf '    served            min %10s  mean %10s  max %10s\n' "$served_min" "$served_mean" "$served_max"
}

check_finite_scenario() { # check_finite_scenario n
    check_limit "all runs completed" "$([ "$bench_runs_ok" -eq "$RUNS" ] && echo 1 || echo 0)" \
        "$bench_runs_ok/$RUNS"
    check_limit "every run served all $1 customers" \
        "$(awk_true "$served_min == $1 && $served_max == $1" && echo 1 || echo 0)" \
        "served min $served_min max $served_max"
    check_limit "mean throughput >= $MIN_THROUGHPUT customers/s" \
        "$(awk_true "$tput_mean >= $MIN_THROUGHPUT" && echo 1 || echo 0)" "$tput_mean"
    local ms_per_customer
    ms_per_customer="$(awk -v t="$time_mean" -v n="$1" 'BEGIN { printf "%.3f", t / n }')"
    check_limit "mean time per customer <= $MAX_MS_PER_CUSTOMER ms" \
        "$(awk_true "$ms_per_customer <= $MAX_MS_PER_CUSTOMER" && echo 1 || echo 0)" "$ms_per_customer ms"
}

# ---------------------------------------------------------------- scenarios

[ -x "$ATTENDANCE" ] || { echo "attendance binary not found in $BIN_DIR"; exit 2; }

echo "== perf_attendance (results appended to $CSV) =="

benchmark "small" 100 1000
check_finite_scenario 100

benchmark "medium" 500 100
check_finite_scenario 500

benchmark "large" 2000 50
check_finite_scenario 2000

benchmark "generous-patience" 300 100000
check_finite_scenario 300
check_limit "satisfaction is 1.0 in every run with X=100000" \
    "$(awk_true "$rate_min == 1" && echo 1 || echo 0)" "min rate $rate_min"

benchmark "infinite-mode" 0 100 "$INFINITE_SECONDS"
check_limit "all runs completed" "$([ "$bench_runs_ok" -eq "$RUNS" ] && echo 1 || echo 0)" \
    "$bench_runs_ok/$RUNS"
check_limit "mean throughput >= $MIN_THROUGHPUT customers/s" \
    "$(awk_true "$tput_mean >= $MIN_THROUGHPUT" && echo 1 || echo 0)" "$tput_mean"

echo "perf_attendance: $violations limit(s) exceeded"
[ "$violations" -eq 0 ]
