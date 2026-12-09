/*
 * memoria.c — Núcleo do simulador (ver memoria.h).
 *
 * As regras seguem exatamente o simulador original em JavaScript
 * (documentadas em DECISOES.md):
 *   - First Fit: primeiro buraco (por endereço) em que o bloco cabe;
 *   - Best/Worst Fit: menor/maior buraco que comporta; em empate, o de menor
 *     endereço (comparação estrita);
 *   - Next Fit: começa no primeiro buraco cujo FIM passa do ponteiro, segue
 *     até o fim da memória e volta ao endereço 0;
 *   - qualquer alocação bem-sucedida move o ponteiro para o fim do bloco;
 *     liberar não move; init e defrag o zeram;
 *   - o bloco fica no início do buraco; a sobra continua livre;
 *   - ids crescem e nunca são reaproveitados; falha não consome id;
 *   - liberar une o buraco com os vizinhos livres (coalescência);
 *   - defrag INIT (k=0), END (k=n) e OPT (menor memória deslocada; em empate
 *     vence o maior k).
 */
#define _GNU_SOURCE
#include "memoria.h"

#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PONTEIRO_SEGUE_TODAS_ALOCACOES 1
#define MAIOR_INTEIRO_SEGURO 9007199254740991ULL /* Number.MAX_SAFE_INTEGER */

const char *const ALGORITMOS[4] = { "first", "best", "worst", "next" };

static const char ALFABETO_IDS[] =
    "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";

/* ====================================================================== */
/* texto_t                                                                */
/* ====================================================================== */

void texto_printf(texto_t *t, const char *fmt, ...)
{
    if (!t) return;
    for (;;) {
        size_t livre = t->cap - t->n;
        va_list ap;
        va_start(ap, fmt);
        int k = vsnprintf(t->s ? t->s + t->n : NULL, livre, fmt, ap);
        va_end(ap);
        if (k < 0) return;
        if ((size_t)k < livre) { t->n += (size_t)k; return; }
        size_t nova = t->cap ? t->cap * 2 : 256;
        while (nova < t->n + (size_t)k + 1) nova *= 2;
        char *p = realloc(t->s, nova);
        if (!p) { perror("realloc"); exit(1); }
        t->s = p;
        t->cap = nova;
    }
}

void texto_limpar(texto_t *t)
{
    t->n = 0;
    if (t->s) t->s[0] = '\0';
}

void texto_liberar(texto_t *t)
{
    free(t->s);
    t->s = NULL;
    t->n = t->cap = 0;
}

/* Acrescenta 'n' cópias do caractere c. */
static void texto_repetir(texto_t *t, char c, size_t n)
{
    if (!t) return;
    for (size_t i = 0; i < n; i++) texto_printf(t, "%c", c);
}

/* ====================================================================== */
/* Formatação                                                             */
/* ====================================================================== */

void formatar_porcentagem(double x, char *buf, size_t tam)
{
    /* toFixed(2) arredonda empates exatos para cima; o printf do glibc
     * arredonda para o par. O long double (64 bits de mantissa) torna x*100
     * exato, permitindo detectar o empate. */
    long double c = (long double)x * 100.0L;
    long double base = floorl(c);
    if (c - base == 0.5L) {
        snprintf(buf, tam, "%.2Lf", (base + 1.0L) / 100.0L);
    } else {
        snprintf(buf, tam, "%.2f", x);
    }
}

static void descrever_bloco(texto_t *t, const segmento_t *s)
{
    texto_printf(t, "id=%" PRIu64 " @%" PRIu64 " +%" PRIu64 "B", s->id, s->inicio, s->tamanho);
}

static void descrever_buraco(texto_t *t, uint64_t inicio, uint64_t tamanho)
{
    texto_printf(t, "@%" PRIu64 " +%" PRIu64 "B", inicio, tamanho);
}

static char caractere_do_id(uint64_t id)
{
    return ALFABETO_IDS[id % (sizeof ALFABETO_IDS - 1)];
}

/* ====================================================================== */
/* Lista de segmentos                                                     */
/* ====================================================================== */

/* Garante espaço para 'extra' segmentos a mais. A lista mora em uma região
 * com o mesmo tipo de página da memória simulada. */
static int garantir_capacidade(simulador_t *s, size_t extra)
{
    if (s->nseg + extra <= s->capseg) return 0;
    size_t nova = s->capseg ? s->capseg * 2 : 4096;
    while (nova < s->nseg + extra) nova *= 2;
    regiao_t r;
    if (regiao_criar(&r, nova * sizeof(segmento_t), s->modo) != 0) return -1;
    if (s->nseg) memcpy(r.base, s->seg, s->nseg * sizeof(segmento_t));
    regiao_destruir(&s->reg_seg);
    s->reg_seg = r;
    s->seg = r.base;
    s->capseg = r.tamanho_mapa / sizeof(segmento_t);
    return 0;
}

/* Substitui 'remover' segmentos a partir de 'i' pelos 'n' segmentos dados
 * (equivalente ao splice do JavaScript). */
static void substituir(simulador_t *s, size_t i, size_t remover, const segmento_t *novos, size_t n)
{
    size_t resto = s->nseg - i - remover;
    memmove(&s->seg[i + n], &s->seg[i + remover], resto * sizeof(segmento_t));
    memcpy(&s->seg[i], novos, n * sizeof(segmento_t));
    s->nseg = s->nseg - remover + n;
}

/* ====================================================================== */
/* Ciclo de vida                                                          */
/* ====================================================================== */

void sim_criar(simulador_t *s, modo_paginas_t modo)
{
    memset(s, 0, sizeof *s);
    s->modo = modo;
    s->proximo_id = 1;
}

void sim_destruir(simulador_t *s)
{
    regiao_destruir(&s->reg_mem);
    regiao_destruir(&s->reg_seg);
    modo_paginas_t modo = s->modo;
    sim_criar(s, modo);
}

static int erro(texto_t *out, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static int erro(texto_t *out, const char *fmt, ...)
{
    if (out) {
        char buf[1024];
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(buf, sizeof buf, fmt, ap);
        va_end(ap);
        texto_printf(out, "%s", buf);
    }
    return SIM_ERRO;
}

static int exigir_init(const simulador_t *s, texto_t *out)
{
    if (s->inicializada) return SIM_OK;
    return erro(out, "Erro: memória não inicializada (use init <tamanho> primeiro)");
}

/* ====================================================================== */
/* init                                                                   */
/* ====================================================================== */

int sim_init(simulador_t *s, uint64_t tamanho, texto_t *out)
{
    if (tamanho == 0 || tamanho > MAIOR_INTEIRO_SEGURO) {
        return erro(out, "Erro: o tamanho da memória deve ser um inteiro positivo");
    }

    /* Cria a nova memória antes de liberar a antiga: se faltar memória, o
     * estado anterior continua válido. */
    regiao_t nova;
    if (regiao_criar(&nova, (size_t)tamanho, s->modo) != 0) {
        return erro(out, "Erro: não foi possível reservar %" PRIu64 " bytes para a memória (%s)",
                    tamanho, strerror(errno));
    }
    regiao_destruir(&s->reg_mem);
    s->reg_mem = nova;
    s->mem = nova.base;

    /* Zera o "vetor que simula a memória física". Isso toca cada página da
     * região, então o custo das faltas de página aparece aqui. */
    memset(s->mem, 0, (size_t)tamanho);

    s->nseg = 0;
    if (garantir_capacidade(s, 1) != 0) {
        return erro(out, "Erro: sem memória para a lista de blocos (%s)", strerror(errno));
    }
    s->seg[0] = (segmento_t){ .inicio = 0, .tamanho = tamanho, .id = 0, .livre = 1 };
    s->nseg = 1;
    s->tamanho = tamanho;
    s->proximo_id = 1;
    s->ponteiro_next = 0;
    s->inicializada = 1;

    texto_printf(out, "Memória inicializada com %" PRIu64 " bytes (1 bloco livre @0 +%" PRIu64 "B)",
                 tamanho, tamanho);
    return SIM_OK;
}

/* ====================================================================== */
/* alloc                                                                  */
/* ====================================================================== */

static int indice_algoritmo(const char *alg)
{
    for (int i = 0; i < 4; i++)
        if (strcmp(alg, ALGORITMOS[i]) == 0) return i;
    return -1;
}

/* Devolve o índice (em s->seg) do buraco escolhido, ou -1. */
static long escolher_buraco(const simulador_t *s, uint64_t tamanho, int alg)
{
    long escolhido = -1;
    const segmento_t *seg = s->seg;
    size_t n = s->nseg;

    switch (alg) {
    case 0: /* first */
        for (size_t i = 0; i < n; i++)
            if (seg[i].livre && seg[i].tamanho >= tamanho) return (long)i;
        return -1;

    case 1: /* best */
    case 2: /* worst */
        for (size_t i = 0; i < n; i++) {
            if (!seg[i].livre || seg[i].tamanho < tamanho) continue;
            if (escolhido < 0 ||
                (alg == 1 && seg[i].tamanho < seg[escolhido].tamanho) ||
                (alg == 2 && seg[i].tamanho > seg[escolhido].tamanho)) {
                escolhido = (long)i;
            }
        }
        return escolhido;

    case 3: { /* next */
        uint64_t p = s->ponteiro_next;
        /* Primeiro os buracos cujo fim passa do ponteiro... */
        for (size_t i = 0; i < n; i++)
            if (seg[i].livre && seg[i].inicio + seg[i].tamanho > p && seg[i].tamanho >= tamanho)
                return (long)i;
        /* ...depois os anteriores, a partir do endereço 0. */
        for (size_t i = 0; i < n; i++)
            if (seg[i].livre && seg[i].inicio + seg[i].tamanho <= p && seg[i].tamanho >= tamanho)
                return (long)i;
        return -1;
    }
    }
    return -1;
}

int sim_alloc(simulador_t *s, uint64_t tamanho, const char *algoritmo, texto_t *out, uint64_t *id_out)
{
    if (exigir_init(s, out) != SIM_OK) return SIM_ERRO;
    if (tamanho == 0 || tamanho > MAIOR_INTEIRO_SEGURO) {
        return erro(out, "Erro: o tamanho do bloco deve ser um inteiro positivo");
    }
    int alg = indice_algoritmo(algoritmo);
    if (alg < 0) {
        return erro(out, "Erro: algoritmo inválido '%s' (use first, best, worst ou next)", algoritmo);
    }

    uint64_t ponteiro_antes = s->ponteiro_next;
    long i = escolher_buraco(s, tamanho, alg);
    if (i < 0) {
        estatisticas_t st = sim_estatisticas(s);
        return erro(out, "Erro: sem espaço contíguo para %" PRIu64 " bytes (livre total: %" PRIu64
                         ", maior buraco: %" PRIu64 ")",
                    tamanho, st.livre, st.maior_buraco);
    }
    if (garantir_capacidade(s, 1) != 0) {
        return erro(out, "Erro: sem memória para a lista de blocos (%s)", strerror(errno));
    }

    segmento_t buraco = s->seg[i];
    segmento_t pedacos[2];
    size_t npedacos = 1;
    pedacos[0] = (segmento_t){ .inicio = buraco.inicio, .tamanho = tamanho, .id = s->proximo_id++, .livre = 0 };
    if (buraco.tamanho > tamanho) {
        pedacos[1] = (segmento_t){ .inicio = buraco.inicio + tamanho, .tamanho = buraco.tamanho - tamanho,
                                   .id = 0, .livre = 1 };
        npedacos = 2;
    }
    substituir(s, (size_t)i, 1, pedacos, npedacos);

    /* Grava o bloco na memória física. */
    memset(s->mem + pedacos[0].inicio, sim_marca(pedacos[0].id), (size_t)tamanho);

    if (alg == 3 || PONTEIRO_SEGUE_TODAS_ALOCACOES) {
        s->ponteiro_next = pedacos[0].inicio + pedacos[0].tamanho;
    }
    if (id_out) *id_out = pedacos[0].id;

    if (out) {
        texto_printf(out, "Alocado ");
        descrever_bloco(out, &pedacos[0]);
        texto_printf(out, " (%s fit, buraco ", algoritmo);
        descrever_buraco(out, buraco.inicio, buraco.tamanho);
        texto_printf(out, ")");
        if (alg == 3) {
            texto_printf(out, " | ponteiro: @%" PRIu64 " -> @%" PRIu64, ponteiro_antes, s->ponteiro_next);
        }
    }
    return SIM_OK;
}

/* ====================================================================== */
/* freeid / freeaddr                                                      */
/* ====================================================================== */

static int liberar(simulador_t *s, size_t indice, texto_t *out)
{
    segmento_t liberado = s->seg[indice];

    /* Apaga o bloco da memória física. */
    memset(s->mem + liberado.inicio, 0, (size_t)liberado.tamanho);

    size_t primeiro = indice, ultimo = indice;
    segmento_t unidos[2];
    int nunidos = 0;
    if (indice > 0 && s->seg[indice - 1].livre) {
        primeiro = indice - 1;
        unidos[nunidos++] = s->seg[primeiro];
    }
    if (indice + 1 < s->nseg && s->seg[indice + 1].livre) {
        ultimo = indice + 1;
        unidos[nunidos++] = s->seg[ultimo];
    }
    uint64_t inicio = s->seg[primeiro].inicio;
    uint64_t fim = s->seg[ultimo].inicio + s->seg[ultimo].tamanho;
    segmento_t buraco = { .inicio = inicio, .tamanho = fim - inicio, .id = 0, .livre = 1 };
    substituir(s, primeiro, ultimo - primeiro + 1, &buraco, 1);
    /* Liberar NÃO move o ponteiro do Next Fit. */

    if (out) {
        texto_printf(out, "Liberado ");
        descrever_bloco(out, &liberado);
        if (nunidos > 0) {
            texto_printf(out, " | coalescência com ");
            for (int k = 0; k < nunidos; k++) {
                if (k) texto_printf(out, " e ");
                descrever_buraco(out, unidos[k].inicio, unidos[k].tamanho);
            }
            texto_printf(out, " -> buraco ");
            descrever_buraco(out, buraco.inicio, buraco.tamanho);
        }
    }
    return SIM_OK;
}

int sim_free_id(simulador_t *s, uint64_t id, texto_t *out)
{
    if (exigir_init(s, out) != SIM_OK) return SIM_ERRO;
    for (size_t i = 0; i < s->nseg; i++)
        if (!s->seg[i].livre && s->seg[i].id == id) return liberar(s, i, out);
    return erro(out, "Erro: não existe bloco alocado com id=%" PRIu64, id);
}

int sim_free_addr(simulador_t *s, uint64_t endereco, texto_t *out)
{
    if (exigir_init(s, out) != SIM_OK) return SIM_ERRO;
    for (size_t i = 0; i < s->nseg; i++)
        if (!s->seg[i].livre && s->seg[i].inicio == endereco) return liberar(s, i, out);
    return erro(out, "Erro: o endereço %" PRIu64 " não é o início de um bloco alocado", endereco);
}

/* ====================================================================== */
/* defrag                                                                 */
/* ====================================================================== */

/* Custo do layout em que os k primeiros blocos ficam colados no início e os
 * demais colados no fim. Se 'novos' não for NULL, recebe os endereços. */
static void layout_k(const simulador_t *s, const segmento_t *blocos, size_t n, size_t k,
                     uint64_t *novos, uint64_t *movidos, uint64_t *deslocada, uint64_t *inicio_buraco)
{
    uint64_t pos = 0, resto = 0, mov = 0, desl = 0;
    for (size_t i = 0; i < k; i++) {
        if (novos) novos[i] = pos;
        if (pos != blocos[i].inicio) { mov++; desl += blocos[i].tamanho; }
        pos += blocos[i].tamanho;
    }
    for (size_t i = k; i < n; i++) resto += blocos[i].tamanho;
    uint64_t pos_fim = s->tamanho - resto;
    for (size_t i = k; i < n; i++) {
        if (novos) novos[i] = pos_fim;
        if (pos_fim != blocos[i].inicio) { mov++; desl += blocos[i].tamanho; }
        pos_fim += blocos[i].tamanho;
    }
    *movidos = mov;
    *deslocada = desl;
    if (inicio_buraco) *inicio_buraco = pos;
}

int sim_defrag(simulador_t *s, const char *opcao, texto_t *out)
{
    if (exigir_init(s, out) != SIM_OK) return SIM_ERRO;
    int op;
    if (strcmp(opcao, "init") == 0) op = 0;
    else if (strcmp(opcao, "end") == 0) op = 1;
    else if (strcmp(opcao, "opt") == 0) op = 2;
    else return erro(out, "Erro: opção de defrag inválida '%s' (use init, end ou opt)", opcao);

    /* Copia os blocos alocados, em ordem de endereço. */
    size_t n = 0;
    for (size_t i = 0; i < s->nseg; i++) n += !s->seg[i].livre;
    segmento_t *blocos = malloc((n ? n : 1) * sizeof *blocos);
    uint64_t *novos = malloc((n ? n : 1) * sizeof *novos);
    uint64_t *custo = NULL;
    if (!blocos || !novos) { perror("malloc"); exit(1); }
    for (size_t i = 0, j = 0; i < s->nseg; i++)
        if (!s->seg[i].livre) blocos[j++] = s->seg[i];
    estatisticas_t st = sim_estatisticas(s);
    uint64_t livre = st.livre;

    size_t k;
    uint64_t movidos, deslocada;
    if (op == 0) {
        k = 0;
    } else if (op == 1) {
        k = n;
    } else {
        /* OPT: testa todo k e fica com a menor memória deslocada; "<=" faz
         * o MAIOR k vencer os empates. */
        custo = malloc((n + 1) * sizeof *custo);
        if (!custo) { perror("malloc"); exit(1); }
        k = 0;
        for (size_t kk = 0; kk <= n; kk++) {
            uint64_t m, d;
            layout_k(s, blocos, n, kk, NULL, &m, &d, NULL);
            custo[kk] = d;
            if (kk == 0 || d <= custo[k]) k = kk;
        }
    }
    uint64_t inicio_buraco;
    layout_k(s, blocos, n, k, novos, &movidos, &deslocada, &inicio_buraco);

    /* Move o conteúdo na memória física. Os k primeiros blocos vão para a
     * esquerda (destino <= origem): movidos em ordem crescente. Os demais vão
     * para a direita: movidos em ordem decrescente. Assim nenhum bloco
     * sobrescreve outro que ainda não foi movido. */
    for (size_t i = 0; i < k; i++)
        if (novos[i] != blocos[i].inicio)
            memmove(s->mem + novos[i], s->mem + blocos[i].inicio, (size_t)blocos[i].tamanho);
    for (size_t i = n; i-- > k;)
        if (novos[i] != blocos[i].inicio)
            memmove(s->mem + novos[i], s->mem + blocos[i].inicio, (size_t)blocos[i].tamanho);
    if (livre > 0) memset(s->mem + inicio_buraco, 0, (size_t)livre);

    /* Nova lista: k blocos, um único buraco, os demais. */
    s->nseg = 0;
    for (size_t i = 0; i < n; i++) {
        if (i == k && livre > 0)
            s->seg[s->nseg++] = (segmento_t){ .inicio = inicio_buraco, .tamanho = livre, .id = 0, .livre = 1 };
        s->seg[s->nseg++] = (segmento_t){ .inicio = novos[i], .tamanho = blocos[i].tamanho,
                                          .id = blocos[i].id, .livre = 0 };
    }
    if (k == n && livre > 0)
        s->seg[s->nseg++] = (segmento_t){ .inicio = inicio_buraco, .tamanho = livre, .id = 0, .livre = 1 };
    s->ponteiro_next = 0;

    if (out) {
        static const char *const ROTULO[] = { "INIT", "END", "OPT" };
        texto_printf(out, "Defrag %s", ROTULO[op]);
        if (op == 2) {
            texto_printf(out, " (k=%zu", k);
            int primeiro = 1;
            for (size_t kk = 0; kk <= n; kk++) {
                if (kk == k || custo[kk] != custo[k]) continue;
                texto_printf(out, primeiro ? ", em empate com k=%zu" : ", k=%zu", kk);
                primeiro = 0;
            }
            texto_printf(out, ")");
        }
        texto_printf(out, ": blocos movidos: %" PRIu64 " | memória deslocada: %" PRIu64 " B\nLayout final: ",
                     movidos, deslocada);
        if (n == 0) texto_printf(out, "(nenhum bloco)");
        for (size_t i = 0, j = 0; i < s->nseg; i++) {
            if (s->seg[i].livre) continue;
            if (j++) texto_printf(out, ", ");
            descrever_bloco(out, &s->seg[i]);
        }
    }
    free(blocos);
    free(novos);
    free(custo);
    return SIM_OK;
}

/* ====================================================================== */
/* stats / show                                                           */
/* ====================================================================== */

estatisticas_t sim_estatisticas(const simulador_t *s)
{
    estatisticas_t st = { .tamanho = s->tamanho };
    for (size_t i = 0; i < s->nseg; i++) {
        if (s->seg[i].livre) {
            st.buracos++;
            if (s->seg[i].tamanho > st.maior_buraco) st.maior_buraco = s->seg[i].tamanho;
        } else {
            st.ocupado += s->seg[i].tamanho;
        }
    }
    st.livre = s->tamanho - st.ocupado;
    st.uso = s->tamanho > 0 ? ((double)st.ocupado / (double)s->tamanho) * 100.0 : 0.0;
    return st;
}

void sim_texto_stats(const simulador_t *s, texto_t *out)
{
    estatisticas_t st = sim_estatisticas(s);
    char uso[64];
    formatar_porcentagem(st.uso, uso, sizeof uso);
    texto_printf(out,
                 "== Estatísticas ==\n"
                 "Tamanho total: %" PRIu64 " bytes\n"
                 "Ocupado: %" PRIu64 " bytes | Livre: %" PRIu64 " bytes\n"
                 "Buracos (fragmentação externa): %" PRIu64 "\n"
                 "Maior buraco livre: %" PRIu64 " bytes\n"
                 "Uso efetivo: %s%%",
                 st.tamanho, st.ocupado, st.livre, st.buracos, st.maior_buraco, uso);
}

/* Escreve as duas linhas do mapa para os bytes [ini, fim). A linha de uso é
 * lida da memória física; a de ids vem da lista de segmentos. */
static void linhas_mapa(const simulador_t *s, uint64_t ini, uint64_t fim, char *uso, char *ids)
{
    size_t j = 0;
    while (j < s->nseg && s->seg[j].inicio + s->seg[j].tamanho <= ini) j++;
    for (uint64_t a = ini; a < fim; a++) {
        while (s->seg[j].inicio + s->seg[j].tamanho <= a) j++;
        uso[a - ini] = s->mem[a] ? '#' : '.';
        ids[a - ini] = s->seg[j].livre ? '.' : caractere_do_id(s->seg[j].id);
    }
    uso[fim - ini] = ids[fim - ini] = '\0';
}

void sim_texto_show(const simulador_t *s, texto_t *out)
{
    enum { LARGURA_LINHA_UNICA = 128, BYTES_POR_LINHA = 64 };
    char uso[LARGURA_LINHA_UNICA + 1], ids[LARGURA_LINHA_UNICA + 1];

    texto_printf(out, "Mapa de Memória (%" PRIu64 " bytes)\n", s->tamanho);
    if (s->tamanho <= LARGURA_LINHA_UNICA) {
        linhas_mapa(s, 0, s->tamanho, uso, ids);
        texto_repetir(out, '-', (size_t)s->tamanho + 2);
        texto_printf(out, "\n[%s]\n[%s]\n", uso, ids);
        texto_repetir(out, '-', (size_t)s->tamanho + 2);
        texto_printf(out, "\n");
    } else {
        char num[32];
        int largura_end = snprintf(num, sizeof num, "%" PRIu64, s->tamanho);
        texto_repetir(out, ' ', (size_t)largura_end + 2);
        texto_repetir(out, '-', BYTES_POR_LINHA + 2);
        texto_printf(out, "\n");
        for (uint64_t ini = 0; ini < s->tamanho; ini += BYTES_POR_LINHA) {
            uint64_t fim = ini + BYTES_POR_LINHA < s->tamanho ? ini + BYTES_POR_LINHA : s->tamanho;
            linhas_mapa(s, ini, fim, uso, ids);
            char rotulo[40];
            snprintf(rotulo, sizeof rotulo, "@%" PRIu64, ini);
            texto_printf(out, "%*s [%s]\n%*s [%s]\n", largura_end + 1, rotulo, uso, largura_end + 1, "", ids);
        }
        texto_repetir(out, ' ', (size_t)largura_end + 2);
        texto_repetir(out, '-', BYTES_POR_LINHA + 2);
        texto_printf(out, "\n");
    }

    texto_printf(out, "\nBlocos ativos: ");
    int algum = 0;
    for (size_t i = 0; i < s->nseg; i++) {
        if (s->seg[i].livre) continue;
        const segmento_t *b = &s->seg[i];
        texto_printf(out, "%s[id=%" PRIu64 "] @%" PRIu64 " +%" PRIu64 "B (usado=%" PRIu64 "B)",
                     algum ? " | " : "", b->id, b->inicio, b->tamanho, b->tamanho);
        algum = 1;
    }
    if (!algum) texto_printf(out, "(nenhum)");
    texto_printf(out, "\n");
    sim_texto_stats(s, out);
}

void sim_texto_paginas(const simulador_t *s, texto_t *out)
{
    texto_printf(out, "Tipo de página pedido: %s\n", modo_paginas_nome(s->modo));
    if (!s->inicializada) {
        texto_printf(out, "Memória ainda não criada (use init <tamanho>)");
        return;
    }
    long kib = regiao_kib_em_huge_pages(&s->reg_mem);
    texto_printf(out,
                 "Memória simulada: %s\n"
                 "Mapeado: %zu bytes em %p\n"
                 "Em Huge Pages agora: %ld KiB de %zu KiB",
                 mecanismo_nome(s->reg_mem.mecanismo), s->reg_mem.tamanho_mapa, s->reg_mem.base,
                 kib, s->reg_mem.tamanho_mapa / 1024);
}

/* ====================================================================== */
/* Interpretador de comandos                                              */
/* ====================================================================== */

/* Lê um inteiro decimal não negativo (como lerInteiro do JS). */
static int ler_inteiro(const char *t, uint64_t *v)
{
    if (!t || !*t) return 0;
    uint64_t n = 0;
    for (const char *p = t; *p; p++) {
        if (*p < '0' || *p > '9') return 0;
        if (n > (UINT64_MAX - 9) / 10) return 0;
        n = n * 10 + (uint64_t)(*p - '0');
    }
    if (n > MAIOR_INTEIRO_SEGURO) return 0;
    *v = n;
    return 1;
}

static void minusculas(char *p)
{
    for (; *p; p++) *p = (char)tolower((unsigned char)*p);
}

int sim_executar(simulador_t *s, const char *linha, texto_t *out)
{
    enum { MAX_PARTES = 8 };
    char *copia = strdup(linha);
    if (!copia) { perror("strdup"); exit(1); }

    /* Divide em palavras separadas por espaços. */
    char *partes[MAX_PARTES];
    int n = 0, total = 0;
    char *estado = NULL;
    for (char *tok = strtok_r(copia, " \t\r\n\v\f", &estado); tok;
         tok = strtok_r(NULL, " \t\r\n\v\f", &estado)) {
        if (n < MAX_PARTES) partes[n++] = tok;
        total++;
    }
    if (total == 0 || partes[0][0] == '#') { free(copia); return SIM_NADA; }

    char nome[32];
    snprintf(nome, sizeof nome, "%s", partes[0]);
    minusculas(nome);
    int nargs = total - 1;
    char **args = partes + 1;
    uint64_t v;
    int r;

#define USO_ERRADO(uso) do { r = erro(out, "Erro: uso correto: %s", uso); goto fim; } while (0)

    if (strcmp(nome, "init") == 0) {
        if (nargs != 1 || !ler_inteiro(args[0], &v)) USO_ERRADO("init <tamanho>");
        r = sim_init(s, v, out);
    } else if (strcmp(nome, "alloc") == 0) {
        if (nargs != 2 || !ler_inteiro(args[0], &v)) USO_ERRADO("alloc <tamanho> <first|best|worst|next>");
        minusculas(args[1]);
        r = sim_alloc(s, v, args[1], out, NULL);
    } else if (strcmp(nome, "freeid") == 0) {
        if (nargs != 1 || !ler_inteiro(args[0], &v)) USO_ERRADO("freeid <id>");
        r = sim_free_id(s, v, out);
    } else if (strcmp(nome, "freeaddr") == 0) {
        if (nargs != 1 || !ler_inteiro(args[0], &v)) USO_ERRADO("freeaddr <endereço>");
        r = sim_free_addr(s, v, out);
    } else if (strcmp(nome, "defrag") == 0) {
        if (nargs != 1) USO_ERRADO("defrag <init|end|opt>");
        minusculas(args[0]);
        r = sim_defrag(s, args[0], out);
    } else if (strcmp(nome, "show") == 0 || strcmp(nome, "stats") == 0) {
        if (nargs != 0) USO_ERRADO(nome);
        r = exigir_init(s, out);
        if (r == SIM_OK) {
            if (nome[1] == 'h') sim_texto_show(s, out);
            else sim_texto_stats(s, out);
        }
    } else if (strcmp(nome, "paginas") == 0) {
        sim_texto_paginas(s, out);
        r = SIM_OK;
    } else {
        r = erro(out, "Erro: comando desconhecido '%s' (digite help para ver os comandos)", partes[0]);
    }
#undef USO_ERRADO
fim:
    free(copia);
    return r;
}
