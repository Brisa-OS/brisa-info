/*
 * noticias-teste — teste automático do Brisa Notícias (21/12/2026; DIRETRIZ BÁSICA de 20/12).
 * No tablet, por SSH, sem ninguém tocar:   DISPLAY=:0 noticias-teste      (no PC: Xvfb + matchbox, TOQUE=xtest)
 * Usa o servidor de /mnt/sd/info.conf (INFO_CONF troca); cache numa pasta do teste. Tamanho do texto e fonte escolhida
 * (noticias_tam, noticias_fonte no estacao.conf) são guardados no começo e devolvidos no fim.
 * Relatório: /tmp/noticias-teste.txt e capturas em /tmp/noticias-teste/. Variáveis: NOTICIAS_BIN, RETRATO=0.
 */
#pragma GCC diagnostic ignored "-Wunused-function"
#include "teste-toque.h"
#include "estacao.h"

static char BIN[300], CACHE_D[300];
static pid_t app;
static int toca(int id) { int x, y; tt_est_le(); if (!tt_zona(id, &x, &y)) return 0; tt_toque(x, y); return 1; }
static pid_t abre(const char *idioma, const char *conf) {
    static char e1[400], e2[400], e3[64], e4[400];
    snprintf(e1, sizeof e1, "INFO_CACHE=%s", CACHE_D); snprintf(e2, sizeof e2, "NOTICIAS_ESTADO=%s", tt_estado);
    snprintf(e3, sizeof e3, "ESTACAO_IDIOMA=%s", idioma ? idioma : "pt");
    snprintf(e4, sizeof e4, "INFO_CONF=%s", conf ? conf : (getenv("INFO_CONF") ? getenv("INFO_CONF") : "/mnt/sd/info.conf"));
    char *env[] = {e1, e2, e3, e4, NULL}; char *argv[] = {BIN, NULL};
    unlink(tt_estado);
    pid_t p = tt_lanca(argv, env); tt_app = p; tt_classe = "noticias";
    double fim = tt_agora() + 8; do { tt_ms(100); tt_est_le_bruto(); } while (!tt_est("tela")[0] && tt_agora() < fim);
    tt_ms(700);
    return p;
}
/* NO6 (23/12): o item abriu? se abriu, volta à lista */
static int abriu_noticia(void) {
    tt_ms(300); tt_est_le();
    if (strcmp(tt_est("tela"), "ler")) return 0;
    toca(5); tt_espera("tela", "lista", 3000); return 1;
}
/* zona de um item que não esteja na faixa de baixo (lá o limiar é 24 px); 0 se não achou */
static int item_alto(int *x, int *y) {
    tt_est_le();
    for (int id = 100; id < 110; id++) if (tt_zona(id, x, y) && *y > 60 && *y < tt_H - 130) return id;
    return 0;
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
static int espera_lista(int ms) {
    double fim = tt_agora() + ms / 1000.0;
    do { tt_ms(200); tt_est_le_bruto(); } while ((tt_est_int("pedindo") || tt_est_int("itens") < 1) && tt_agora() < fim);
    tt_est_le(); return tt_est_int("itens") > 0 && !tt_est_int("pedindo");
}
static void roda(void) {
    char det[400], fon_id[32] = "", fon_nome[80] = ""; int ok;
    app = abre(NULL, NULL);
    ok = espera_lista(30000);
    tt_passo("N1", "abre com as manchetes de todas as fontes", ok && tt_est_int("itens") >= 20 && !strcmp(tt_est("fonte"), "todas") && !tt_est_int("offline"),
             "itens=%s offline=%s aviso=«%s»", tt_est("itens"), tt_est("offline"), tt_est("aviso"));
    tt_png("lista");
    int fontes_dif = 0; { char vis[20][20]; int nv = 0;
        for (const char *l = tt_est_buf; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) { int z; char f[20];
            if (sscanf(l, "item %d %19s", &z, f) == 2) { int j; for (j = 0; j < nv && strcmp(vis[j], f); j++) ; if (j == nv && nv < 20) snprintf(vis[nv++], 20, "%s", f); } }
        fontes_dif = nv; }
    tt_passo("N2", "mistura várias fontes", fontes_dif >= 3, "%d fontes na lista", fontes_dif);
    tt_calibra(tt_W / 2, 30);
    int r = alvos_pequenos(det, sizeof det);
    tt_passo("N3", "alvos de toque ≥ 44 px e dentro da tela", r == 0, "%s", det);
    /* abrir uma notícia */
    toca(100); tt_espera("tela", "ler", 3000);
    tt_passo("N4", "tocar numa manchete abre o texto grande", !strcmp(tt_est("tela"), "ler") && tt_est_int("lendo") == 0, "tela=%s alt=%s", tt_est("tela"), tt_est("alt_ler"));
    tt_png("ler");
    double e0 = atof(tt_est("escala")); int a0 = tt_est_int("alt_ler");
    toca(3); tt_ms(300); toca(3); tt_ms(400); tt_est_le();
    double e1 = atof(tt_est("escala")); int a1 = tt_est_int("alt_ler");
    tt_passo("N5", "A+ aumenta o texto (e fica guardado)", e1 > e0 && a1 > a0 && conf_le_int("noticias_tam", 100) == (int)lround(e1 * 100), "escala %.2f → %.2f, altura %d → %d", e0, e1, a0, a1);
    tt_png("ler-grande");
    if (tt_est_int("alt_ler") > tt_est_int("H")) {
        int x, y; tt_zona(90, &x, &y); tt_arrasta(x, y + 60, x, y - 120, 400); tt_est_le();
        tt_passo("N6", "arrastar rola o texto", tt_est_int("rol_ler") > 50, "rol_ler=%s", tt_est("rol_ler"));
    } else tt_pula("N6", "arrastar rola o texto", "o texto coube na tela");
    toca(4); tt_ms(300); toca(4); tt_ms(300);
    toca(5); tt_espera("tela", "lista", 3000);
    tt_passo("N7", "‹ Voltar volta à lista", !strcmp(tt_est("tela"), "lista"), "tela=%s escala=%s", tt_est("tela"), tt_est("escala"));
    /* NO6 (23/12): arrastar/segurar nunca abre; toque curto e parado abre */
    { int x, y, id = item_alto(&x, &y);
      if (id) {
          int n = tt_gestos_fantasma(x, y, abriu_noticia, det, sizeof det);
          tt_passo("NO6a", "rolagem nunca abre notícia (lado, diagonal 14 px, segurar 600 ms, soluço do touch)", n == 0, "item %d em (%d,%d): %s", id, x, y, det);
          id = item_alto(&x, &y); if (id) tt_toque(x, y);
          int a = id && abriu_noticia();
          tt_passo("NO6b", "toque curto e parado abre a notícia", a, "item %d em (%d,%d)", id, x, y);
      } else { tt_pula("NO6a", "rolagem nunca abre notícia", "nenhum item fora da faixa de baixo"); tt_pula("NO6b", "toque curto abre", "sem item"); }
    }
    /* rolar a lista */
    { int x, y; tt_zona(90, &x, &y); tt_arrasta(x, y + 100, x, y - 100, 400); tt_est_le(); }
    tt_passo("N8", "arrastar rola a lista", tt_est_int("rol") > 50, "rol=%s", tt_est("rol"));
    /* escolher uma fonte */
    toca(1); tt_espera("tela", "fontes", 3000); double fim = tt_agora() + 15; do { tt_ms(200); tt_est_le_bruto(); } while (tt_est_int("fontes") < 1 && tt_agora() < fim);
    tt_est_le();
    tt_passo("N9", "Fonte abre a lista de fontes", !strcmp(tt_est("tela"), "fontes") && tt_est_int("fontes") >= 5, "fontes=%s", tt_est("fontes"));
    tt_png("fontes");
    r = alvos_pequenos(det, sizeof det);
    tt_passo("N10", "alvos ≥ 44 px na lista de fontes", r == 0, "%s", det);
    { const char *l = strstr(tt_est_buf, "\nfon 402 "); if (l) sscanf(l + 9, "%31s %*d %79[^\n]", fon_id, fon_nome); }
    toca(402); tt_espera("tela", "lista", 3000); ok = espera_lista(30000);
    int so_ela = 1; for (const char *l = tt_est_buf; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) { int z; char f[32]; if (sscanf(l, "item %d %31s", &z, f) == 2 && strcmp(f, fon_id)) so_ela = 0; }
    tt_passo("N11", "escolher uma fonte mostra só ela", ok && !strcmp(tt_est("fonte"), fon_id) && so_ela, "fonte=%s (%s) itens=%s", tt_est("fonte"), fon_nome, tt_est("itens"));
    tt_png("uma-fonte");
    toca(1); tt_espera("tela", "fontes", 3000); toca(400); tt_espera("tela", "lista", 3000); ok = espera_lista(30000);
    tt_passo("N12", "voltar para Todas", ok && !strcmp(tt_est("fonte"), "todas"), "fonte=%s", tt_est("fonte"));
    /* 0.2: escolher as fontes no app (✓ = entra em "Todas"; o servidor filtra com &s=) */
    {
        char id1[32] = "", id2[32] = ""; const char *l;
        toca(1); tt_espera("tela", "fontes", 3000); tt_est_le(); int nf = tt_est_int("fontes");
        if ((l = strstr(tt_est_buf, "\nfon 401 "))) sscanf(l + 9, "%31s", id1);
        if ((l = strstr(tt_est_buf, "\nfon 402 "))) sscanf(l + 9, "%31s", id2);
        toca(601); toca(602); tt_est_le(); int nm = tt_est_int("n_marcadas"); const char *cf = conf_le("noticias_marcadas", "");
        int conf_ok = !strstr(cf, id1) && !strstr(cf, id2) && cf[0];
        tt_png("fontes-marcadas");
        toca(5); tt_espera("tela", "lista", 3000); tt_ms(500); ok = espera_lista(30000);
        int sem = 1, n_it = 0; for (l = tt_est_buf; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) { int z; char f[32]; if (sscanf(l, "item %d %31s", &z, f) == 2) { n_it++; if (!strcmp(f, id1) || !strcmp(f, id2)) sem = 0; } }
        tt_passo("N12b", "desmarcar 2 fontes: \"Todas\" vem sem elas (guardado)", ok && nm == nf - 2 && conf_ok && sem && n_it >= 10,
                 "marcadas %d de %d, conf=«%s», itens %d, sem as 2=%d", nm, nf, cf, n_it, sem);
        toca(1); tt_espera("tela", "fontes", 3000); toca(601); toca(602); tt_est_le(); int nm2 = tt_est_int("n_marcadas");
        int ax, ay; tt_zona(90, &ax, &ay); tt_arrasta(ax, ay + 80, ax, ay - 120, 500); tt_est_le(); int rf = tt_est_int("rol_fon");
        toca(5); tt_espera("tela", "lista", 3000); ok = espera_lista(30000);
        tt_passo("N12c", "remarcar volta a todas; a lista de fontes rola com o dedo", nm2 == nf && !strcmp(conf_le("noticias_marcadas", ""), "todas") && rf > 20 && ok,
                 "marcadas %d de %d, conf=«%s», rol_fon=%d", nm2, nf, conf_le("noticias_marcadas", ""), rf);
    }
    /* repouso */
    tt_ms(1500);
    long c1 = tt_cpu_ticks(app), f1 = tt_forks(); tt_ms(10000); long c2 = tt_cpu_ticks(app), f2 = tt_forks(); long rss = tt_rss_kb(app);
    tt_passo("N13", "repouso: CPU ~0 em 10 s, RAM baixa", c1 >= 0 && c2 - c1 <= 2 && rss > 0 && rss < 16000, "CPU %ld tiques, forks +%ld, RSS %ld KB", c2 - c1, f2 - f1, rss);
    Window ws[8]; int nw0 = tt_janelas_classe("noticias", ws, 8);
    char *argv[] = {BIN, NULL}; pid_t p2 = tt_lanca(argv, NULL); int saiu = 0;
    for (int i = 0; i < 80 && !saiu; i++) { if (waitpid(p2, NULL, WNOHANG) == p2) saiu = 1; else tt_ms(50); }
    if (!saiu) tt_encerra(p2);
    tt_ms(300); int nw1 = tt_janelas_classe("noticias", ws, 8);
    tt_passo("N14", "abrir de novo não cria 2ª janela", saiu && nw0 == 1 && nw1 == 1, "saiu=%d janelas %d → %d", saiu, nw0, nw1);
    int ms = tt_encerra(app); app = 0;
    tt_passo("N15", "SIGTERM: sai rápido", ms >= 0 && ms < 1000, "%d ms", ms);
    /* sem servidor: lista guardada */
    char conf[300]; snprintf(conf, sizeof conf, "%s/info-falso.conf", tt_dir);
    FILE *f = fopen(conf, "w"); if (f) { fprintf(f, "servidor=http://127.0.0.1:9\ntoken=teste-teste-teste-teste\n"); fclose(f); }
    app = abre(NULL, conf); fim = tt_agora() + 10; do { tt_ms(200); tt_est_le_bruto(); } while (tt_est_int("pedindo") && tt_agora() < fim);
    tt_est_le();
    tt_passo("N16", "sem servidor: mostra a última lista e avisa", tt_est_int("itens") >= 20 && tt_est_int("offline") && tt_est("aviso")[0], "itens=%s aviso=«%s»", tt_est("itens"), tt_est("aviso"));
    tt_png("sem-rede");
    tt_encerra(app); app = 0;
    app = abre("en", NULL); tt_ms(300);
    Window wn[4]; char *nome = NULL; if (tt_janelas_classe("noticias", wn, 4)) XFetchName(tt_d, wn[0], &nome);
    tt_passo("N17", "idioma en: título \"News\"", nome && !strcmp(nome, "News"), "título=«%s»", nome ? nome : "");
    if (nome) XFree(nome);
    tt_encerra(app); app = 0;
}
static void retrato(void) {
    if (getenv("RETRATO") && !strcmp(getenv("RETRATO"), "0")) { tt_pula("RT", "retrato", "RETRATO=0"); return; }
    if (tt_W < tt_H) { tt_pula("RT", "retrato (giro)", "a tela já está em retrato"); return; }
    if (access("/usr/bin/gira-tela", X_OK)) { tt_pula("RT", "retrato", "sem gira-tela"); return; }
    char antes[32] = "normal"; { tt_roda_limpo("gira-tela atual > /tmp/gira-tela-atual 2>/dev/null"); FILE *p = fopen("/tmp/gira-tela-atual", "r"); if (p) { if (fgets(antes, sizeof antes, p)) antes[strcspn(antes, "\n")] = 0; fclose(p); } }
    tt_roda_limpo("gira-tela direita >/dev/null 2>&1"); tt_ms(4000);
    { XWindowAttributes a; XGetWindowAttributes(tt_d, tt_raiz, &a); tt_W = a.width; tt_H = a.height; }
    tt_fim_toque(); if (!getenv("TOQUE")) tt_cria_uinput();
    app = abre(NULL, NULL); espera_lista(20000); char det[400]; int r = alvos_pequenos(det, sizeof det);
    tt_passo("RT", "retrato: abre com a lista e os alvos cabem", tt_W < tt_H && r == 0 && tt_est_int("itens") > 0, "tela %dx%d%s", tt_W, tt_H, det);
    tt_png("retrato");
    tt_encerra(app); app = 0;
    char c[80]; snprintf(c, sizeof c, "gira-tela %s >/dev/null 2>&1", antes); tt_roda_limpo(c); tt_ms(3000);
}
static char tam_antes[16], fonte_antes[32];
static void devolve(void) { conf_grava("noticias_tam", tam_antes); conf_grava("noticias_fonte", fonte_antes); }
static void ao_sair(int s) { (void)s; if (app > 0) tt_encerra(app); devolve(); tt_fim_toque(); _exit(2); }
int main(void) {
    if (!tt_inicia("noticias")) return 1;
    snprintf(CACHE_D, sizeof CACHE_D, "%s/cache", tt_dir);
    snprintf(BIN, sizeof BIN, "%s", getenv("NOTICIAS_BIN") ? getenv("NOTICIAS_BIN") : "noticias");
    snprintf(tam_antes, sizeof tam_antes, "%s", conf_le("noticias_tam", "100"));
    snprintf(fonte_antes, sizeof fonte_antes, "%s", conf_le("noticias_fonte", "todas"));
    signal(SIGINT, ao_sair); signal(SIGTERM, ao_sair); signal(SIGHUP, ao_sair);
    Window ja[4];
    if (tt_janelas_classe("noticias", ja, 4)) { tt_anota("ERRO: o Notícias já está aberto; feche antes do teste.\n"); return 1; }
    conf_grava("noticias_tam", "100"); conf_grava("noticias_fonte", "todas");
    roda();
    retrato();
    devolve();
    return tt_resumo();
}
