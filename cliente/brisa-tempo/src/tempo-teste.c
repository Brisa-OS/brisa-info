/*
 * tempo-teste — teste automático do Brisa Tempo (21/12/2026; DIRETRIZ BÁSICA de 20/12).
 * No tablet, por SSH, sem ninguém tocar:   DISPLAY=:0 tempo-teste      (no PC: Xvfb + matchbox, TOQUE=xtest)
 * Usa o servidor de verdade (/mnt/sd/info.conf; INFO_CONF troca). Cache numa pasta do teste (nada em /root/.estacao).
 * A cidade escolhida (tempo_cidade no estacao.conf) é guardada no começo e devolvida no fim.
 * Relatório: /tmp/tempo-teste.txt e capturas em /tmp/tempo-teste/. Variáveis: TEMPO_BIN (padrão "tempo"), RETRATO=0.
 */
#include "teste-toque.h"
#include "estacao.h"

static char BIN[300], CACHE_D[300];
static pid_t app;
static int toca(int id) { int x, y; tt_est_le(); if (!tt_zona(id, &x, &y)) return 0; tt_toque(x, y); return 1; }
static pid_t abre(const char *idioma, const char *conf) {
    static char e1[400], e2[400], e3[64], e4[400];
    snprintf(e1, sizeof e1, "INFO_CACHE=%s", CACHE_D); snprintf(e2, sizeof e2, "TEMPO_ESTADO=%s", tt_estado);
    snprintf(e3, sizeof e3, "ESTACAO_IDIOMA=%s", idioma ? idioma : "pt");
    snprintf(e4, sizeof e4, "INFO_CONF=%s", conf ? conf : (getenv("INFO_CONF") ? getenv("INFO_CONF") : "/mnt/sd/info.conf"));
    char *env[] = {e1, e2, e3, e4, NULL}; char *argv[] = {BIN, NULL};
    unlink(tt_estado);
    pid_t p = tt_lanca(argv, env); tt_app = p; tt_classe = "tempo";
    tt_espera("tela", "principal", 8000); tt_ms(700);
    return p;
}
static int alvos_pequenos(char *det, size_t n) {
    int ruins = 0; det[0] = 0;
    for (const char *l = tt_est_buf; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) {
        int id; double cx, cy, w, h;
        if (sscanf(l, "z %d %lf %lf %lf %lf", &id, &cx, &cy, &w, &h) != 5) continue;
        int fora = cx - w / 2 < -2 || cy - h / 2 < -2 || cx + w / 2 > tt_W + 2 || cy + h / 2 > tt_H + 2;
        if ((w < 44 || h < 44 || fora) && id != 90) { ruins++; size_t k = strlen(det); snprintf(det + k, n - k, " z%d(%.0fx%.0f%s)", id, w, h, fora ? " fora" : ""); }
    }
    return ruins;
}
static int espera_dados(int ms) {
    double fim = tt_agora() + ms / 1000.0;
    do { tt_est_le_bruto(); if (!strcmp(tt_est("pedindo"), "0") && !strcmp(tt_est("dados"), "1")) { tt_est_le(); return 1; } tt_ms(150); } while (tt_agora() < fim);
    tt_est_le(); return 0;
}

static int n_resultados(void) { return tt_est_int("resultados"); }
/* toque longo no campo de busca (22/12): seleciona a palavra, Selecionar tudo, Apagar e Colar (texto servido pelo teste) */
static int mt_campo(int zid, int *x, int *y) {   /* ponto 40 px depois do início do campo (em cima da 1ª palavra) */
    int cx, cy; if (!tt_zona(zid, &cx, &cy)) return 0;
    char k[16]; snprintf(k, sizeof k, "z %d ", zid); const char *l = strstr(tt_est_buf, k); double w = 0;
    if (l) { int i; double a, b, h; sscanf(l, "z %d %lf %lf %lf %lf", &i, &a, &b, &w, &h); }
    *x = cx - (int)(w / 2) + 40; *y = cy; return 1;
}
static void mt_teste(const char *px, int zid, int (*resultados)(void)) {
    char id1[16], id2[16]; snprintf(id1, sizeof id1, "%sMT1", px); snprintf(id2, sizeof id2, "%sMT2", px);
    int x, y; tt_est_le();
    if (!mt_campo(zid, &x, &y)) { tt_passo(id1, "toque longo no campo de busca", 0, "campo z%d não achado", zid); return; }
    char antes[120]; snprintf(antes, sizeof antes, "%s", tt_est("busca"));
    tt_longo(x, y, 0, 0); tt_est_le();
    int ab = tt_est_int("mt_aberto"), sel = tt_est_int("mt_sel"), tem_copiar = strstr(tt_est_buf, "z 9001 ") != NULL;
    tt_png("toque-longo-busca");
    tt_passo(id1, "toque longo no campo de busca: seleciona a palavra e abre Copiar/Colar", ab && sel && tem_copiar, "aberto=%d sel=%d copiar=%d busca=«%s»", ab, sel, tem_copiar, antes);
    toca(9003); tt_ms(300); toca(9005); tt_ms(300); tt_est_le();
    int vazio = !tt_est("busca")[0];
    pid_t sv = tt_serve_clip_bg("Curitiba", 5000);   /* acaba sozinho: SIGTERM no filho rodaria o ao_sair herdado (mata o app) */
    tt_est_le(); mt_campo(zid, &x, &y); tt_longo(x, y, 0, 0); tt_est_le(); int ab2 = tt_est_int("mt_aberto");
    toca(9002); tt_ms(500);
    double fim = tt_agora() + 20; do { tt_ms(300); tt_est_le_bruto(); } while ((strcmp(tt_est("busca"), "Curitiba") || resultados() < 1) && tt_agora() < fim);
    tt_est_le(); waitpid(sv, NULL, 0);
    tt_passo(id2, "Selecionar tudo + Apagar + Colar pela barra (a busca refaz sozinha)", vazio && ab2 && !strcmp(tt_est("busca"), "Curitiba") && resultados() >= 1,
             "apagou=%d barra=%d busca=«%s» resultados=%d", vazio, ab2, tt_est("busca"), resultados());
}
/* T7b: escolher a cidade volta à tela principal (e grava): reabre a busca e digita de novo, como antes dos gestos */
static void rebusca(void) {
    toca(1); tt_espera("tela", "cidade", 3000); tt_digita("Florianopolis");
    double fim = tt_agora() + 15; do { tt_ms(300); tt_est_le_bruto(); } while (tt_est_int("resultados") < 1 && tt_agora() < fim);
    tt_est_le();
}
static void roda(void) {
    char det[400]; int x, y;
    app = abre(NULL, NULL);
    int ok = espera_dados(20000);
    tt_passo("T1", "abre e mostra a previsão do servidor (agora + 6 dias)", ok && tt_est_int("dias") >= 6 && tt_est_int("offline") == 0,
             "dados=%s dias=%s horas=%s cidade=«%s» aviso=«%s»", tt_est("dados"), tt_est("dias"), tt_est("horas"), tt_est("cidade"), tt_est("aviso"));
    tt_png("principal");
    tt_calibra(tt_W / 2, tt_H - 20);
    int r = alvos_pequenos(det, sizeof det);
    tt_passo("T2", "alvos de toque ≥ 44 px e dentro da tela", r == 0, "%s", det);
    char *ag = tt_le_arq("/tmp/tempo-agora");
    tt_passo("T3", "publica /tmp/tempo-agora (para a tela inicial)", ag && strchr(ag, '\t') != NULL, "«%.60s»", ag ? ag : "");
    free(ag);
    long t0 = atol(tt_est("atualizado"));
    tt_ms(1200); toca(2); tt_ms(300); ok = espera_dados(20000);
    tt_passo("T4", "↻ atualiza a previsão", ok && atol(tt_est("atualizado")) >= t0 && tt_est_int("offline") == 0, "atualizado %ld → %s", t0, tt_est("atualizado"));
    /* cidade */
    toca(1); tt_espera("tela", "cidade", 3000);
    tt_passo("T5", "tocar na cidade abre a busca com o teclado", !strcmp(tt_est("tela"), "cidade") && tt_est_int("teclado") == 1, "tela=%s teclado=%s", tt_est("tela"), tt_est("teclado"));
    tt_digita("Florianopolis");
    double fim = tt_agora() + 15; do { tt_ms(300); tt_est_le_bruto(); } while (tt_est_int("resultados") < 1 && tt_agora() < fim);
    tt_est_le();
    tt_passo("T6", "digitar busca sozinho e lista cidades", tt_est_int("resultados") >= 1, "resultados=%s aviso=«%s»", tt_est("resultados"), tt_est("aviso"));
    tt_png("busca-cidade");
    r = alvos_pequenos(det, sizeof det);
    tt_passo("T7", "alvos ≥ 44 px na busca (com o teclado aberto)", r == 0, "%s", det);
    tt_passo_fantasma("T7b", "uma cidade da busca", 100, 200, "tela", "cidade", rebusca, 1);   /* 23/12 (NO6): est_toque_eh_clique */
    if (tt_zona(100, &x, &y)) tt_toque(x, y);
    tt_espera("tela", "principal", 3000); ok = espera_dados(20000);
    tt_passo("T8", "escolher a cidade mostra a previsão dela", ok && strstr(tt_est("cidade"), "Florian") != NULL && tt_est_int("teclado") == 0,
             "cidade=«%s» teclado=%s", tt_est("cidade"), tt_est("teclado"));
    tt_png("outra-cidade");
    const char *cc = conf_le("tempo_cidade", "");
    tt_passo("T9", "a cidade fica gravada (tempo_cidade)", strstr(cc, "Florian") != NULL, "tempo_cidade=«%s»", cc);
    toca(1); tt_espera("tela", "cidade", 3000); toca(12); tt_espera("tela", "principal", 3000); ok = espera_dados(20000);
    cc = conf_le("tempo_cidade", "");
    tt_passo("T10", "Automática volta à cidade do servidor", ok && !cc[0] && strstr(tt_est("cidade"), "Florian") == NULL, "cidade=«%s»", tt_est("cidade"));
    /* toque longo na busca (22/12) */
    toca(1); tt_espera("tela", "cidade", 3000); tt_digita("Florianopolis");
    fim = tt_agora() + 15; do { tt_ms(300); tt_est_le_bruto(); } while (tt_est_int("resultados") < 1 && tt_agora() < fim);
    mt_teste("T", 11, n_resultados);
    toca(10); tt_espera("tela", "principal", 3000); espera_dados(20000);
    /* repouso */
    tt_ms(1500);
    long c1 = tt_cpu_ticks(app), f1 = tt_forks(); tt_ms(10000); long c2 = tt_cpu_ticks(app), f2 = tt_forks(); long rss = tt_rss_kb(app);
    tt_passo("T11", "repouso: CPU ~0 em 10 s, RAM baixa", c1 >= 0 && c2 - c1 <= 2 && rss > 0 && rss < 16000, "CPU %ld tiques, forks do sistema +%ld, RSS %ld KB", c2 - c1, f2 - f1, rss);
    /* instância única */
    Window ws[8]; int nw0 = tt_janelas_classe("tempo", ws, 8);
    char *argv[] = {BIN, NULL}; pid_t p2 = tt_lanca(argv, NULL); int saiu = 0;
    for (int i = 0; i < 80 && !saiu; i++) { if (waitpid(p2, NULL, WNOHANG) == p2) saiu = 1; else tt_ms(50); }
    if (!saiu) tt_encerra(p2);
    tt_ms(300); int nw1 = tt_janelas_classe("tempo", ws, 8);
    tt_passo("T12", "abrir de novo não cria 2ª janela", saiu && nw0 == 1 && nw1 == 1, "saiu=%d janelas %d → %d", saiu, nw0, nw1);
    int ms = tt_encerra(app); app = 0;
    tt_passo("T13", "SIGTERM: sai rápido", ms >= 0 && ms < 1000, "%d ms", ms);
    /* sem rede: servidor inexistente → mostra o cache */
    char conf[300]; snprintf(conf, sizeof conf, "%s/info-falso.conf", tt_dir);
    FILE *f = fopen(conf, "w"); if (f) { fprintf(f, "servidor=http://127.0.0.1:9\ntoken=teste-teste-teste-teste\n"); fclose(f); }
    app = abre(NULL, conf); tt_ms(1500); fim = tt_agora() + 10; do { tt_ms(200); tt_est_le_bruto(); } while (tt_est_int("pedindo") && tt_agora() < fim);
    tt_est_le();
    tt_passo("T14", "sem servidor: mostra a última previsão e avisa", tt_est_int("dados") == 1 && tt_est_int("offline") == 1 && tt_est("aviso")[0], "dados=%s offline=%s aviso=«%s»", tt_est("dados"), tt_est("offline"), tt_est("aviso"));
    tt_png("sem-rede");
    tt_encerra(app); app = 0;
    app = abre("en", NULL); tt_ms(300);
    Window wn[4]; char *nome = NULL; if (tt_janelas_classe("tempo", wn, 4)) XFetchName(tt_d, wn[0], &nome);
    tt_passo("T15", "idioma en: título \"Weather\"", nome && !strcmp(nome, "Weather"), "título=«%s»", nome ? nome : "");
    espera_dados(15000); tt_png("ingles"); if (nome) XFree(nome);
    tt_encerra(app); app = 0;
}
static void retrato(void) {
    if (getenv("RETRATO") && !strcmp(getenv("RETRATO"), "0")) { tt_pula("R1", "retrato", "RETRATO=0"); return; }
    if (tt_W < tt_H) { tt_pula("R1", "retrato (giro)", "a tela já está em retrato"); return; }
    if (access("/usr/bin/gira-tela", X_OK)) { tt_pula("R1", "retrato", "sem gira-tela"); return; }
    char antes[32] = "normal"; { tt_roda_limpo("gira-tela atual > /tmp/gira-tela-atual 2>/dev/null"); FILE *p = fopen("/tmp/gira-tela-atual", "r"); if (p) { if (fgets(antes, sizeof antes, p)) antes[strcspn(antes, "\n")] = 0; fclose(p); } }
    tt_roda_limpo("gira-tela direita >/dev/null 2>&1"); tt_ms(4000);
    { XWindowAttributes a; XGetWindowAttributes(tt_d, tt_raiz, &a); tt_W = a.width; tt_H = a.height; }
    tt_fim_toque(); if (!getenv("TOQUE")) tt_cria_uinput();
    app = abre(NULL, NULL); espera_dados(15000); char det[400]; int r = alvos_pequenos(det, sizeof det);
    tt_passo("R1", "retrato: abre com a previsão e os alvos cabem", tt_W < tt_H && r == 0 && tt_est_int("dados") == 1, "tela %dx%d%s", tt_W, tt_H, det);
    tt_png("retrato");
    tt_encerra(app); app = 0;
    char c[80]; snprintf(c, sizeof c, "gira-tela %s >/dev/null 2>&1", antes); tt_roda_limpo(c); tt_ms(3000);
}
static char cid_antes[256];
static void ao_sair(int s) { (void)s; if (app > 0) tt_encerra(app); conf_grava("tempo_cidade", cid_antes); tt_fim_toque(); _exit(2); }
int main(void) {
    if (!tt_inicia("tempo")) return 1;
    snprintf(CACHE_D, sizeof CACHE_D, "%s/cache", tt_dir);
    snprintf(BIN, sizeof BIN, "%s", getenv("TEMPO_BIN") ? getenv("TEMPO_BIN") : "tempo");
    snprintf(cid_antes, sizeof cid_antes, "%s", conf_le("tempo_cidade", ""));
    signal(SIGINT, ao_sair); signal(SIGTERM, ao_sair); signal(SIGHUP, ao_sair);
    Window ja[4];
    if (tt_janelas_classe("tempo", ja, 4)) { tt_anota("ERRO: o Tempo já está aberto; feche antes do teste.\n"); return 1; }
    roda();
    retrato();
    conf_grava("tempo_cidade", cid_antes);
    return tt_resumo();
}
