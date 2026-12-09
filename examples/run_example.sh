#!/usr/bin/env bash
# Runs one (or every) example scenario from examples/scenarios/.
#
# Usage:
#   examples/run_example.sh                 list available scenarios
#   examples/run_example.sh 01_small        run one scenario
#   examples/run_example.sh 06_infinite     interactive: press 's' to stop
#   examples/run_example.sh --auto 06_infinite   sends 's' after STOP_AFTER seconds
#   examples/run_example.sh --auto all      run every scenario non-interactively
set -euo pipefail

PROJECT_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SCENARIO_DIR="$PROJECT_ROOT/examples/scenarios"
ATTENDANCE="$PROJECT_ROOT/bin/attendance"
DEFAULT_STOP_AFTER=3

auto_mode=0
work_dir=""

cleanup() {
    if [ -n "$work_dir" ]; then rm -rf "$work_dir"; fi
}
trap cleanup EXIT

# Reads KEY=value from a scenario file without executing it.
read_setting() { # read_setting file key default
    local value
    value="$(grep -E "^$2=" "$1" | tail -n1 | cut -d= -f2- | tr -d '"')"
    echo "${value:-$3}"
}

list_scenarios() {
    echo "Cenários disponíveis:"
    local file
    for file in "$SCENARIO_DIR"/*.conf; do
        printf '  %-24s %s\n' "$(basename "$file" .conf)" "$(read_setting "$file" DESCRIPTION '')"
    done
    echo
    echo "Uso: $0 [--auto] <cenário|all>"
}

build_if_needed() {
    if [ ! -x "$ATTENDANCE" ] || [ ! -x "$PROJECT_ROOT/bin/analyst" ] || [ ! -x "$PROJECT_ROOT/bin/client" ]; then
        echo ">> Compilando o projeto (make)..."
        make -C "$PROJECT_ROOT" --no-print-directory >/dev/null
    fi
}

is_non_negative_integer() {
    [[ "$1" =~ ^[0-9]+$ ]]
}

run_scenario() { # run_scenario name
    local file="$SCENARIO_DIR/$1.conf"
    [ -f "$file" ] || { echo "Cenário desconhecido: '$1'"; list_scenarios; exit 1; }

    local n x stop_after description
    n="$(read_setting "$file" N '')"
    x="$(read_setting "$file" X '')"
    stop_after="$(read_setting "$file" STOP_AFTER "$DEFAULT_STOP_AFTER")"
    description="$(read_setting "$file" DESCRIPTION '')"
    if ! is_non_negative_integer "$n" || ! is_non_negative_integer "$x"; then
        echo "O cenário '$1' deve definir N e X como inteiros não negativos"
        exit 1
    fi

    echo "=================================================================="
    echo ">> Cenário $1: $description"
    echo ">> Comando: bin/attendance $n $x"

    # Runtime files (demanda.txt, lng.txt, analyst.pid) go to a scratch directory.
    cleanup
    work_dir="$(mktemp -d /tmp/attendance_example_XXXXXX)"

    if [ "$n" -ne 0 ]; then
        (cd "$work_dir" && "$ATTENDANCE" "$n" "$x" </dev/null)
    elif [ "$auto_mode" -eq 1 ]; then
        echo ">> Modo infinito: 's' será enviado automaticamente após ${stop_after}s"
        (cd "$work_dir" && (sleep "$stop_after"; printf 's'; sleep 2) | "$ATTENDANCE" "$n" "$x")
    else
        (cd "$work_dir" && "$ATTENDANCE" "$n" "$x")
    fi
}

main() {
    if [ "${1:-}" = "--auto" ]; then
        auto_mode=1
        shift
    fi
    if [ $# -eq 0 ]; then
        list_scenarios
        exit 0
    fi

    build_if_needed

    if [ "$1" = "all" ]; then
        local file
        for file in "$SCENARIO_DIR"/*.conf; do
            run_scenario "$(basename "$file" .conf)"
        done
    else
        run_scenario "$1"
    fi
}

main "$@"
