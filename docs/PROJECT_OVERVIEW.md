# Visão Geral do Projeto – Simulador de Atendimento

> Documento de referência técnica, escrito para ser lido por pessoas **e por LLMs**
> antes de alterar ou integrar algo neste repositório. Ele descreve o que o sistema faz,
> como as peças se comunicam, quais regras não podem ser quebradas e como estender o código.
>
> Fonte da verdade do enunciado: `docs/descfinal.pdf`.
> Fonte da verdade do comportamento: o código em `src/` e os testes em `tests/`.
> Se este documento e o código divergirem, **o código vence**. Nesse caso, atualize este arquivo.

---

## 1. Resumo em uma frase

Um processo **Atendimento** (`bin/attendance`) cria processos **Cliente** (`bin/client`),
coloca-os numa fila, atende-os um a um usando semáforos POSIX nomeados, mede a taxa de
satisfação, e acorda periodicamente um processo **Analista** (`bin/analyst`) que imprime os
PIDs atendidos. Tudo isso usa **threads de usuário próprias**, com troca de contexto via
`ucontext` e um escalonador implementado no projeto.

## 2. Restrições do enunciado (não negociáveis)

| Restrição | Consequência no código |
|---|---|
| Linguagem C, Linux | `-std=gnu11`, usa `/proc/self/exe`, `/dev/shm` |
| Proibido usar bibliotecas de paralelismo/IPC (ex.: pthreads) | Threads em `src/uthread.c` com `getcontext`/`makecontext`/`swapcontext`. **Nunca adicione `-pthread` nem `#include <pthread.h>`** |
| As threads devem usar troca de contexto e escalonador próprio | Escalonador round-robin **cooperativo** em `uthread_run()` |
| O processo Cliente é dado pronto | `src/client.c` é uma transcrição fiel do PDF. **Não altere sua lógica** |
| Semáforos `/sem_atend` e `/sem_block` (diagrama) | Nomes em `src/shared_names.h` |
| Analista imprime no máximo 10 PIDs por despertar e apaga os impressos | `ANALYST_BATCH_SIZE = 10` em `src/analyst.c` |
| N = 0 → clientes infinitos; para com a tecla `s`; fila pausa com 100 em espera | Thread Teclado; `MAX_WAITING_CUSTOMERS = 100` |
| Ao parar com `s`, a LNG deve ser esvaziada antes de sair | `drain_lng()` em `src/attendance.c` |

## 3. Glossário (enunciado em PT ↔ código em EN)

O código (identificadores e comentários) está em inglês americano. O enunciado e as
mensagens que os programas e scripts imprimem estão em português (PT-BR). A saída dos
testes continua em inglês.

| Enunciado (PT) | Código (EN) |
|---|---|
| Processo Atendimento | `attendance` (`src/attendance.c`) |
| Processo Analista | `analyst` (`src/analyst.c`) |
| Processo Cliente | `client` (`src/client.c`) |
| Thread Recepção | `reception_thread()` |
| Thread Atendente | `attendant_thread()` |
| (thread extra) leitura da tecla `s` | `keyboard_thread()` |
| Fila de clientes | `customer_queue_t` (`src/customer_queue.[ch]`) |
| Cliente na fila | `customer_t` |
| Hora de chegada | `customer_t.arrival_ms` |
| Prioridade alta / baixa | `PRIORITY_HIGH` / `PRIORITY_LOW` |
| Tempo para atendimento | `customer_t.service_time` |
| Paciência | `customer_t.patience_ms` |
| Satisfeito | `customer_is_satisfied()` |
| Arquivo Demanda | `DEMAND_FILE` = `demanda.txt` |
| LNG – Lista de Números Gerados | `LNG_FILE` = `lng.txt` (`src/lng_file.[ch]`) |
| `/sem_atend` | `SERVICE_SEMAPHORE_NAME` |
| `/sem_block` | `LNG_LOCK_SEMAPHORE_NAME` |
| Taxa de satisfação | `Taxa de satisfação` no relatório; `rate` no código |

## 4. Interface de linha de comando

```
bin/attendance N X
```

- `N`: inteiro ≥ 0. Quantidade de clientes; `0` = infinito.
- `X`: inteiro ≥ 0. Paciência (ms) da prioridade baixa; a prioridade alta usa `X / 2.0`.

Códigos de saída de `bin/attendance`:

| Código | Significado |
|---|---|
| `0` | Execução concluída normalmente (inclui parada por `s`, `SIGINT` ou `SIGTERM`) |
| `1` | Erro fatal (falha ao criar processo/semáforo, ler demanda, memória etc.) |
| `2` | Argumentos inválidos; imprime `Uso:` em stderr |

### Formato da saída (estável, usado pelos testes)

Linhas do Analista, intercaladas durante a execução (de 1 a 10 PIDs por linha):

```
[Analista] PIDs: <pid> <pid> ...
```

No modo infinito, antes de tudo:

```
Modo infinito: pressione 's' para encerrar.
```

Relatório final (sempre no fim do stdout):

```
===== Relatório do Atendimento =====
N (clientes pedidos):    <N>[ (infinito)]
X (paciência, ms):       <X>
Clientes criados:        <int>
Clientes atendidos:      <int>
Clientes satisfeitos:    <int>
Clientes não atendidos:  <int>
Despertares do Analista: <int>
Taxa de satisfação:      <float 6 casas> (<percentual 2 casas>%)
Tempo total de execução: <float 3 casas> ms
```

O script `tests/integration_test.sh` faz o parsing dessas linhas pelo prefixo antes de `:`.
**Se mudar o texto de qualquer linha, atualize o script de integração.**

Relações garantidas (verificadas pelos testes de integração):

- `satisfied <= served`
- `rate == satisfied / served` (ou `0` se `served == 0`)
- `served + not_served == created`
- quantidade de PIDs impressos pelo Analista `== served`, todos distintos
- No modo finito (sem sinal de parada): `created == served == N` e `not_served == 0`

## 5. Arquitetura

### 5.1 Processos e recursos compartilhados

```
                     fork+exec                        fork+exec
 ┌───────────────┐ ─────────────► ┌──────────┐      ┌───────────┐
 │  attendance   │                │  client  │ ...  │  analyst  │
 │  (Processo 1) │ ◄── SIGSTOP ── │ (Proc 3) │      │ (Proc 2)  │
 │               │ ── SIGCONT ──► │          │      │           │
 │  threads:     │                └────┬─────┘      └─────┬─────┘
 │  - reception  │                     │ escreve          │ lê/reescreve
 │  - attendant  │ ◄── lê ──── demanda.txt                │
 │  - keyboard   │                     │ sem_wait/post    │ sem_wait/post
 │               │ ── sem ──────► /sem_atend              │
 │               │ ── sem ──────► /sem_block ◄────────────┘
 │               │ ── append ───► lng.txt ◄─────────────── lê 10, apaga
 │               │ ── SIGCONT ───────────────────────────► (acorda)
 └───────────────┘ ◄── SIGSTOP (dorme de novo) ──────────── 
```

Arquivos de execução, criados no **diretório de trabalho atual** e removidos ao final:

| Arquivo | Quem escreve | Quem lê | Observação |
|---|---|---|---|
| `demanda.txt` | client | reception | Um único arquivo; seguro porque a Recepção cria um cliente por vez e só lê após o cliente parar (SIGSTOP) |
| `lng.txt` | attendant (append) | analyst (lê e reescreve sem os impressos) | Protegido por `/sem_block` |
| `analyst.pid` | analyst | attendance (na inicialização) | Validado contra o PID retornado pelo `fork` |

Os executáveis `client` e `analyst` são localizados **no mesmo diretório do binário
`attendance`**, via `readlink("/proc/self/exe")`. O diretório de trabalho pode ser qualquer um.

### 5.2 Protocolo de um atendimento (passo a passo)

1. **Recepção** marca `arrival_ms`, faz `fork` e `execl(client)`.
2. O **cliente** sorteia o tempo (1, 5 ou 15), escreve `demanda.txt` e executa `raise(SIGSTOP)`.
3. A **Recepção** espera com `cooperative_waitpid(pid, WUNTRACED)` até ver `WIFSTOPPED`,
   lê e apaga `demanda.txt`, sorteia a prioridade (50%/50% com `rand() % 2`), calcula a
   paciência e insere o cliente na fila.
4. O **Atendente** escolhe o próximo cliente com `queue_pop_next()` e envia `SIGCONT`.
5. O **cliente** abre `/sem_atend`, faz `sem_wait`, `usleep(tempo)` (microssegundos!),
   `sem_post` e termina.
6. O **Atendente** espera o término com `cooperative_waitpid(pid, 0)` e registra
   `finished_ms`. Em seguida espera `/sem_atend` estar aberto, trava `/sem_block`, faz
   append do PID em `lng.txt`, destrava e atualiza as estatísticas.
7. Satisfeito ⇔ `finished_ms - arrival_ms <= patience_ms`.
8. Quando há ≥ 10 PIDs pendentes e o Analista dorme, o Atendente envia `SIGCONT` ao Analista.
9. O **Analista** trava `/sem_block`, imprime até 10 PIDs, reescreve `lng.txt` sem eles,
   destrava, faz `fflush(stdout)` e `raise(SIGSTOP)`.

### 5.3 Encerramento

- **Modo finito**: a Recepção termina após criar N clientes; o Atendente termina quando a
  fila esvazia e a Recepção já terminou.
- **Modo infinito**: `s`/`S` na entrada padrão, `SIGINT` ou `SIGTERM` setam
  `stop_requested`. A Recepção para de criar (se um cliente estava nascendo, ele é
  morto). O Atendente **conclui o atendimento em curso** e para.
- Em ambos os casos o Atendente chama `drain_lng()`: reconta `lng.txt` (sob `/sem_block`)
  e acorda o Analista até a LNG ficar vazia.
- Depois do escalonador terminar, `shut_down()`:
  1. mata (`SIGKILL`) e colhe os clientes que ficaram na fila (contados em `not served`);
  2. encerra o Analista (`SIGTERM` + `SIGCONT`, porque um processo parado só age sobre
     `SIGTERM` depois de continuar);
  3. faz `sem_close` + `sem_unlink` dos dois semáforos;
  4. remove `analyst.pid`, `demanda.txt` e `lng.txt` (este último só se não houve erro fatal).
- O tempo total é medido logo antes de imprimir o relatório, após a limpeza.

### 5.4 Threads de usuário e escalonador (`src/uthread.[ch]`)

API:

```c
int  uthread_create(uthread_entry_t entry, void *arg); // id >= 0 ou -1
void uthread_yield(void);       // devolve a CPU: "fiz progresso"
void uthread_yield_idle(void);  // devolve a CPU: "só estou esperando"
int  uthread_self(void);        // -1 fora de thread
void uthread_run(void);         // roda até todas terminarem; depois reseta o módulo
unsigned long uthread_context_switches(void);
```

- Até `UTHREAD_MAX_THREADS = 16` threads, cada uma com pilha de `UTHREAD_STACK_SIZE = 128 KiB` (malloc).
- Round-robin na ordem de criação. A thread roda até chamar `uthread_yield*()` ou retornar.
- Se uma rodada inteira só teve `uthread_yield_idle()`, o escalonador chama `sched_yield()`.
  Depois de 2000 rodadas ociosas seguidas, passa a dormir 100 µs por rodada, para não
  ocupar 100% de um núcleo esperando o teclado.
- **Não é preemptivo.** Uma thread que entra em laço sem chamar yield trava as demais.

### 5.5 Esperas cooperativas (`src/cooperative_wait.[ch]`)

- `cooperative_waitpid(pid, &status, options)`: `waitpid` com `WNOHANG` em laço + `uthread_yield_idle()`.
- `cooperative_sem_wait(sem)`: `sem_trywait` em laço + `uthread_yield_idle()`.

**Regra de ouro:** dentro de uma thread de usuário, **nunca** use `waitpid` sem `WNOHANG`,
`sem_wait`, `sleep`/`usleep`, `read` bloqueante ou qualquer chamada que bloqueie. Isso
bloquearia o processo inteiro e, portanto, todas as threads. Use as funções acima.
Chamadas bloqueantes só são permitidas **antes** de `uthread_run()` (ex.: `analyst_spawn`)
ou **depois** dele (ex.: `analyst_terminate`, `discard_waiting_customers`).

### 5.6 Fila e política de escolha (`src/customer_queue.[ch]`)

- Vetor dinâmico em **ordem de chegada** (capacidade inicial 128, dobra quando enche).
- `queue_pop_next(queue, now_ms, &out)`:
  1. entre os clientes com `deadline = arrival_ms + patience_ms >= now_ms`, escolhe o de menor
     deadline (EDF); em empate, o de chegada mais antiga;
  2. se nenhum ainda puder ser satisfeito, escolhe o mais antigo (FIFO).
- `queue_pop_front()`: sempre o mais antigo (usado no descarte final).
- Busca linear O(n). A fila fica limitada a 100 clientes, então o custo é pequeno.

### 5.7 Analista – lado do Atendimento (`src/analyst_handle.[ch]`)

```c
typedef struct { pid_t pid; bool asleep; long wake_ups; } analyst_handle_t;
int  analyst_spawn(analyst_handle_t *, const char *path); // bloqueante; antes do escalonador
void analyst_refresh_state(analyst_handle_t *);           // não bloqueante (WUNTRACED|WNOHANG)
bool analyst_wake(analyst_handle_t *);                    // SIGCONT se estiver dormindo
void analyst_terminate(analyst_handle_t *);               // bloqueante; depois do escalonador
```

O Atendimento só acorda o Analista quando sabe que ele está dormindo (`asleep == true`).
Ele detecta que o Analista voltou a dormir por meio do relatório de `WUNTRACED` do `waitpid`.

### 5.8 Arquivo LNG (`src/lng_file.[ch]`)

Funções puras de arquivo; **quem chama deve segurar `/sem_block`**:
`lng_reset`, `lng_append`, `lng_count`, `lng_read_all` (o chamador libera com `free`) e
`lng_write_all`. Formato: um inteiro por linha.

### 5.9 Estado do processo Atendimento

Todo o estado fica em `attendance_t` (em `src/attendance.c`). Ele é passado como `arg`
para as threads. A única global mutável relevante é `stop_requested`
(`volatile sig_atomic_t`), escrita pelo handler de sinal e pela thread Teclado.
`main()` usa uma instância `static attendance_t app`.

## 6. Mapa de arquivos

```
Makefile                 build, run, test, clean
README.md                guia rápido (PT)
docs/descfinal.pdf       enunciado original
docs/PROJECT_OVERVIEW.md este documento
src/shared_names.h       nomes de semáforos/arquivos + constantes compartilhadas
src/attendance.c         Processo 1 (main, threads, ciclo de vida, relatório)
src/uthread.[ch]         threads de usuário + escalonador
src/cooperative_wait.*   waitpid/sem_wait não bloqueantes
src/customer_queue.*     fila + política EDF
src/analyst_handle.*     controle do Analista pelo Atendimento
src/lng_file.*           I/O do arquivo LNG
src/stopwatch.*          relógio monotônico (ms desde stopwatch_start)
src/analyst.c            Processo 2
src/client.c             Processo 3 (fornecido; não alterar)
tests/minitest.h         macros de teste (CHECK, CHECK_EQ, RUN_TEST, MINITEST_SUMMARY)
tests/test_uthread.c     escalonador
tests/test_customer_queue.c  fila/política/satisfação
tests/test_lng_file.c    arquivo LNG
tests/test_analyst.c     processo Analista real (recebe o caminho do binário em argv[1])
tests/integration_test.sh    testes ponta a ponta de bin/attendance
tests/perf.h             helpers de performance (limites via variáveis de ambiente)
tests/perf_uthread.c     benchmark do escalonador
tests/perf_customer_queue.c  benchmark da fila
tests/perf_attendance.sh     benchmark ponta a ponta (gera build/perf/attendance.csv)
examples/scenarios/*.conf    cenários de exemplo (pares CHAVE=valor: DESCRIPTION, N, X, STOP_AFTER)
examples/run_example.sh      compila se preciso e roda um cenário (ou todos com --auto all)
examples/sample_output_*.txt saídas reais de exemplo
examples/README.md           guia dos exemplos
scripts/check_environment.sh verifica dependências da máquina (make check-env)
```

Dependências de link (definidas no `Makefile`):

- `bin/attendance` ← attendance, analyst_handle, cooperative_wait, customer_queue, lng_file, stopwatch, uthread
- `bin/analyst` ← analyst, lng_file
- `bin/client` ← client.c (compilado sem os warnings extras)

Saídas: objetos em `build/`, binários em `bin/`, binários de teste em `build/tests/`.

## 7. Build e testes

```sh
make                    # bin/attendance, bin/analyst, bin/client
make run N=20 X=100     # valores padrão: N=20, X=100
make unit-test          # 4 suítes em C (30 casos)
make integration-test   # 14 casos em bash
make test               # ambos; imprime "All tests passed." no sucesso
make perf-test          # performance (fora do make test; ~25 s)
make check-env          # verifica dependências
make example SCENARIO=01_small   # roda um cenário de examples/scenarios
make examples           # roda todos os cenários (modo --auto)
make clean
```

Flags: `-std=gnu11 -O2 -Wall -Wextra -Wpedantic -Wshadow -Wno-unused-result`. O código
compila sem warnings com essas flags (verificado com gcc 13.3). Ao alterar o código, mantenha
zero warnings.

Testes de integração (cada caso roda em um diretório temporário próprio em `/tmp`):

| Caso | O que verifica |
|---|---|
| rejects invalid arguments | código 2 + `Uso:` para entradas inválidas |
| N=1 | 1 criado, 1 atendido |
| N=25 X=100000 | taxa 1.0; Analista imprime em 3 lotes (10/10/5) |
| N=30 X=0 | taxa 0.0 |
| N=300 X=50 | todos atendidos; contadores consistentes |
| N=0 + `s` | para; `served + not_served == created`; `not_served <= 100`; todos os PIDs impressos |
| N=0 + `S` | maiúscula também para |
| N=0 ignora outras teclas | só para após `s` |
| N=0 + `s` imediato | encerra limpo |
| SIGTERM | relatório e limpeza normais |
| caminho relativo | localiza `client`/`analyst` a partir de outro diretório |
| semáforos antigos | recupera após uma execução morta com SIGKILL |
| N=100 X=5 | contadores consistentes |
| sem órfãos | nenhum processo `client`/`analyst` sobra ao final |

Todo caso também verifica que não sobraram `lng.txt`, `demanda.txt`, `analyst.pid`,
`/dev/shm/sem.sem_atend` nem `/dev/shm/sem.sem_block`.

### Testes de performance

`make perf-test` = `perf_uthread` + `perf_customer_queue` + `perf_attendance.sh`. Cada medição
tem um limite folgado, ajustável por variável de ambiente (ver `README.md`).
`PERF_REPORT_ONLY=1` só reporta. O benchmark ponta a ponta acumula resultados em
`build/perf/attendance.csv` (colunas: `timestamp,scenario,n,x,run,served,satisfied,rate,total_ms,throughput`).

Números de referência medidos em 2026-11-10 (gcc 13.3, Ubuntu 24.04 no WSL2, 12 CPUs),
apenas como ordem de grandeza; outras máquinas terão valores diferentes:

| Medição | Valor medido | Limite padrão |
|---|---|---|
| troca de contexto | ~180–195 ns | 2000 ns |
| criar + rodar + terminar 1 thread | ~1,5–1,7 µs | 20 µs |
| rodada ociosa (antes do recuo) | ~530–550 ns | 50 µs |
| `pop_next` + `push` com 100 na fila | ~470–490 ns | 5 µs |
| encher + esvaziar 5000 clientes | ~60–70 ms | 1000 ms |
| vazão ponta a ponta (N=100…2000) | ~1500–1800 clientes/s | ≥ 100 clientes/s |
| tempo médio por cliente | ~0,55–0,66 ms | ≤ 10 ms |

Pelos números acima, escalonador e fila custam menos de ~2 µs por cliente, contra ~0,6 ms
por cliente no total. O restante é gasto em operações de processo do sistema operacional
(`fork`/`exec` do cliente, sinais, `waitpid`, semáforos e arquivos). A divisão exata entre
essas operações não foi medida.

> Observação de ambiente: se o shell tiver um proxy de saída (ex.: o hook RTK), a saída do
> `make` pode aparecer truncada. Use o código de saída do `make test` como verificação.

## 8. Limitações conhecidas

- **Uma instância por vez na máquina**: os nomes dos semáforos são globais (`/sem_atend`,
  `/sem_block`, fixados pelo cliente fornecido). Duas execuções simultâneas interferem uma
  na outra, inclusive suítes de teste rodando em paralelo. A inicialização faz `sem_unlink`
  dos semáforos antigos, o que quebraria uma outra instância em andamento.
- **Arquivos no diretório atual**: `demanda.txt` tem nome fixo no cliente. Duas execuções no
  mesmo diretório colidem.
- **Tempo de serviço do cliente**: o cliente usa `srand(time(NULL))`. Clientes criados no
  mesmo segundo sorteiam o mesmo tempo. Além disso, `usleep(tempo)` é em microssegundos.
  Comportamento do código fornecido, mantido de propósito.
- **Escalonador cooperativo**: não há preempção por timer. É uma interpretação do requisito
  "implementar o escalonador"; confirme com o professor se preempção for exigida.
- **Busy-polling**: enquanto há trabalho pendente, o processo usa CPU ativamente
  (`sched_yield`), para reduzir latência.
- **Somente Linux**: depende de `/proc/self/exe` e de semáforos POSIX nomeados.

## 9. Como estender (receitas)

### Adicionar uma nova thread ao Atendimento
1. Escreva `static void my_thread(void *arg)` em `src/attendance.c`, fazendo
   `attendance_t *app = arg;`.
2. Toda espera deve usar `cooperative_*` ou `uthread_yield_idle()`. Chame `uthread_yield()`
   depois de trabalho útil.
3. Respeite `stop_requested` e as flags `reception_finished`/`attendant_finished` para terminar.
4. Registre-a em `start_threads()`. Limite: 16 threads no total.

### Trocar a política de escolha da fila
- Altere `find_most_urgent_feasible()`/`queue_pop_next()` em `src/customer_queue.c`.
- Atualize os testes `test_earliest_deadline_first`, `test_expired_customers_go_last`,
  `test_deadline_tie_prefers_earlier_arrival` e afins em `tests/test_customer_queue.c`.
- O vetor da fila deve continuar em ordem de chegada: `queue_pop_front()` e o fallback FIFO
  dependem disso.

### Mudar a estratégia de despertar o Analista
- Altere `wake_analyst_if_batch_ready()` em `src/attendance.c` (ex.: por tempo).
- Mantenha `unprinted_pids` coerente: o Analista imprime `min(10, linhas na LNG)` por despertar.
- Não remova `drain_lng()`: ela garante o requisito de esvaziar a LNG antes de sair.

### Adicionar um campo ao relatório
- Adicione o contador em `statistics_t`, atualize `print_report()` e, se quiser validá-lo,
  adicione a checagem em `tests/integration_test.sh` (use `report_value "Nome do campo"`).

### Adicionar uma suíte de testes unitários em C
1. Crie `tests/test_x.c` incluindo `"minitest.h"`. Use `RUN_TEST` e retorne
   `MINITEST_SUMMARY("test_x")`.
2. No `Makefile`, adicione uma regra `$(BUILD_DIR)/tests/test_x` e inclua-a em `UNIT_TESTS`.

### Adicionar um caso de integração
- Em `tests/integration_test.sh`, crie uma função `test_*` com
  `begin_test "..."` … `end_test`, use `run_attendance N X [stdin]` e os helpers `expect_*`.
  Depois chame a função na seção `main` do script.

## 10. Checklist antes de concluir uma mudança

- [ ] `make clean && make` compila **sem warnings**.
- [ ] `make test` termina com código 0.
- [ ] Nenhuma chamada bloqueante foi adicionada dentro de threads de usuário.
- [ ] `src/client.c` não teve a lógica alterada.
- [ ] Nenhuma dependência de pthreads/biblioteca de paralelismo foi adicionada.
- [ ] Se o formato de saída mudou, `tests/integration_test.sh` foi atualizado.
- [ ] Este documento e o `README.md` continuam corretos.
