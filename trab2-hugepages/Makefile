# Trabalho 2 (aulas práticas) — Simulador de Alocação de Memória com Huge Pages

CC      ?= gcc
CFLAGS  ?= -O2 -g -Wall -Wextra -std=c11
LDLIBS  += -lm

NUCLEO = src/memoria.c src/regiao.c
HDRS   = src/memoria.h src/regiao.h

# Parâmetros do teste de desempenho (make bench MEM=2048 ACESSOS=50000000 ...)
MEM        ?= 1024
OPS        ?= 20000
ACESSOS    ?= 20000000
REPETICOES ?= 3
HUGE_MODO  ?= auto

.PHONY: all test bench run hugepages clean

all: bin/memsim bin/bench

bin/memsim: src/memsim.c $(NUCLEO) $(HDRS) | bin
	$(CC) $(CFLAGS) -o $@ src/memsim.c $(NUCLEO) $(LDLIBS)

bin/bench: src/bench.c $(NUCLEO) $(HDRS) | bin
	$(CC) $(CFLAGS) -o $@ src/bench.c $(NUCLEO) $(LDLIBS)

bin/test_memoria: tests/test_memoria.c $(NUCLEO) $(HDRS) | bin
	$(CC) $(CFLAGS) -o $@ tests/test_memoria.c $(NUCLEO) $(LDLIBS)

bin:
	mkdir -p bin

# Testes de correção: núcleo + comparação com o simulador original (JS).
test: bin/memsim bin/test_memoria
	./bin/test_memoria
	bash tests/run_tests.sh

# Teste pedido no enunciado: tempo normal x tempo com Huge Pages.
bench: bin/bench
	./bin/bench --mem $(MEM) --ops $(OPS) --acessos $(ACESSOS) \
	    --repeticoes $(REPETICOES) --huge-modo $(HUGE_MODO)

# Sessão interativa com Huge Pages.
run: bin/memsim
	./bin/memsim --huge

# Reserva Huge Pages no pool do hugetlbfs (precisa de sudo).
hugepages:
	sudo ./scripts/reservar-hugepages.sh $(MEM)

clean:
	rm -rf bin
