/*
 * tempo — Brisa Tempo (C3 do docs/28, 21/12/2026, alfa 0.1): previsão do tempo para o tablet.
 *   - agora (temperatura, sensação, umidade, vento, nascer/pôr do sol), as próximas 24 h e hoje + 5 dias;
 *   - ícones desenhados em cairo (sol, lua, nuvem, chuva, trovoada, neve, neblina), dia e noite;
 *   - cidade: a do servidor (automática, pelo IP de casa) ou escolhida pela busca (fica no estacao.conf, tempo_cidade);
 *   - o servidor Brisa Info (projetos/brisa-info) busca no Open-Meteo; o tablet só lê umas linhas de texto;
 *   - sem rede: mostra a última previsão guardada (/root/.estacao/info/tempo.txt) com a hora em que foi buscada;
 *   - publica /tmp/tempo-agora ("temp<TAB>código<TAB>dia<TAB>cidade<TAB>epoch") para a tela inicial (futuro).
 * Leveza: nada roda em repouso; o pedido HTTP é um processo filho que some ao terminar; atualiza sozinho a cada 30 min
 * só enquanto aberto.
 * Teste: TEMPO_ESTADO=<arquivo> (estado + zonas a cada desenho; tempo-teste). Prévia no PC: TEMPO_PNG=saida.png.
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

enum { Z_CIDADE = 1, Z_ATUALIZA, Z_VOLTAR = 10, Z_BUSCA, Z_AUTO, Z_LISTA = 90, Z_RES = 100 };

/* ---- dados ---- */
typedef struct { char data[12]; int max, min, cod, chuva; char nasce[6], poe[6]; } Dia;
typedef struct { char hora[4]; int temp, cod, chuva, dia; } Hora;
static char cidade[120]; static int ag_temp, ag_cod, ag_dia = 1, ag_umid, ag_sens, ag_vento, tem_dados;
static Dia dias[8]; static int ndias; static Hora horas[10]; static int nhoras;
static time_t atualizado; static int offline;
static char aviso[200];
static InfoPed ped; static int pedindo; enum { P_TEMPO = 1, P_CIDADES };
static double prox_auto;

/* ---- busca de cidade ---- */
enum { T_PRINCIPAL, T_CIDADE };
static int tela = T_PRINCIPAL;
static char busca[80]; static double t_busca; static int busca_pend;
typedef struct { char lat[16], lon[16], nome[80], reg[80], pais[60]; } Cid;
static Cid res[12]; static int nres; static int teclado_vis;

static double agora_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
static void teclado(int sim) {
    if (sim == teclado_vis) return;
    teclado_vis = sim;
    if (d) { if (sim) est_foca(d, win); est_executa(sim ? "teclado mostrar" : "teclado esconder"); }
}

/* ---------------------------------------------------------------- descrição dos códigos WMO */
static const char *descricao(int c) {
    if (c == 0) return _("Céu limpo");
    if (c == 1) return _("Quase limpo");
    if (c == 2) return _("Parcialmente nublado");
    if (c == 3) return _("Nublado");
    if (c == 45 || c == 48) return _("Neblina");
    if (c >= 51 && c <= 57) return _("Garoa");
    if (c >= 61 && c <= 67) return c >= 65 ? _("Chuva forte") : _("Chuva");
    if (c >= 71 && c <= 77) return _("Neve");
    if (c >= 80 && c <= 82) return _("Pancadas de chuva");
    if (c == 85 || c == 86) return _("Neve");
    if (c >= 95) return _("Trovoadas");
    return "";
}

/* ---------------------------------------------------------------- ícones */
static void sol(double cx, double cy, double r) {
    cairo_new_path(cr); cairo_set_source_rgb(cr, 1.0, 0.76, 0.18); cairo_arc(cr, cx, cy, r, 0, 2 * M_PI); cairo_fill(cr);
    cairo_set_line_width(cr, r * 0.22); cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    for (int i = 0; i < 8; i++) { double a = i * M_PI / 4; cairo_move_to(cr, cx + cos(a) * r * 1.35, cy + sin(a) * r * 1.35); cairo_line_to(cr, cx + cos(a) * r * 1.75, cy + sin(a) * r * 1.75); }
    cairo_stroke(cr);
}
static void lua(double cx, double cy, double r) {
    cairo_save(cr); cairo_set_source_rgb(cr, 0.95, 0.88, 0.55);
    cairo_new_path(cr); cairo_arc(cr, cx, cy, r, 0, 2 * M_PI); cairo_new_sub_path(cr); cairo_arc_negative(cr, cx + r * 0.55, cy - r * 0.35, r * 0.85, 2 * M_PI, 0);
    cairo_set_fill_rule(cr, CAIRO_FILL_RULE_EVEN_ODD); cairo_fill(cr); cairo_restore(cr);
}
static void nuvem(double cx, double cy, double s, double cinza) {
    double k = s / 100;
    cairo_new_path(cr);
    cairo_arc(cr, cx - 22 * k, cy + 6 * k, 18 * k, 0, 2 * M_PI); cairo_new_sub_path(cr);
    cairo_arc(cr, cx + 4 * k, cy - 8 * k, 25 * k, 0, 2 * M_PI); cairo_new_sub_path(cr);
    cairo_arc(cr, cx + 28 * k, cy + 8 * k, 16 * k, 0, 2 * M_PI); cairo_new_sub_path(cr);
    est_ret(cr, cx - 40 * k, cy + 4 * k, 84 * k, 20 * k, 10 * k);
    cairo_save(cr); cairo_translate(cr, 0, 3 * k + 0.5);   /* sombra embaixo: a nuvem ganha volume sem contorno */
    cairo_set_source_rgba(cr, 0.3, 0.38, 0.48, 0.45); cairo_fill_preserve(cr); cairo_restore(cr);
    cairo_set_source_rgb(cr, cinza, cinza + 0.02, cinza + 0.05); cairo_fill(cr);
}
static void gotas(double cx, double cy, double s, int n, int neve) {
    double k = s / 100;
    for (int i = 0; i < n; i++) {
        double x = cx + (i - (n - 1) / 2.0) * 20 * k, y = cy + 34 * k + (i % 2) * 8 * k;
        if (neve) { cairo_set_source_rgb(cr, 0.55, 0.75, 0.95); cairo_arc(cr, x, y, 5 * k, 0, 2 * M_PI); cairo_fill(cr); }
        else { cairo_set_source_rgb(cr, 0.2, 0.55, 0.95); cairo_set_line_width(cr, 5 * k); cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
               cairo_move_to(cr, x + 3 * k, y - 6 * k); cairo_line_to(cr, x - 3 * k, y + 7 * k); cairo_stroke(cr); }
    }
}
static void raio(double cx, double cy, double s) {
    double k = s / 100;
    cairo_set_source_rgb(cr, 1.0, 0.8, 0.1);
    cairo_move_to(cr, cx + 2 * k, cy + 14 * k); cairo_line_to(cr, cx - 12 * k, cy + 38 * k); cairo_line_to(cr, cx - 1 * k, cy + 38 * k);
    cairo_line_to(cr, cx - 8 * k, cy + 56 * k); cairo_line_to(cr, cx + 14 * k, cy + 30 * k); cairo_line_to(cr, cx + 3 * k, cy + 30 * k);
    cairo_line_to(cr, cx + 10 * k, cy + 14 * k); cairo_close_path(cr); cairo_fill(cr);
}
/* ícone para o código WMO numa caixa de s px centrada em (cx, cy) */
static void icone_tempo(int c, int dia, double cx, double cy, double s) {
    cairo_save(cr); cairo_new_path(cr);
    double k = s / 100;
    if (c == 0 || c == 1) { if (dia) sol(cx, cy, 22 * k); else lua(cx, cy, 26 * k); }
    else if (c == 2) { if (dia) sol(cx + 18 * k, cy - 16 * k, 17 * k); else lua(cx + 18 * k, cy - 18 * k, 18 * k); nuvem(cx - 4 * k, cy + 6 * k, s * 0.85, 0.96); }
    else if (c == 3) { nuvem(cx + 12 * k, cy - 12 * k, s * 0.6, 0.78); nuvem(cx - 4 * k, cy + 6 * k, s * 0.85, 0.9); }
    else if (c == 45 || c == 48) {
        nuvem(cx, cy - 10 * k, s * 0.8, 0.88);
        cairo_set_source_rgba(cr, 0.55, 0.6, 0.66, 0.9); cairo_set_line_width(cr, 5 * k); cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        for (int i = 0; i < 3; i++) { cairo_move_to(cr, cx - 34 * k + i * 6 * k, cy + 22 * k + i * 11 * k); cairo_line_to(cr, cx + 34 * k - i * 6 * k, cy + 22 * k + i * 11 * k); }
        cairo_stroke(cr);
    } else if ((c >= 51 && c <= 67) || (c >= 80 && c <= 82)) {
        if (c >= 80 && dia) sol(cx + 20 * k, cy - 22 * k, 14 * k);
        nuvem(cx, cy - 10 * k, s * 0.85, 0.86); gotas(cx, cy - 6 * k, s, c >= 61 ? 3 : 2, 0);
    } else if ((c >= 71 && c <= 77) || c == 85 || c == 86) { nuvem(cx, cy - 10 * k, s * 0.85, 0.9); gotas(cx, cy - 6 * k, s, 3, 1); }
    else if (c >= 95) { nuvem(cx, cy - 12 * k, s * 0.85, 0.7); raio(cx, cy - 6 * k, s); }
    else nuvem(cx, cy, s * 0.85, 0.9);
    cairo_restore(cr);
}

/* ---------------------------------------------------------------- dados */
static void publica_agora(void) {
    FILE *f = fopen("/tmp/tempo-agora.novo", "w"); if (!f) return;
    fprintf(f, "%d\t%d\t%d\t%s\t%ld\n", ag_temp, ag_cod, ag_dia, cidade, (long)atualizado); fclose(f);
    rename("/tmp/tempo-agora.novo", "/tmp/tempo-agora");
}
static int interpreta(char *b) {
    int ok = 0; ndias = nhoras = 0;
    for (char *l = strtok(b, "\n"); l; l = strtok(NULL, "\n")) {
        if (!strncmp(l, "cidade=", 7)) snprintf(cidade, sizeof cidade, "%s", l + 7);
        else if (!strncmp(l, "atualizado=", 11)) atualizado = atol(l + 11);
        else if (!strncmp(l, "agora=", 6)) { ok = sscanf(l + 6, "%d\t%d\t%d\t%d\t%d\t%d", &ag_temp, &ag_cod, &ag_dia, &ag_umid, &ag_sens, &ag_vento) >= 3; }
        else if (l[0] == 'd' && l[1] == '\t' && ndias < 8) {
            char *p = l + 2; Dia *x = &dias[ndias];
            snprintf(x->data, sizeof x->data, "%s", info_campo(&p)); x->max = atoi(info_campo(&p)); x->min = atoi(info_campo(&p));
            x->cod = atoi(info_campo(&p)); x->chuva = atoi(info_campo(&p));
            snprintf(x->nasce, sizeof x->nasce, "%s", info_campo(&p)); snprintf(x->poe, sizeof x->poe, "%s", info_campo(&p)); ndias++;
        } else if (l[0] == 'h' && l[1] == '\t' && nhoras < 10) {
            char *p = l + 2; Hora *x = &horas[nhoras];
            snprintf(x->hora, sizeof x->hora, "%s", info_campo(&p)); x->temp = atoi(info_campo(&p)); x->cod = atoi(info_campo(&p));
            x->chuva = atoi(info_campo(&p)); x->dia = atoi(info_campo(&p)); nhoras++;
        }
    }
    return ok && ndias > 0;
}
static void cidade_escolhida(char *lat, char *lon, char *nome) {   /* tempo_cidade=lat|lon|nome ("" = automática) */
    lat[0] = lon[0] = nome[0] = 0;
    const char *v = conf_le("tempo_cidade", "");
    if (!v[0]) return;
    char b[256]; snprintf(b, sizeof b, "%s", v); char *p = b;
    char *a = strsep(&p, "|"), *o = p ? strsep(&p, "|") : NULL;
    if (a && o && p) { snprintf(lat, 16, "%s", a); snprintf(lon, 16, "%s", o); snprintf(nome, 120, "%s", p); }
}
static void codifica(const char *s, char *o, size_t on) {
    size_t k = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p && k + 4 < on; p++)
        if ((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || strchr("-_.~", *p)) o[k++] = *p;
        else k += snprintf(o + k, on - k, "%%%02X", *p);
    o[k] = 0;
}
static void pede_tempo(void) {
    if (pedindo) return;
    if (info_conf()) { snprintf(aviso, sizeof aviso, "%s", _("Configure o servidor em /mnt/sd/info.conf")); return; }
    char lat[16], lon[16], nome[120], cam[400];
    cidade_escolhida(lat, lon, nome);
    if (lat[0]) { char n2[300]; codifica(nome, n2, sizeof n2); snprintf(cam, sizeof cam, "/info/tempo?lat=%s&lon=%s&nome=%s", lat, lon, n2); }
    else snprintf(cam, sizeof cam, "/info/tempo");
    if (info_pede(&ped, "GET", cam, NULL, P_TEMPO) == 0) { pedindo = 1; aviso[0] = 0; }
    prox_auto = agora_s() + 1800;
}
static void pede_cidades(void) {
    if (pedindo || strlen(busca) < 2) return;
    if (info_conf()) return;
    char q[300], cam[400]; codifica(busca, q, sizeof q); snprintf(cam, sizeof cam, "/info/cidades?q=%s", q);
    if (info_pede(&ped, "GET", cam, NULL, P_CIDADES) == 0) pedindo = 1;
}
static void chegou(void) {
    pedindo = 0;
    if (ped.tag == P_TEMPO) {
        if (ped.cod == 200 && ped.n > 0) {
            info_cache_grava("tempo", ped.b, ped.n);
            char *c = strdup(ped.b);
            if (interpreta(c)) { tem_dados = 1; offline = 0; publica_agora(); } else snprintf(aviso, sizeof aviso, "%s", _("Resposta estranha do servidor."));
            free(c);
        } else {
            offline = 1;
            if (ped.cod == 403) snprintf(aviso, sizeof aviso, "%s", _("Token recusado (veja /mnt/sd/info.conf)"));
            else if (ped.cod < 0) snprintf(aviso, sizeof aviso, "%s", _("Sem conexão com o servidor."));
            else snprintf(aviso, sizeof aviso, _("O servidor não conseguiu a previsão (%d)."), ped.cod);
        }
    } else if (ped.tag == P_CIDADES) {
        nres = 0;
        if (ped.cod == 200) {
            for (char *l = strtok(ped.b, "\n"); l && nres < 12; l = strtok(NULL, "\n")) {
                if (l[0] != 'c' || l[1] != '\t') continue;
                char *p = l + 2; Cid *x = &res[nres];
                snprintf(x->lat, sizeof x->lat, "%s", info_campo(&p)); snprintf(x->lon, sizeof x->lon, "%s", info_campo(&p));
                snprintf(x->nome, sizeof x->nome, "%s", info_campo(&p)); snprintf(x->reg, sizeof x->reg, "%s", info_campo(&p));
                snprintf(x->pais, sizeof x->pais, "%s", info_campo(&p)); nres++;
            }
            if (busca_pend == 0 && !nres) snprintf(aviso, sizeof aviso, "%s", _("Nenhuma cidade com esse nome."));
            else aviso[0] = 0;
        } else snprintf(aviso, sizeof aviso, "%s", _("Sem conexão com o servidor."));
    }
}
static void carrega_cache(void) {
    time_t q; char *b = info_cache_le("tempo", &q);
    if (b) { if (interpreta(b)) { tem_dados = 1; offline = 1; } free(b); }
}

/* ---------------------------------------------------------------- desenho */
static const char *dia_semana(const char *data, int i) {
    static const char *DS[] = {N_("Domingo"), N_("Segunda"), N_("Terça"), N_("Quarta"), N_("Quinta"), N_("Sexta"), N_("Sábado")};
    if (i == 0) return _("Hoje");
    if (i == 1) return _("Amanhã");
    struct tm t = {0}; int a, m, dd;
    if (sscanf(data, "%d-%d-%d", &a, &m, &dd) != 3) return "";
    t.tm_year = a - 1900; t.tm_mon = m - 1; t.tm_mday = dd; t.tm_hour = 12; mktime(&t);
    return _(DS[t.tm_wday]);
}
static void desenha_topo(void) {
    double m = 10, bh = 52, y = 8;
    est_cor(cr, T.barra, 1); cairo_rectangle(cr, 0, 0, W, bh + 16); cairo_fill(cr);
    if (tela == T_CIDADE) {
        double vw = 120;
        est_pilula(cr, m, y, vw, bh, _("‹ Voltar"), "#ffffff", 1, 16); zona(m, y, vw, bh, Z_VOLTAR);
        double fx = m + vw + 10, fw = W - fx - m;
        est_cartao(cr, fx, y, fw, bh, 0);
        est_cor(cr, T.destaque, 1); cairo_set_line_width(cr, 2.5); est_ret(cr, fx + 1.5, y + 1.5, fw - 3, bh - 3, 13); cairo_stroke(cr);
        est_cor(cr, busca[0] ? T.texto : T.texto2, busca[0] ? 1 : 0.8);
        if (busca[0]) est_mt_campo(cr, busca, NULL, fx + 16, y + bh / 2 + 6, 16, fw - 32, y + 10, bh - 20);   /* toque longo (22/12) */
        else est_mt.tem = 0;
        est_cor(cr, busca[0] ? T.texto : T.texto2, busca[0] ? 1 : 0.8);
        EST_TEXTO_RESPONSIVO = 0; double lw = est_texto(cr, busca[0] ? busca : _("Nome da cidade"), fx + 16, y + bh / 2 + 6, 16, 0, 0, fw - 32); EST_TEXTO_RESPONSIVO = 1;   /* campo em edição: encolhe, sem "…" */
        if (!est_mt.tudo) { est_cor(cr, T.destaque, 1); cairo_rectangle(cr, fx + 16 + (busca[0] ? lw : 0) + 2, y + 12, 2, bh - 24); cairo_fill(cr); }
        zona(fx, y, fw, bh, Z_BUSCA);
        return;
    }
    double aw = 60, cw = W - 3 * m - aw;
    est_ret(cr, m, y, cw, bh, 14); est_cor(cr, T.lateral, 1); cairo_fill(cr);
    est_glifo(cr, "globo", m + 28, y + bh / 2, 24, T.texto2, 1);
    est_cor(cr, T.texto, 1); est_rotulo(cr, cidade[0] ? cidade : _("Escolher cidade"), m + 50, y + bh / 2 + 7, cw - 64, 18, 1, 0);
    zona(m, y, cw, bh, Z_CIDADE);
    double ax = W - m - aw;
    est_ret(cr, ax, y, aw, bh, 14); est_cor(cr, T.destaque, pedindo ? 0.5 : 1); cairo_fill(cr);
    est_glifo(cr, "setas", ax + aw / 2, y + bh / 2, 26, "#ffffff", 1); zona(ax, y, aw, bh, Z_ATUALIZA);
}
static void desenha_principal(void) {
    double m = 10, y0 = 52 + 16 + 8;
    if (!tem_dados) {
        est_cor(cr, T.texto2, 1);
        est_rotulo(cr, pedindo ? _("Buscando a previsão…") : aviso[0] ? aviso : _("Sem previsão ainda."), W / 2.0, y0 + 80, W - 40, 17, 0, 1);
        return;
    }
    int paisagem = W > H;
    double aw = paisagem ? W * 0.44 : W - 2 * m, ah = paisagem ? H - y0 - m : 300;
    /* cartão "agora" */
    est_cartao(cr, m, y0, aw, ah, 0);
    double ic = paisagem ? 104 : 96;
    icone_tempo(ag_cod, ag_dia, m + 20 + ic / 2, y0 + 16 + ic / 2, ic);
    char t[96]; snprintf(t, sizeof t, "%d°", ag_temp);
    est_cor(cr, T.texto, 1); est_rotulo(cr, t, m + ic + 36, y0 + 76, aw - ic - 50, EST_FONTE > 1 ? 54 / EST_FONTE : 54, 1, 0);   /* F6: o número grande não cresce */
    double dk = EST_FONTE > 1 ? EST_FONTE - 1 : 0;   /* F6: acima de 100% as linhas descem com o texto */
    est_cor(cr, T.texto, 1); est_rotulo(cr, descricao(ag_cod), m + ic + 38, y0 + 104 + 12 * dk, aw - ic - 50, 16, 1, 0);
    est_cor(cr, T.texto2, 1);
    snprintf(t, sizeof t, _("Sensação %d° · Umidade %d%%"), ag_sens, ag_umid); est_rotulo(cr, t, m + 18, y0 + ic + 44 + 12 * dk, aw - 36, 14.5, 0, 0);
    snprintf(t, sizeof t, _("Vento %d km/h"), ag_vento);
    if (ndias) { char s[80]; snprintf(s, sizeof s, _(" · Sol %s–%s"), dias[0].nasce, dias[0].poe); strncat(t, s, sizeof t - strlen(t) - 1); }
    est_rotulo(cr, t, m + 18, y0 + ic + 66 + 20 * dk, aw - 36, 14.5, 0, 0);
    /* próximas horas */
    double hy = y0 + ic + 82 + 20 * dk, hh = ah - (hy - y0) - 30; if (hh > 110) { hy += (hh - 110) / 2; hh = 110; }
    if (nhoras && hh > 70) {
        int n = nhoras > 8 ? 8 : nhoras; double cw = (aw - 20) / n;
        for (int i = 0; i < n; i++) {
            double cx = m + 10 + cw * i + cw / 2;
            est_cor(cr, T.texto2, 1); est_rotulo(cr, horas[i].hora, cx, hy + 16, cw, 12.5, 0, 1);
            icone_tempo(horas[i].cod, horas[i].dia, cx, hy + 10 + hh / 2, cw * 0.8 < 40 ? cw * 0.8 : 40);
            snprintf(t, sizeof t, "%d°", horas[i].temp); est_cor(cr, T.texto, 1); est_rotulo(cr, t, cx, hy + hh - 4, cw, 14, 1, 1);
        }
    }
    char q[64]; info_quando(atualizado, q, sizeof q);
    est_cor(cr, offline ? T.perigo : T.texto2, 1);
    snprintf(t, sizeof t, offline ? _("Sem rede · previsão de %s") : _("Atualizado %s"), q);
    est_rotulo(cr, pedindo ? _("Atualizando…") : t, m + 18, y0 + ah - 10, aw - 36, 12.5, 0, 0);
    /* hoje + 5 dias */
    double lx = paisagem ? m + aw + m : m, ly = paisagem ? y0 : y0 + ah + m, lw = paisagem ? W - lx - m : W - 2 * m;
    double lh_tot = H - ly - m; int n = ndias > 6 ? 6 : ndias; double rh = lh_tot / n;
    for (int i = 0; i < n; i++) {
        double ry = ly + i * rh; Dia *x = &dias[i];
        est_cartao(cr, lx, ry, lw, rh - 6, 0);
        double my = ry + (rh - 6) / 2;
        est_cor(cr, T.texto, 1); est_rotulo(cr, dia_semana(x->data, i), lx + 14, my + 6, lw * 0.3, 15.5, 1, 0);
        double isz = rh - 12 < 44 ? rh - 12 : 44;
        icone_tempo(x->cod, 1, lx + lw * 0.38, my, isz);
        if (x->chuva >= 20) { snprintf(t, sizeof t, "%d%%", x->chuva); cairo_set_source_rgb(cr, 0.2, 0.5, 0.9); est_rotulo(cr, t, lx + lw * 0.38 + isz / 2 + 8, my + 5, 60, 13, 1, 0); }
        snprintf(t, sizeof t, "%d°", x->max); est_cor(cr, T.texto, 1); est_rotulo(cr, t, lx + lw - 70, my + 6, 60, 17, 1, 2);
        snprintf(t, sizeof t, "%d°", x->min); est_cor(cr, T.texto2, 1); est_rotulo(cr, t, lx + lw - 14, my + 6, 50, 16, 0, 2);
    }
}
static double rol_res, topo_res, alt_res;
static void desenha_cidade(void) {
    double m = 10, y = 52 + 16 + 8, ih = 64;
    topo_res = y; alt_res = H - y;
    cairo_save(cr); cairo_rectangle(cr, 0, y, W, H - y); cairo_clip(cr);
    zona(0, y, W, H - y, Z_LISTA);
    double iy = y - rol_res;
    est_cartao(cr, m, iy, W - 2 * m, ih - 8, 0);
    est_glifo(cr, "casa", m + 30, iy + (ih - 8) / 2, 24, T.destaque, 1);
    est_cor(cr, T.texto, 1); est_rotulo(cr, _("Automática (pela rede de casa)"), m + 56, iy + 25, W - 2 * m - 70, 16, 1, 0);
    est_cor(cr, T.texto2, 1); est_rotulo(cr, _("O servidor descobre a cidade pelo endereço da Internet"), m + 56, iy + 46, W - 2 * m - 70, 12.5, 0, 0);
    if (iy + ih > y) zona(m, iy > y ? iy : y, W - 2 * m, ih - 8 - (iy > y ? 0 : y - iy), Z_AUTO);
    for (int i = 0; i < nres; i++) {
        double ry = iy + (i + 1) * ih; if (ry > H) break;
        est_cartao(cr, m, ry, W - 2 * m, ih - 8, 0);
        est_cor(cr, T.texto, 1); est_rotulo(cr, res[i].nome, m + 18, ry + 25, W - 2 * m - 36, 16.5, 1, 0);
        char s[200]; snprintf(s, sizeof s, "%s%s%s", res[i].reg, res[i].reg[0] ? " · " : "", res[i].pais);
        est_cor(cr, T.texto2, 1); est_rotulo(cr, s, m + 18, ry + 46, W - 2 * m - 36, 13, 0, 0);
        double a = ry > y ? ry : y, b = ry + ih - 8 < H ? ry + ih - 8 : H; if (b - a >= 30) zona(m, a, W - 2 * m, b - a, Z_RES + i);
    }
    if (pedindo) { est_cor(cr, T.texto2, 1); est_rotulo(cr, _("Buscando…"), W / 2.0, iy + (nres + 1) * ih + 30, W - 40, 15, 0, 1); }
    else if (aviso[0]) { est_cor(cr, T.texto2, 1); est_rotulo(cr, aviso, W / 2.0, iy + (nres + 1) * ih + 30, W - 40, 15, 0, 1); }
    cairo_restore(cr);
}
static void publica(void) {
    if (!tu_estado_abre("TEMPO_ESTADO")) return;
    FILE *f = tu_est_f;
    { int ox = 0, oy = 0; Window ch; if (d) XTranslateCoordinates(d, win, DefaultRootWindow(d), 0, 0, &ox, &oy, &ch); fprintf(f, "origem=%d %d\n", ox, oy); }
    fprintf(f, "tela=%s\nW=%d\nH=%d\ncidade=%s\ndados=%d\ntemp=%d\ncodigo=%d\ndias=%d\nhoras=%d\noffline=%d\npedindo=%d\n",
            tela == T_CIDADE ? "cidade" : "principal", W, H, cidade, tem_dados, ag_temp, ag_cod, ndias, nhoras, offline, pedindo);
    fprintf(f, "mt_aberto=%d\nmt_sel=%d\n", est_mt.aberto, est_mt.tudo);
    fprintf(f, "busca=%s\nresultados=%d\nteclado=%d\naviso=%s\natualizado=%ld\n", busca, nres, teclado_vis, aviso, (long)atualizado);
    for (int i = 0; i < nres; i++) fprintf(f, "res %d %s\n", Z_RES + i, res[i].nome);
    tu_estado_fecha();
}
static void desenha(void) {
    if (!cr) return;
    if (idioma_confere() && d) est_janela_app(d, win, _("Tempo"), "tempo");
    cairo_push_group(cr); zonas_limpa(); tema_carrega(); est_fundo(cr, W, H);
    desenha_topo();
    if (tela == T_CIDADE) { desenha_cidade(); est_mt_desenha(cr, W, H); } else desenha_principal();
    cairo_pop_group_to_source(cr); cairo_paint(cr); cairo_surface_flush(sup); if (d) XFlush(d);
    publica();
}

/* ---------------------------------------------------------------- toques e teclas */
static void abre_cidade(void) { est_mt.aberto = est_mt.tudo = 0; tela = T_CIDADE; busca[0] = 0; nres = 0; rol_res = 0; aviso[0] = 0; teclado(1); }
static void fecha_cidade(void) { est_mt.aberto = est_mt.tudo = est_mt.tem = 0; tela = T_PRINCIPAL; teclado(0); aviso[0] = 0; }
static void busca_mudou(void) { busca_pend = 1; t_busca = agora_s() + 0.8; }
static void toque(int z) {
    if (est_mt.aberto) {   /* barra Copiar/Colar/Selecionar tudo do toque longo */
        char antes[sizeof busca]; snprintf(antes, sizeof antes, "%s", busca);
        est_mt_toque(z, d, win, busca, sizeof busca);
        if (strcmp(antes, busca)) busca_mudou();
        return;
    }
    if (z >= Z_RES && z < Z_RES + nres) {
        Cid *c = &res[z - Z_RES]; char v[300], nome[200];
        snprintf(nome, sizeof nome, "%s%s%s", c->nome, c->reg[0] ? ", " : "", c->reg);
        for (char *p = nome; *p; p++) if (*p == '|') *p = '/';
        snprintf(v, sizeof v, "%s|%s|%s", c->lat, c->lon, nome); conf_grava("tempo_cidade", v);
        snprintf(cidade, sizeof cidade, "%s", nome); fecha_cidade(); pede_tempo(); return;
    }
    switch (z) {
    case Z_CIDADE: abre_cidade(); break;
    case Z_ATUALIZA: pede_tempo(); break;
    case Z_VOLTAR: fecha_cidade(); break;
    case Z_BUSCA: teclado(1); break;
    case Z_AUTO: conf_grava("tempo_cidade", ""); cidade[0] = 0; fecha_cidade(); pede_tempo(); break;
    }
}
static void tecla(XKeyEvent *k) {
    char b[16]; KeySym ks; XLookupString(k, b, sizeof b, &ks, NULL);
    if (tela != T_CIDADE) { if (ks == XK_Escape) sair = 1; else if (ks == XK_F5) pede_tempo(); return; }
    size_t l = strlen(busca);
    if (est_tecla_colar(k)) { est_mt_cola(d, win, busca, sizeof busca); }
    else if (ks == XK_Escape) { if (est_mt.aberto) { est_mt.aberto = 0; return; } fecha_cidade(); return; }
    else if (ks == XK_BackSpace) { if (!est_mt_substitui(busca) && l) busca[tu_ant(busca, (int)l)] = 0; }
    else if (ks == XK_Return || ks == XK_KP_Enter) { busca_pend = 0; pede_cidades(); return; }
    else if (!(k->state & ControlMask)) { char u[8]; int n = tu_utf8_de_keysym(ks, u);
        if (n > 0) { if (est_mt_substitui(busca)) l = strlen(busca); if (l + n < sizeof busca - 1) { memcpy(busca + l, u, n); busca[l + n] = 0; } } }
    est_mt.aberto = 0;
    busca_pend = 1; t_busca = agora_s() + 0.8;   /* busca sozinha quando para de digitar */
}

static void ao_sinal(int s) { (void)s; sair = 1; }
int main(int argc, char **argv) {
    EST_TEXTO_RESPONSIVO = 1;   /* F6 (docs/36 §18): est_texto/est_botao/est_pilula com limite → curta, piso 0,85×, "…" */
    (void)argc; (void)argv;
    const char *png = getenv("TEMPO_PNG");
    if (png) {   /* prévia no PC, com o cache */
        tema_carrega(); idioma_inicia("tempo");
        if (getenv("TEMPO_W")) W = atoi(getenv("TEMPO_W"));
        if (getenv("TEMPO_H")) H = atoi(getenv("TEMPO_H"));
        sup = cairo_image_surface_create(CAIRO_FORMAT_RGB24, W, H); cr = cairo_create(sup);
        carrega_cache(); desenha(); cairo_surface_write_to_png(sup, png); return 0;
    }
    if (!(d = XOpenDisplay(NULL))) { fprintf(stderr, "tempo: sem DISPLAY\n"); return 1; }
    tema_carrega();
    if (est_ja_aberto(d, "tempo")) return 0;
    idioma_inicia("tempo");
    struct sigaction sg; memset(&sg, 0, sizeof sg); sg.sa_handler = ao_sinal; sigaction(SIGTERM, &sg, NULL); sigaction(SIGINT, &sg, NULL); sigaction(SIGHUP, &sg, NULL);
    signal(SIGCHLD, SIG_IGN); signal(SIGPIPE, SIG_IGN);
    scr = DefaultScreen(d); W = DisplayWidth(d, scr); H = DisplayHeight(d, scr);
    win = XCreateSimpleWindow(d, RootWindow(d, scr), 0, 0, W, H, 0, 0, BlackPixel(d, scr));
    est_janela_app(d, win, _("Tempo"), "tempo");
    { long pid = getpid(); XChangeProperty(d, win, XInternAtom(d, "_NET_WM_PID", False), XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&pid, 1); }
    XSelectInput(d, win, ExposureMask | ButtonPressMask | ButtonReleaseMask | ButtonMotionMask | StructureNotifyMask | KeyPressMask);
    XMapRaised(d, win); est_mt_liga(d, win, desenha);
    sup = cairo_xlib_surface_create(d, win, DefaultVisual(d, scr), W, H); cr = cairo_create(sup);
    { char lat[16], lon[16], nome[120]; cidade_escolhida(lat, lon, nome); if (nome[0]) snprintf(cidade, sizeof cidade, "%s", nome); }
    carrega_cache(); pede_tempo();
    int alvo = -1, py0 = 0, arrastou = 0; double rol0 = 0; XEvent e; EstGesto gst = {0};
    while (!sair) {
        while (!XPending(d) && !sair) {
            fd_set fs; FD_ZERO(&fs); int xf = ConnectionNumber(d); FD_SET(xf, &fs); int mx = xf;
            if (pedindo && ped.fd > 0) { FD_SET(ped.fd, &fs); if (ped.fd > mx) mx = ped.fd; }
            double prazo = prox_auto - agora_s();
            if (busca_pend) { double b = t_busca - agora_s(); if (b < prazo) prazo = b; }
            if (prazo < 0) prazo = 0;
            struct timeval tv = {(long)prazo, (long)((prazo - (long)prazo) * 1e6)};
            int r = select(mx + 1, &fs, NULL, NULL, &tv);
            if (r < 0) continue;
            if (pedindo && ped.fd > 0 && FD_ISSET(ped.fd, &fs)) { if (info_recebe(&ped)) { chegou(); desenha(); } }
            if (busca_pend && agora_s() >= t_busca && !pedindo) { busca_pend = 0; pede_cidades(); desenha(); }
            if (agora_s() >= prox_auto) { if (tela == T_PRINCIPAL) pede_tempo(); else prox_auto = agora_s() + 60; desenha(); }
        }
        if (sair) break;
        XNextEvent(d, &e);
        if (est_pediu_fechar(&e)) break;
        if (e.type == Expose && e.xexpose.count == 0) desenha();
        else if (e.type == ConfigureNotify && (e.xconfigure.width != W || e.xconfigure.height != H)) {
            W = e.xconfigure.width; H = e.xconfigure.height; cairo_xlib_surface_set_size(sup, W, H); desenha();
        } else if (e.type == KeyPress) { tecla(&e.xkey); desenha(); }
        else if (e.type == ButtonPress && (e.xbutton.button == 4 || e.xbutton.button == 5)) { rol_res += e.xbutton.button == 4 ? -60 : 60; if (rol_res < 0) rol_res = 0; desenha(); }
        else if (e.type == ButtonPress && e.xbutton.button == 3) {   /* toque longo (brisa-texto): seleção no campo de busca */
            if (tela == T_CIDADE && zona_em(e.xbutton.x, e.xbutton.y) == Z_BUSCA && !est_mt.aberto) {
                teclado(1); est_mt_abre(e.xbutton.x, e.xbutton.y, 0); alvo = -2; desenha();
            }
        }
        else if (e.type == ButtonPress && e.xbutton.button == 1) {
            if (est_mt_aperta(e.xbutton.x, e.xbutton.y)) { alvo = -2; continue; }
            alvo = zona_em(e.xbutton.x, e.xbutton.y); py0 = e.xbutton.y; arrastou = 0; rol0 = rol_res;
            est_gesto_aperta(&gst, &e.xbutton);   /* 23/12 (NO6): toque × rolagem */
            if (alvo != Z_LISTA && alvo >= 0) { est_realca(cr, sup, e.xbutton.x, e.xbutton.y); XFlush(d); }
        } else if (e.type == MotionNotify && alvo >= 0) {
            while (XCheckTypedWindowEvent(d, win, MotionNotify, &e)) ;
            est_gesto_move(&gst, e.xmotion.x, e.xmotion.y);
            int dy = e.xmotion.y - py0;
            if (tela == T_CIDADE && !est_mt.aberto && (alvo == Z_LISTA || alvo == Z_AUTO || alvo >= Z_RES) && (arrastou || abs(dy) > 14)) {
                arrastou = 1; rol_res = rol0 - dy;
                double maxr = (nres + 1) * 64 - alt_res + 8; if (maxr < 0) maxr = 0;
                if (rol_res > maxr) rol_res = maxr;
                if (rol_res < 0) rol_res = 0;
                desenha();
            }
        } else if (e.type == ButtonRelease && e.xbutton.button == 1) {
            if (alvo == -2) { alvo = -1; desenha(); continue; }
            int z = zona_em(e.xbutton.x, e.xbutton.y);
            if (est_mt.aberto && !arrastou && alvo != -1) { toque(z); alvo = -1; desenha(); continue; }
            int gclique = est_gesto_clique(&gst, &e.xbutton);   /* item da lista: só toque curto e parado (est_toque_eh_clique) */
            if (!arrastou && alvo >= 0 && (alvo >= Z_RES || (alvo == Z_AUTO && tela == T_CIDADE) ? gclique : z == alvo)) toque(alvo);
            alvo = -1; arrastou = 0; desenha();
        }
    }
    if (teclado_vis) est_executa("teclado esconder");
    XDestroyWindow(d, win); XCloseDisplay(d);
    return 0;
}
