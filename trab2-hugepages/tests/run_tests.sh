#!/usr/bin/env bash
# Compara a saída do memsim (C) com a saída do simulador original em
# JavaScript (tests/esperado/, gerada com node memsim.js), para cada roteiro,
# nos modos normal e Huge Pages, em execução normal e em --comparar.
set -u
cd "$(dirname "$0")/.."

MEMSIM=./bin/memsim
ok=0
falhou=0

checar() {
    local descricao="$1" esperado="$2"; shift 2
    if diff -u "$esperado" <("$@" 2>/dev/null) >/tmp/memsim_diff.$$; then
        ok=$((ok + 1))
    else
        falhou=$((falhou + 1))
        echo "FALHOU: $descricao"
        head -40 /tmp/memsim_diff.$$
    fi
}

for modo in --normal --huge; do
    for roteiro in roteiros/*.cmd; do
        nome=$(basename "$roteiro" .cmd)
        checar "$nome ($modo)" "tests/esperado/$nome.txt" "$MEMSIM" "$modo" "$roteiro"
        if [ -f "tests/esperado/$nome.comparar.txt" ]; then
            checar "$nome --comparar ($modo)" "tests/esperado/$nome.comparar.txt" \
                "$MEMSIM" "$modo" --comparar "$roteiro"
        fi
    done
    # entrada por pipe deve dar o mesmo resultado que o roteiro
    checar "pipe ($modo)" tests/esperado/exemplo-enunciado.txt \
        bash -c "$MEMSIM $modo < roteiros/exemplo-enunciado.cmd"
done
rm -f /tmp/memsim_diff.$$

echo "run_tests: $ok ok, $falhou falha(s)"
[ "$falhou" -eq 0 ]
