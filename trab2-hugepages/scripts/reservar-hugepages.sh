#!/usr/bin/env bash
# Reserva Huge Pages de 2 MiB no pool do hugetlbfs, o suficiente para uma
# memória simulada de MIB megabytes (padrão 1024) mais uma folga.
# Uso: sudo ./scripts/reservar-hugepages.sh [MIB]
# A reserva vale até o próximo boot. Para desfazer: sudo sysctl vm.nr_hugepages=0
set -eu

MIB="${1:-1024}"
PAGINAS=$(( (MIB + 1) / 2 + 16 ))

if [ "$(id -u)" -ne 0 ]; then
    echo "Execute com sudo: sudo $0 $MIB" >&2
    exit 1
fi

sysctl -w vm.nr_hugepages="$PAGINAS" >/dev/null
OBTIDAS=$(cat /proc/sys/vm/nr_hugepages)
echo "Huge Pages de 2 MiB reservadas: $OBTIDAS (pedidas: $PAGINAS)"
grep -E 'HugePages_(Total|Free)|Hugepagesize' /proc/meminfo
if [ "$OBTIDAS" -lt "$PAGINAS" ]; then
    echo "Aviso: a memória está fragmentada; o kernel só conseguiu $OBTIDAS páginas." >&2
    echo "O simulador vai usar Transparent Huge Pages quando o pool não bastar." >&2
fi
