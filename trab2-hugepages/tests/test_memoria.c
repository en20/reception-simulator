/*
 * test_memoria.c — Testes do núcleo em C.
 *
 * Para cada tipo de página (normal, THP e huge automático):
 *   - sessão de exemplo do enunciado e tabela do defrag;
 *   - 5000 operações aleatórias (todos os algoritmos e opções de defrag),
 *     conferindo após cada uma os invariantes da lista de segmentos E o
 *     conteúdo da memória física: cada byte de um bloco tem a marca do seu
 *     id e cada byte livre é 0 (isso valida os memset/memmove reais).
 */
#define _GNU_SOURCE
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/memoria.h"

static int falhas = 0, verificacoes = 0;

#define CHECAR(cond, ...)                                              \
    do {                                                               \
        verificacoes++;                                                \
        if (!(cond)) {                                                 \
            falhas++;                                                  \
            fprintf(stderr, "FALHOU %s:%d: ", __FILE__, __LINE__);     \
            fprintf(stderr, __VA_ARGS__);                              \
            fprintf(stderr, "\n");                                     \
        }                                                              \
    } while (0)

static void checar_invariantes(const simulador_t *s, const char *ctx)
{
    uint64_t esperado = 0;
    for (size_t i = 0; i < s->nseg; i++) {
        const segmento_t *g = &s->seg[i];
        CHECAR(g->inicio == esperado, "%s: lacuna/sobreposição no segmento %zu", ctx, i);
        CHECAR(g->tamanho > 0, "%s: segmento %zu de tamanho 0", ctx, i);
        if (i > 0) CHECAR(!(g->livre && s->seg[i - 1].livre), "%s: buracos vizinhos em %zu", ctx, i);
        uint8_t marca = g->livre ? 0 : sim_marca(g->id);
        for (uint64_t a = g->inicio; a < g->inicio + g->tamanho; a++) {
            if (s->mem[a] != marca) {
                CHECAR(0, "%s: byte %" PRIu64 " = %u, esperado %u", ctx, a, s->mem[a], marca);
                break;
            }
        }
        esperado = g->inicio + g->tamanho;
    }
    CHECAR(esperado == s->tamanho, "%s: soma dos segmentos %" PRIu64 " != %" PRIu64, ctx, esperado, s->tamanho);
}

static void executar(simulador_t *s, const char *linha, const char *esperado)
{
    texto_t out = { 0 };
    sim_executar(s, linha, &out);
    CHECAR(out.s && strcmp(out.s, esperado) == 0, "'%s'\n  obtido:   %s\n  esperado: %s", linha,
           out.s ? out.s : "(nada)", esperado);
    texto_liberar(&out);
}

static void teste_enunciado(modo_paginas_t modo)
{
    simulador_t s;
    sim_criar(&s, modo);
    executar(&s, "init 64", "Memória inicializada com 64 bytes (1 bloco livre @0 +64B)");
    executar(&s, "alloc 10 first", "Alocado id=1 @0 +10B (first fit, buraco @0 +64B)");
    executar(&s, "alloc 8 first", "Alocado id=2 @10 +8B (first fit, buraco @10 +54B)");
    executar(&s, "alloc 6 first", "Alocado id=3 @18 +6B (first fit, buraco @18 +46B)");
    executar(&s, "freeid 2", "Liberado id=2 @10 +8B");
    executar(&s, "defrag opt",
             "Defrag OPT (k=2, em empate com k=1): blocos movidos: 1 | memória deslocada: 6 B\n"
             "Layout final: id=1 @0 +10B, id=3 @10 +6B");
    checar_invariantes(&s, "enunciado");
    sim_destruir(&s);

    sim_criar(&s, modo);
    sim_executar(&s, "init 64", NULL);
    sim_executar(&s, "alloc 10 first", NULL);
    sim_executar(&s, "alloc 8 first", NULL);
    sim_executar(&s, "alloc 6 first", NULL);
    sim_executar(&s, "freeid 2", NULL);
    executar(&s, "defrag init",
             "Defrag INIT: blocos movidos: 2 | memória deslocada: 16 B\n"
             "Layout final: id=1 @48 +10B, id=3 @58 +6B");
    checar_invariantes(&s, "defrag init");
    sim_destruir(&s);
}

static void teste_porcentagem(void)
{
    char b[32];
    formatar_porcentagem(0.125, b, sizeof b);   /* empate exato: toFixed sobe */
    CHECAR(strcmp(b, "0.13") == 0, "0.125 -> %s", b);
    formatar_porcentagem(70.0, b, sizeof b);
    CHECAR(strcmp(b, "70.00") == 0, "70 -> %s", b);
    formatar_porcentagem(100.0 / 3.0, b, sizeof b);
    CHECAR(strcmp(b, "33.33") == 0, "33.33 -> %s", b);
}

static void teste_aleatorio(modo_paginas_t modo)
{
    static const char *const OPC[] = { "init", "end", "opt" };
    simulador_t s;
    sim_criar(&s, modo);
    uint64_t x = 12345;
    uint64_t vivos[4096];
    size_t n = 0;
    char ctx[64];
    sim_init(&s, 4096, NULL);
    for (int i = 0; i < 5000; i++) {
        x = x * 6364136223846793005ULL + 1442695040888963407ULL;
        unsigned r = (unsigned)(x >> 33);
        if (r % 100 < 55 || n == 0) {
            uint64_t id;
            if (sim_alloc(&s, 1 + (r >> 8) % 300, ALGORITMOS[(r >> 4) % 4], NULL, &id) == SIM_OK) vivos[n++] = id;
        } else if (r % 100 < 95) {
            size_t k = (r >> 8) % n;
            if (r & 1) CHECAR(sim_free_id(&s, vivos[k], NULL) == SIM_OK, "freeid");
            else {
                uint64_t addr = 0;
                for (size_t j = 0; j < s.nseg; j++)
                    if (s.seg[j].id == vivos[k] && !s.seg[j].livre) addr = s.seg[j].inicio;
                CHECAR(sim_free_addr(&s, addr, NULL) == SIM_OK, "freeaddr");
            }
            vivos[k] = vivos[--n];
        } else {
            sim_defrag(&s, OPC[(r >> 8) % 3], NULL);
            CHECAR(s.ponteiro_next == 0, "ponteiro após defrag");
        }
        snprintf(ctx, sizeof ctx, "%s op %d", modo_paginas_nome(modo), i);
        checar_invariantes(&s, ctx);
        if (falhas > 20) break;
    }
    sim_destruir(&s);
}

int main(void)
{
    modo_paginas_t modos[] = { PAGINAS_NORMAIS, PAGINAS_THP, PAGINAS_HUGE };
    teste_porcentagem();
    for (size_t i = 0; i < sizeof modos / sizeof modos[0]; i++) {
        teste_enunciado(modos[i]);
        teste_aleatorio(modos[i]);
    }
    printf("test_memoria: %d verificações, %d falha(s)\n", verificacoes, falhas);
    return falhas ? 1 : 0;
}
