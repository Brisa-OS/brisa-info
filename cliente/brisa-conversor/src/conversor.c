/*
 * conversor — Brisa Conversor (C11 do docs/28, 21/12/2026, alfa 0.1): unidades e moedas.
 *   - unidades sem rede: comprimento, massa, temperatura, volume (com medidas de cozinha), área (hectare, alqueires),
 *     velocidade e dados; teclado numérico próprio na tela (sem teclado virtual);
 *   - moedas: câmbio do dia em reais pelo servidor Brisa Info (AwesomeAPI; reserva open.er-api), guardado para usar sem
 *     rede (mostra a data da cotação);
 *   - lembra a categoria e as unidades escolhidas (estacao.conf: conv_cat, conv_<cat>).
 * Leveza: nada roda em repouso; a cotação é pedida ao abrir Moedas se a guardada tiver mais de 1 h.
 * Teste: CONVERSOR_ESTADO=<arquivo> (estado + zonas; conversor-teste).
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

enum { Z_CAT = 1, Z_ATUALIZA, Z_VOLTAR, Z_DE, Z_PARA, Z_TROCA, Z_TECLA = 20, Z_OPC = 100 };
enum { T_CONV, T_CATS, T_UNID };
static int tela = T_CONV, escolhendo;   /* 0 = De, 1 = Para */

typedef struct { const char *nome, *sim; double f; } Unid;
#define MAXU 24
typedef struct { const char *id, *nome; int n; Unid u[MAXU]; } Cat;
static Cat CATS[] = {
    {"moedas", N_("Moedas"), 0, {{0}}},
    {"comprimento", N_("Comprimento"), 9, {{N_("milímetro"), "mm", 0.001}, {N_("centímetro"), "cm", 0.01}, {N_("metro"), "m", 1}, {N_("quilômetro"), "km", 1000},
        {N_("polegada"), "in", 0.0254}, {N_("pé"), "ft", 0.3048}, {N_("jarda"), "yd", 0.9144}, {N_("milha"), "mi", 1609.344}, {N_("milha náutica"), "nmi", 1852}}},
    {"massa", N_("Massa"), 7, {{N_("miligrama"), "mg", 1e-6}, {N_("grama"), "g", 0.001}, {N_("quilograma"), "kg", 1}, {N_("tonelada"), "t", 1000},
        {N_("onça"), "oz", 0.028349523125}, {N_("libra"), "lb", 0.45359237}, {N_("arroba"), "@", 15}}},
    {"temperatura", N_("Temperatura"), 3, {{N_("Celsius"), "°C", 0}, {N_("Fahrenheit"), "°F", 0}, {N_("Kelvin"), "K", 0}}},
    {"volume", N_("Volume"), 9, {{N_("mililitro"), "mL", 0.001}, {N_("litro"), "L", 1}, {N_("metro cúbico"), "m³", 1000}, {N_("colher de chá"), N_("c. chá"), 0.005},
        {N_("colher de sopa"), N_("c. sopa"), 0.015}, {N_("xícara"), N_("xíc."), 0.24}, {N_("onça fluida (EUA)"), "fl oz", 0.0295735295625},
        {N_("galão (EUA)"), "gal", 3.785411784}, {N_("galão (Reino Unido)"), "gal UK", 4.54609}}},
    {"area", N_("Área"), 8, {{N_("centímetro²"), "cm²", 1e-4}, {N_("metro²"), "m²", 1}, {N_("hectare"), "ha", 1e4}, {N_("quilômetro²"), "km²", 1e6},
        {N_("alqueire paulista"), N_("alq. SP"), 24200}, {N_("alqueire mineiro"), N_("alq. MG"), 48400}, {N_("acre"), "ac", 4046.8564224}, {N_("pé²"), "ft²", 0.09290304}}},
    {"velocidade", N_("Velocidade"), 4, {{N_("quilômetro por hora"), "km/h", 1 / 3.6}, {N_("metro por segundo"), "m/s", 1}, {N_("milha por hora"), "mph", 0.44704}, {N_("nó"), "kn", 1852.0 / 3600}}},
    {"dados", N_("Dados"), 9, {{N_("bit"), "bit", 0.125}, {N_("byte"), "B", 1}, {N_("quilobyte"), "KB", 1e3}, {N_("megabyte"), "MB", 1e6}, {N_("gigabyte"), "GB", 1e9},
        {N_("terabyte"), "TB", 1e12}, {N_("kibibyte"), "KiB", 1024}, {N_("mebibyte"), "MiB", 1048576}, {N_("gibibyte"), "GiB", 1073741824.0}}},
};
#define NCAT ((int)(sizeof CATS / sizeof CATS[0]))
static int cat = 1, ude[NCAT], upara[NCAT];
static char ent[24] = "1";

/* ---- moedas (valor em reais de 1 unidade) ---- */
typedef struct { char cod[8], nome[40]; double v, var; long quando; } Moeda;
static Moeda moe[24]; static int nmoe; static time_t cambio_t; static int cambio_offline;
static char nomes_moe[24][48], sims_moe[24][8];
static char aviso[160];
static InfoPed ped; static int pedindo;

static void monta_moedas(void) {
    Cat *c = &CATS[0]; c->n = 0;
    c->u[c->n++] = (Unid){N_("Real"), "BRL", 1};
    for (int i = 0; i < nmoe && c->n < MAXU; i++) {
        snprintf(nomes_moe[i], sizeof nomes_moe[i], "%s", moe[i].nome); snprintf(sims_moe[i], sizeof sims_moe[i], "%s", moe[i].cod);
        c->u[c->n++] = (Unid){nomes_moe[i], sims_moe[i], moe[i].v};
    }
}
static void interpreta_cambio(char *b) {
    nmoe = 0;
    for (char *l = strtok(b, "\n"); l && nmoe < 23; l = strtok(NULL, "\n")) {
        if (l[0] != 'm' || l[1] != '\t') continue;
        char *p = l + 2; Moeda *x = &moe[nmoe];
        snprintf(x->cod, sizeof x->cod, "%s", info_campo(&p)); snprintf(x->nome, sizeof x->nome, "%s", info_campo(&p));
        x->v = atof(info_campo(&p)); x->var = atof(info_campo(&p)); x->quando = atol(info_campo(&p));
        if (x->v > 0) nmoe++;
    }
    monta_moedas();
}
static void carrega_cambio(void) { char *b = info_cache_le("cambio", &cambio_t); if (b) { interpreta_cambio(b); free(b); cambio_offline = 1; } }
static void pede_cambio(void) {
    if (pedindo) return;
    if (info_conf()) { snprintf(aviso, sizeof aviso, "%s", _("Configure o servidor em /mnt/sd/info.conf")); return; }
    if (info_pede(&ped, "GET", "/info/cambio", NULL, 1) == 0) pedindo = 1;
}
static void chegou(void) {
    pedindo = 0;
    if (ped.cod == 200 && ped.n > 10) { info_cache_grava("cambio", ped.b, ped.n); interpreta_cambio(ped.b); cambio_t = time(NULL); cambio_offline = 0; aviso[0] = 0; }
    else { cambio_offline = 1; snprintf(aviso, sizeof aviso, "%s", ped.cod == 403 ? _("Token recusado (veja /mnt/sd/info.conf)") : _("Sem conexão: usando a última cotação guardada.")); }
}

/* ---------------------------------------------------------------- conta */
static int ponto_dec(void) { return !strcmp(idioma_atual(), "pt") ? ',' : '.'; }
static double valor_ent(void) { char b[32]; snprintf(b, sizeof b, "%s", ent); for (char *p = b; *p; p++) if (*p == ',') *p = '.'; return atof(b); }
static double converte(double v, int c, int a, int b) {
    if (a < 0 || b < 0 || a >= CATS[c].n || b >= CATS[c].n) return 0;
    if (!strcmp(CATS[c].id, "temperatura")) {
        double k = a == 0 ? v + 273.15 : a == 1 ? (v - 32) * 5 / 9 + 273.15 : v;
        return b == 0 ? k - 273.15 : b == 1 ? (k - 273.15) * 9 / 5 + 32 : k;
    }
    return v * CATS[c].u[a].f / CATS[c].u[b].f;
}
static void fmt(double v, char *o, size_t n) {   /* até 6 algarismos significativos, sem notação científica no comum */
    double a = fabs(v);
    if (a != 0 && (a >= 1e12 || a < 1e-6)) snprintf(o, n, "%.4g", v);
    else {
        int casas = a >= 1000 ? 2 : a >= 1 ? 4 : a >= 0.01 ? 6 : 8;
        snprintf(o, n, "%.*f", casas, v);
        if (strchr(o, '.')) { char *e = o + strlen(o) - 1; while (*e == '0') *e-- = 0; if (*e == '.') *e = 0; }
        if (!strcmp(o, "-0")) snprintf(o, n, "0");
    }
    for (char *p = o; *p; p++) if (*p == '.') *p = (char)ponto_dec();
}
static void guarda_unid(void) { char k[40], v[24]; snprintf(k, sizeof k, "conv_%s", CATS[cat].id); snprintf(v, sizeof v, "%d %d", ude[cat], upara[cat]); conf_grava(k, v); }
static void le_unid(void) {
    for (int c = 0; c < NCAT; c++) {
        char k[40]; snprintf(k, sizeof k, "conv_%s", CATS[c].id); const char *v = conf_le(k, "");
        int a = -1, b = -1;
        if (sscanf(v, "%d %d", &a, &b) != 2 || a < 0 || b < 0 || a >= MAXU || b >= MAXU) {
            if (!strcmp(CATS[c].id, "moedas")) { a = 1; b = 0; } else if (!strcmp(CATS[c].id, "comprimento")) { a = 5; b = 2; }
            else if (!strcmp(CATS[c].id, "temperatura")) { a = 1; b = 0; } else { a = 1; b = 2 < CATS[c].n ? 2 : 0; }
        }
        ude[c] = a; upara[c] = b;
    }
}
static void tecla_num(int k) {   /* '0'..'9', ',', 'b' (⌫), 'c' (limpar), 's' (sinal), 'z' (00) */
    size_t l = strlen(ent);
    if (k == 'b') { if (l) ent[l - 1] = 0; if (!ent[0] || !strcmp(ent, "-")) snprintf(ent, sizeof ent, "0"); return; }
    if (k == 'c') { snprintf(ent, sizeof ent, "0"); return; }
    if (k == 's') { if (ent[0] == '-') memmove(ent, ent + 1, l); else if (strcmp(ent, "0") && l + 1 < sizeof ent) { memmove(ent + 1, ent, l + 1); ent[0] = '-'; } return; }
    if (l >= 14) return;
    if (k == ',') { if (!strchr(ent, ',')) { ent[l] = ','; ent[l + 1] = 0; } return; }
    if (k == 'z') { if (strcmp(ent, "0") && strcmp(ent, "-0")) { tecla_num('0'); tecla_num('0'); } return; }
    if (!strcmp(ent, "0")) { ent[0] = (char)k; return; }
    if (!strcmp(ent, "-0")) { ent[1] = (char)k; return; }
    ent[l] = (char)k; ent[l + 1] = 0;
}

/* ---------------------------------------------------------------- desenho */
static const char *TECLAS[16] = {"7", "8", "9", "⌫", "4", "5", "6", "C", "1", "2", "3", "±", "0", "00", ",", "⇅"};
static const int TCOD[16] = {'7', '8', '9', 'b', '4', '5', '6', 'c', '1', '2', '3', 's', '0', 'z', ',', 't'};
static double m = 10;
/* F6 (24/12): número encolhe para caber (número não leva "…"; mesmos passos de 0,5 px do est_texto: a 100% sai igual) */
static double cabe(const char *s, double tam, int neg, double maxw) {
    double px = tam * EST_FONTE; while (px > 8 && est_mede_px(cr, s, px, neg) > maxw) px -= 0.5;
    return px / EST_FONTE;
}
static void cartao_valor(double x, double y, double w, double h, const char *rot, const char *val, int un, int z, int destaque) {
    est_cartao(cr, x, y, w, h, 0);
    if (destaque) { est_cor(cr, T.destaque, 1); cairo_set_line_width(cr, 2.5); est_ret(cr, x + 1.5, y + 1.5, w - 3, h - 3, 13); cairo_stroke(cr); }
    est_cor(cr, T.texto2, 1); est_texto(cr, rot, x + 16, y + 24, 13, 0, 0, w * 0.4);
    double bw = w * 0.42 < 200 ? w * 0.42 : 200, bx = x + w - bw - 10, by = y + 10, bh = h - 20 < 64 ? h - 20 : 64;
    Unid *u = &CATS[cat].u[un];
    est_ret(cr, bx, by, bw, bh, 12); est_cor(cr, T.lateral, 1); cairo_fill(cr);
    est_cor(cr, T.texto, 1); est_texto(cr, _(u->sim), bx + bw / 2, by + bh / 2 - 1, 17, 1, 1, bw - 16);
    est_cor(cr, T.texto2, 1); est_texto(cr, _(u->nome), bx + bw / 2, by + bh / 2 + 17, 11.5, 0, 1, bw - 12);
    zona(bx, by, bw, bh, z);
    est_cor(cr, T.texto, 1); est_texto(cr, val, x + 16, y + h - 18, cabe(val, 34, 1, bx - x - 26), 1, 0, bx - x - 26);
}
static void desenha_conv(void) {
    double y0 = 52 + 16 + 8; int pais = W > H;
    double dw = pais ? W * 0.52 : W - 2 * m, kx = pais ? m + dw + m : m, kw = pais ? W - kx - m : W - 2 * m;
    double ch = pais ? (H - y0 - m - 50) / 2 : 116, ky = pais ? y0 : y0 + 2 * ch + 50 + m, kh = H - ky - m;
    if (CATS[cat].n == 0) {
        est_cor(cr, T.texto2, 1); est_texto(cr, pedindo ? _("Buscando a cotação…") : aviso[0] ? aviso : _("Sem cotação ainda."), W / 2.0, y0 + 80, 16, 0, 1, W - 40);
        return;
    }
    char sv[40], sr[48]; snprintf(sv, sizeof sv, "%s", ent); for (char *p = sv; *p; p++) if (*p == ',') *p = (char)ponto_dec();
    double r = converte(valor_ent(), cat, ude[cat], upara[cat]); fmt(r, sr, sizeof sr);
    cartao_valor(m, y0, dw, ch, _("De"), sv, ude[cat], Z_DE, 1);
    cartao_valor(m, y0 + ch + 50, dw, ch, _("Para"), sr, upara[cat], Z_PARA, 0);
    /* ⇅ entre os dois e a linha de referência */
    double tx = m + 8, ty = y0 + ch + 3;
    est_ret(cr, tx, ty, 56, 44, 12); est_cor(cr, T.destaque, 1); cairo_fill(cr); est_cor(cr, "#ffffff", 1); est_texto(cr, "⇅", tx + 28, ty + 30, 22, 1, 1, 50);
    zona(tx, ty, 56, 44, Z_TROCA);
    char um[48], ref[160]; fmt(converte(1, cat, ude[cat], upara[cat]), um, sizeof um);
    snprintf(ref, sizeof ref, "1 %s = %s %s", _(CATS[cat].u[ude[cat]].sim), um, _(CATS[cat].u[upara[cat]].sim));
    if (!strcmp(CATS[cat].id, "moedas")) {
        char q[40]; info_quando(cambio_t, q, sizeof q);
        char t2[120]; snprintf(t2, sizeof t2, cambio_offline ? _(" · cotação guardada (%s)") : _(" · cotação %s"), q); strncat(ref, t2, sizeof ref - strlen(ref) - 1);
    }
    est_cor(cr, aviso[0] ? T.perigo : T.texto2, 1); est_texto(cr, pedindo ? _("Atualizando a cotação…") : aviso[0] ? aviso : ref, tx + 68, ty + 28, 13, 0, 0, dw - 80);
    /* teclado numérico */
    double gw = kw / 4, gh = kh / 4;
    for (int i = 0; i < 16; i++) {
        double x = kx + (i % 4) * gw, y = ky + (i / 4) * gh;
        int esp = i % 4 == 3;
        est_ret(cr, x + 3, y + 3, gw - 6, gh - 6, 12);
        est_cor(cr, i == 15 ? T.destaque : esp ? T.lateral : T.cartao, 1); cairo_fill(cr);
        const char *rot = i == 14 ? (ponto_dec() == ',' ? "," : ".") : TECLAS[i];
        est_cor(cr, i == 15 ? "#ffffff" : i == 7 ? T.perigo : T.texto, 1); est_texto(cr, rot, x + gw / 2, y + gh / 2 + 9, 24, 1, 1, gw - 12);
        zona(x + 3, y + 3, gw - 6, gh - 6, Z_TECLA + i);
    }
}
static void desenha_lista_opc(int n, const char *(*rot)(int), const char *(*sub)(int), int sel) {
    double y0 = 52 + 16 + 8; int col = W > H ? 3 : 2; double cw = (W - m * (col + 1)) / col, kf = EST_FONTE > 1 ? EST_FONTE : 1, ih = 62 * kf;
    int linhas = (n + col - 1) / col; if (y0 + linhas * ih > H) ih = (H - y0) / linhas;
    for (int i = 0; i < n; i++) {
        double x = m + (i % col) * (cw + m), y = y0 + (i / col) * ih;
        est_cartao(cr, x, y, cw, ih - 8, i == sel);
        est_cor(cr, i == sel ? T.destaque : T.texto, 1);
        const char *s = sub ? sub(i) : NULL;
        est_texto(cr, rot(i), x + 14, y + (s ? (ih - 8) / 2 - 2 : (ih - 8) / 2 + 6), 15.5, 1, 0, cw - 28);
        if (s) { est_cor(cr, T.texto2, 1); est_texto(cr, s, x + 14, y + (ih - 8) / 2 + 16, 12, 0, 0, cw - 28); }
        zona(x, y, cw, ih - 8, Z_OPC + i);
    }
}
static const char *rot_cat(int i) { return _(CATS[i].nome); }
static const char *rot_un(int i) { return _(CATS[cat].u[i].nome); }
static const char *sub_un(int i) { return _(CATS[cat].u[i].sim); }
static void desenha_topo(void) {
    double bh = 52, y = 8;
    est_cor(cr, T.barra, 1); cairo_rectangle(cr, 0, 0, W, bh + 16); cairo_fill(cr);
    if (tela != T_CONV) {
        est_pilula(cr, m, y, 120, bh, _("‹ Voltar"), "#ffffff", 1, 16); zona(m, y, 120, bh, Z_VOLTAR);
        est_cor(cr, T.barra_txt, 1);
        est_texto(cr, tela == T_CATS ? _("O que converter?") : escolhendo ? _("Converter para") : _("Converter de"), m + 136, y + bh / 2 + 7, 18, 1, 0, W - 160);
        return;
    }
    int moedas = !strcmp(CATS[cat].id, "moedas");
    double fw = W - 2 * m - (moedas ? 68 : 0);
    est_ret(cr, m, y, fw, bh, 14); est_cor(cr, T.lateral, 1); cairo_fill(cr);
    char t[80]; snprintf(t, sizeof t, "%s ▾", _(CATS[cat].nome));
    est_cor(cr, T.texto, 1); est_texto(cr, t, m + 18, y + bh / 2 + 7, 18, 1, 0, fw - 30); zona(m, y, fw, bh, Z_CAT);
    if (moedas) { double x = W - m - 60; est_ret(cr, x, y, 60, bh, 14); est_cor(cr, T.destaque, pedindo ? 0.5 : 1); cairo_fill(cr);
        est_glifo(cr, "setas", x + 30, y + bh / 2, 24, "#ffffff", 1); zona(x, y, 60, bh, Z_ATUALIZA); }
}
static void publica(void) {
    if (!tu_estado_abre("CONVERSOR_ESTADO")) return;
    FILE *f = tu_est_f;
    { int ox = 0, oy = 0; Window ch; if (d) XTranslateCoordinates(d, win, DefaultRootWindow(d), 0, 0, &ox, &oy, &ch); fprintf(f, "origem=%d %d\n", ox, oy); }
    static const char *tn[] = {"conv", "categorias", "unidades"};
    char sr[48] = ""; if (CATS[cat].n) fmt(converte(valor_ent(), cat, ude[cat], upara[cat]), sr, sizeof sr);
    fprintf(f, "tela=%s\nW=%d\nH=%d\ncat=%s\nde=%s\npara=%s\nentrada=%s\nresultado=%s\nmoedas=%d\ncambio_offline=%d\npedindo=%d\naviso=%s\n",
            tn[tela], W, H, CATS[cat].id, CATS[cat].n ? CATS[cat].u[ude[cat]].sim : "", CATS[cat].n ? CATS[cat].u[upara[cat]].sim : "", ent, sr, nmoe, cambio_offline, pedindo, aviso);
    for (int i = 0; i < NCAT; i++) fprintf(f, "catz %d %s\n", Z_OPC + i, CATS[i].id);
    for (int i = 0; i < CATS[cat].n; i++) fprintf(f, "unz %d %s\n", Z_OPC + i, CATS[cat].u[i].sim);
    tu_estado_fecha();
}
static void desenha(void) {
    if (!cr) return;
    if (idioma_confere() && d) est_janela_app(d, win, _("Conversor"), "conversor");
    cairo_push_group(cr); zonas_limpa(); tema_carrega(); est_fundo(cr, W, H);
    desenha_topo();
    if (tela == T_CATS) desenha_lista_opc(NCAT, rot_cat, NULL, cat);
    else if (tela == T_UNID) desenha_lista_opc(CATS[cat].n, rot_un, sub_un, escolhendo ? upara[cat] : ude[cat]);
    else desenha_conv();
    cairo_pop_group_to_source(cr); cairo_paint(cr); cairo_surface_flush(sup); if (d) XFlush(d);
    publica();
}

/* ---------------------------------------------------------------- toques */
static void entra_cat(int c) {
    cat = c; char v[8]; snprintf(v, sizeof v, "%d", c); if (strcmp(conf_le("conv_cat", ""), v)) conf_grava("conv_cat", v);
    if (!strcmp(CATS[c].id, "moedas") && (!nmoe || time(NULL) - cambio_t > 3600)) pede_cambio();
    if (ude[cat] >= CATS[cat].n) ude[cat] = CATS[cat].n > 1 ? 1 : 0;
    if (upara[cat] >= CATS[cat].n) upara[cat] = 0;
}
static void toque(int z) {
    if (tela == T_CATS && z >= Z_OPC && z < Z_OPC + NCAT) { entra_cat(z - Z_OPC); tela = T_CONV; return; }
    if (tela == T_UNID && z >= Z_OPC && z < Z_OPC + CATS[cat].n) { if (escolhendo) upara[cat] = z - Z_OPC; else ude[cat] = z - Z_OPC; guarda_unid(); tela = T_CONV; return; }
    if (z >= Z_TECLA && z < Z_TECLA + 16) {
        int k = TCOD[z - Z_TECLA];
        if (k == 't') { int a = ude[cat]; ude[cat] = upara[cat]; upara[cat] = a; guarda_unid(); } else tecla_num(k);
        return;
    }
    switch (z) {
    case Z_CAT: tela = T_CATS; break;
    case Z_VOLTAR: tela = T_CONV; break;
    case Z_ATUALIZA: pede_cambio(); break;
    case Z_DE: escolhendo = 0; tela = T_UNID; break;
    case Z_PARA: escolhendo = 1; tela = T_UNID; break;
    case Z_TROCA: { int a = ude[cat]; ude[cat] = upara[cat]; upara[cat] = a; guarda_unid(); } break;
    }
}
static void ao_sinal(int s) { (void)s; sair = 1; }
/* prévia sem X (F6, 24/12): CONVERSOR_PNG=saida.png [CONVERSOR_W/_H] [CONVERSOR_TELA=0 comprimento|1 categorias|2 unidades|3 moedas] */
static int previa(const char *png) {
    tema_carrega(); idioma_inicia("conversor");
    if (getenv("CONVERSOR_W")) W = atoi(getenv("CONVERSOR_W"));
    if (getenv("CONVERSOR_H")) H = atoi(getenv("CONVERSOR_H"));
    sup = cairo_image_surface_create(CAIRO_FORMAT_RGB24, W, H); cr = cairo_create(sup);
    int t = getenv("CONVERSOR_TELA") ? atoi(getenv("CONVERSOR_TELA")) : 0;
    for (int c = 0; c < NCAT; c++) { ude[c] = 1; upara[c] = CATS[c].n > 2 ? 2 : 0; }
    snprintf(ent, sizeof ent, "1234,5");
    cat = 4;   /* volume: nomes longos (galão do Reino Unido) */
    ude[4] = 8; upara[4] = 4;
    if (t == 1) tela = T_CATS;
    else if (t == 2) tela = T_UNID;
    else if (t == 3) {
        char b[] = "m\tUSD\tDólar americano\t5.4321\t0.3\t0\nm\tEUR\tEuro\t5.9876\t-0.1\t0\nm\tARS\tPeso argentino\t0.0054\t0\t0\n";
        interpreta_cambio(b); cambio_t = time(NULL) - 7200; cambio_offline = 1; cat = 0; ude[0] = 1; upara[0] = 0;
    }
    desenha(); cairo_surface_write_to_png(sup, png); return 0;
}
int main(void) {
    EST_TEXTO_RESPONSIVO = 1;   /* F6 (24/12): rótulos com limite abreviam / "…" em vez de encolher sem fim */
    if (getenv("CONVERSOR_PNG")) return previa(getenv("CONVERSOR_PNG"));
    if (!(d = XOpenDisplay(NULL))) { fprintf(stderr, "conversor: sem DISPLAY\n"); return 1; }
    tema_carrega();
    if (est_ja_aberto(d, "conversor")) return 0;
    idioma_inicia("conversor");
    struct sigaction sg; memset(&sg, 0, sizeof sg); sg.sa_handler = ao_sinal; sigaction(SIGTERM, &sg, NULL); sigaction(SIGINT, &sg, NULL); sigaction(SIGHUP, &sg, NULL);
    signal(SIGCHLD, SIG_IGN); signal(SIGPIPE, SIG_IGN);
    scr = DefaultScreen(d); W = DisplayWidth(d, scr); H = DisplayHeight(d, scr);
    win = XCreateSimpleWindow(d, RootWindow(d, scr), 0, 0, W, H, 0, 0, BlackPixel(d, scr));
    est_janela_app(d, win, _("Conversor"), "conversor");
    { long pid = getpid(); XChangeProperty(d, win, XInternAtom(d, "_NET_WM_PID", False), XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&pid, 1); }
    XSelectInput(d, win, ExposureMask | ButtonPressMask | ButtonReleaseMask | StructureNotifyMask | KeyPressMask);
    XMapRaised(d, win);
    sup = cairo_xlib_surface_create(d, win, DefaultVisual(d, scr), W, H); cr = cairo_create(sup);
    carrega_cambio(); le_unid();
    const char *cc = conf_le("conv_cat", ""); int c0 = cc[0] ? atoi(cc) : 1; entra_cat(c0 >= 0 && c0 < NCAT ? c0 : 1);
    int alvo = -1; XEvent e;
    while (!sair) {
        while (!XPending(d) && !sair) {
            fd_set fs; FD_ZERO(&fs); int xf = ConnectionNumber(d); FD_SET(xf, &fs); int mx = xf;
            if (pedindo && ped.fd > 0) { FD_SET(ped.fd, &fs); if (ped.fd > mx) mx = ped.fd; }
            if (select(mx + 1, &fs, NULL, NULL, NULL) < 0) continue;
            if (pedindo && ped.fd > 0 && FD_ISSET(ped.fd, &fs) && info_recebe(&ped)) { chegou(); desenha(); }
        }
        if (sair) break;
        XNextEvent(d, &e);
        if (est_pediu_fechar(&e)) break;
        if (e.type == Expose && e.xexpose.count == 0) desenha();
        else if (e.type == ConfigureNotify && (e.xconfigure.width != W || e.xconfigure.height != H)) {
            W = e.xconfigure.width; H = e.xconfigure.height; cairo_xlib_surface_set_size(sup, W, H); desenha();
        } else if (e.type == KeyPress) {
            char b[8]; KeySym ks; XLookupString(&e.xkey, b, sizeof b, &ks, NULL);
            if (ks == XK_Escape) { if (tela != T_CONV) tela = T_CONV; else break; }
            else if (tela == T_CONV) {
                if (ks >= XK_0 && ks <= XK_9) tecla_num('0' + (int)(ks - XK_0));
                else if (ks >= XK_KP_0 && ks <= XK_KP_9) tecla_num('0' + (int)(ks - XK_KP_0));
                else if (ks == XK_comma || ks == XK_period || ks == XK_KP_Decimal || ks == XK_KP_Separator) tecla_num(',');
                else if (ks == XK_BackSpace) tecla_num('b');
                else if (ks == XK_Delete) tecla_num('c');
                else if (ks == XK_minus || ks == XK_KP_Subtract) tecla_num('s');
            }
            desenha();
        } else if (e.type == ButtonPress && e.xbutton.button == 1) {
            alvo = zona_em(e.xbutton.x, e.xbutton.y);
            if (alvo >= 0) { est_realca(cr, sup, e.xbutton.x, e.xbutton.y); XFlush(d); }
        } else if (e.type == ButtonRelease && e.xbutton.button == 1) {
            int z = zona_em(e.xbutton.x, e.xbutton.y);
            if (alvo >= 0 && z == alvo) toque(alvo);
            alvo = -1; desenha();
        }
    }
    XDestroyWindow(d, win); XCloseDisplay(d);
    return 0;
}
