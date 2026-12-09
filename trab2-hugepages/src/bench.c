/*
 * bench.c — Teste de desempenho: páginas normais × Huge Pages.
 *
 * Executa exatamente a mesma carga de trabalho (mesma semente) no simulador
 * com páginas normais de 4 KiB e com Huge Pages de 2 MiB, e imprime o tempo
 * de cada fase, o tempo total e o ganho.
 *
 * Fases (todas sobre a memória simulada, que é memória real):
 *   1. init      cria a memória e zera todos os bytes (faltas de página);
 *   2. alloc/free sequência aleatória de alocações (first/best/worst/next,
 *                alternados) e liberações; cada alloc grava o bloco e cada
 *                free o apaga;
 *   3. acessos   leituras em endereços aleatórios da memória, cada endereço
 *                dependendo do byte lido antes (como uma lista encadeada).
 *                É a fase que mais sofre com falhas de TLB;
 *   4. defrag    defrag opt, que move os blocos de verdade (memmove).
 *
 * Ao final, as duas versões precisam produzir o mesmo checksum (mesmo estado
 * de memória e mesmos valores lidos): isso confirma que só mudou o tipo de
 * página, não o resultado da simulação.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>

#include "memoria.h"

enum { F_INIT, F_ALLOC, F_ACESSOS, F_DEFRAG, N_FASES };
static const char *const NOME_FASE[N_FASES] = {
    "init (zerar a memória)",
    "alloc/free",
    "acessos aleatórios",
    "defrag opt",
};

typedef struct {
    uint64_t mib;        /* tamanho da memória simulada */
    uint64_t ops;        /* operações alloc/free */
    uint64_t acessos;    /* leituras aleatórias */
    uint64_t semente;
    int repeticoes;
    modo_paginas_t modo_huge;
} parametros_t;

typedef struct {
    double ms[N_FASES];
    double total;
    long faltas;         /* faltas de página (minor) */
    long kib_huge;       /* KiB da memória em Huge Pages */
    mecanismo_t mecanismo;
    uint64_t checksum;
    uint64_t allocs_ok, allocs_falhos, frees;
} resultado_t;

static double agora_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

static long faltas_minor(void)
{
    struct rusage r;
    getrusage(RUSAGE_SELF, &r);
    return r.ru_minflt;
}

/* xorshift64*: gerador pseudoaleatório rápido e reprodutível. */
static inline uint64_t aleatorio(uint64_t *x)
{
    *x ^= *x >> 12;
    *x ^= *x << 25;
    *x ^= *x >> 27;
    return *x * 0x2545F4914F6CDD1DULL;
}

static uint64_t misturar(uint64_t h, uint64_t v)
{
    h ^= v + 0x9E3779B97F4A7C15ULL + (h << 6) + (h >> 2);
    return h;
}

static int rodar(const parametros_t *p, modo_paginas_t modo, resultado_t *res)
{
    memset(res, 0, sizeof *res);
    uint64_t tamanho = p->mib * 1024 * 1024;
    uint64_t rng = p->semente ? p->semente : 1;
    simulador_t sim;
    sim_criar(&sim, modo);
    texto_t erro = { 0 };
    long faltas0 = faltas_minor();
    double t0, inicio = agora_ms();

    /* 1. init */
    t0 = agora_ms();
    if (sim_init(&sim, tamanho, &erro) != SIM_OK) {
        fprintf(stderr, "%s\n", erro.s);
        texto_liberar(&erro);
        return -1;
    }
    res->ms[F_INIT] = agora_ms() - t0;
    res->mecanismo = sim.reg_mem.mecanismo;

    /* 2. alloc/free: 60% alloc de 4 KiB a 1 MiB; se não couber, libera. */
    uint64_t *vivos = malloc((p->ops + 1) * sizeof *vivos);
    size_t nvivos = 0;
    if (!vivos) { perror("malloc"); exit(1); }
    t0 = agora_ms();
    for (uint64_t i = 0; i < p->ops; i++) {
        uint64_t r = aleatorio(&rng);
        int quer_alocar = nvivos == 0 || (r % 100) < 60;
        if (quer_alocar) {
            uint64_t t = 4096 + aleatorio(&rng) % (1024 * 1024 - 4096 + 1);
            uint64_t id;
            if (sim_alloc(&sim, t, ALGORITMOS[i % 4], NULL, &id) == SIM_OK) {
                vivos[nvivos++] = id;
                res->allocs_ok++;
                continue;
            }
            res->allocs_falhos++;
            if (nvivos == 0) continue;
        }
        size_t k = (size_t)(aleatorio(&rng) % nvivos);
        sim_free_id(&sim, vivos[k], NULL);
        vivos[k] = vivos[--nvivos];
        res->frees++;
    }
    res->ms[F_ALLOC] = agora_ms() - t0;
    free(vivos);

    /* 3. acessos aleatórios dependentes. */
    t0 = agora_ms();
    uint64_t soma = 0, x = rng;
    const volatile uint8_t *mem = sim.mem;
    for (uint64_t i = 0; i < p->acessos; i++) {
        uint8_t v = mem[aleatorio(&x) % tamanho];
        x += v;          /* o próximo endereço depende do valor lido */
        soma += v;
    }
    res->ms[F_ACESSOS] = agora_ms() - t0;

    /* 4. defrag */
    t0 = agora_ms();
    sim_defrag(&sim, "opt", NULL);
    res->ms[F_DEFRAG] = agora_ms() - t0;

    res->total = agora_ms() - inicio;
    res->faltas = faltas_minor() - faltas0;
    res->kib_huge = regiao_kib_em_huge_pages(&sim.reg_mem);

    /* Checksum (fora da medição): memória, lista de blocos e leituras. */
    uint64_t h = misturar(0, soma);
    const uint64_t *palavras = (const uint64_t *)sim.mem;
    for (uint64_t i = 0; i < tamanho / 8; i++) h = misturar(h, palavras[i]);
    for (size_t i = 0; i < sim.nseg; i++) {
        h = misturar(h, sim.seg[i].inicio);
        h = misturar(h, sim.seg[i].tamanho);
        h = misturar(h, sim.seg[i].id);
    }
    res->checksum = h;

    sim_destruir(&sim);
    texto_liberar(&erro);
    return 0;
}

/* Imprime 's' alinhado à esquerda em 'largura' colunas, contando caracteres
 * UTF-8 (o printf conta bytes e desalinharia "aleatórios", "página"...). */
static void coluna(const char *s, int largura)
{
    int n = 0;
    for (const char *c = s; *c; c++) n += ((unsigned char)*c & 0xC0) != 0x80;
    printf("%s%*s", s, largura > n ? largura - n : 0, "");
}

static uint64_t ler_numero(const char *opcao, const char *v)
{
    char *fim;
    errno = 0;
    unsigned long long n = strtoull(v ? v : "", &fim, 10);
    if (!v || *v == '\0' || *fim != '\0' || errno) {
        fprintf(stderr, "Valor inválido para %s: %s\n", opcao, v ? v : "(faltando)");
        exit(1);
    }
    return n;
}

static void uso(FILE *f)
{
    fprintf(f,
            "Uso: bench [opções]\n"
            "  --mem MiB         tamanho da memória simulada (padrão 1024)\n"
            "  --ops N           operações alloc/free (padrão 20000)\n"
            "  --acessos N       leituras aleatórias (padrão 20000000)\n"
            "  --semente S       semente do gerador (padrão 42)\n"
            "  --repeticoes R    rodadas de cada versão; mostra a média (padrão 3)\n"
            "  --huge-modo M     auto | hugetlb | thp (padrão auto)\n");
}

int main(int argc, char **argv)
{
    parametros_t p = { .mib = 1024, .ops = 20000, .acessos = 20000000, .semente = 42,
                       .repeticoes = 3, .modo_huge = PAGINAS_HUGE };

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) { uso(stdout); return 0; }
        else if (strcmp(a, "--mem") == 0) { p.mib = ler_numero(a, v); i++; }
        else if (strcmp(a, "--ops") == 0) { p.ops = ler_numero(a, v); i++; }
        else if (strcmp(a, "--acessos") == 0) { p.acessos = ler_numero(a, v); i++; }
        else if (strcmp(a, "--semente") == 0) { p.semente = ler_numero(a, v); i++; }
        else if (strcmp(a, "--repeticoes") == 0) { p.repeticoes = (int)ler_numero(a, v); i++; }
        else if (strcmp(a, "--huge-modo") == 0) {
            if (v && strcmp(v, "auto") == 0) p.modo_huge = PAGINAS_HUGE;
            else if (v && strcmp(v, "hugetlb") == 0) p.modo_huge = PAGINAS_HUGETLB;
            else if (v && strcmp(v, "thp") == 0) p.modo_huge = PAGINAS_THP;
            else { uso(stderr); return 1; }
            i++;
        } else { uso(stderr); return 1; }
    }
    if (p.mib == 0 || p.repeticoes < 1) { uso(stderr); return 1; }

    printf("===== Teste: Simulador de Alocação de Memória — normal × Huge Pages =====\n");
    printf("Memória simulada: %" PRIu64 " MiB | alloc/free: %" PRIu64 " ops | acessos: %" PRIu64
           " | semente: %" PRIu64 " | repetições: %d\n\n",
           p.mib, p.ops, p.acessos, p.semente, p.repeticoes);

    resultado_t soma[2] = { 0 }, r;
    uint64_t checksum[2] = { 0 };
    int checksum_ok = 1;
    modo_paginas_t modos[2] = { PAGINAS_NORMAIS, p.modo_huge };

    for (int rep = 0; rep < p.repeticoes; rep++) {
        /* Alterna a ordem a cada rodada para não favorecer nenhuma versão. */
        for (int j = 0; j < 2; j++) {
            int v = (rep % 2 == 0) ? j : 1 - j;
            if (rodar(&p, modos[v], &r) != 0) return 1;
            printf("rodada %d/%d  %-6s  total %9.1f ms  (%s)\n", rep + 1, p.repeticoes,
                   v == 0 ? "normal" : "huge", r.total, mecanismo_nome(r.mecanismo));
            fflush(stdout);
            for (int f = 0; f < N_FASES; f++) soma[v].ms[f] += r.ms[f];
            soma[v].total += r.total;
            soma[v].faltas = r.faltas;
            soma[v].kib_huge = r.kib_huge;
            soma[v].mecanismo = r.mecanismo;
            soma[v].allocs_ok = r.allocs_ok;
            soma[v].allocs_falhos = r.allocs_falhos;
            soma[v].frees = r.frees;
            if (rep == 0 && j == 0) checksum[0] = r.checksum;
            if (r.checksum != checksum[0]) checksum_ok = 0;
            checksum[v] = r.checksum;
        }
    }

    double n = p.repeticoes;
    printf("\nMédia de %d rodada(s), em milissegundos:\n\n", p.repeticoes);
    printf("%-26s %16s %20s %8s\n", "Fase", "Normal (4 KiB)", "Huge Pages (2 MiB)", "Ganho");
    printf("%-26s %16s %20s %8s\n", "--------------------------", "----------------",
           "------------------", "-------");
    for (int f = 0; f < N_FASES; f++) {
        double a = soma[0].ms[f] / n, b = soma[1].ms[f] / n;
        coluna(NOME_FASE[f], 26);
        printf(" %16.1f %20.1f %7.2fx\n", a, b, b > 0 ? a / b : 0);
    }
    double ta = soma[0].total / n, tb = soma[1].total / n;
    printf("%-26s %16.1f %20.1f %7.2fx\n", "TOTAL", ta, tb, tb > 0 ? ta / tb : 0);

    printf("\n");
    coluna("Faltas de página (minor)", 26);
    printf(" %16ld %20ld\n", soma[0].faltas, soma[1].faltas);
    coluna("Memória em Huge Pages", 26);
    printf(" %12ld MiB %16ld MiB\n", soma[0].kib_huge / 1024, soma[1].kib_huge / 1024);
    printf("\nVersão normal: %s\n", mecanismo_nome(soma[0].mecanismo));
    printf("Versão huge:   %s\n", mecanismo_nome(soma[1].mecanismo));
    printf("Operações: %" PRIu64 " allocs, %" PRIu64 " allocs sem espaço, %" PRIu64 " frees\n",
           soma[0].allocs_ok, soma[0].allocs_falhos, soma[0].frees);
    printf("Checksum: normal %016" PRIx64 " | huge %016" PRIx64 " -> %s\n", checksum[0], checksum[1],
           checksum_ok ? "iguais (mesmo resultado nas duas versões)" : "DIFERENTES (erro!)");

    printf("\nTempo de execução normal:          %.1f ms\n", ta);
    printf("Tempo de execução com Huge Pages:  %.1f ms\n", tb);
    printf("Melhora: %.2fx mais rápido (%.1f%% menos tempo)\n", ta / tb, (1 - tb / ta) * 100);

    if (soma[1].mecanismo == MECANISMO_THP && soma[1].kib_huge == 0) {
        printf("\nAtenção: o kernel não entregou Huge Pages (THP). Reserve páginas com\n"
               "  sudo ./scripts/reservar-hugepages.sh\n");
    }
    return checksum_ok ? 0 : 2;
}
