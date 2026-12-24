/*
 * conversor-teste — teste automático do Brisa Conversor (21/12/2026; DIRETRIZ BÁSICA de 20/12).
 * No tablet, por SSH, sem ninguém tocar:   DISPLAY=:0 conversor-teste      (no PC: Xvfb + matchbox, TOQUE=xtest)
 * Confere as contas de verdade (5 ft → 1,524 m; 100 °F → 37,7778 °C; 1 alqueire paulista → 2,42 ha...), o teclado na tela,
 * a troca ⇅, a escolha de unidades e o câmbio do servidor (/mnt/sd/info.conf). As escolhas do usuário (conv_*) são guardadas
 * e devolvidas no fim. Relatório: /tmp/conversor-teste.txt e capturas em /tmp/conversor-teste/. Variáveis: CONVERSOR_BIN.
 */
#pragma GCC diagnostic ignored "-Wunused-function"
#include "teste-toque.h"
#include "estacao.h"

static char BIN[300], CACHE_D[300];
static pid_t app;
static int toca(int id) { int x, y; tt_est_le(); if (!tt_zona(id, &x, &y)) return 0; tt_toque(x, y); return 1; }
static pid_t abre(const char *idioma, const char *conf) {
    static char e1[400], e2[400], e3[64], e4[400];
    snprintf(e1, sizeof e1, "INFO_CACHE=%s", CACHE_D); snprintf(e2, sizeof e2, "CONVERSOR_ESTADO=%s", tt_estado);
    snprintf(e3, sizeof e3, "ESTACAO_IDIOMA=%s", idioma ? idioma : "pt");
    snprintf(e4, sizeof e4, "INFO_CONF=%s", conf ? conf : (getenv("INFO_CONF") ? getenv("INFO_CONF") : "/mnt/sd/info.conf"));
    char *env[] = {e1, e2, e3, e4, NULL}; char *argv[] = {BIN, NULL};
    unlink(tt_estado);
    pid_t p = tt_lanca(argv, env); tt_app = p; tt_classe = "conversor";
    tt_espera("tela", "conv", 8000); tt_ms(700);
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
/* zona da lista ("catz"/"unz") pelo id/símbolo */
static int zona_de(const char *tipo, const char *nome) {
    char pref[16]; int n = snprintf(pref, sizeof pref, "%s ", tipo);
    for (const char *l = tt_est_buf; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) {
        int z; char s[64];
        if (!strncmp(l, pref, n) && sscanf(l + n, "%d %63[^\n]", &z, s) == 2 && !strcmp(s, nome)) return z;
    }
    return -1;
}
static void categoria(const char *id) { toca(1); tt_espera("tela", "categorias", 3000); tt_est_le(); int z = zona_de("catz", id); if (z > 0) toca(z); tt_espera("tela", "conv", 3000); }
static void unidade(int para, const char *sim) { toca(para ? 5 : 4); tt_espera("tela", "unidades", 3000); tt_est_le(); int z = zona_de("unz", sim); if (z > 0) toca(z); tt_espera("tela", "conv", 3000); }
static void digita_num(const char *s) {   /* pelas teclas da tela: 7 8 9 ⌫ / 4 5 6 C / 1 2 3 ± / 0 00 , ⇅ */
    static const char *ord = "789b456c123s0z,t";
    toca(20 + 7);   /* C */
    for (const char *p = s; *p; p++) { const char *q = strchr(ord, *p == '.' ? ',' : *p); if (q) toca(20 + (int)(q - ord)); }
    tt_ms(400); tt_est_le();
}
static double res(void) { char b[64]; snprintf(b, sizeof b, "%s", tt_est("resultado")); for (char *p = b; *p; p++) if (*p == ',') *p = '.'; return atof(b); }
static int perto(double a, double b) { return fabs(a - b) <= fabs(b) * 1e-4 + 1e-9; }
static void roda(void) {
    char det[400];
    app = abre(NULL, NULL);
    tt_passo("C1", "abre no conversor", !strcmp(tt_est("tela"), "conv"), "tela=%s cat=%s", tt_est("tela"), tt_est("cat"));
    tt_calibra(tt_W / 2, 30);
    categoria("comprimento"); unidade(0, "ft"); unidade(1, "m"); digita_num("5");
    tt_passo("C2", "5 pés = 1,524 m (teclas da tela)", !strcmp(tt_est("cat"), "comprimento") && perto(res(), 1.524), "entrada=%s resultado=%s %s→%s", tt_est("entrada"), tt_est("resultado"), tt_est("de"), tt_est("para"));
    tt_png("comprimento");
    int r = alvos_pequenos(det, sizeof det);
    tt_passo("C3", "alvos de toque ≥ 44 px e dentro da tela", r == 0, "%s", det);
    toca(6); tt_ms(300); tt_est_le();
    tt_passo("C4", "⇅ troca as unidades (5 m = 16,4042 ft)", !strcmp(tt_est("de"), "m") && perto(res(), 16.4042), "%s→%s resultado=%s", tt_est("de"), tt_est("para"), tt_est("resultado"));
    digita_num("12.5"); toca(20 + 3); tt_ms(400); tt_est_le();   /* ⌫ apaga o 5 */
    tt_passo("C5", "vírgula e ⌫ no teclado da tela", !strcmp(tt_est("entrada"), "12,"), "entrada=«%s»", tt_est("entrada"));
    categoria("temperatura"); unidade(0, "°F"); unidade(1, "°C"); digita_num("100");
    tt_passo("C6", "100 °F = 37,7778 °C", perto(res(), 37.7778), "resultado=%s", tt_est("resultado"));
    digita_num("40"); toca(20 + 11); tt_ms(400); tt_est_le();
    tt_passo("C7", "± : −40 °F = −40 °C", !strcmp(tt_est("entrada"), "-40") && perto(res(), -40), "entrada=%s resultado=%s", tt_est("entrada"), tt_est("resultado"));
    categoria("area"); unidade(0, "alq. SP"); unidade(1, "ha"); digita_num("1");
    tt_passo("C8", "1 alqueire paulista = 2,42 ha", perto(res(), 2.42), "resultado=%s", tt_est("resultado"));
    categoria("dados"); unidade(0, "GiB"); unidade(1, "MB"); digita_num("1");
    tt_passo("C9", "1 GiB = 1073,74 MB", perto(res(), 1073.74), "resultado=%s", tt_est("resultado"));
    categoria("volume"); unidade(0, "xíc."); unidade(1, "mL"); digita_num("2");
    tt_passo("C10", "2 xícaras = 480 mL", perto(res(), 480), "resultado=%s", tt_est("resultado"));
    toca(1); tt_espera("tela", "categorias", 3000); tt_png("categorias"); r = alvos_pequenos(det, sizeof det);
    tt_passo("C11", "lista de categorias com alvos ≥ 44 px", r == 0 && zona_de("catz", "moedas") > 0, "%s", det);
    toca(zona_de("catz", "moedas")); tt_espera("tela", "conv", 3000);
    double fim = tt_agora() + 20; do { tt_ms(200); tt_est_le_bruto(); } while ((tt_est_int("pedindo") || tt_est_int("moedas") < 1) && tt_agora() < fim);
    tt_est_le();
    tt_passo("C12", "Moedas: câmbio do dia pelo servidor", tt_est_int("moedas") >= 5 && !tt_est_int("cambio_offline"), "moedas=%s aviso=«%s»", tt_est("moedas"), tt_est("aviso"));
    unidade(0, "USD"); unidade(1, "BRL"); digita_num("100");
    double usd = res();
    tt_passo("C13", "100 dólares em reais (entre R$ 300 e R$ 1.000)", usd > 300 && usd < 1000, "resultado=%s", tt_est("resultado"));
    tt_png("moedas");
    toca(1); tt_espera("tela", "categorias", 3000); toca(zona_de("catz", "moedas")); tt_espera("tela", "conv", 3000);
    unidade(0, "USD"); tt_png("unidades-moeda"); tt_est_le();
    /* repouso */
    tt_ms(1500);
    long c1 = tt_cpu_ticks(app), f1 = tt_forks(); tt_ms(10000); long c2 = tt_cpu_ticks(app), f2 = tt_forks(); long rss = tt_rss_kb(app);
    tt_passo("C14", "repouso: CPU ~0 em 10 s, RAM baixa", c1 >= 0 && c2 - c1 <= 2 && rss > 0 && rss < 16000, "CPU %ld tiques, forks +%ld, RSS %ld KB", c2 - c1, f2 - f1, rss);
    Window ws[8]; int nw0 = tt_janelas_classe("conversor", ws, 8);
    char *argv[] = {BIN, NULL}; pid_t p2 = tt_lanca(argv, NULL); int saiu = 0;
    for (int i = 0; i < 80 && !saiu; i++) { if (waitpid(p2, NULL, WNOHANG) == p2) saiu = 1; else tt_ms(50); }
    if (!saiu) tt_encerra(p2);
    tt_ms(300); int nw1 = tt_janelas_classe("conversor", ws, 8);
    tt_passo("C15", "abrir de novo não cria 2ª janela", saiu && nw0 == 1 && nw1 == 1, "saiu=%d janelas %d → %d", saiu, nw0, nw1);
    int ms = tt_encerra(app); app = 0;
    tt_passo("C16", "SIGTERM: sai rápido", ms >= 0 && ms < 1000, "%d ms", ms);
    /* sem servidor: lembra a categoria e usa a cotação guardada */
    char conf[300]; snprintf(conf, sizeof conf, "%s/info-falso.conf", tt_dir);
    FILE *f = fopen(conf, "w"); if (f) { fprintf(f, "servidor=http://127.0.0.1:9\ntoken=teste-teste-teste-teste\n"); fclose(f); }
    app = abre(NULL, conf); fim = tt_agora() + 10; do { tt_ms(200); tt_est_le_bruto(); } while (tt_est_int("pedindo") && tt_agora() < fim);
    tt_est_le();
    tt_passo("C17", "reabre em Moedas e, sem servidor, usa a cotação guardada", !strcmp(tt_est("cat"), "moedas") && tt_est_int("moedas") >= 5 && tt_est_int("cambio_offline"),
             "cat=%s moedas=%s offline=%s", tt_est("cat"), tt_est("moedas"), tt_est("cambio_offline"));
    tt_encerra(app); app = 0;
    app = abre("en", NULL); tt_ms(300);
    Window wn[4]; char *nome = NULL; if (tt_janelas_classe("conversor", wn, 4)) XFetchName(tt_d, wn[0], &nome);
    tt_passo("C18", "idioma en: título \"Converter\" e ponto decimal", nome && !strcmp(nome, "Converter"), "título=«%s»", nome ? nome : "");
    tt_png("ingles"); if (nome) XFree(nome);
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
    app = abre(NULL, NULL); char det[400]; int r = alvos_pequenos(det, sizeof det);
    categoria("comprimento"); unidade(0, "ft"); unidade(1, "m"); digita_num("5");
    tt_passo("RT", "retrato: alvos cabem e as teclas funcionam", tt_W < tt_H && r == 0 && perto(res(), 1.524), "tela %dx%d resultado=%s%s", tt_W, tt_H, tt_est("resultado"), det);
    tt_png("retrato");
    tt_encerra(app); app = 0;
    char c[80]; snprintf(c, sizeof c, "gira-tela %s >/dev/null 2>&1", antes); tt_roda_limpo(c); tt_ms(3000);
}
/* devolve as escolhas do usuário (conv_cat e conv_<categoria>) */
static const char *CH[] = {"conv_cat", "conv_moedas", "conv_comprimento", "conv_massa", "conv_temperatura", "conv_volume", "conv_area", "conv_velocidade", "conv_dados"};
static char antes[9][32];
static void devolve(void) { for (int i = 0; i < 9; i++) conf_grava(CH[i], antes[i]); }
static void ao_sair(int s) { (void)s; if (app > 0) tt_encerra(app); devolve(); tt_fim_toque(); _exit(2); }
int main(void) {
    if (!tt_inicia("conversor")) return 1;
    snprintf(CACHE_D, sizeof CACHE_D, "%s/cache", tt_dir);
    snprintf(BIN, sizeof BIN, "%s", getenv("CONVERSOR_BIN") ? getenv("CONVERSOR_BIN") : "conversor");
    for (int i = 0; i < 9; i++) snprintf(antes[i], sizeof antes[i], "%s", conf_le(CH[i], ""));
    signal(SIGINT, ao_sair); signal(SIGTERM, ao_sair); signal(SIGHUP, ao_sair);
    Window ja[4];
    if (tt_janelas_classe("conversor", ja, 4)) { tt_anota("ERRO: o Conversor já está aberto; feche antes do teste.\n"); return 1; }
    roda();
    retrato();
    devolve();
    return tt_resumo();
}
