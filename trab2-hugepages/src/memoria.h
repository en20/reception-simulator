/*
 * memoria.h — Núcleo do Simulador de Alocação de Memória (versão em C).
 *
 * Reescrita em C do núcleo src/memoria.js do simulador das aulas teóricas,
 * com as mesmas regras e as mesmas mensagens. A diferença é que agora a
 * "memória física" simulada é memória real, obtida com mmap em páginas
 * normais (4 KiB) ou em Huge Pages (2 MiB) — ver regiao.h:
 *
 *   - init  cria a região e a zera (cada byte é tocado: é aqui que acontecem
 *           as faltas de página);
 *   - alloc preenche os bytes do bloco com a marca do id (id % 255 + 1);
 *   - free  zera os bytes do bloco;
 *   - defrag move de fato o conteúdo dos blocos (memmove);
 *   - show  lê a linha de uso (#/.) diretamente da memória.
 *
 * Estrutura de dados: lista ordenada de segmentos (blocos de controle) que
 * cobre toda a memória, sem lacunas nem sobreposição, sem dois buracos
 * vizinhos e sem segmentos de tamanho 0. A própria lista também fica em uma
 * região com o mesmo tipo de página.
 */
#ifndef MEMORIA_H
#define MEMORIA_H

#include <stdint.h>
#include <stddef.h>

#include "regiao.h"

/* ---------- texto de saída (cresce conforme necessário) ---------- */

typedef struct {
    char *s;
    size_t n, cap;
} texto_t;

/* Acrescenta texto formatado. Com t == NULL não faz nada (modo silencioso). */
void texto_printf(texto_t *t, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void texto_limpar(texto_t *t);
void texto_liberar(texto_t *t);

/* ---------- simulador ---------- */

typedef struct {
    uint64_t inicio;   /* endereço do primeiro byte */
    uint64_t tamanho;  /* quantidade de bytes */
    uint64_t id;       /* identificador do bloco (0 quando livre) */
    int livre;         /* 1 = buraco, 0 = bloco alocado */
} segmento_t;

typedef struct {
    modo_paginas_t modo;    /* tipo de página pedido para as regiões */
    uint64_t tamanho;       /* tamanho total da memória */
    regiao_t reg_mem;       /* memória física simulada */
    uint8_t *mem;
    regiao_t reg_seg;       /* lista de segmentos */
    segmento_t *seg;
    size_t nseg, capseg;
    uint64_t proximo_id;    /* nunca reaproveitado */
    uint64_t ponteiro_next; /* ponteiro do Next Fit */
    int inicializada;
} simulador_t;

typedef struct {
    uint64_t tamanho, ocupado, livre, buracos, maior_buraco;
    double uso; /* porcentagem */
} estatisticas_t;

/* Resultado das operações. */
enum { SIM_OK = 0, SIM_ERRO = -1, SIM_NADA = 1 };

void sim_criar(simulador_t *s, modo_paginas_t modo);
void sim_destruir(simulador_t *s);

/* Cada operação escreve sua mensagem em 'out' (pode ser NULL). */
int sim_init(simulador_t *s, uint64_t tamanho, texto_t *out);
int sim_alloc(simulador_t *s, uint64_t tamanho, const char *algoritmo, texto_t *out, uint64_t *id_out);
int sim_free_id(simulador_t *s, uint64_t id, texto_t *out);
int sim_free_addr(simulador_t *s, uint64_t endereco, texto_t *out);
int sim_defrag(simulador_t *s, const char *opcao, texto_t *out);

estatisticas_t sim_estatisticas(const simulador_t *s);
void sim_texto_stats(const simulador_t *s, texto_t *out);
void sim_texto_show(const simulador_t *s, texto_t *out);
void sim_texto_paginas(const simulador_t *s, texto_t *out);

/* Interpreta uma linha de comando. SIM_NADA para linha vazia ou comentário. */
int sim_executar(simulador_t *s, const char *linha, texto_t *out);

/* Byte gravado na memória para o bloco 'id' (nunca 0). */
static inline uint8_t sim_marca(uint64_t id) { return (uint8_t)(id % 255 + 1); }

/* Formata uma porcentagem como Number.prototype.toFixed(2) do JavaScript. */
void formatar_porcentagem(double x, char *buf, size_t tam);

extern const char *const ALGORITMOS[4];

#endif
