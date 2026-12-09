/*
 * regiao.c — Implementação das regiões de memória (ver regiao.h).
 */
#define _GNU_SOURCE
#include "regiao.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#ifndef MAP_HUGE_SHIFT
#define MAP_HUGE_SHIFT 26
#endif
#ifndef MAP_HUGE_2MB
#define MAP_HUGE_2MB (21 << MAP_HUGE_SHIFT)
#endif

static size_t arredondar(size_t n, size_t multiplo)
{
    return (n + multiplo - 1) / multiplo * multiplo;
}

static int criar_normal(regiao_t *r, size_t tamanho)
{
    size_t pagina = (size_t)sysconf(_SC_PAGESIZE);
    size_t t = arredondar(tamanho, pagina);
    void *p = mmap(NULL, t, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) return -1;
    /* Garante páginas de 4 KiB mesmo com THP configurado como "always". */
    (void)madvise(p, t, MADV_NOHUGEPAGE);
    r->base = p;
    r->tamanho_mapa = t;
    r->mecanismo = MECANISMO_4K;
    return 0;
}

static int criar_hugetlb(regiao_t *r, size_t tamanho)
{
    size_t t = arredondar(tamanho, TAMANHO_HUGE_PAGE);
    /* Em mapeamentos privados o kernel reserva as páginas já no mmap: se o
     * pool (vm.nr_hugepages) não tiver páginas livres suficientes, falha aqui
     * com ENOMEM, e não mais tarde com SIGBUS. */
    void *p = mmap(NULL, t, PROT_READ | PROT_WRITE,
                   MAP_PRIVATE | MAP_ANONYMOUS | MAP_HUGETLB | MAP_HUGE_2MB, -1, 0);
    if (p == MAP_FAILED) return -1;
    r->base = p;
    r->tamanho_mapa = t;
    r->mecanismo = MECANISMO_HUGETLB;
    return 0;
}

static int criar_thp(regiao_t *r, size_t tamanho)
{
    size_t t = arredondar(tamanho, TAMANHO_HUGE_PAGE);
    /* Mapeia 2 MiB a mais para poder alinhar o início em 2 MiB: só trechos
     * alinhados podem virar Huge Pages. */
    size_t total = t + TAMANHO_HUGE_PAGE;
    char *p = mmap(NULL, total, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) return -1;
    char *ini = (char *)arredondar((size_t)(uintptr_t)p, TAMANHO_HUGE_PAGE);
    size_t antes = (size_t)(ini - p);
    size_t depois = total - antes - t;
    if (antes) munmap(p, antes);
    if (depois) munmap(ini + t, depois);
    if (madvise(ini, t, MADV_HUGEPAGE) != 0) {
        int e = errno;   /* THP desabilitado neste kernel ("never") */
        munmap(ini, t);
        errno = e;
        return -1;
    }
    r->base = ini;
    r->tamanho_mapa = t;
    r->mecanismo = MECANISMO_THP;
    return 0;
}

int regiao_criar(regiao_t *r, size_t tamanho, modo_paginas_t modo)
{
    memset(r, 0, sizeof *r);
    if (tamanho == 0) tamanho = 1;
    r->tamanho = tamanho;

    switch (modo) {
    case PAGINAS_NORMAIS:
        return criar_normal(r, tamanho);
    case PAGINAS_HUGETLB:
        return criar_hugetlb(r, tamanho);
    case PAGINAS_THP:
        return criar_thp(r, tamanho);
    case PAGINAS_HUGE:
        if (criar_hugetlb(r, tamanho) == 0) return 0;
        return criar_thp(r, tamanho);
    }
    errno = EINVAL;
    return -1;
}

void regiao_destruir(regiao_t *r)
{
    if (r->base) munmap(r->base, r->tamanho_mapa);
    memset(r, 0, sizeof *r);
}

long regiao_kib_em_huge_pages(const regiao_t *r)
{
    if (!r->base) return 0;
    FILE *f = fopen("/proc/self/smaps", "r");
    if (!f) return -1;

    uintptr_t alvo = (uintptr_t)r->base;
    char linha[512];
    int dentro = 0;
    long kib = 0;
    while (fgets(linha, sizeof linha, f)) {
        unsigned long ini, fim;
        /* Cabeçalho de uma área: "inicio-fim perms ..." */
        if (sscanf(linha, "%lx-%lx ", &ini, &fim) == 2 && strchr(linha, '-') < strchr(linha, ' ')) {
            if (dentro) break;
            dentro = (alvo >= ini && alvo < fim);
            continue;
        }
        if (!dentro) continue;
        long v;
        if (sscanf(linha, "AnonHugePages: %ld kB", &v) == 1 ||
            sscanf(linha, "Private_Hugetlb: %ld kB", &v) == 1 ||
            sscanf(linha, "Shared_Hugetlb: %ld kB", &v) == 1) {
            kib += v;
        }
    }
    fclose(f);
    return kib;
}

const char *mecanismo_nome(mecanismo_t m)
{
    switch (m) {
    case MECANISMO_4K: return "páginas normais de 4 KiB";
    case MECANISMO_HUGETLB: return "Huge Pages de 2 MiB (hugetlbfs, MAP_HUGETLB)";
    case MECANISMO_THP: return "Huge Pages de 2 MiB (Transparent Huge Pages, madvise)";
    default: return "nenhuma";
    }
}

const char *modo_paginas_nome(modo_paginas_t m)
{
    switch (m) {
    case PAGINAS_NORMAIS: return "normal";
    case PAGINAS_HUGE: return "huge";
    case PAGINAS_HUGETLB: return "hugetlb";
    case PAGINAS_THP: return "thp";
    }
    return "?";
}
