/*
 * regiao.h — Regiões de memória com páginas normais ou Huge Pages.
 *
 * Toda a memória do simulador (o vetor que simula a memória física e a lista
 * de blocos de controle) é obtida por aqui, com mmap. O tipo de página é
 * escolhido na criação da região:
 *
 *   PAGINAS_NORMAIS   páginas de 4 KiB. A região recebe MADV_NOHUGEPAGE para
 *                     que o kernel não a promova a Huge Pages mesmo quando o
 *                     THP estiver em "always" (assim a comparação é justa).
 *   PAGINAS_HUGETLB   Huge Pages de 2 MiB do pool hugetlbfs (MAP_HUGETLB).
 *                     Exige páginas reservadas: sysctl vm.nr_hugepages=N.
 *   PAGINAS_THP       Transparent Huge Pages: região alinhada em 2 MiB e
 *                     marcada com madvise(MADV_HUGEPAGE).
 *   PAGINAS_HUGE      automático: tenta hugetlbfs e, se o pool não tiver
 *                     páginas livres suficientes, usa THP.
 */
#ifndef REGIAO_H
#define REGIAO_H

#include <stddef.h>

#define TAMANHO_HUGE_PAGE ((size_t)2 * 1024 * 1024)

typedef enum {
    PAGINAS_NORMAIS,
    PAGINAS_HUGE,      /* automático: hugetlbfs, senão THP */
    PAGINAS_HUGETLB,
    PAGINAS_THP
} modo_paginas_t;

typedef enum {
    MECANISMO_NENHUM,
    MECANISMO_4K,
    MECANISMO_HUGETLB,
    MECANISMO_THP
} mecanismo_t;

typedef struct {
    void *base;          /* início da região (NULL se vazia) */
    size_t tamanho;      /* tamanho pedido */
    size_t tamanho_mapa; /* tamanho realmente mapeado (múltiplo da página) */
    mecanismo_t mecanismo;
} regiao_t;

/* Cria a região. Devolve 0 em caso de sucesso, -1 em erro (errno indica). */
int regiao_criar(regiao_t *r, size_t tamanho, modo_paginas_t modo);

/* Devolve a região ao sistema. Pode ser chamada com região vazia. */
void regiao_destruir(regiao_t *r);

/* Quantos KiB da região estão de fato em Huge Pages (lido de /proc/self/smaps). */
long regiao_kib_em_huge_pages(const regiao_t *r);

const char *mecanismo_nome(mecanismo_t m);
const char *modo_paginas_nome(modo_paginas_t m);

#endif
