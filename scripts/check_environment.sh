#!/usr/bin/env bash
# Checks whether this machine has everything needed to build, run and test
# the project. Prints one line per requirement and exits 1 if any is missing.
set -u

missing=0

ok()   { printf '  [ OK ] %s\n' "$1"; }
fail() { printf '  [FALHA] %s\n' "$1"; missing=$((missing + 1)); }
warn() { printf '  [AVISO] %s\n' "$1"; }

require_command() { # require_command name purpose
    if command -v "$1" >/dev/null 2>&1; then
        ok "$1 ($2)"
    else
        fail "$1 não encontrado ($2)"
    fi
}

echo "== Verificação do ambiente =="

if [ "$(uname -s)" = "Linux" ]; then
    ok "kernel Linux ($(uname -r))"
else
    fail "é necessário Linux (encontrado: $(uname -s))"
fi

require_command gcc     "compilador"
require_command make    "compilação"
require_command bash    "scripts"
require_command mkfifo  "testes de integração"
require_command pgrep   "testes de integração"
require_command timeout "testes de integração"
require_command realpath "testes de integração"
require_command awk     "testes de integração e de performance"

if [ -d /dev/shm ] && [ -w /dev/shm ]; then
    ok "/dev/shm tem permissão de escrita (semáforos POSIX nomeados)"
else
    fail "/dev/shm não existe ou não tem permissão de escrita (semáforos POSIX nomeados)"
fi

if [ -r /proc/self/exe ] || [ -L /proc/self/exe ]; then
    ok "/proc/self/exe está disponível"
else
    fail "/proc/self/exe não está disponível"
fi

if [ -e /dev/shm/sem.sem_atend ] || [ -e /dev/shm/sem.sem_block ]; then
    warn "há semáforos de outra execução em /dev/shm (outra instância rodando ou uma execução interrompida; eles são recriados ao iniciar)"
fi

if [ "$missing" -eq 0 ]; then
    echo "Tudo pronto. Próximo passo: make && make run"
    exit 0
fi
echo "$missing requisito(s) faltando. No Debian/Ubuntu: sudo apt install build-essential procps coreutils gawk"
exit 1
