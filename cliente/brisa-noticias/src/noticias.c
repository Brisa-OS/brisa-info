/*
 * noticias — Brisa Notícias (C10 do docs/28, 21/12/2026, alfa 0.1): manchetes leves sem abrir o navegador.
 *   - o servidor Brisa Info junta os feeds RSS (G1, Folha, BBC Brasil, Agência Brasil, UOL, CNN, Estadão, DW, ge,
 *     Tecnoblog...; lista configurável no servidor), limpa o HTML e manda só título + resumo em texto;
 *   - lista com título em negrito e resumo; tocar abre a notícia em texto grande; A− / A+ mudam o tamanho (fica guardado);
 *   - fonte: "Todas" (misturadas, mais novas primeiro) ou uma só; sem rede mostra a última lista guardada.
 *   - 0.2 (22/12): escolher as fontes no próprio app: em "Fontes", ✓ marca quais entram em "Todas" (guardado em
 *     noticias_marcadas; o servidor 0.2 filtra com &s=); tocar no nome mostra só aquela; a lista de fontes rola.
 * Leveza: nada roda em repouso; quebra de linhas calculada só quando a lista, a largura ou o tamanho mudam.
 * Teste: NOTICIAS_ESTADO=<arquivo> (estado + zonas; noticias-teste).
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

enum { Z_FONTE = 1, Z_MENOS, Z_MAIS, Z_ATUALIZA, Z_VOLTAR, Z_LISTA = 90, Z_ITEM = 100, Z_FON = 400, Z_MARCA = 600 };
enum { T_LISTA, T_LER, T_FONTES };
static int tela = T_LISTA;

typedef struct { char fonte[16]; long data; char *tit, *res; double h; } Noticia;
static Noticia *nt; static int nn; static char *buf_nt;
typedef struct { char id[16], nome[64]; } Fonte;
static Fonte fon[40]; static int nfon;
static char fonte[16] = "todas";
static char marcadas[400];   /* ids separados por vírgula das fontes que entram em "Todas"; vazio = todas */
static double rol_fon; static int marcas_mudaram;
static double esc = 1.0, rol, rol_ler, alt_ler;
static int lendo = -1, lay_ok;
static double lay_w, lay_esc;
static char aviso[200]; static time_t quando; static int offline;
static InfoPed ped; static int pedindo; enum { P_NOT = 1, P_FEEDS };

static int marcada(const char *id) {
    if (!marcadas[0]) return 1;
    size_t l = strlen(id); const char *p = marcadas;
    while ((p = strstr(p, id))) { if ((p == marcadas || p[-1] == ',') && (p[l] == ',' || !p[l])) return 1; p += l; }
    return 0;
}
static int n_marcadas(void) { int n = 0; for (int i = 0; i < nfon; i++) n += marcada(fon[i].id); return n; }
static void alterna_marca(int i) {   /* i = índice em fon[]; nunca deixa zero fontes marcadas */
    int quer[40]; for (int k = 0; k < nfon; k++) quer[k] = marcada(fon[k].id);
    quer[i] = !quer[i];
    int n = 0; for (int k = 0; k < nfon; k++) n += quer[k];
    if (!n) return;
    char o[400] = "";
    if (n < nfon) for (int k = 0; k < nfon; k++) if (quer[k] && strlen(o) + strlen(fon[k].id) + 2 < sizeof o) { if (o[0]) strcat(o, ","); strcat(o, fon[k].id); }
    snprintf(marcadas, sizeof marcadas, "%s", o); conf_grava("noticias_marcadas", marcadas[0] ? marcadas : "todas");
    marcas_mudaram = 1;
}
static const char *nome_fonte(const char *id) {
    for (int i = 0; i < nfon; i++) if (!strcmp(fon[i].id, id)) return fon[i].nome;
    return id;
}
static void interpreta_feeds(char *b) {
    nfon = 0;
    for (char *l = strtok(b, "\n"); l && nfon < 40; l = strtok(NULL, "\n")) {
        if (l[0] != 'f' || l[1] != '\t') continue;
        char *p = l + 2; snprintf(fon[nfon].id, sizeof fon[nfon].id, "%s", info_campo(&p)); snprintf(fon[nfon].nome, sizeof fon[nfon].nome, "%s", info_campo(&p)); nfon++;
    }
}
static void interpreta(const char *b) {
    free(buf_nt); buf_nt = strdup(b); nn = 0;
    int cap = 1; for (const char *s = b; *s; s++) if (*s == '\n') cap++;
    nt = realloc(nt, sizeof *nt * cap);
    for (char *l = strtok(buf_nt, "\n"); l; l = strtok(NULL, "\n")) {
        if (l[0] != 'n' || l[1] != '\t') continue;
        char *p = l + 2; Noticia *x = &nt[nn];
        snprintf(x->fonte, sizeof x->fonte, "%s", info_campo(&p)); x->data = atol(info_campo(&p)); x->tit = info_campo(&p); x->res = info_campo(&p);
        if (x->tit[0]) nn++;
    }
    lay_ok = 0;
}
static void cache_nome(char *o, size_t n) { snprintf(o, n, "noticias-%s", fonte); }
static void carrega_cache(void) {
    char cn[64]; cache_nome(cn, sizeof cn); char *b = info_cache_le(cn, &quando);
    if (b) { interpreta(b); free(b); offline = 1; } else nn = 0;
    b = info_cache_le("noticias-fontes", NULL); if (b) { interpreta_feeds(b); free(b); }
}
static void pede(void) {
    if (pedindo && ped.fd > 0) { close(ped.fd); ped.fd = 0; }
    pedindo = 0;
    if (info_conf()) { snprintf(aviso, sizeof aviso, "%s", _("Configure o servidor em /mnt/sd/info.conf")); return; }
    char cam[600]; snprintf(cam, sizeof cam, "/info/noticias?f=%s&n=50%s%s", fonte, !strcmp(fonte, "todas") && marcadas[0] ? "&s=" : "",
                            !strcmp(fonte, "todas") ? marcadas : "");
    if (info_pede(&ped, "GET", cam, NULL, P_NOT) == 0) { pedindo = 1; aviso[0] = 0; }
}
static void pede_feeds(void) {
    if (pedindo || info_conf()) return;
    if (info_pede(&ped, "GET", "/info/feeds", NULL, P_FEEDS) == 0) pedindo = 1;
}
static void chegou(void) {
    pedindo = 0;
    if (ped.tag == P_FEEDS) { if (ped.cod == 200) { info_cache_grava("noticias-fontes", ped.b, ped.n); interpreta_feeds(ped.b); } return; }
    if (ped.cod == 200 && ped.n > 0) {
        char cn[64]; cache_nome(cn, sizeof cn); info_cache_grava(cn, ped.b, ped.n);
        interpreta(ped.b); quando = time(NULL); offline = 0; rol = 0; aviso[0] = 0;
        if (!nfon) pede_feeds();
    } else {
        offline = 1;
        snprintf(aviso, sizeof aviso, "%s", ped.cod == 403 ? _("Token recusado (veja /mnt/sd/info.conf)") : ped.cod < 0 ? _("Sem conexão com o servidor.") : _("O servidor não conseguiu as notícias agora."));
    }
}

/* ---------------------------------------------------------------- desenho */
#define TT (17 * esc)
#define TR (13.5 * esc)
static double m = 10;
static void layout(void) {   /* altura de cada cartão (título até 3 linhas + meta + resumo até 2 linhas) */
    if (lay_ok && lay_w == W && lay_esc == esc) return;
    double tw = W - 2 * m - 32;
    for (int i = 0; i < nn; i++) {
        int lt = info_quebra(cr, nt[i].tit, 0, 0, TT, 1, tw, TT * 1.3, 3, 0);
        int lr = nt[i].res[0] ? info_quebra(cr, nt[i].res, 0, 0, TR, 0, tw, TR * 1.35, 2, 0) : 0;
        nt[i].h = 16 + lt * TT * 1.3 * EST_FONTE + 22 * esc * EST_FONTE + lr * TR * 1.35 * EST_FONTE + 14;
    }
    lay_ok = 1; lay_w = W; lay_esc = esc;
}
static void desenha_topo(void) {
    double bh = 52, y = 8;
    est_cor(cr, T.barra, 1); cairo_rectangle(cr, 0, 0, W, bh + 16); cairo_fill(cr);
    if (tela != T_LISTA) {
        est_pilula(cr, m, y, 120, bh, _("‹ Voltar"), "#ffffff", 1, 16); zona(m, y, 120, bh, Z_VOLTAR);
        if (tela == T_FONTES) { est_cor(cr, T.barra_txt, 1); est_texto(cr, _("Escolha a fonte"), m + 136, y + bh / 2 + 7, 18, 1, 0, W - 160); return; }
    } else {
        double fw = W - 2 * m - 3 * 60 - 3 * 8;
        est_ret(cr, m, y, fw, bh, 14); est_cor(cr, T.lateral, 1); cairo_fill(cr);
        est_glifo(cr, "documento", m + 26, y + bh / 2, 22, T.texto2, 1);
        char t[120]; snprintf(t, sizeof t, "%s ▾", strcmp(fonte, "todas") ? nome_fonte(fonte) : _("Todas as fontes"));
        est_cor(cr, T.texto, 1); est_texto(cr, t, m + 46, y + bh / 2 + 7, 17, 1, 0, fw - 58);
        zona(m, y, fw, bh, Z_FONTE);
    }
    double x = W - m - 60;
    est_ret(cr, x, y, 60, bh, 14); est_cor(cr, T.destaque, pedindo ? 0.5 : 1); cairo_fill(cr);
    est_glifo(cr, "setas", x + 30, y + bh / 2, 24, "#ffffff", 1); zona(x, y, 60, bh, Z_ATUALIZA);
    x -= 68; est_ret(cr, x, y, 60, bh, 14); est_cor(cr, T.lateral, 1); cairo_fill(cr); est_cor(cr, T.texto, esc < 1.75 ? 1 : 0.35);
    est_texto(cr, "A+", x + 30, y + bh / 2 + 8, 20, 1, 1, 56); zona(x, y, 60, bh, Z_MAIS);
    x -= 68; est_ret(cr, x, y, 60, bh, 14); est_cor(cr, T.lateral, 1); cairo_fill(cr); est_cor(cr, T.texto, esc > 0.85 ? 1 : 0.35);
    est_texto(cr, "A−", x + 30, y + bh / 2 + 7, 15, 1, 1, 56); zona(x, y, 60, bh, Z_MENOS);
}
static void desenha_lista(void) {
    double y0 = 52 + 16 + 8, area = H - y0;
    layout();
    double tot = 0; for (int i = 0; i < nn; i++) tot += nt[i].h + 8;
    double rodape = 40; double maxr = tot + rodape - area; if (maxr < 0) maxr = 0;
    if (rol > maxr) rol = maxr;
    if (rol < 0) rol = 0;
    cairo_save(cr); cairo_rectangle(cr, 0, y0, W, area); cairo_clip(cr);
    zona(0, y0, W, area, Z_LISTA);
    if (!nn) { est_cor(cr, T.texto2, 1); est_texto(cr, pedindo ? _("Buscando as notícias…") : aviso[0] ? aviso : _("Nenhuma notícia."), W / 2.0, y0 + 60, 16, 0, 1, W - 40); }
    double y = y0 - rol, tw = W - 2 * m - 32;
    for (int i = 0; i < nn; i++) {
        Noticia *x = &nt[i]; double h = x->h;
        if (y + h >= y0 && y <= y0 + area) {
            est_cartao(cr, m, y, W - 2 * m, h, 0);
            est_cor(cr, T.texto, 1); double by = y + 14 + TT * EST_FONTE;
            int lt = info_quebra(cr, x->tit, m + 16, by, TT, 1, tw, TT * 1.3 * EST_FONTE, 3, 1);
            double my = by + (lt - 1) * TT * 1.3 * EST_FONTE + 22 * esc * EST_FONTE;
            char q[40], meta[120]; info_quando(x->data, q, sizeof q); snprintf(meta, sizeof meta, "%s · %s", nome_fonte(x->fonte), q);
            est_cor(cr, T.destaque, 1); est_texto(cr, meta, m + 16, my, 12 * esc, 1, 0, tw);
            if (x->res[0]) { est_cor(cr, T.texto2, 1); info_quebra(cr, x->res, m + 16, my + TR * 1.35 * EST_FONTE + 2, TR, 0, tw, TR * 1.35 * EST_FONTE, 2, 1); }
            double a = y > y0 ? y : y0, b = y + h < y0 + area ? y + h : y0 + area;
            if (b - a >= 30) zona(m, a, W - 2 * m, b - a, Z_ITEM + i);
        }
        y += h + 8;
    }
    if (nn) {
        char q[40], t[120]; info_quando(quando, q, sizeof q);
        snprintf(t, sizeof t, offline ? _("Sem rede · lista de %s") : _("Atualizado %s"), q);
        est_cor(cr, offline ? T.perigo : T.texto2, 1); est_texto(cr, pedindo ? _("Atualizando…") : aviso[0] ? aviso : t, W / 2.0, y + 22, 13, 0, 1, W - 40);
    }
    cairo_restore(cr);
}
static void desenha_ler(void) {
    if (lendo < 0 || lendo >= nn) return;
    Noticia *x = &nt[lendo];
    double y0 = 52 + 16 + 8, area = H - y0, tw = W - 2 * m - 40, tt = 23 * esc, tr = 18.5 * esc;
    int lt = info_quebra(cr, x->tit, 0, 0, tt, 1, tw, tt * 1.3 * EST_FONTE, 20, 0);
    int lr = info_quebra(cr, x->res, 0, 0, tr, 0, tw, tr * 1.5 * EST_FONTE, 200, 0);
    alt_ler = 20 + lt * tt * 1.3 * EST_FONTE + 40 * esc + lr * tr * 1.5 * EST_FONTE + 30;
    double maxr = alt_ler - area + 10; if (maxr < 0) maxr = 0;
    if (rol_ler > maxr) rol_ler = maxr;
    if (rol_ler < 0) rol_ler = 0;
    cairo_save(cr); cairo_rectangle(cr, 0, y0, W, area); cairo_clip(cr);
    zona(0, y0, W, area, Z_LISTA);
    double y = y0 - rol_ler;
    est_cartao(cr, m, y, W - 2 * m, alt_ler > area - 10 ? alt_ler : area - 10, 0);
    double by = y + 20 + tt * EST_FONTE;
    est_cor(cr, T.texto, 1); info_quebra(cr, x->tit, m + 20, by, tt, 1, tw, tt * 1.3 * EST_FONTE, 20, 1);
    double my = by + (lt - 1) * tt * 1.3 * EST_FONTE + 30 * esc;
    char q[40], meta[120]; info_quando(x->data, q, sizeof q); snprintf(meta, sizeof meta, "%s · %s", nome_fonte(x->fonte), q);
    est_cor(cr, T.destaque, 1); est_texto(cr, meta, m + 20, my, 14 * esc, 1, 0, tw);
    est_cor(cr, T.texto, 1);
    if (x->res[0]) info_quebra(cr, x->res, m + 20, my + tr * 1.6 * EST_FONTE, tr, 0, tw, tr * 1.5 * EST_FONTE, 200, 1);
    else { est_cor(cr, T.texto2, 1); est_texto(cr, _("(esta fonte não manda resumo)"), m + 20, my + 40, 15, 0, 0, tw); }
    cairo_restore(cr);
}
static void desenha_fontes(void) {
    double y0 = 52 + 16 + 8, ih = 60, area = H - y0; int col = W > H ? 2 : 1; double cw = (W - m * (col + 1)) / col;
    int linhas = (nfon + 1 + col - 1) / col; double maxrol = linhas * ih + 40 - area; if (maxrol < 0) maxrol = 0;
    if (rol_fon > maxrol) rol_fon = maxrol;
    if (rol_fon < 0) rol_fon = 0;
    cairo_save(cr); cairo_rectangle(cr, 0, y0, W, area); cairo_clip(cr);
    zona(0, y0, W, area, Z_LISTA);
    for (int i = 0; i <= nfon; i++) {
        int r = i / col, c = i % col; double x = m + c * (cw + m), y = y0 + r * ih - rol_fon;
        if (y + ih < y0 || y > H) continue;
        const char *id = i == 0 ? "todas" : fon[i - 1].id;
        char nome[96];
        if (i) snprintf(nome, sizeof nome, "%s", fon[i - 1].nome);
        else if (n_marcadas() < nfon) snprintf(nome, sizeof nome, _("Todas as marcadas (%d de %d)"), n_marcadas(), nfon);
        else snprintf(nome, sizeof nome, "%s", _("Todas as fontes"));
        int sel = !strcmp(id, fonte);
        est_cartao(cr, x, y, cw, ih - 8, sel);
        double tw = cw - 36 - (i ? 52 : 0);
        est_cor(cr, sel ? T.destaque : T.texto, 1); est_texto(cr, nome, x + 18, y + (ih - 8) / 2 + 6, 16.5, 1, 0, tw);
        double a = y > y0 ? y : y0, b = y + ih - 8 < H ? y + ih - 8 : H;
        if (b - a >= 44) zona(x, a, cw - (i ? 56 : 0), b - a, Z_FON + i);
        if (i) {   /* ✓ entra em "Todas" */
            int mk = marcada(id); double bx = x + cw - 50, by = y + (ih - 8) / 2 - 15;
            est_cor(cr, mk ? T.ok : T.texto2, mk ? 1 : 0.5); cairo_set_line_width(cr, 2.5); est_ret(cr, bx + 8, by, 30, 30, 7);
            if (mk) cairo_fill(cr); else cairo_stroke(cr);
            if (mk) { est_cor(cr, "#ffffff", 1); cairo_set_line_width(cr, 3.5); cairo_move_to(cr, bx + 15, by + 15); cairo_line_to(cr, bx + 21, by + 22); cairo_line_to(cr, bx + 31, by + 8); cairo_stroke(cr); }
            if (b - a >= 44) zona(x + cw - 56, a, 56, b - a, Z_MARCA + i);
        }
    }
    cairo_restore(cr);
    if (!nfon) { est_cor(cr, T.texto2, 1); est_texto(cr, pedindo ? _("Carregando…") : _("Lista de fontes indisponível."), W / 2.0, y0 + 110, 15, 0, 1, W - 40); }
}
static void publica(void) {
    if (!tu_estado_abre("NOTICIAS_ESTADO")) return;
    FILE *f = tu_est_f;
    { int ox = 0, oy = 0; Window ch; if (d) XTranslateCoordinates(d, win, DefaultRootWindow(d), 0, 0, &ox, &oy, &ch); fprintf(f, "origem=%d %d\n", ox, oy); }
    static const char *tn[] = {"lista", "ler", "fontes"};
    fprintf(f, "marcadas=%s\nn_marcadas=%d\nrol_fon=%.0f\n", marcadas, n_marcadas(), rol_fon);
    fprintf(f, "tela=%s\nW=%d\nH=%d\nfonte=%s\nitens=%d\nfontes=%d\nescala=%.2f\nrol=%.0f\nrol_ler=%.0f\nalt_ler=%.0f\npedindo=%d\noffline=%d\naviso=%s\nlendo=%d\n",
            tn[tela], W, H, fonte, nn, nfon, esc, rol, rol_ler, alt_ler, pedindo, offline, aviso, lendo);
    for (int i = 0; i < nn && i < 60; i++) fprintf(f, "item %d %s %s\n", Z_ITEM + i, nt[i].fonte, nt[i].tit);
    for (int i = 0; i < nfon; i++) fprintf(f, "fon %d %s %d %s\n", Z_FON + 1 + i, fon[i].id, marcada(fon[i].id), fon[i].nome);
    tu_estado_fecha();
}
static void desenha(void) {
    if (!cr) return;
    if (idioma_confere() && d) est_janela_app(d, win, _("Notícias"), "noticias");
    cairo_push_group(cr); zonas_limpa(); tema_carrega(); est_fundo(cr, W, H);
    desenha_topo();
    if (tela == T_LER) desenha_ler(); else if (tela == T_FONTES) desenha_fontes(); else desenha_lista();
    cairo_pop_group_to_source(cr); cairo_paint(cr); cairo_surface_flush(sup); if (d) XFlush(d);
    publica();
}

/* ---------------------------------------------------------------- toques */
static void muda_esc(double de) {
    double n = esc + de; if (n < 0.85) n = 0.85;
    if (n > 1.75) n = 1.75;
    if (n == esc) return;
    esc = n; lay_ok = 0; char v[16]; snprintf(v, sizeof v, "%d", (int)lround(esc * 100)); conf_grava("noticias_tam", v);
}
static void toque(int z) {
    if (z >= Z_ITEM && z < Z_ITEM + nn && tela == T_LISTA) { lendo = z - Z_ITEM; rol_ler = 0; tela = T_LER; return; }
    if (z > Z_MARCA && z <= Z_MARCA + nfon && tela == T_FONTES) { alterna_marca(z - Z_MARCA - 1); return; }
    if (z >= Z_FON && z <= Z_FON + nfon && tela == T_FONTES) {
        snprintf(fonte, sizeof fonte, "%s", z == Z_FON ? "todas" : fon[z - Z_FON - 1].id); conf_grava("noticias_fonte", fonte);
        tela = T_LISTA; rol = 0; carrega_cache(); pede(); return;
    }
    switch (z) {
    case Z_FONTE: tela = T_FONTES; marcas_mudaram = 0; if (!nfon) pede_feeds(); break;
    case Z_VOLTAR:
        if (tela == T_FONTES && marcas_mudaram && !strcmp(fonte, "todas")) { rol = 0; pede(); }   /* "Todas" mudou: busca de novo */
        marcas_mudaram = 0; tela = T_LISTA; break;
    case Z_ATUALIZA: pede(); break;
    case Z_MENOS: muda_esc(-0.15); break;
    case Z_MAIS: muda_esc(0.15); break;
    }
}
static void ao_sinal(int s) { (void)s; sair = 1; }
/* prévia sem X (F6, 24/12): NOTICIAS_PNG=saida.png [NOTICIAS_W/_H] [NOTICIAS_TELA=0 lista|1 ler|2 fontes]; dados fixos, sem rede */
static int previa(const char *png) {
    tema_carrega(); idioma_inicia("noticias");
    if (getenv("NOTICIAS_W")) W = atoi(getenv("NOTICIAS_W"));
    if (getenv("NOTICIAS_H")) H = atoi(getenv("NOTICIAS_H"));
    sup = cairo_image_surface_create(CAIRO_FORMAT_RGB24, W, H); cr = cairo_create(sup);
    char fb[] = "f\tg1\tG1\nf\tfolha\tFolha de S.Paulo\nf\tbbc\tBBC News Brasil\nf\tagbr\tAgência Brasil\nf\ttecno\tTecnoblog\n";
    interpreta_feeds(fb);
    char nb[1200]; long t0 = (long)time(NULL);
    snprintf(nb, sizeof nb, "n\tg1\t%ld\tGoverno anuncia novo programa de incentivo à energia solar em escolas públicas de todo o país\tO programa prevê painéis em 5 mil escolas até 2028, com economia estimada de 30%% na conta de luz.\n"
             "n\tbbc\t%ld\tCientistas descobrem nova espécie de sapo na Mata Atlântica\tA espécie, menor que uma unha, foi achada no litoral paulista.\n"
             "n\ttecno\t%ld\tTablet antigo ganha vida nova com sistema leve\t\n", t0 - 1800, t0 - 7200, t0 - 90000);
    interpreta(nb); quando = t0 - 600; snprintf(marcadas, sizeof marcadas, "g1,folha,bbc");
    int t = getenv("NOTICIAS_TELA") ? atoi(getenv("NOTICIAS_TELA")) : 0;
    tela = t == 1 ? T_LER : t == 2 ? T_FONTES : T_LISTA; lendo = 0;
    desenha(); cairo_surface_write_to_png(sup, png); return 0;
}
int main(void) {
    EST_TEXTO_RESPONSIVO = 1;   /* F6 (24/12): rótulos com limite abreviam / "…" em vez de encolher sem fim */
    if (getenv("NOTICIAS_PNG")) return previa(getenv("NOTICIAS_PNG"));
    if (!(d = XOpenDisplay(NULL))) { fprintf(stderr, "noticias: sem DISPLAY\n"); return 1; }
    tema_carrega();
    if (est_ja_aberto(d, "noticias")) return 0;
    idioma_inicia("noticias");
    struct sigaction sg; memset(&sg, 0, sizeof sg); sg.sa_handler = ao_sinal; sigaction(SIGTERM, &sg, NULL); sigaction(SIGINT, &sg, NULL); sigaction(SIGHUP, &sg, NULL);
    signal(SIGCHLD, SIG_IGN); signal(SIGPIPE, SIG_IGN);
    scr = DefaultScreen(d); W = DisplayWidth(d, scr); H = DisplayHeight(d, scr);
    win = XCreateSimpleWindow(d, RootWindow(d, scr), 0, 0, W, H, 0, 0, BlackPixel(d, scr));
    est_janela_app(d, win, _("Notícias"), "noticias");
    { long pid = getpid(); XChangeProperty(d, win, XInternAtom(d, "_NET_WM_PID", False), XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&pid, 1); }
    XSelectInput(d, win, ExposureMask | ButtonPressMask | ButtonReleaseMask | ButtonMotionMask | StructureNotifyMask | KeyPressMask);
    XMapRaised(d, win);
    sup = cairo_xlib_surface_create(d, win, DefaultVisual(d, scr), W, H); cr = cairo_create(sup);
    esc = conf_le_int("noticias_tam", 100) / 100.0; if (esc < 0.85 || esc > 1.75) esc = 1.0;
    snprintf(fonte, sizeof fonte, "%s", conf_le("noticias_fonte", "todas"));
    snprintf(marcadas, sizeof marcadas, "%s", conf_le("noticias_marcadas", "todas"));
    if (!strcmp(marcadas, "todas")) marcadas[0] = 0;
    for (char *p = marcadas; *p; p++) if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') || *p == ',' || *p == '-' || *p == '_')) { marcadas[0] = 0; break; }
    for (char *p = fonte; *p; p++) if (!((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z'))) { snprintf(fonte, sizeof fonte, "todas"); break; }
    carrega_cache(); pede();
    int alvo = -1, py0 = 0, arrastou = 0; double rol0 = 0; XEvent e; EstGesto g = {0};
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
            W = e.xconfigure.width; H = e.xconfigure.height; cairo_xlib_surface_set_size(sup, W, H); lay_ok = 0; desenha();
        } else if (e.type == KeyPress) {
            KeySym ks = XLookupKeysym(&e.xkey, 0);
            if (ks == XK_Escape) { if (tela != T_LISTA) tela = T_LISTA; else break; }
            else if (ks == XK_F5) pede();
            else if (ks == XK_Down || ks == XK_Next) { if (tela == T_LER) rol_ler += ks == XK_Next ? H / 2 : 60; else rol += ks == XK_Next ? H / 2 : 60; }
            else if (ks == XK_Up || ks == XK_Prior) { if (tela == T_LER) rol_ler -= ks == XK_Prior ? H / 2 : 60; else rol -= ks == XK_Prior ? H / 2 : 60; }
            desenha();
        } else if (e.type == ButtonPress && (e.xbutton.button == 4 || e.xbutton.button == 5)) {
            double dv = e.xbutton.button == 4 ? -80 : 80; if (tela == T_LER) rol_ler += dv; else rol += dv; desenha();
        } else if (e.type == ButtonPress && e.xbutton.button == 1) {
            alvo = zona_em(e.xbutton.x, e.xbutton.y); py0 = e.xbutton.y; arrastou = 0; rol0 = tela == T_LER ? rol_ler : rol;
            est_gesto_aperta(&g, &e.xbutton);
            if (tela == T_FONTES) rol0 = rol_fon;
            if (alvo >= 0 && alvo != Z_LISTA) { est_realca(cr, sup, e.xbutton.x, e.xbutton.y); XFlush(d); }
        } else if (e.type == MotionNotify && alvo >= 0) {
            while (XCheckTypedWindowEvent(d, win, MotionNotify, &e)) ;
            est_gesto_move(&g, e.xmotion.x, e.xmotion.y);
            int dy = e.xmotion.y - py0;
            if ((alvo == Z_LISTA || alvo >= Z_ITEM) && (arrastou || abs(dy) > 14)) {
                arrastou = 1; if (tela == T_LER) rol_ler = rol0 - dy; else if (tela == T_FONTES) rol_fon = rol0 - dy; else rol = rol0 - dy; desenha();
            }
        } else if (e.type == ButtonRelease && e.xbutton.button == 1) {
            int z = zona_em(e.xbutton.x, e.xbutton.y);
            /* 23/12 (NO6): item da lista só abre com toque curto e parado (est_toque_eh_clique); antes, "dedo escorregou"
               até 30/40 px e só o eixo vertical contava: deslizar de lado ou um arrasto curto abria a notícia */
            int clique = est_gesto_clique(&g, &e.xbutton);
            if (!arrastou && alvo >= 0 && (alvo >= Z_ITEM ? clique : z == alvo)) toque(alvo);
            alvo = -1; arrastou = 0; desenha();
        }
    }
    XDestroyWindow(d, win); XCloseDisplay(d);
    return 0;
}
