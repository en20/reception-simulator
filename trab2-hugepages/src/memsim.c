/*
 * memsim.c — Interface de linha de comando do simulador (versão em C).
 *
 * Mesmos modos de uso do memsim.js original, mais a escolha do tipo de página:
 *
 *   memsim [opções]                      sessão interativa (prompt "> ")
 *   memsim [opções] roteiro.cmd          executa um roteiro, ecoando cada comando
 *   memsim [opções] --comparar roteiro   roda o roteiro 4 vezes, trocando o
 *                                        algoritmo de todos os alloc, e compara
 *   cat roteiro.cmd | memsim [opções]    entrada por pipe
 *
 * Opções de página (padrão: --huge):
 *   --huge      Huge Pages de 2 MiB (hugetlbfs; se não houver páginas
 *               reservadas, Transparent Huge Pages)
 *   --hugetlb   somente hugetlbfs (falha se o pool não tiver páginas)
 *   --thp       somente Transparent Huge Pages
 *   --normal    páginas normais de 4 KiB
 *   -v          informa na saída de erro o tipo de página usado em cada init
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "memoria.h"

static const char AJUDA[] =
    "Comandos disponíveis:\n"
    "  init <tamanho>                       cria (ou reinicia) a memória\n"
    "  alloc <tamanho> <first|best|worst|next>  aloca um bloco\n"
    "  freeid <id>                          libera o bloco pelo identificador\n"
    "  freeaddr <endereço>                  libera o bloco que começa no endereço\n"
    "  show                                 mapa de memória + blocos + estatísticas\n"
    "  stats                                apenas as estatísticas\n"
    "  defrag <init|end|opt>                compacta a memória\n"
    "  paginas                              tipo de página usado pela memória\n"
    "  help                                 mostra esta ajuda\n"
    "  exit | quit                          encerra";

static int verboso = 0;

/* Remove espaços do início e do fim (altera a string). */
static char *aparar(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *f = s + strlen(s);
    while (f > s && isspace((unsigned char)f[-1])) *--f = '\0';
    return s;
}

/* Processa uma linha e imprime a saída (equivalente a processar() do JS). */
static void processar(simulador_t *sim, const char *linha)
{
    if (strcasecmp(linha, "help") == 0 || strcasecmp(linha, "ajuda") == 0) {
        puts(AJUDA);
        return;
    }
    void *base_antes = sim->reg_mem.base;
    texto_t out = { 0 };
    int r = sim_executar(sim, linha, &out);
    if (r != SIM_NADA && out.n > 0) puts(out.s);
    texto_liberar(&out);
    if (verboso && sim->reg_mem.base != base_antes && sim->reg_mem.base) {
        fprintf(stderr, "[memória em %s]\n", mecanismo_nome(sim->reg_mem.mecanismo));
    }
}

static char *ler_arquivo(const char *caminho)
{
    FILE *f = fopen(caminho, "rb");
    if (!f) { perror(caminho); exit(1); }
    texto_t t = { 0 };
    char buf[4096];
    size_t k;
    while ((k = fread(buf, 1, sizeof buf, f)) > 0) texto_printf(&t, "%.*s", (int)k, buf);
    fclose(f);
    if (!t.s) texto_printf(&t, "%s", "");
    return t.s;
}

/* Executa todas as linhas de um roteiro, ecoando cada comando. */
static void executar_roteiro(char *texto, modo_paginas_t modo)
{
    simulador_t sim;
    sim_criar(&sim, modo);
    char *estado = NULL;
    for (char *linha = strtok_r(texto, "\n", &estado); linha; linha = strtok_r(NULL, "\n", &estado)) {
        char *t = aparar(linha);
        if (*t == '\0' || *t == '#') continue;
        printf("> %s\n", t);
        processar(&sim, t);
    }
    sim_destruir(&sim);
}

/* Troca o algoritmo de um "alloc <n> <alg>" (equivalente ao replace do JS). */
static void trocar_algoritmo(const char *t, const char *alg, char *saida, size_t tam)
{
    const char *p = t;
    if (strncasecmp(p, "alloc", 5) == 0) {
        p += 5;
        const char *q = p;
        while (isspace((unsigned char)*q)) q++;
        if (q > p && isdigit((unsigned char)*q)) {
            while (isdigit((unsigned char)*q)) q++;
            const char *r = q;
            while (isspace((unsigned char)*r)) r++;
            if (r > q && *r) {
                const char *fim = r;
                while (*fim && !isspace((unsigned char)*fim)) fim++;
                snprintf(saida, tam, "%.*s%s%s", (int)(r - t), t, alg, fim);
                return;
            }
        }
    }
    snprintf(saida, tam, "%s", t);
}

/* Modo --comparar: estatísticas finais de cada algoritmo, lado a lado. */
static void comparar(const char *texto, modo_paginas_t modo)
{
    puts("Algoritmo | Falhas | Ocupado | Livre | Buracos | Maior buraco | Uso efetivo");
    puts("----------+--------+---------+-------+---------+--------------+------------");
    for (int a = 0; a < 4; a++) {
        simulador_t sim;
        sim_criar(&sim, modo);
        int falhas = 0;
        char *copia = strdup(texto);
        char *estado = NULL;
        for (char *linha = strtok_r(copia, "\n", &estado); linha; linha = strtok_r(NULL, "\n", &estado)) {
            char *t = aparar(linha);
            char trocada[4096];
            trocar_algoritmo(t, ALGORITMOS[a], trocada, sizeof trocada);
            int r = sim_executar(&sim, trocada, NULL);
            if (r == SIM_ERRO && strncasecmp(trocada, "alloc", 5) == 0) falhas++;
        }
        free(copia);
        estatisticas_t st = sim_estatisticas(&sim);
        char uso[64];
        formatar_porcentagem(st.uso, uso, sizeof uso);
        strcat(uso, "%");
        printf("%-9s | %6d | %7llu | %5llu | %7llu | %12llu | %11s\n", ALGORITMOS[a], falhas,
               (unsigned long long)st.ocupado, (unsigned long long)st.livre,
               (unsigned long long)st.buracos, (unsigned long long)st.maior_buraco, uso);
        sim_destruir(&sim);
    }
}

/* Sessão interativa (ou leitura por pipe). */
static void interativo(modo_paginas_t modo)
{
    simulador_t sim;
    sim_criar(&sim, modo);
    int tty = isatty(STDIN_FILENO);
    if (tty) {
        puts("Simulador de Alocação de Memória — digite help para ver os comandos.");
        printf("Tipo de página: %s (use o comando paginas para detalhes)\n", modo_paginas_nome(modo));
        verboso = 1;
    }
    char *linha = NULL;
    size_t cap = 0;
    for (;;) {
        if (tty) { printf("> "); fflush(stdout); }
        if (getline(&linha, &cap, stdin) < 0) break;
        char *t = aparar(linha);
        if (strcmp(t, "exit") == 0 || strcmp(t, "quit") == 0 || strcmp(t, "sair") == 0) break;
        if (!tty && *t != '\0' && *t != '#') printf("> %s\n", t);
        processar(&sim, t);
    }
    if (tty) putchar('\n');
    free(linha);
    sim_destruir(&sim);
}

static void uso(FILE *f)
{
    fprintf(f, "Uso: memsim [--huge|--hugetlb|--thp|--normal] [-v] [roteiro.cmd | --comparar roteiro.cmd]\n\n%s\n",
            AJUDA);
}

int main(int argc, char **argv)
{
    modo_paginas_t modo = PAGINAS_HUGE;
    const char *roteiro = NULL;
    int modo_comparar = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) { uso(stdout); return 0; }
        else if (strcmp(a, "--huge") == 0) modo = PAGINAS_HUGE;
        else if (strcmp(a, "--hugetlb") == 0) modo = PAGINAS_HUGETLB;
        else if (strcmp(a, "--thp") == 0) modo = PAGINAS_THP;
        else if (strcmp(a, "--normal") == 0) modo = PAGINAS_NORMAIS;
        else if (strcmp(a, "-v") == 0) verboso = 1;
        else if (strcmp(a, "--comparar") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "Uso: memsim --comparar roteiro.cmd\n"); return 1; }
            modo_comparar = 1;
            roteiro = argv[++i];
        } else if (a[0] == '-') { uso(stderr); return 1; }
        else roteiro = a;
    }

    if (roteiro) {
        char *texto = ler_arquivo(roteiro);
        if (modo_comparar) comparar(texto, modo);
        else executar_roteiro(texto, modo);
        free(texto);
    } else {
        interativo(modo);
    }
    return 0;
}
