/*
 * radio — Brisa Rádio e podcasts (C9 do docs/28, 21/12/2026, alfa 0.1).
 *   - Rádios: as mais ouvidas do Brasil (Radio Browser) e busca por nome; tocar com um toque;
 *   - Podcasts: os seguidos, episódios (os 2 mais novos de cada já ficam prontos no servidor), busca e "Seguir";
 *     continua de onde parou (posição em /root/.estacao/info/podcasts-pos.txt), voltar 15 s / avançar 30 s;
 *   - o servidor Brisa Info converte tudo (AAC, HLS, HTTPS, M4A...) para MP3 simples; o tablet só toca com o mpg123,
 *     que lê direto do socket (info_toca: o token não aparece na linha de comando);
 *   - o som continua com o app em segundo plano; fechar o app para o som.
 * Leveza: parado = nada roda (sem temporizador); tocando = 1 redesenho por segundo só para o relógio.
 * Teste: RADIO_ESTADO=<arquivo> (estado + zonas; radio-teste). INFO_TOCADOR troca o tocador (PC sem som).
 */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <cairo/cairo-xlib.h>
#include <sys/select.h>
#include "estacao.h"
#include "idioma.h"
#include "texto-util.h"
#include "info-cliente.h"

static Display *d; static Window win; static int W = 800, H = 451, scr;
static cairo_surface_t *sup; static cairo_t *cr;
static volatile sig_atomic_t sair;

enum { Z_ABA_R = 1, Z_ABA_P, Z_BUSCAR, Z_VOLTAR, Z_CAMPO, Z_ATUALIZA, Z_DEIXAR, Z_P_TOCA = 20, Z_P_PARA, Z_P_VOLTA, Z_P_AVANCA,
       Z_LISTA = 90, Z_ITEM = 100 };
enum { A_RADIOS, A_PODCASTS, A_EPIS };
static int aba = A_RADIOS, buscando;
static char busca[80];

typedef struct { char tipo; char id[48]; char t1[200]; char t2[160]; char url[300]; int dur, pronto; long data; } Item;
static Item *it; static int nit, cap;
static double rol;
static char aviso[200];
static char pod_id[16], pod_nome[120];   /* podcast aberto (aba de episódios) */

/* ---- rede ---- */
static InfoPed ped; static int pedindo;
enum { P_RADIOS = 1, P_PODS, P_EPIS, P_BUSCA_R, P_BUSCA_P, P_SEGUIR, P_DEIXAR };
static double t_busca; static int busca_pend;

/* ---- tocando ---- */
static InfoSom som;
enum { S_PARADO, S_CONECTANDO, S_TOCANDO, S_PAUSADO, S_ERRO };
static int sestado; static char s_tipo; static char s_id[48], s_tit[200], s_sub[160]; static int s_dur;
static double s_pos0, s_t0, s_pausado; static char s_msg[160];
static double ult_grava;
static int teclado_vis;

static double agora_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void teclado(int sim) {
    if (sim == teclado_vis) return;
    teclado_vis = sim;
    if (d) { if (sim) est_foca(d, win); est_executa(sim ? "teclado mostrar" : "teclado esconder"); }
}
static void codifica(const char *s, char *o, size_t on) {
    size_t k = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p && k + 4 < on; p++)
        if ((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || strchr("-_.~", *p)) o[k++] = *p;
        else k += snprintf(o + k, on - k, "%%%02X", *p);
    o[k] = 0;
}
static void hms(int s, char *o, size_t n) {
    if (s < 0) s = 0;
    if (s >= 3600) snprintf(o, n, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60); else snprintf(o, n, "%d:%02d", s / 60, s % 60);
}

/* ---------------------------------------------------------------- posições dos episódios */
static void pos_arq(char *o, size_t n) { info_cache_arq("podcasts-pos", o, n); }
static int pos_le(const char *id) {
    char a[400]; pos_arq(a, sizeof a); FILE *f = fopen(a, "r"); if (!f) return 0;
    char l[160]; int p = 0; size_t k = strlen(id);
    while (fgets(l, sizeof l, f)) if (!strncmp(l, id, k) && l[k] == '\t') p = atoi(l + k + 1);
    fclose(f); return p;
}
static void pos_grava(const char *id, int p) {
    char a[400], t[410]; pos_arq(a, sizeof a); snprintf(t, sizeof t, "%s.novo", a);
    char *b = info_cache_le("podcasts-pos", NULL); size_t k = strlen(id);
    { char dir[400]; snprintf(dir, sizeof dir, "%s", a); char *s = strrchr(dir, '/'); if (s) { *s = 0; tu_mkdir_p(dir); } }
    FILE *f = fopen(t, "w"); if (!f) { free(b); return; }
    int n = 0;
    if (b) for (char *l = strtok(b, "\n"); l; l = strtok(NULL, "\n")) if (!(strncmp(l, id, k) == 0 && l[k] == '\t') && n++ < 300) fprintf(f, "%s\n", l);
    fprintf(f, "%s\t%d\n", id, p); fclose(f); rename(t, a); free(b);
}

/* ---------------------------------------------------------------- listas */
static Item *novo(void) { if (nit == cap) { cap = cap ? cap * 2 : 64; it = realloc(it, sizeof *it * cap); } memset(&it[nit], 0, sizeof *it); return &it[nit++]; }
static void interpreta(char *b) {
    nit = 0;
    for (char *l = strtok(b, "\n"); l; l = strtok(NULL, "\n")) {
        if (!l[0] || l[1] != '\t') continue;
        char *p = l + 2, t = l[0];
        if (t == 'r') { Item *x = novo(); x->tipo = 'r'; snprintf(x->id, sizeof x->id, "%s", info_campo(&p)); snprintf(x->t1, sizeof x->t1, "%s", info_campo(&p));
            char *lug = info_campo(&p), *fmt = info_campo(&p); snprintf(x->t2, sizeof x->t2, "%s%s%s", lug, lug[0] && fmt[0] ? " · " : "", fmt); }
        else if (t == 'p') { Item *x = novo(); x->tipo = 'p'; snprintf(x->id, sizeof x->id, "%s", info_campo(&p)); snprintf(x->t1, sizeof x->t1, "%s", info_campo(&p)); snprintf(x->t2, sizeof x->t2, "%s", info_campo(&p)); }
        else if (t == 'b') { Item *x = novo(); x->tipo = 'b'; snprintf(x->url, sizeof x->url, "%s", info_campo(&p)); snprintf(x->t1, sizeof x->t1, "%s", info_campo(&p)); snprintf(x->t2, sizeof x->t2, "%s", info_campo(&p)); }
        else if (t == 'e') { Item *x = novo(); x->tipo = 'e'; snprintf(x->id, sizeof x->id, "%s", info_campo(&p)); x->data = atol(info_campo(&p)); x->dur = atoi(info_campo(&p));
            snprintf(x->t1, sizeof x->t1, "%s", info_campo(&p)); info_campo(&p); x->pronto = atoi(info_campo(&p)); }
    }
}
static const char *cache_nome(void) {
    static char n[64];
    if (aba == A_RADIOS) return "radios";
    if (aba == A_PODCASTS) return "podcasts";
    snprintf(n, sizeof n, "ep-%s", pod_id); return n;
}
static void pede(const char *metodo, const char *cam, const char *corpo, int tag) {
    if (pedindo && ped.fd > 0) { close(ped.fd); ped.fd = 0; }
    pedindo = 0;
    if (info_conf()) { snprintf(aviso, sizeof aviso, "%s", _("Configure o servidor em /mnt/sd/info.conf")); return; }
    if (info_pede(&ped, metodo, cam, corpo, tag) == 0) pedindo = 1;
}
static void carrega(int rede) {   /* lista da aba atual: cache na hora, servidor em seguida */
    buscando = 0; busca[0] = 0; busca_pend = 0; aviso[0] = 0; rol = 0;
    char *b = info_cache_le(cache_nome(), NULL);
    if (b) { interpreta(b); free(b); } else nit = 0;
    if (!rede) return;
    char cam[200];
    if (aba == A_RADIOS) pede("GET", "/info/radios", NULL, P_RADIOS);
    else if (aba == A_PODCASTS) pede("GET", "/info/podcasts", NULL, P_PODS);
    else { snprintf(cam, sizeof cam, "/info/episodios?p=%s", pod_id); pede("GET", cam, NULL, P_EPIS); }
}
static void faz_busca(void) {
    if (strlen(busca) < 2) return;
    char q[300], cam[400]; codifica(busca, q, sizeof q);
    if (aba == A_RADIOS) { snprintf(cam, sizeof cam, "/info/radios?q=%s", q); pede("GET", cam, NULL, P_BUSCA_R); }
    else { snprintf(cam, sizeof cam, "/info/podcasts/busca?q=%s", q); pede("GET", cam, NULL, P_BUSCA_P); }
}
static void chegou(void) {
    pedindo = 0;
    int t = ped.tag;
    if (ped.cod != 200) {
        snprintf(aviso, sizeof aviso, "%s", ped.cod == 403 ? _("Token recusado (veja /mnt/sd/info.conf)") : ped.cod < 0 ? _("Sem conexão com o servidor.") : _("O servidor não conseguiu agora. Tente de novo."));
        return;
    }
    if (t == P_SEGUIR || t == P_DEIXAR) {
        aba = A_PODCASTS; carrega(1);
        snprintf(aviso, sizeof aviso, "%s", t == P_SEGUIR ? _("Podcast seguido.") : _("Deixou de seguir.")); return;
    }
    if ((t == P_RADIOS && aba == A_RADIOS && !buscando) || (t == P_PODS && aba == A_PODCASTS && !buscando) || (t == P_EPIS && aba == A_EPIS))
        info_cache_grava(cache_nome(), ped.b, ped.n);
    else if (!((t == P_BUSCA_R && aba == A_RADIOS && buscando) || (t == P_BUSCA_P && aba == A_PODCASTS && buscando))) return;   /* resposta velha */
    interpreta(ped.b); aviso[0] = 0;
    if (!nit) snprintf(aviso, sizeof aviso, "%s", buscando ? _("Nada encontrado.") : aba == A_PODCASTS ? _("Nenhum podcast seguido. Toque na lupa para buscar.") : _("Lista vazia."));
}

/* ---------------------------------------------------------------- tocar */
static int s_posicao(void) {
    if (sestado == S_TOCANDO) return (int)(s_pos0 + agora_s() - s_t0 - s_pausado);
    if (sestado == S_PAUSADO) return (int)s_pos0;
    return (int)s_pos0;
}
static void guarda_pos(void) { if (s_tipo == 'e' && s_id[0] && (sestado == S_TOCANDO || sestado == S_PAUSADO || sestado == S_ERRO)) { int p = s_posicao(); pos_grava(s_id, s_dur && p > s_dur - 20 ? 0 : p); } }
static void para(void) { if (sestado != S_ERRO) guarda_pos(); info_para(&som); if (sestado != S_ERRO && sestado != S_PAUSADO) sestado = S_PARADO; }
static void inicia(char tipo, const char *id, const char *tit, const char *sub, int dur, int pos) {
    para();
    char cam[200];
    if (tipo == 'r') snprintf(cam, sizeof cam, "/info/radio/%s", id); else snprintf(cam, sizeof cam, "/info/episodio/%s?t=%d", id, pos);
    s_tipo = tipo; snprintf(s_id, sizeof s_id, "%s", id); snprintf(s_tit, sizeof s_tit, "%s", tit); snprintf(s_sub, sizeof s_sub, "%s", sub);
    s_dur = dur; s_pos0 = pos; s_pausado = 0; s_msg[0] = 0;
    if (info_conf()) { sestado = S_ERRO; snprintf(s_msg, sizeof s_msg, "%s", _("Configure o servidor em /mnt/sd/info.conf")); return; }
    char x[16]; if (info_toca(&som, cam, x, sizeof x)) { sestado = S_ERRO; snprintf(s_msg, sizeof s_msg, "%s", _("Não consegui iniciar o tocador.")); return; }
    sestado = S_CONECTANDO; s_t0 = agora_s(); ult_grava = s_t0;
}
static void som_evento(void) {   /* o pipe do tocador ficou legível */
    char b[64]; ssize_t n = read(som.fd, b, sizeof b - 1);
    if (n > 0) {
        b[n] = 0;
        if (!strncmp(b, "OK", 2)) { sestado = S_TOCANDO; s_t0 = agora_s(); int du = atoi(b + 3); if (du > 0) s_dur = du; }
        else if (b[0] == 'E') { int c = atoi(b + 1); info_para(&som); sestado = S_ERRO;
            snprintf(s_msg, sizeof s_msg, "%s", c == 503 ? _("Servidor ocupado; tente daqui a pouco.") : c < 0 ? _("Sem conexão com o servidor.") : _("Esta rádio não respondeu. Escolha outra.")); }
        return;
    }
    /* EOF: o tocador saiu */
    int era = sestado, p = s_posicao();
    if (som.fd > 0) close(som.fd);
    som.fd = 0; som.pid = 0;
    if (era == S_TOCANDO && s_tipo == 'e' && s_dur && p > s_dur - 30) { pos_grava(s_id, 0); sestado = S_PARADO; snprintf(s_msg, sizeof s_msg, "%s", _("Episódio terminado.")); }
    else if (era == S_TOCANDO || era == S_CONECTANDO) { guarda_pos(); s_pos0 = p; sestado = S_ERRO; snprintf(s_msg, sizeof s_msg, "%s", s_tipo == 'r' ? _("A rádio parou. Toque ▶ para tentar de novo.") : _("O áudio parou. Toque ▶ para continuar.")); }
}
/* pausa = parar e guardar a posição; continuar = pedir de novo a partir dela (o mpg123 parado com SIGSTOP não volta:
   o ALSA dá "underrun" e ele sai com "Cannot flush to my output", 21/12). O episódio pronto no servidor recomeça na hora. */
static void toca_pausa(void) {
    if (sestado == S_TOCANDO || sestado == S_CONECTANDO) {
        if (s_tipo == 'r') { para(); return; }   /* rádio ao vivo: parar */
        int p = s_posicao(); guarda_pos(); info_para(&som); s_pos0 = p; sestado = S_PAUSADO;
    } else if (s_id[0]) {   /* cópias: inicia() escreve em s_id/s_tit/s_sub (snprintf sobre o próprio buffer apagava o id) */
        char id[48], t[200], su[160]; snprintf(id, sizeof id, "%s", s_id); snprintf(t, sizeof t, "%s", s_tit); snprintf(su, sizeof su, "%s", s_sub);
        inicia(s_tipo, id, t, su, s_dur, s_tipo == 'e' ? s_posicao() : 0);
    }
}
static void pula(int dt) {
    if (s_tipo != 'e' || !s_id[0]) return;
    int p = s_posicao() + dt; if (p < 0) p = 0;
    if (s_dur && p > s_dur - 5) p = s_dur - 5;
    char id[48], t[200], s[160]; snprintf(id, sizeof id, "%s", s_id); snprintf(t, sizeof t, "%s", s_tit); snprintf(s, sizeof s, "%s", s_sub);
    guarda_pos(); info_para(&som); sestado = S_PARADO; inicia('e', id, t, s, s_dur, p);
}

/* ---------------------------------------------------------------- desenho */
static void triangulo(double cx, double cy, double r, const char *c) { est_cor(cr, c, 1); cairo_move_to(cr, cx - r * 0.6, cy - r); cairo_line_to(cr, cx + r, cy); cairo_line_to(cr, cx - r * 0.6, cy + r); cairo_close_path(cr); cairo_fill(cr); }
static void barras(double cx, double cy, double r, const char *c) { est_cor(cr, c, 1); cairo_rectangle(cr, cx - r * 0.8, cy - r, r * 0.55, 2 * r); cairo_rectangle(cr, cx + r * 0.25, cy - r, r * 0.55, 2 * r); cairo_fill(cr); }
static void quadrado(double cx, double cy, double r, const char *c) { est_cor(cr, c, 1); cairo_rectangle(cr, cx - r * 0.8, cy - r * 0.8, r * 1.6, r * 1.6); cairo_fill(cr); }
static void seta_volta(double cx, double cy, const char *rot, int frente) {
    est_cor(cr, T.texto, 1); cairo_set_line_width(cr, 2.6); cairo_new_path(cr);
    double a0 = -M_PI * 0.5 + (frente ? 0.5 : -0.5), r = 17;
    if (frente) cairo_arc(cr, cx, cy, r, a0, a0 + M_PI * 1.6); else cairo_arc_negative(cr, cx, cy, r, a0, a0 - M_PI * 1.6);
    cairo_stroke(cr);
    double ax = cx + r * cos(a0), ay = cy + r * sin(a0), s = frente ? -1 : 1;   /* ponta da seta no começo do arco */
    cairo_move_to(cr, ax + s * 7, ay - 5); cairo_line_to(cr, ax - s * 2, ay); cairo_line_to(cr, ax + s * 7, ay + 5); cairo_close_path(cr); cairo_fill(cr);
    est_texto(cr, rot, cx, cy + 5, 11, 1, 1, 26);
}
static double KF(void) { return EST_FONTE > 1 ? EST_FONTE : 1; }   /* F6: alturas crescem com o texto */
static double alt_player(void) { return s_id[0] ? 80 * KF() : 0; }
static void desenha_topo(void) {
    double m = 10, bh = 52, y = 8;
    est_cor(cr, T.barra, 1); cairo_rectangle(cr, 0, 0, W, bh + 16); cairo_fill(cr);
    if (buscando) {
        est_pilula(cr, m, y, 60, bh, "‹", "#ffffff", 1, 22); zona(m, y, 60, bh, Z_VOLTAR);
        double fx = m + 70, fw = W - fx - m;
        est_cartao(cr, fx, y, fw, bh, 0);
        est_cor(cr, T.destaque, 1); cairo_set_line_width(cr, 2.5); est_ret(cr, fx + 1.5, y + 1.5, fw - 3, bh - 3, 13); cairo_stroke(cr);
        if (busca[0]) est_mt_campo(cr, busca, NULL, fx + 16, y + bh / 2 + 6, 16, fw - 32, y + 10, bh - 20);   /* toque longo (22/12) */
        else est_mt.tem = 0;
        est_cor(cr, busca[0] ? T.texto : T.texto2, busca[0] ? 1 : 0.8);
        EST_TEXTO_RESPONSIVO = !busca[0];   /* campo com texto: encolhe como antes (o est_mt_campo usa o mesmo desenho) */
        double lw = est_texto(cr, busca[0] ? busca : aba == A_RADIOS ? _("Nome da rádio ou cidade") : _("Nome do podcast"), fx + 16, y + bh / 2 + 6, 16, 0, 0, fw - 32); EST_TEXTO_RESPONSIVO = 1;
        if (!est_mt.tudo) { est_cor(cr, T.destaque, 1); cairo_rectangle(cr, fx + 16 + (busca[0] ? lw : 0) + 2, y + 12, 2, bh - 24); cairo_fill(cr); }
        zona(fx, y, fw, bh, Z_CAMPO);
        return;
    }
    if (aba == A_EPIS) {
        double vw = W < 600 ? 60 : 140;
        est_pilula(cr, m, y, vw, bh, W < 600 ? "‹" : _("‹ Podcasts"), "#ffffff", 1, W < 600 ? 22 : 16); zona(m, y, vw, bh, Z_VOLTAR);
        double dw = 60, tx = m + vw + 12;
        est_cor(cr, T.barra_txt, 1); est_texto(cr, pod_nome, tx, y + bh / 2 + 7, 17, 1, 0, W - tx - dw - 2 * m);
        est_ret(cr, W - m - dw, y, dw, bh, 14); est_cor(cr, T.perigo, 1); cairo_fill(cr);
        est_cor(cr, "#ffffff", 1); cairo_set_line_width(cr, 3); cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        double cx = W - m - dw / 2, cy = y + bh / 2; cairo_move_to(cr, cx - 9, cy); cairo_line_to(cr, cx + 9, cy); cairo_stroke(cr);
        zona(W - m - dw, y, dw, bh, Z_DEIXAR);
        return;
    }
    double tw = W < 600 ? (W - 4 * m - 2 * 60) / 2 : 150;
    est_pilula(cr, m, y, tw, bh, _("Rádios"), aba == A_RADIOS ? T.destaque : "#ffffff", aba != A_RADIOS, 16); zona(m, y, tw, bh, Z_ABA_R);
    est_pilula(cr, m * 2 + tw, y, tw, bh, _("Podcasts"), aba == A_PODCASTS ? T.destaque : "#ffffff", aba != A_PODCASTS, 16); zona(m * 2 + tw, y, tw, bh, Z_ABA_P);
    double bx = W - m - 60;
    est_ret(cr, bx, y, 60, bh, 14); est_cor(cr, T.lateral, 1); cairo_fill(cr);
    cairo_save(cr); cairo_translate(cr, bx + 30, y + bh / 2); est_cor(cr, T.texto2, 1); cairo_set_line_width(cr, 2.6);
    cairo_new_path(cr); cairo_arc(cr, -3, -3, 9, 0, 2 * M_PI); cairo_stroke(cr); cairo_move_to(cr, 4, 4); cairo_line_to(cr, 11, 11); cairo_stroke(cr); cairo_restore(cr);
    zona(bx, y, 60, bh, Z_BUSCAR);
    bx -= 68;
    est_ret(cr, bx, y, 60, bh, 14); est_cor(cr, T.lateral, 1); cairo_fill(cr); est_glifo(cr, "setas", bx + 30, y + bh / 2, 24, T.texto2, pedindo ? 0.4 : 1);
    zona(bx, y, 60, bh, Z_ATUALIZA);
}
static double ih_de(void) { return (aba == A_EPIS && !buscando ? 92 : 70) * KF(); }
static void desenha_lista(void) {
    double m = 10, y = 52 + 16 + 8, area = H - y - alt_player(), ih = ih_de();
    double maxr = nit * ih - area + 8; if (maxr < 0) maxr = 0;
    if (rol > maxr) rol = maxr;
    if (rol < 0) rol = 0;
    cairo_save(cr); cairo_rectangle(cr, 0, y, W, area); cairo_clip(cr);
    zona(0, y, W, area, Z_LISTA);
    if (!nit || aviso[0]) {
        est_cor(cr, T.texto2, 1);
        const char *t = aviso[0] ? aviso : pedindo ? _("Carregando…") : "";
        if (!nit) est_texto(cr, t, W / 2.0, y + 60, 16, 0, 1, W - 40);
    }
    for (int k = 0; k < nit; k++) {
        double iy = y + k * ih - rol;
        if (iy + ih < y || iy > y + area) continue;
        Item *x = &it[k];
        int ativo = s_id[0] && !strcmp(x->id, s_id) && (sestado == S_TOCANDO || sestado == S_PAUSADO || sestado == S_CONECTANDO);
        est_cartao(cr, m, iy, W - 2 * m, ih - 8, ativo);
        double ix = m + 34, cy = iy + (ih - 8) / 2;
        if (x->tipo == 'r') est_glifo(cr, "som", ix, cy, 26, ativo ? T.destaque : T.texto2, 1);
        else if (x->tipo == 'e') { if (ativo && sestado != S_PAUSADO) barras(ix, cy, 9, T.destaque); else triangulo(ix, cy, 10, x->pronto ? T.ok : T.texto2); }
        else if (x->tipo == 'b') { est_cor(cr, T.ok, 1); cairo_set_line_width(cr, 3.2); cairo_move_to(cr, ix - 10, cy); cairo_line_to(cr, ix + 10, cy); cairo_move_to(cr, ix, cy - 10); cairo_line_to(cr, ix, cy + 10); cairo_stroke(cr); }
        else est_glifo(cr, "pulso", ix, cy, 26, T.texto2, 1);
        double tx = m + 62, tw = W - 2 * m - 76;
        if (x->tipo == 'e') {
            est_cor(cr, T.texto, 1); int nl = info_quebra(cr, x->t1, tx, iy + 26 * KF(), 15, 1, tw, 20 * KF(), 2, 1);
            char s[120], q[40] = "", du[24] = ""; info_quando((time_t)x->data, q, sizeof q); if (x->dur) hms(x->dur, du, sizeof du);
            int p = pos_le(x->id);
            char ps[40] = ""; if (p > 30) { char h2[24]; hms(p, h2, sizeof h2); snprintf(ps, sizeof ps, _(" · parou em %s"), h2); }
            snprintf(s, sizeof s, "%s%s%s%s%s", q, du[0] ? " · " : "", du, ps, x->pronto ? _(" · pronto") : "");
            est_cor(cr, T.texto2, 1); est_texto(cr, s, tx, iy + (26 + nl * 20 + 6) * KF(), 12.5, 0, 0, tw);
        } else {
            est_cor(cr, T.texto, 1); est_texto(cr, x->t1, tx, iy + 28 * KF(), 16.5, 1, 0, tw);
            est_cor(cr, T.texto2, 1); est_texto(cr, x->tipo == 'b' ? (x->t2[0] ? x->t2 : _("Toque para seguir")) : x->t2, tx, iy + 50 * KF(), 13, 0, 0, tw);
        }
        double a = iy > y ? iy : y, b = iy + ih - 8 < y + area ? iy + ih - 8 : y + area;
        if (b - a >= 30) zona(m, a, W - 2 * m, b - a, Z_ITEM + k);
    }
    cairo_restore(cr);
    if (nit && aviso[0]) {   /* aviso por cima, no pé da lista */
        double ay = y + area - 52; est_cartao(cr, m, ay, W - 2 * m, 44, 0); est_cor(cr, T.texto, 1); est_texto(cr, aviso, m + 16, ay + 28, 14, 0, 0, W - 2 * m - 32);
    }
}
static void desenha_player(void) {
    if (!s_id[0]) return;
    if (est_tlog_ok) est_tlog(cr, "⧉camada", 0, 0, 0, 0, 0, 0, 0);   /* F6: a barra do tocador cobre o pé da lista (texto-apps) */
    double ph = alt_player(), y = H - ph;
    est_cor(cr, T.barra, 1); cairo_rectangle(cr, 0, y, W, ph); cairo_fill(cr);
    double bw = 64, bh = 60, by = y + (ph - bh) / 2, x = W - 10;
    int ep = s_tipo == 'e';
    /* botões da direita: [volta 15] [▶/⏸] [avança 30] (episódio) ou [▶/■] (rádio) */
    if (ep) { x -= bw; est_ret(cr, x, by, bw, bh, 14); est_cor(cr, T.cartao, 1); cairo_fill(cr); seta_volta(x + bw / 2, by + bh / 2, "30", 1); zona(x, by, bw, bh, Z_P_AVANCA); x -= 8; }
    x -= bw + 8;
    est_ret(cr, x, by, bw + 8, bh, 14); est_cor(cr, T.destaque, 1); cairo_fill(cr);
    if (sestado == S_TOCANDO) { if (ep) barras(x + (bw + 8) / 2, by + bh / 2, 12, "#ffffff"); else quadrado(x + (bw + 8) / 2, by + bh / 2, 11, "#ffffff"); }
    else if (sestado == S_CONECTANDO) { est_cor(cr, "#ffffff", 1); est_texto(cr, "…", x + (bw + 8) / 2, by + bh / 2 + 8, 24, 1, 1, bw); }
    else triangulo(x + (bw + 8) / 2 + 2, by + bh / 2, 13, "#ffffff");
    zona(x, by, bw + 8, bh, Z_P_TOCA);
    if (ep) { x -= bw + 8; est_ret(cr, x, by, bw, bh, 14); est_cor(cr, T.cartao, 1); cairo_fill(cr); seta_volta(x + bw / 2, by + bh / 2, "15", 0); zona(x, by, bw, bh, Z_P_VOLTA); }
    double tw = x - 26;
    est_cor(cr, T.barra_txt, 1); est_texto(cr, s_tit, 16, y + 32 * KF(), 15.5, 1, 0, tw);
    char s[200], a[24], b[24];
    if (sestado == S_ERRO || (sestado == S_PARADO && s_msg[0])) snprintf(s, sizeof s, "%s", s_msg);
    else if (sestado == S_CONECTANDO) snprintf(s, sizeof s, "%s", _("Conectando…"));
    else if (ep) { hms(s_posicao(), a, sizeof a); hms(s_dur, b, sizeof b); snprintf(s, sizeof s, "%s / %s%s", a, b, sestado == S_PAUSADO ? _(" · pausado") : ""); }
    else snprintf(s, sizeof s, "%s%s", sestado == S_TOCANDO ? _("Ao vivo") : _("Parado"), s_sub[0] ? " · " : ""), strncat(s, s_sub, sizeof s - strlen(s) - 1);
    est_cor(cr, sestado == S_ERRO ? "#ff9b8f" : T.barra_txt, 0.85); est_texto(cr, s, 16, y + 58 * KF(), 13, 0, 0, tw);
    if (ep && s_dur > 0 && sestado != S_ERRO) {   /* barrinha de progresso */
        double f = (double)s_posicao() / s_dur; if (f > 1) f = 1;
        if (f < 0) f = 0;
        est_cor(cr, "#ffffff", 0.2); cairo_rectangle(cr, 0, y, W, 4); cairo_fill(cr);
        est_cor(cr, T.destaque, 1); cairo_rectangle(cr, 0, y, W * f, 4); cairo_fill(cr);
    }
}
static const char *nome_estado(void) { static const char *n[] = {"parado", "conectando", "tocando", "pausado", "erro"}; return n[sestado]; }
static void publica(void) {
    if (!tu_estado_abre("RADIO_ESTADO")) return;
    FILE *f = tu_est_f;
    { int ox = 0, oy = 0; Window ch; if (d) XTranslateCoordinates(d, win, DefaultRootWindow(d), 0, 0, &ox, &oy, &ch); fprintf(f, "origem=%d %d\n", ox, oy); }
    static const char *ab[] = {"radios", "podcasts", "episodios"};
    fprintf(f, "mt_aberto=%d\nmt_sel=%d\n", est_mt.aberto, est_mt.tudo);
    fprintf(f, "aba=%s\nW=%d\nH=%d\nbusca=%s\nbuscando=%d\nitens=%d\npedindo=%d\naviso=%s\nteclado=%d\nrol=%.0f\n", ab[aba], W, H, busca, buscando, nit, pedindo, aviso, teclado_vis, rol);
    fprintf(f, "som=%s\nsom_tipo=%c\nsom_id=%s\nsom_titulo=%s\npos=%d\ndur=%d\nsom_pid=%d\nsom_msg=%s\npodcast=%s\n", nome_estado(), s_tipo ? s_tipo : '-', s_id, s_tit, s_posicao(), s_dur, (int)som.pid, s_msg, pod_id);
    for (int k = 0; k < nit; k++) fprintf(f, "item %d %c %s %s\n", Z_ITEM + k, it[k].tipo, it[k].tipo == 'b' ? "-" : it[k].id, it[k].t1);
    tu_estado_fecha();
}
static void desenha(void) {
    if (!cr) return;
    if (idioma_confere() && d) est_janela_app(d, win, _("Rádio e podcasts"), "radio");
    cairo_push_group(cr); zonas_limpa(); tema_carrega(); est_fundo(cr, W, H);
    desenha_topo(); desenha_lista(); desenha_player();
    if (buscando) est_mt_desenha(cr, W, H);
    cairo_pop_group_to_source(cr); cairo_paint(cr); cairo_surface_flush(sup); if (d) XFlush(d);
    publica();
}

/* ---------------------------------------------------------------- toques */
static void abre_busca(void) { est_mt.aberto = est_mt.tudo = 0; buscando = 1; busca[0] = 0; nit = 0; rol = 0; aviso[0] = 0; teclado(1); }
static void fecha_busca(void) { est_mt.aberto = est_mt.tudo = est_mt.tem = 0; teclado(0); buscando = 0; carrega(0); }
static void toque(int z) {
    if (est_mt.aberto) {   /* barra Copiar/Colar/Selecionar tudo do toque longo */
        char antes[sizeof busca]; snprintf(antes, sizeof antes, "%s", busca);
        est_mt_toque(z, d, win, busca, sizeof busca);
        if (strcmp(antes, busca)) { busca_pend = 1; t_busca = agora_s() + 0.9; }
        return;
    }
    if (z >= Z_ITEM && z < Z_ITEM + nit) {
        Item *x = &it[z - Z_ITEM];
        if (x->tipo == 'r') {
            if (s_id[0] && !strcmp(s_id, x->id) && (sestado == S_TOCANDO || sestado == S_CONECTANDO)) para();
            else inicia('r', x->id, x->t1, x->t2, 0, 0);
        } else if (x->tipo == 'p') { snprintf(pod_id, sizeof pod_id, "%s", x->id); snprintf(pod_nome, sizeof pod_nome, "%s", x->t1); aba = A_EPIS; carrega(1); }
        else if (x->tipo == 'e') {
            if (s_id[0] && !strcmp(s_id, x->id) && (sestado == S_TOCANDO || sestado == S_PAUSADO)) toca_pausa();
            else inicia('e', x->id, x->t1, pod_nome, x->dur, pos_le(x->id));
        } else if (x->tipo == 'b') { char c[340]; snprintf(c, sizeof c, "+ %s", x->url); teclado(0); buscando = 0; snprintf(aviso, sizeof aviso, "%s", _("Seguindo…")); pede("POST", "/info/podcasts", c, P_SEGUIR); }
        return;
    }
    switch (z) {
    case Z_ABA_R: if (aba != A_RADIOS) { aba = A_RADIOS; carrega(1); } break;
    case Z_ABA_P: if (aba != A_PODCASTS) { aba = A_PODCASTS; carrega(1); } break;
    case Z_BUSCAR: if (aba == A_EPIS) aba = A_PODCASTS; abre_busca(); break;
    case Z_CAMPO: teclado(1); break;
    case Z_VOLTAR: if (buscando) fecha_busca(); else { aba = A_PODCASTS; carrega(1); } break;
    case Z_ATUALIZA: carrega(1); break;
    case Z_DEIXAR: { char c[40]; snprintf(c, sizeof c, "- %s", pod_id); pede("POST", "/info/podcasts", c, P_DEIXAR); } break;
    case Z_P_TOCA: toca_pausa(); break;
    case Z_P_VOLTA: pula(-15); break;
    case Z_P_AVANCA: pula(30); break;
    }
}
static void tecla(XKeyEvent *k) {
    char b[16]; KeySym ks; XLookupString(k, b, sizeof b, &ks, NULL);
    if (!buscando) {
        if (ks == XK_Escape) { if (aba == A_EPIS) { aba = A_PODCASTS; carrega(1); } else sair = 1; }
        else if (ks == XK_space) toca_pausa();
        return;
    }
    size_t l = strlen(busca);
    if (est_tecla_colar(k)) est_mt_cola(d, win, busca, sizeof busca);
    else if (ks == XK_Escape) { if (est_mt.aberto) { est_mt.aberto = 0; return; } fecha_busca(); return; }
    else if (ks == XK_BackSpace) { if (!est_mt_substitui(busca) && l) busca[tu_ant(busca, (int)l)] = 0; }
    else if (ks == XK_Return || ks == XK_KP_Enter) { busca_pend = 0; faz_busca(); return; }
    else if (!(k->state & ControlMask)) { char u[8]; int n = tu_utf8_de_keysym(ks, u);
        if (n > 0) { if (est_mt_substitui(busca)) l = strlen(busca); if (l + n < sizeof busca - 1) { memcpy(busca + l, u, n); busca[l + n] = 0; } } }
    est_mt.aberto = 0;
    busca_pend = 1; t_busca = agora_s() + 0.9;
}
static void ao_sinal(int s) { (void)s; sair = 1; }
/* prévia sem X (F6, 24/12): RADIO_PNG=saida.png [RADIO_W/RADIO_H] [RADIO_TELA=0 rádios|1 episódios|2 busca]; dados fixos, sem rede */
static int previa(const char *png) {
    tema_carrega(); idioma_inicia("radio");
    if (getenv("RADIO_W")) W = atoi(getenv("RADIO_W"));
    if (getenv("RADIO_H")) H = atoi(getenv("RADIO_H"));
    int t = getenv("RADIO_TELA") ? atoi(getenv("RADIO_TELA")) : 0;
    static const char *R[][2] = {{"Rádio Jovem Pan FM São Paulo", "São Paulo, SP · MP3 128k"}, {"CBN Rio de Janeiro", "Rio de Janeiro, RJ · AAC"},
        {"Rádio Gaúcha", "Porto Alegre, RS · MP3"}, {"BandNews FM Belo Horizonte 89,5", "Belo Horizonte, MG · AAC+ 64k"}, {"Antena 1", "São Paulo · MP3"}};
    static const char *E[] = {"Episódio 245: como a inteligência artificial está mudando o trabalho no campo e na cidade", "Entrevista especial de fim de ano", "Resumo da semana"};
    if (t == 1) {
        aba = A_EPIS; snprintf(pod_id, sizeof pod_id, "p1"); snprintf(pod_nome, sizeof pod_nome, "Café da Manhã — o podcast diário de notícias");
        for (int i = 0; i < 3; i++) { Item *x = novo(); x->tipo = 'e'; snprintf(x->id, sizeof x->id, "e%d", i); snprintf(x->t1, sizeof x->t1, "%s", E[i]);
            x->data = time(NULL) - (i + 1) * 90000L; x->dur = 1800 + i * 600; x->pronto = i == 0; }
        s_tipo = 'e'; snprintf(s_id, sizeof s_id, "e0"); snprintf(s_tit, sizeof s_tit, "%s", E[0]); s_dur = 2400; s_pos0 = 754; sestado = S_PAUSADO;
    } else if (t == 2) {
        aba = A_PODCASTS; buscando = 1; snprintf(busca, sizeof busca, "ciência");
        for (int i = 0; i < 2; i++) { Item *x = novo(); x->tipo = 'b'; snprintf(x->url, sizeof x->url, "http://x/%d", i); snprintf(x->t1, sizeof x->t1, i ? "Ciência Suja" : "Dragões de Garagem — ciência para todos");
            snprintf(x->t2, sizeof x->t2, "%s", i ? "" : "Divulgação científica com bom humor"); }
    } else {
        for (int i = 0; i < 5; i++) { Item *x = novo(); x->tipo = 'r'; snprintf(x->id, sizeof x->id, "r%d", i); snprintf(x->t1, sizeof x->t1, "%s", R[i][0]); snprintf(x->t2, sizeof x->t2, "%s", R[i][1]); }
        s_tipo = 'r'; snprintf(s_id, sizeof s_id, "r1"); snprintf(s_tit, sizeof s_tit, "%s", R[1][0]); snprintf(s_sub, sizeof s_sub, "%s", R[1][1]); sestado = S_PARADO;
    }
    sup = cairo_image_surface_create(CAIRO_FORMAT_RGB24, W, H); cr = cairo_create(sup);
    desenha(); cairo_surface_write_to_png(sup, png); return 0;
}
int main(void) {
    EST_TEXTO_RESPONSIVO = 1;   /* F6 (24/12): rótulos com limite abreviam / "…" em vez de encolher sem fim */
    if (getenv("RADIO_PNG")) return previa(getenv("RADIO_PNG"));
    if (!(d = XOpenDisplay(NULL))) { fprintf(stderr, "radio: sem DISPLAY\n"); return 1; }
    tema_carrega();
    if (est_ja_aberto(d, "radio")) return 0;
    idioma_inicia("radio");
    struct sigaction sg; memset(&sg, 0, sizeof sg); sg.sa_handler = ao_sinal; sigaction(SIGTERM, &sg, NULL); sigaction(SIGINT, &sg, NULL); sigaction(SIGHUP, &sg, NULL);
    signal(SIGCHLD, SIG_IGN); signal(SIGPIPE, SIG_IGN);
    scr = DefaultScreen(d); W = DisplayWidth(d, scr); H = DisplayHeight(d, scr);
    win = XCreateSimpleWindow(d, RootWindow(d, scr), 0, 0, W, H, 0, 0, BlackPixel(d, scr));
    est_janela_app(d, win, _("Rádio e podcasts"), "radio");
    { long pid = getpid(); XChangeProperty(d, win, XInternAtom(d, "_NET_WM_PID", False), XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&pid, 1); }
    XSelectInput(d, win, ExposureMask | ButtonPressMask | ButtonReleaseMask | ButtonMotionMask | StructureNotifyMask | KeyPressMask);
    XMapRaised(d, win); est_mt_liga(d, win, desenha);
    sup = cairo_xlib_surface_create(d, win, DefaultVisual(d, scr), W, H); cr = cairo_create(sup);
    if (conf_le_int("radio_aba", 0) == 1) aba = A_PODCASTS;
    carrega(1);
    int alvo = -1, py0 = 0, arrastou = 0; double rol0 = 0; XEvent e; EstGesto gst = {0};
    while (!sair) {
        while (!XPending(d) && !sair) {
            fd_set fs; FD_ZERO(&fs); int xf = ConnectionNumber(d); FD_SET(xf, &fs); int mx = xf;
            if (pedindo && ped.fd > 0) { FD_SET(ped.fd, &fs); if (ped.fd > mx) mx = ped.fd; }
            if (som.fd > 0) { FD_SET(som.fd, &fs); if (som.fd > mx) mx = som.fd; }
            struct timeval tv, *ptv = NULL; double prazo = 1e9;
            if (sestado == S_TOCANDO || sestado == S_CONECTANDO) prazo = 1.0;   /* relógio do player */
            if (busca_pend) { double b = t_busca - agora_s(); if (b < prazo) prazo = b; }
            if (prazo < 1e8) { if (prazo < 0) prazo = 0; tv.tv_sec = (long)prazo; tv.tv_usec = (long)((prazo - (long)prazo) * 1e6); ptv = &tv; }
            int r = select(mx + 1, &fs, NULL, NULL, ptv);
            if (r < 0) continue;
            int muda = 0;
            if (pedindo && ped.fd > 0 && FD_ISSET(ped.fd, &fs) && info_recebe(&ped)) { chegou(); muda = 1; }
            if (som.fd > 0 && FD_ISSET(som.fd, &fs)) { som_evento(); muda = 1; }
            if (busca_pend && agora_s() >= t_busca) { busca_pend = 0; faz_busca(); muda = 1; }
            if (r == 0 && (sestado == S_TOCANDO || sestado == S_CONECTANDO)) {
                muda = 1;
                if (sestado == S_TOCANDO && agora_s() - ult_grava > 15) { ult_grava = agora_s(); guarda_pos(); }
            }
            if (muda) desenha();
        }
        if (sair) break;
        XNextEvent(d, &e);
        if (est_pediu_fechar(&e)) break;
        if (e.type == Expose && e.xexpose.count == 0) desenha();
        else if (e.type == ConfigureNotify && (e.xconfigure.width != W || e.xconfigure.height != H)) {
            W = e.xconfigure.width; H = e.xconfigure.height; cairo_xlib_surface_set_size(sup, W, H); desenha();
        } else if (e.type == KeyPress) { tecla(&e.xkey); desenha(); }
        else if (e.type == ButtonPress && (e.xbutton.button == 4 || e.xbutton.button == 5)) { rol += e.xbutton.button == 4 ? -70 : 70; desenha(); }
        else if (e.type == ButtonPress && e.xbutton.button == 3) {   /* toque longo (brisa-texto): seleção no campo de busca */
            if (buscando && zona_em(e.xbutton.x, e.xbutton.y) == Z_CAMPO && !est_mt.aberto) {
                teclado(1); est_mt_abre(e.xbutton.x, e.xbutton.y, 0); alvo = -2; desenha();
            }
        }
        else if (e.type == ButtonPress && e.xbutton.button == 1) {
            if (est_mt_aperta(e.xbutton.x, e.xbutton.y)) { alvo = -2; continue; }
            alvo = zona_em(e.xbutton.x, e.xbutton.y); py0 = e.xbutton.y; arrastou = 0; rol0 = rol;
            est_gesto_aperta(&gst, &e.xbutton);   /* 23/12 (NO6): toque × rolagem */
            if (alvo >= 0 && alvo != Z_LISTA) { est_realca(cr, sup, e.xbutton.x, e.xbutton.y); XFlush(d); }
        } else if (e.type == MotionNotify && alvo >= 0) {
            while (XCheckTypedWindowEvent(d, win, MotionNotify, &e)) ;
            est_gesto_move(&gst, e.xmotion.x, e.xmotion.y);
            int dy = e.xmotion.y - py0;
            if (!est_mt.aberto && (alvo == Z_LISTA || alvo >= Z_ITEM) && (arrastou || abs(dy) > 14)) { arrastou = 1; rol = rol0 - dy; desenha(); }
        } else if (e.type == ButtonRelease && e.xbutton.button == 1) {
            if (alvo == -2) { alvo = -1; desenha(); continue; }
            int z = zona_em(e.xbutton.x, e.xbutton.y);
            if (est_mt.aberto && !arrastou && alvo != -1) { toque(z); alvo = -1; desenha(); continue; }
            int gclique = est_gesto_clique(&gst, &e.xbutton);   /* item da lista: só toque curto e parado (est_toque_eh_clique) */
            if (!arrastou && alvo >= 0 && (alvo >= Z_ITEM ? gclique : z == alvo)) toque(alvo);
            alvo = -1; arrastou = 0; desenha();
        }
    }
    if (conf_le_int("radio_aba", 0) != (aba != A_RADIOS)) conf_grava("radio_aba", aba == A_RADIOS ? "0" : "1");
    para();
    if (teclado_vis) est_executa("teclado esconder");
    XDestroyWindow(d, win); XCloseDisplay(d);
    return 0;
}
