# Trabalhos de Sistemas Operacionais

Este repositório tem os dois trabalhos práticos, ambos em C para Linux:

| Trabalho | Enunciado | Pasta |
|---|---|---|
| **Trabalho 1**: Simulador de Atendimento (threads com troca de contexto, processos, semáforos) | [`docs/descfinal.pdf`](docs/descfinal.pdf) | raiz do repositório (este README) |
| **Trabalho 2**: Simulador de Alocação de Memória com Huge Pages (tempo normal x Huge Pages) | [`docs/trab2.pdf`](docs/trab2.pdf) | [`trab2-hugepages/`](trab2-hugepages/README.md) |

---

# 🎯 COMO RODAR NA APRESENTAÇÃO

> Tudo a partir da raiz do repositório (`cd ~/reception-simulator`). Requisitos: Linux, `gcc`, `make`.

## ▶️ Trabalho 1: Simulador de Atendimento

```sh
make clean && make && make test     # 1. compila e roda todos os testes

./bin/attendance 30 100             # 2. execução normal: N=30 clientes, paciência X=100 ms
./bin/attendance 200 1              # 3. paciência curta: aparecem clientes insatisfeitos
./bin/attendance 20 0               #    paciência zero: taxa sempre 0%

./bin/attendance 0 100              # 4. modo infinito: aperte  s  para encerrar
```

Uso: `./bin/attendance N X`. `N` é o número de clientes (`0` = infinitos) e `X` é a paciência
em ms da prioridade baixa (a prioridade alta tem `X/2`).

**Durante o modo infinito**, abra um segundo terminal (na mesma pasta) para mostrar o que está
acontecendo:

```sh
ps -o pid,stat,comm -C attendance,analyst,client   # analyst com STAT "T" = dormindo
ls /dev/shm | grep sem                              # semáforos sem_atend e sem_block
head lng.txt                                        # PIDs esperando o Analista
```

Ao apertar `s`, o Analista é acordado até esvaziar o `lng.txt`. Depois o programa imprime a
taxa de satisfação (só os clientes atendidos) e o tempo total.

## ▶️ Trabalho 2: Simulador de Memória com Huge Pages

```sh
cd trab2-hugepages
make && make test                              # 1. compila e roda os testes
./bin/memsim roteiros/exemplo-enunciado.cmd    # 2. mostra o simulador funcionando
make bench                                     # 3. TESTE DO ENUNCIADO (~30 s): tempo normal x Huge Pages
```

No fim, o `make bench` imprime o **tempo de execução normal**, o **tempo com Huge Pages**, a
**melhora** e o mesmo checksum nas duas versões.

Variações (opcionais):

```sh
make bench MEM=512 ACESSOS=10000000 REPETICOES=1   # versão rápida (~5 s)
./bin/memsim                                       # interativo: init 64, alloc 10 first, show, paginas (Ctrl+D sai)
make hugepages && make bench                       # usa o pool hugetlbfs (pede sudo e 2 GiB livres)
sudo sysctl vm.nr_hugepages=0                      # devolve as Huge Pages reservadas
```

---

# Trabalho 1: Simulador de Atendimento

Implementação em C, para Linux, do trabalho descrito em `docs/descfinal.pdf`.

> Documentação técnica completa (arquitetura, contratos, invariantes e como estender):
> [`docs/PROJECT_OVERVIEW.md`](docs/PROJECT_OVERVIEW.md)

## Processos

| Binário          | Papel                                                                         |
|------------------|-------------------------------------------------------------------------------|
| `bin/attendance` | Processo 1 – "Atendimento". Roda as threads Recepção, Atendente e Teclado     |
| `bin/analyst`    | Processo 2 – "Analista". A cada despertar imprime até 10 PIDs da LNG          |
| `bin/client`     | Processo 3 – "Cliente". Fornecido pelo professor, compilado sem alterações    |

As threads são **threads de usuário** construídas com `ucontext`
(`getcontext`/`makecontext`/`swapcontext`) e um escalonador próprio, cooperativo e
round-robin (`src/uthread.c`). Nenhuma biblioteca de threads é usada (nada de pthreads).
Como todas as threads compartilham um único fluxo de execução do kernel, nenhuma faz
chamadas bloqueantes: as esperas fazem polling (`WNOHANG`, `sem_trywait`, `select` com
timeout zero) e devolvem a CPU ao escalonador.

## Início rápido (acabou de baixar o projeto?)

```sh
make check-env           # confere se a máquina tem tudo o que é preciso
make example             # compila e roda um cenário pequeno de exemplo
make examples            # roda todos os cenários de exemplo
```

Os cenários prontos e as saídas de exemplo estão em [`examples/`](examples/README.md).

## Compilar, executar e testar

```sh
make                     # compila tudo em bin/
make run N=20 X=100      # executa ./bin/attendance 20 100
./bin/attendance 0 100   # modo infinito: pressione 's' para encerrar
make test                # testes unitários + testes de integração
make unit-test           # apenas testes unitários
make integration-test    # apenas testes de integração
make perf-test           # testes de performance (mais lentos; fora do make test)
make clean               # remove build/, bin/ e arquivos gerados em execução
```

### Testes de performance

`make perf-test` roda três partes:

- `perf_uthread`: custo da troca de contexto, da criação de threads e de uma rodada ociosa
  do escalonador;
- `perf_customer_queue`: custo da escolha do próximo cliente com a fila cheia (100) e com
  5000 clientes;
- `perf_attendance.sh`: executa o programa real várias vezes (`PERF_RUNS`, padrão 3) e mostra
  mín/média/máx do tempo total, da vazão (clientes/s) e da taxa de satisfação. Os resultados
  são acumulados em `build/perf/attendance.csv`, para comparar versões.

Os limites são propositalmente folgados: servem para pegar regressões graves (por exemplo,
uma chamada bloqueante travando todas as threads), não pequenas variações. Todos podem ser
ajustados por variáveis de ambiente, e `PERF_REPORT_ONLY=1` só reporta, sem falhar:

```sh
PERF_RUNS=5 PERF_MIN_THROUGHPUT=200 make perf-test
PERF_REPORT_ONLY=1 make perf-test
```

Variáveis disponíveis: `PERF_MAX_NS_PER_SWITCH`, `PERF_MAX_NS_PER_THREAD`,
`PERF_MAX_NS_PER_IDLE_ROUND`, `PERF_MAX_NS_PER_QUEUE_OP`, `PERF_MAX_MS_BULK_DRAIN`,
`PERF_RUNS`, `PERF_MIN_THROUGHPUT`, `PERF_MAX_MS_PER_CUSTOMER`, `PERF_INFINITE_SECONDS`,
`PERF_REPORT_ONLY`.

- `N`: número de clientes a gerar (`0` = infinitos).
- `X`: paciência, em ms, dos clientes de prioridade baixa (prioridade alta tem `X/2`).

Ao final, o programa imprime a taxa de satisfação (satisfeitos / atendidos) e o tempo total
de execução.

### Exemplo de saída

```
[Analista] PIDs: 65548 65549 65550 65551 65552 65553 65554 65555 65556 65557
===== Relatório do Atendimento =====
N (clientes pedidos):    10
X (paciência, ms):       100
Clientes criados:        10
Clientes atendidos:      10
Clientes satisfeitos:    10
Clientes não atendidos:  0
Despertares do Analista: 1
Taxa de satisfação:      1.000000 (100.00%)
Tempo total de execução: 10.817 ms
```

(Os valores variam a cada execução e de máquina para máquina.)

## Decisões de projeto

- **Política da fila** (`src/customer_queue.c`): entre os clientes que ainda podem ficar
  satisfeitos, atende primeiro o de prazo mais próximo (EDF – *Earliest Deadline First*).
  Clientes cuja paciência já estourou são atendidos por último, em ordem de chegada.
- **Hora de chegada**: medida imediatamente antes do `fork` do cliente.
- **Fim do atendimento**: quando o processo cliente termina, após sair da região crítica
  de `/sem_atend`.
- **Despertar do Analista**: sempre que há 10 PIDs pendentes na LNG; ao encerrar, o
  Analista é acordado quantas vezes forem necessárias até esvaziar a LNG.
- **Limite da fila**: a Recepção pausa enquanto houver 100 clientes esperando (aplicado
  para qualquer `N`, não só `N = 0`).
- **Sinais**: `SIGINT` (Ctrl+C) e `SIGTERM` encerram o programa da mesma forma que a
  tecla `s`.
- **Desempenho** (o tempo total entra na nota): o cliente é linkado de forma estática
  (o código não muda, mas cada `exec` evita carregar a libc dinâmica); os clientes são
  criados com `vfork` (não copia as tabelas de páginas, já que o filho só faz `exec`); e o
  *timer slack* do processo é reduzido para 1 ns com `prctl`, herdado pelos clientes, para
  que o `usleep` de 1–15 µs não durma ~50 µs a mais.
- **Escalonador cooperativo** (não preemptivo): o enunciado pede que o escalonador seja
  implementado; a escolha por um escalonador cooperativo é uma interpretação nossa.

## Estrutura

```
src/attendance.c        Processo 1: threads, ciclo de vida e relatório
src/uthread.[ch]        threads de usuário + escalonador
src/cooperative_wait.*  esperas não bloqueantes que cedem a CPU
src/customer_queue.*    fila de clientes e política de escolha
src/analyst_handle.*    criar/acordar/encerrar o Analista (lado do Atendimento)
src/lng_file.*          acesso ao arquivo LNG
src/stopwatch.*         relógio monotônico relativo ao início do programa
src/shared_names.h      nomes de semáforos/arquivos e constantes compartilhadas
src/analyst.c           Processo 2
src/client.c            Processo 3 (fornecido)
tests/                  testes unitários (C), de integração e de performance
examples/               cenários de exemplo, script para rodá-los e saídas reais
scripts/                utilitários (verificação de ambiente)
docs/                   enunciados (descfinal.pdf, trab2.pdf) e documentação técnica
trab2-hugepages/        Trabalho 2: simulador de alocação de memória com Huge Pages
```

## Requisitos

- Linux (usa `/proc/self/exe`, semáforos POSIX nomeados em `/dev/shm`).
- `gcc`, `make`, `bash`. Os testes de integração usam `mkfifo`, `pgrep`, `timeout`,
  `realpath` e `awk`.
- Testado com gcc 13.3, glibc 2.39 e GNU Make 4.3 (Ubuntu 24.04 no WSL2).
