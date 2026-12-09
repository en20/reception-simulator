# Trabalho 2 (aulas práticas): Simulador de Alocação de Memória com Huge Pages

Enunciado: [`../docs/trab2.pdf`](../docs/trab2.pdf)

> Reescreva o Simulador de Alocação de Memória proposto como Trabalho 2 das aulas teóricas
> usando Huge Pages. Elabore um teste e imprima o tempo de execução normal e o tempo de
> execução com Huge Pages.

O simulador original (aulas teóricas) foi feito em JavaScript/Node.js, que não tem acesso
a Huge Pages. Por isso ele foi **reescrito em C para Linux**, com as mesmas regras e as
mesmas mensagens. A diferença é que a "memória física" simulada agora é **memória real**,
obtida com `mmap` em páginas normais (4 KiB) ou em Huge Pages (2 MiB):

| Operação | O que acontece na memória real |
|---|---|
| `init <tamanho>` | cria a região com `mmap` e zera todos os bytes (cada página é tocada) |
| `alloc` | grava os bytes do bloco com a marca do id (`id % 255 + 1`) |
| `freeid` / `freeaddr` | zera os bytes do bloco |
| `defrag` | move o conteúdo dos blocos de verdade (`memmove`) |
| `show` | a linha `#`/`.` do mapa é lida diretamente da memória |

A lista de blocos de controle (segmentos) também mora em uma região com o mesmo tipo de
página.

## Como as Huge Pages são obtidas (`src/regiao.c`)

| Modo | Como |
|---|---|
| `--normal` | `mmap` anônimo + `madvise(MADV_NOHUGEPAGE)`. Garante páginas de 4 KiB mesmo com THP em `always`, para a comparação ser justa |
| `--hugetlb` | `mmap(... MAP_HUGETLB \| MAP_HUGE_2MB)`. Usa o pool do hugetlbfs, que precisa ter páginas reservadas |
| `--thp` | região alinhada em 2 MiB + `madvise(MADV_HUGEPAGE)` (Transparent Huge Pages) |
| `--huge` (padrão) | tenta `hugetlb`; se o pool não tiver páginas livres suficientes, usa `thp` |

O programa confere em `/proc/self/smaps` (`AnonHugePages` / `Private_Hugetlb`) quanto da
memória está realmente em Huge Pages e mostra isso no teste e no comando `paginas`.

## Compilar e executar

Requisitos: Linux, `gcc` e `make` (testado no Ubuntu 24.04 no WSL2, kernel 6.18).

```sh
cd trab2-hugepages
make                 # compila bin/memsim e bin/bench
make test            # testes de correção
make bench           # TESTE DO ENUNCIADO: tempo normal x tempo com Huge Pages
```

### (Opcional) Reservar Huge Pages do hugetlbfs

Sem reserva, o modo `--huge` usa Transparent Huge Pages, que já funciona na maioria das
distribuições (`/sys/kernel/mm/transparent_hugepage/enabled` em `always` ou `madvise`).
Para usar o pool do hugetlbfs:

```sh
make hugepages       # = sudo ./scripts/reservar-hugepages.sh 1024
make bench           # agora a versão huge usa MAP_HUGETLB
sudo sysctl vm.nr_hugepages=0    # devolve as páginas ao sistema
```

## O teste (`make bench`)

`bin/bench` roda **a mesma carga de trabalho, com a mesma semente**, na versão normal e na
versão com Huge Pages, alternando a ordem a cada rodada, e imprime a média de cada fase:

1. **init**: cria 1 GiB de memória simulada e zera tudo. Com páginas de 4 KiB são cerca de
   262 mil faltas de página; com Huge Pages, 512.
2. **alloc/free**: 20 000 operações aleatórias (blocos de 4 KiB a 1 MiB, alternando
   first/best/worst/next). Cada alloc grava o bloco e cada free o apaga.
3. **acessos aleatórios**: 20 milhões de leituras em endereços aleatórios. Cada endereço
   depende do byte lido antes, como numa lista encadeada, então não dá para esconder a
   latência. Essa fase depende da TLB: com 4 KiB quase toda leitura erra a TLB; com 2 MiB,
   1 GiB cabe em 512 entradas.
4. **defrag opt**: compacta a memória, movendo os blocos com `memmove`.

No fim, as duas versões têm que produzir o **mesmo checksum** (mesma memória, mesma lista de
blocos e mesmos valores lidos). Isso prova que só mudou o tipo de página, não o resultado.

Parâmetros: `make bench MEM=2048 OPS=50000 ACESSOS=50000000 REPETICOES=5 HUGE_MODO=thp`
(ou `./bin/bench --help`).

### Resultado de exemplo

Saída completa em [`exemplo-saida-bench.txt`](exemplo-saida-bench.txt) (WSL2, THP):

```
Fase                         Normal (4 KiB)   Huge Pages (2 MiB)    Ganho
-------------------------- ----------------   ------------------  -------
init (zerar a memória)                597.5                151.5    3.94x
alloc/free                            795.5                729.0    1.09x
acessos aleatórios                   2702.4               2075.9    1.30x
defrag opt                            110.9                 99.5    1.11x
TOTAL                                4206.3               3055.8    1.38x

Faltas de página (minor)             262168                  513
Memória em Huge Pages                 0 MiB             1024 MiB

Tempo de execução normal:          4206.3 ms
Tempo de execução com Huge Pages:  3055.8 ms
Melhora: 1.38x mais rápido (27.4% menos tempo)
```

Com o pool do hugetlbfs (`make hugepages`) a mesma máquina deu 4114.7 ms × 3334.3 ms
(1.23x) e init 3.90x mais rápido. Os números variam de máquina para máquina. No WSL2 a
memória da VM passa por uma segunda tradução feita pelo Hyper-V, então o ganho nos acessos
aleatórios tende a ser maior em Linux nativo.

## Simulador interativo / roteiros

Os comandos são os mesmos do simulador original:

```sh
./bin/memsim                           # interativo, Huge Pages (padrão)
./bin/memsim --normal                  # interativo, páginas de 4 KiB
./bin/memsim roteiros/exemplo-enunciado.cmd
./bin/memsim --comparar roteiros/comparacao.cmd
cat roteiros/exemplo-nextfit.cmd | ./bin/memsim
```

| Comando | Efeito |
|---|---|
| `init <tamanho>` | cria a memória com um único bloco livre (reinicia ids e ponteiro) |
| `alloc <tamanho> <first\|best\|worst\|next>` | aloca um bloco com o algoritmo indicado |
| `freeid <id>` | libera o bloco pelo identificador |
| `freeaddr <endereço>` | libera o bloco que começa no endereço |
| `show` | mapa de memória, blocos ativos e estatísticas |
| `stats` | apenas as estatísticas |
| `defrag <init\|end\|opt>` | compacta a memória e mostra blocos movidos e memória deslocada |
| `paginas` | **novo:** tipo de página usado e quanto está em Huge Pages |

```
> init 64
Memória inicializada com 64 bytes (1 bloco livre @0 +64B)
> paginas
Tipo de página pedido: huge
Memória simulada: Huge Pages de 2 MiB (Transparent Huge Pages, madvise)
...
```

As regras (critérios de empate do Best/Worst Fit, ponteiro do Next Fit, coalescência,
escolha do `k` no `defrag opt`) são as do simulador original e estão comentadas no início
de `src/memoria.c`.

## Testes (`make test`)

- `tests/test_memoria.c`: nos modos normal, THP e huge, roda a sessão do enunciado e a
  tabela do defrag, depois 5000 operações aleatórias. Após **cada** operação confere os
  invariantes da lista (sem lacunas, sem buracos vizinhos, sem segmentos vazios) e o
  conteúdo **byte a byte** da memória real (marca do id nos blocos, 0 nos buracos). Isso
  valida os `memset` e a ordem dos `memmove` do defrag.
- `tests/run_tests.sh`: compara a saída do `memsim` em C, caractere por caractere, com a
  saída do simulador original em JavaScript (`tests/esperado/`, gerada com
  `node memsim.js`) para todos os roteiros, em modo normal, `--comparar` e por pipe, com
  páginas normais e com Huge Pages.

## Estrutura

```
trab2-hugepages/
├── Makefile
├── src/regiao.[ch]      regiões de memória: 4 KiB, hugetlbfs ou THP
├── src/memoria.[ch]     núcleo do simulador (port do memoria.js)
├── src/memsim.c         CLI (interativa, roteiro, --comparar)
├── src/bench.c          teste normal x Huge Pages
├── roteiros/            roteiros de exemplo (.cmd)
├── scripts/reservar-hugepages.sh
├── tests/               testes + saídas de referência do simulador original
└── exemplo-saida-bench.txt
```
