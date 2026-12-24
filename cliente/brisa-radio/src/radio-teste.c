/*
 * radio-teste — teste automático do Brisa Rádio e podcasts (21/12/2026; DIRETRIZ BÁSICA de 20/12).
 * No tablet, por SSH, sem ninguém tocar:   DISPLAY=:0 radio-teste      (no PC: Xvfb + matchbox, TOQUE=xtest)
 * Toca de verdade (rádio e episódio) com o volume em 25% (som baixo durante o teste); usa o servidor de /mnt/sd/info.conf.
 * Cache e posições numa pasta do teste. Seguir/deixar de seguir só mexe num podcast que ainda não era seguido.
 * Relatório: /tmp/radio-teste.txt e capturas em /tmp/radio-teste/. Variáveis: RADIO_BIN (padrão "radio"), RETRATO=0.
 */
#pragma GCC diagnostic ignored "-Wunused-function"
#include "teste-toque.h"
#include "estacao.h"

static char BIN[300], CACHE_D[300];
static pid_t app;
static int toca(int id) { int x, y; tt_est_le(); if (!tt_zona(id, &x, &y)) return 0; tt_toque(x, y); return 1; }
static void para_som(void) { toca(20); }
static pid_t abre(const char *idioma) {
    static char e1[400], e2[400], e3[64];
    snprintf(e1, sizeof e1, "INFO_CACHE=%s", CACHE_D); snprintf(e2, sizeof e2, "RADIO_ESTADO=%s", tt_estado);
    snprintf(e3, sizeof e3, "ESTACAO_IDIOMA=%s", idioma ? idioma : "pt");
    char *env[] = {e1, e2, e3, NULL}; char *argv[] = {BIN, NULL};
    unlink(tt_estado);
    pid_t p = tt_lanca(argv, env); tt_app = p; tt_classe = "radio";
    double fim = tt_agora() + 8; do { tt_ms(100); tt_est_le_bruto(); } while (!tt_est("aba")[0] && tt_agora() < fim);
    tt_ms(700);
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
static int espera_lista(int ms) {   /* pedido terminado e itens na lista */
    double fim = tt_agora() + ms / 1000.0;
    do { tt_ms(200); tt_est_le_bruto(); } while ((tt_est_int("pedindo") || tt_est_int("itens") < 1) && tt_agora() < fim);
    tt_est_le(); return tt_est_int("itens") > 0;
}
static int espera_som(const char *v, int ms) {
    double fim = tt_agora() + ms / 1000.0;
    do { tt_ms(200); tt_est_le_bruto(); if (!strcmp(tt_est("som"), v)) { tt_est_le(); return 1; } } while (tt_agora() < fim);
    tt_est_le(); return 0;
}
static char estado_proc(int pid) {   /* R S T Z... ou 0 se não existe */
    char a[64], b[512]; snprintf(a, sizeof a, "/proc/%d/stat", pid); FILE *f = fopen(a, "r"); if (!f) return 0;
    size_t n = fread(b, 1, sizeof b - 1, f); fclose(f); b[n] = 0; char *s = strrchr(b, ')'); return s && s[1] ? s[2] : 0;
}
static int conta_itens(char tipo) {
    int n = 0; char pref[8]; snprintf(pref, sizeof pref, " %c ", tipo);
    for (const char *l = tt_est_buf; l && *l; l = strchr(l, '\n') ? strchr(l, '\n') + 1 : NULL) if (!strncmp(l, "item ", 5) && strstr(l, pref) && strstr(l, pref) < strchr(l, '\n')) n++;
    return n;
}

static int n_itens(void) { return tt_est_int("itens"); }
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
static void roda(void) {
    char det[400]; int x, y, ok;
    app = abre(NULL);
    if (strcmp(tt_est("aba"), "radios")) { toca(1); }
    ok = espera_lista(25000);
    tt_passo("R1", "abre com a lista de rádios do servidor", ok && !strcmp(tt_est("aba"), "radios") && tt_est_int("itens") >= 10, "aba=%s itens=%s aviso=«%s»", tt_est("aba"), tt_est("itens"), tt_est("aviso"));
    tt_png("radios");
    tt_calibra(tt_W / 2, 30);
    int r = alvos_pequenos(det, sizeof det);
    tt_passo("R2", "alvos de toque ≥ 44 px e dentro da tela", r == 0, "%s", det);
    tt_passo_fantasma("R2b", "uma rádio da lista", 100, 200, "som", "parado", para_som, 0);   /* 23/12: est_toque_eh_clique (o toque curto é o R3) */
    /* tocar uma rádio (tenta as 3 primeiras: alguma pode estar fora do ar) */
    ok = 0;
    for (int i = 0; i < 3 && !ok; i++) { toca(100 + i); ok = espera_som("tocando", 25000); if (!ok) tt_anota("      (rádio %d não tocou: %s)\n", i, tt_est("som_msg")); }
    int pid = tt_est_int("som_pid");
    tt_passo("R3", "tocar uma rádio: conecta e o mpg123 toca", ok && pid > 0 && estado_proc(pid), "som=%s pid=%d titulo=«%s»", tt_est("som"), pid, tt_est("som_titulo"));
    tt_png("radio-tocando");
    tt_ms(2000);
    long c1 = tt_cpu_ticks(app), m1 = pid > 0 ? tt_cpu_ticks(pid) : 0; tt_ms(5000); long c2 = tt_cpu_ticks(app), m2 = pid > 0 ? tt_cpu_ticks(pid) : 0;
    tt_passo("R4", "tocando: o app gasta pouco (relógio 1×/s)", c2 - c1 <= 15, "app %ld tiques em 5 s (%.1f%%), mpg123 %ld tiques (%.0f%%)", c2 - c1, (c2 - c1) / 5.0, m2 - m1, (m2 - m1) / 5.0);
    r = alvos_pequenos(det, sizeof det);
    tt_passo("R5", "alvos ≥ 44 px com o tocador aberto", r == 0, "%s", det);
    toca(20); ok = espera_som("parado", 5000); tt_ms(800);
    tt_passo("R6", "■ para a rádio e o mpg123 sai", ok && !estado_proc(pid), "som=%s mpg123=%c", tt_est("som"), estado_proc(pid) ? estado_proc(pid) : '-');
    /* busca de rádio */
    toca(3); tt_espera("buscando", "1", 3000); tt_digita("jovem pan");
    double fim = tt_agora() + 20; do { tt_ms(300); tt_est_le_bruto(); } while ((tt_est_int("itens") < 1 || tt_est_int("pedindo")) && tt_agora() < fim);
    tt_est_le();
    tt_passo("R7", "buscar rádio pelo nome", tt_est_int("itens") >= 1 && strcasestr(tt_est_buf, "jovem pan") != NULL, "itens=%s aviso=«%s»", tt_est("itens"), tt_est("aviso"));
    tt_png("busca-radio");
    mt_teste("R", 5, n_itens);   /* toque longo na busca (22/12) */
    toca(4); tt_ms(500); tt_est_le();
    tt_passo("R8", "‹ fecha a busca e volta à lista", tt_est_int("buscando") == 0 && tt_est_int("itens") >= 10 && tt_est_int("teclado") == 0, "buscando=%s itens=%s", tt_est("buscando"), tt_est("itens"));
    /* podcasts */
    toca(2); ok = espera_lista(25000);
    int npod = conta_itens('p');
    tt_passo("R9", "aba Podcasts mostra os seguidos", ok && !strcmp(tt_est("aba"), "podcasts") && npod >= 1, "itens=%s podcasts=%d", tt_est("itens"), npod);
    tt_png("podcasts");
    toca(100); tt_espera("aba", "episodios", 3000); ok = espera_lista(40000);
    tt_passo("R10", "abrir um podcast lista os episódios", ok && tt_est_int("itens") >= 3, "podcast=%s itens=%s", tt_est("podcast"), tt_est("itens"));
    tt_png("episodios");
    toca(100); ok = espera_som("tocando", 40000);
    int dur = tt_est_int("dur"); pid = tt_est_int("som_pid");
    tt_passo("R11", "tocar o episódio mais novo", ok && dur > 60 && pid > 0, "som=%s dur=%d msg=«%s»", tt_est("som"), dur, tt_est("som_msg"));
    tt_ms(3000);
    toca(23); ok = espera_som("tocando", 30000); tt_ms(1500); tt_est_le();
    int pos = tt_est_int("pos");
    tt_passo("R12", "avançar 30 s reabre no ponto novo", ok && pos >= 30, "pos=%d", pos);
    pid = tt_est_int("som_pid"); int pos_p = tt_est_int("pos");
    toca(20); espera_som("pausado", 3000); tt_ms(800);
    char st = estado_proc(pid);
    tt_passo("R13", "⏸ pausa (para o mpg123 e guarda a posição)", !strcmp(tt_est("som"), "pausado") && !st && tt_est_int("pos") >= pos_p, "som=%s mpg123=%c pos=%s", tt_est("som"), st ? st : '-', tt_est("pos"));
    tt_png("episodio-pausado");
    int pos_pausa = tt_est_int("pos");
    toca(20); ok = espera_som("tocando", 20000);
    tt_passo("R14", "▶ continua do mesmo ponto", ok && tt_est_int("som_pid") > 0 && tt_est_int("pos") >= pos_pausa && tt_est_int("pos") <= pos_pausa + 6, "som=%s pos=%s (pausou em %d)", tt_est("som"), tt_est("pos"), pos_pausa);
    pid = tt_est_int("som_pid");
    tt_ms(2000);
    char eid[64]; snprintf(eid, sizeof eid, "%s", tt_est("som_id"));
    int ms = tt_encerra(app); app = 0; tt_ms(800);
    char pa[400]; snprintf(pa, sizeof pa, "%s/podcasts-pos.txt", CACHE_D); char *pf = tt_le_arq(pa);
    int salvo = 0; if (pf) { char *q = strstr(pf, eid); if (q) salvo = atoi(q + strlen(eid) + 1); free(pf); }
    tt_passo("R15", "fechar para o som e guarda a posição", ms >= 0 && ms < 1500 && !estado_proc(pid) && salvo >= 30, "saiu em %d ms, mpg123=%c, posição guardada=%d s", ms, estado_proc(pid) ? estado_proc(pid) : '-', salvo);
    /* reabrir: lembra a aba e continua de onde parou */
    app = abre(NULL); espera_lista(20000);
    int aba_ok = !strcmp(tt_est("aba"), "podcasts");
    toca(100); tt_espera("aba", "episodios", 3000); espera_lista(30000); toca(100); ok = espera_som("tocando", 40000);
    tt_passo("R16", "reabre na aba Podcasts e o episódio continua de onde parou", aba_ok && ok && tt_est_int("pos") >= salvo - 2 && salvo >= 30, "aba=%d pos=%s guardada=%d", aba_ok, tt_est("pos"), salvo);
    toca(20); espera_som("pausado", 3000);
    /* seguir e deixar de seguir (só um podcast que não estava na lista) */
    toca(4); tt_espera("aba", "podcasts", 3000); espera_lista(20000); npod = conta_itens('p');
    toca(3); tt_espera("buscando", "1", 3000); tt_digita("historia em meia hora");
    fim = tt_agora() + 25; do { tt_ms(300); tt_est_le_bruto(); } while ((tt_est_int("itens") < 1 || tt_est_int("pedindo")) && tt_agora() < fim);
    tt_est_le();
    tt_passo("R17", "buscar podcast (iTunes pelo servidor)", conta_itens('b') >= 1, "resultados=%d aviso=«%s»", conta_itens('b'), tt_est("aviso"));
    tt_png("busca-podcast");
    toca(100); fim = tt_agora() + 40; do { tt_ms(300); tt_est_le_bruto(); } while ((tt_est_int("pedindo") || strcmp(tt_est("aba"), "podcasts") || tt_est_int("buscando")) && tt_agora() < fim);
    espera_lista(20000); int npod2 = conta_itens('p');
    tt_passo("R18", "Seguir põe o podcast na lista", npod2 >= npod, "antes=%d depois=%d aviso=«%s»", npod, npod2, tt_est("aviso"));
    if (npod2 == npod + 1) {   /* era novo: abre o último (o novo) e deixa de seguir */
        char lin[32]; snprintf(lin, sizeof lin, "%d", 100 + npod2 - 1); (void)lin;
        tt_est_le(); int zx, zy;
        for (int k = 0; k < 4 && (!tt_zona(100 + npod2 - 1, &zx, &zy) || zy > tt_H - 90); k++) {   /* o novo é o último: rola até ele */
            tt_arrasta(tt_W / 2, tt_H - 120, tt_W / 2, 140, 500); tt_ms(600); tt_est_le();
        }
        if (tt_zona(100 + npod2 - 1, &zx, &zy)) {
            /* a lista pode estar rolada: o item novo é o último */
            tt_toque(zx, zy); tt_espera("aba", "episodios", 3000); espera_lista(30000);
            toca(7); fim = tt_agora() + 30; do { tt_ms(300); tt_est_le_bruto(); } while ((tt_est_int("pedindo") || strcmp(tt_est("aba"), "podcasts")) && tt_agora() < fim);
            espera_lista(20000);
        }
        int ficou = conta_itens('p');
        if (ficou != npod) { char c[300]; snprintf(c, sizeof c, "%s", "o teste não conseguiu deixar de seguir: tire o podcast novo à mão"); tt_anota(c); tt_anota("\n"); }
        tt_passo("R19", "Deixar de seguir tira da lista", ficou == npod, "podcasts=%d (esperado %d)", ficou, npod);
    } else tt_pula("R19", "Deixar de seguir", "o podcast já era seguido (não mexo na lista do usuário)");
    /* repouso parado */
    tt_ms(1500);
    long a1 = tt_cpu_ticks(app), f1 = tt_forks(); tt_ms(10000); long a2 = tt_cpu_ticks(app), f2 = tt_forks(); long rss = tt_rss_kb(app);
    tt_passo("R20", "parado: CPU ~0 em 10 s, RAM baixa", a2 - a1 <= 2 && rss > 0 && rss < 16000, "CPU %ld tiques, forks +%ld, RSS %ld KB", a2 - a1, f2 - f1, rss);
    Window ws[8]; int nw0 = tt_janelas_classe("radio", ws, 8);
    char *argv[] = {BIN, NULL}; pid_t p2 = tt_lanca(argv, NULL); int saiu = 0;
    for (int i = 0; i < 80 && !saiu; i++) { if (waitpid(p2, NULL, WNOHANG) == p2) saiu = 1; else tt_ms(50); }
    if (!saiu) tt_encerra(p2);
    tt_ms(300); int nw1 = tt_janelas_classe("radio", ws, 8);
    tt_passo("R21", "abrir de novo não cria 2ª janela", saiu && nw0 == 1 && nw1 == 1, "saiu=%d janelas %d → %d", saiu, nw0, nw1);
    tt_encerra(app); app = 0;
    app = abre("en"); tt_ms(300);
    Window wn[4]; char *nome = NULL; if (tt_janelas_classe("radio", wn, 4)) XFetchName(tt_d, wn[0], &nome);
    tt_passo("R22", "idioma en: título \"Radio and podcasts\"", nome && !strcmp(nome, "Radio and podcasts"), "título=«%s»", nome ? nome : "");
    tt_png("ingles"); if (nome) XFree(nome);
    tt_encerra(app); app = 0; (void)x; (void)y;
}
static void retrato(void) {
    if (getenv("RETRATO") && !strcmp(getenv("RETRATO"), "0")) { tt_pula("RT", "retrato", "RETRATO=0"); return; }
    if (tt_W < tt_H) { tt_pula("RT", "retrato (giro)", "a tela já está em retrato"); return; }
    if (access("/usr/bin/gira-tela", X_OK)) { tt_pula("RT", "retrato", "sem gira-tela"); return; }
    char antes[32] = "normal"; { tt_roda_limpo("gira-tela atual > /tmp/gira-tela-atual 2>/dev/null"); FILE *p = fopen("/tmp/gira-tela-atual", "r"); if (p) { if (fgets(antes, sizeof antes, p)) antes[strcspn(antes, "\n")] = 0; fclose(p); } }
    tt_roda_limpo("gira-tela direita >/dev/null 2>&1"); tt_ms(4000);
    { XWindowAttributes a; XGetWindowAttributes(tt_d, tt_raiz, &a); tt_W = a.width; tt_H = a.height; }
    tt_fim_toque(); if (!getenv("TOQUE")) tt_cria_uinput();
    app = abre(NULL); espera_lista(20000); toca(1); espera_lista(20000); char det[400]; int r = alvos_pequenos(det, sizeof det);
    tt_passo("RT", "retrato: abre com a lista e os alvos cabem", tt_W < tt_H && r == 0 && tt_est_int("itens") > 0, "tela %dx%d%s", tt_W, tt_H, det);
    tt_png("retrato");
    tt_encerra(app); app = 0;
    char c[80]; snprintf(c, sizeof c, "gira-tela %s >/dev/null 2>&1", antes); tt_roda_limpo(c); tt_ms(3000);
}
static char aba_antes[16];
static void ao_sair(int s) { (void)s; if (app > 0) tt_encerra(app); conf_grava("radio_aba", aba_antes); tt_fim_toque(); _exit(2); }
int main(void) {
    if (!tt_inicia("radio")) return 1;
    snprintf(CACHE_D, sizeof CACHE_D, "%s/cache", tt_dir);
    snprintf(BIN, sizeof BIN, "%s", getenv("RADIO_BIN") ? getenv("RADIO_BIN") : "radio");
    snprintf(aba_antes, sizeof aba_antes, "%s", conf_le("radio_aba", "0"));
    signal(SIGINT, ao_sair); signal(SIGTERM, ao_sair); signal(SIGHUP, ao_sair);
    Window ja[4];
    if (tt_janelas_classe("radio", ja, 4)) { tt_anota("ERRO: o Rádio já está aberto; feche antes do teste.\n"); return 1; }
    if (!access("/usr/bin/amixer", X_OK)) tt_roda_limpo("amixer -q sset 'Power Amplifier' 25% 2>/dev/null");   /* som baixo */
    conf_grava("radio_aba", "0");
    roda();
    retrato();
    conf_grava("radio_aba", aba_antes);
    return tt_resumo();
}
