/*
 * info-cliente.h — cliente do serviço Brisa Info (21/12/2026; projetos/brisa-info, docs/33-brisa-info.md).
 * Usado pelos apps Tempo, Rádio e podcasts, Notícias e Conversor. Inclua DEPOIS do estacao.h e do idioma.h.
 *  - configuração: /mnt/sd/info.conf (servidor=http://IP:8099, token=...; root 600). INFO_CONF=arquivo troca (teste);
 *  - pedido assíncrono SEM thread: um processo filho faz o HTTP e escreve "CÓDIGO\n" + corpo num pipe; o app põe o fd
 *    no select e lê quando chegar (info_pede / info_recebe). Em repouso nada roda;
 *  - cache em disco da última resposta boa (/root/.estacao/info/<nome>.txt): sem rede, o app mostra o que tinha;
 *  - som: info_toca abre a conexão num filho, confere o 200 e vira "mpg123 -q -" lendo do próprio socket (o token não
 *    aparece na linha de comando). Um pipe de estado fecha quando o mpg123 sai (o app percebe pelo select);
 *  - info_quebra: texto quebrado em linhas na largura (cairo), para manchetes e resumos. F6 (24/12): cada linha entra no
 *    EST_TEXTO_LOG (texto-apps); o desenho não muda.
 * Os apps ignoram SIGCHLD (o kernel recolhe os filhos).
 */
#ifndef INFO_CLIENTE_H
#define INFO_CLIENTE_H
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>

static char info_host[128], info_porta[8] = "8099", info_token[128];
static __attribute__((unused)) int info_conf(void) {
    const char *a = getenv("INFO_CONF"); FILE *f = fopen(a && *a ? a : "/mnt/sd/info.conf", "r"); if (!f) return -1;
    char l[300], url[200] = "";
    while (fgets(l, sizeof l, f)) {
        l[strcspn(l, "\r\n")] = 0;
        if (!strncmp(l, "servidor=", 9)) snprintf(url, sizeof url, "%.199s", l + 9);
        else if (!strncmp(l, "token=", 6)) snprintf(info_token, sizeof info_token, "%.127s", l + 6);
    }
    fclose(f);
    const char *u = !strncmp(url, "http://", 7) ? url + 7 : url;
    snprintf(info_host, sizeof info_host, "%.*s", (int)strcspn(u, "/"), u);
    char *dp = strchr(info_host, ':'); if (dp) { *dp = 0; snprintf(info_porta, sizeof info_porta, "%.7s", dp + 1); }
    return info_host[0] && info_token[0] ? 0 : -1;
}
/* conecta e manda o pedido; devolve o socket (ou -1) */
static int info_abre(const char *metodo, const char *cam, const char *corpo, int prazo) {
    struct addrinfo dica = {0}, *r = NULL; dica.ai_socktype = SOCK_STREAM;
    if (!info_host[0] || getaddrinfo(info_host, info_porta, &dica, &r) || !r) return -1;
    int fd = socket(r->ai_family, SOCK_STREAM | SOCK_CLOEXEC, 0);
    struct timeval to = {prazo, 0};
    if (fd >= 0) { setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof to); setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &to, sizeof to); }
    if (fd < 0 || connect(fd, r->ai_addr, r->ai_addrlen)) { freeaddrinfo(r); if (fd >= 0) close(fd); return -1; }
    freeaddrinfo(r);
    char ped[1400]; size_t nc = corpo ? strlen(corpo) : 0;
    int n = snprintf(ped, sizeof ped, "%s %s HTTP/1.0\r\nHost: %s\r\nX-Info-Token: %s\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
                     metodo, cam, info_host, info_token, nc);
    if (n >= (int)sizeof ped || write(fd, ped, n) != n || (nc && write(fd, corpo, nc) != (ssize_t)nc)) { close(fd); return -1; }
    return fd;
}
/* lê o cabeçalho byte a byte (para o socket seguir no ponto do corpo); devolve o código HTTP ou -1 */
static int info_cabecalho(int fd, char *extra, size_t nextra) {
    char h[2048]; size_t k = 0;
    while (k + 1 < sizeof h) {
        ssize_t m = read(fd, h + k, 1);
        if (m < 0 && errno == EINTR) continue;
        if (m <= 0) return -1;
        k++; if (k >= 4 && !memcmp(h + k - 4, "\r\n\r\n", 4)) break;
    }
    h[k] = 0;
    if (strncmp(h, "HTTP/1.", 7)) return -1;
    if (extra && nextra) { extra[0] = 0; char *x = strstr(h, "X-Duracao: "); if (x) snprintf(extra, nextra, "%.*s", (int)strcspn(x + 11, "\r\n"), x + 11); }
    return atoi(h + 9);
}

/* ---- pedido assíncrono ---- */
typedef struct { int fd; char *b; size_t n, cap; int tag, cod; } InfoPed;
static __attribute__((unused)) int info_pede(InfoPed *p, const char *metodo, const char *cam, const char *corpo, int tag) {
    int pp[2]; if (pipe(pp)) return -1;
    pid_t f = fork();
    if (f < 0) { close(pp[0]); close(pp[1]); return -1; }
    if (f == 0) {
        close(pp[0]); signal(SIGPIPE, SIG_IGN);
        int s = info_abre(metodo, cam, corpo, 25), cod = s >= 0 ? info_cabecalho(s, NULL, 0) : -1;
        char c[16]; int n = snprintf(c, sizeof c, "%d\n", cod); if (write(pp[1], c, n) != n) _exit(1);
        if (s >= 0) { char b[8192]; ssize_t m; size_t tot = 0;
            while ((m = read(s, b, sizeof b)) > 0 && tot < (2u << 20)) { if (write(pp[1], b, m) != m) break; tot += m; } }
        _exit(0);
    }
    close(pp[1]); fcntl(pp[0], F_SETFD, FD_CLOEXEC);
    free(p->b); memset(p, 0, sizeof *p); p->fd = pp[0]; p->tag = tag; p->cod = -1;
    return 0;
}
/* chamar quando p->fd estiver legível; 1 = terminou (p->cod, p->b/p->n com o corpo, terminado em 0) */
static __attribute__((unused)) int info_recebe(InfoPed *p) {
    if (p->fd <= 0) return 0;
    if (p->n + 8193 > p->cap) { p->cap = p->cap ? p->cap * 2 : 16384; while (p->n + 8193 > p->cap) p->cap *= 2; p->b = realloc(p->b, p->cap); }
    ssize_t m = read(p->fd, p->b + p->n, 8192);
    if (m < 0 && errno == EINTR) return 0;
    if (m > 0) { p->n += m; p->b[p->n] = 0; return 0; }
    close(p->fd); p->fd = 0;
    if (!p->b) { p->b = malloc(1); p->n = 0; }
    p->b[p->n] = 0;
    char *nl = memchr(p->b, '\n', p->n);
    if (nl) { p->cod = atoi(p->b); size_t k = nl + 1 - p->b; memmove(p->b, nl + 1, p->n - k + 1); p->n -= k; }
    return 1;
}

/* ---- cache em disco ---- */
static __attribute__((unused)) void info_cache_arq(const char *nome, char *o, size_t n) {
    const char *d = getenv("INFO_CACHE"); snprintf(o, n, "%s/%s.txt", d && *d ? d : "/root/.estacao/info", nome);
}
static __attribute__((unused)) void info_cache_grava(const char *nome, const char *b, size_t n) {
    char a[400], t[410]; info_cache_arq(nome, a, sizeof a);
    char dir[400]; snprintf(dir, sizeof dir, "%s", a); char *s = strrchr(dir, '/'); if (s) { *s = 0; char c[420]; snprintf(c, sizeof c, "%s", dir);
        for (char *q = c + 1; *q; q++) { if (*q == '/') { *q = 0; mkdir(c, 0700); *q = '/'; } }
        mkdir(c, 0700); }
    snprintf(t, sizeof t, "%s.novo", a); FILE *f = fopen(t, "w"); if (!f) return;
    fwrite(b, 1, n, f); fclose(f); rename(t, a);
}
static __attribute__((unused)) char *info_cache_le(const char *nome, time_t *quando) {
    char a[400]; info_cache_arq(nome, a, sizeof a); struct stat st;
    if (stat(a, &st)) return NULL;
    if (quando) *quando = st.st_mtime;
    FILE *f = fopen(a, "r"); if (!f) return NULL;
    char *b = malloc(st.st_size + 1); size_t r = fread(b, 1, st.st_size, f); b[r] = 0; fclose(f); return b;
}

/* ---- som: mpg123 lendo do socket ---- */
typedef struct { pid_t pid; int fd; int pausado; } InfoSom;
/* fd fica legível com "OK\n" (tocando), "E<código>\n" (erro) e EOF quando o tocador sai */
static __attribute__((unused)) int info_toca(InfoSom *s, const char *cam, char *dur, size_t ndur) {
    int pp[2]; if (pipe(pp)) return -1;
    if (dur && ndur) dur[0] = 0;
    pid_t f = fork();
    if (f < 0) { close(pp[0]); close(pp[1]); return -1; }
    if (f == 0) {
        setsid(); close(pp[0]); signal(SIGPIPE, SIG_DFL); signal(SIGCHLD, SIG_DFL);
        int k = info_abre("GET", cam, NULL, 30); char x[32] = "";
        int cod = k >= 0 ? info_cabecalho(k, x, sizeof x) : -1;
        char l[48]; int n = cod == 200 ? snprintf(l, sizeof l, "OK %s\n", x) : snprintf(l, sizeof l, "E%d\n", cod);
        if (write(pp[1], l, n) != n || cod != 200) _exit(1);
        int fl = fcntl(k, F_GETFD); fcntl(k, F_SETFD, fl & ~FD_CLOEXEC);
        struct timeval sem = {0, 0}; setsockopt(k, SOL_SOCKET, SO_RCVTIMEO, &sem, sizeof sem);   /* rádio: sem prazo de leitura */
        dup2(k, 0); close(k);
        int nul = open("/dev/null", O_RDWR); if (nul >= 0) { dup2(nul, 1); dup2(nul, 2); close(nul); }
        const char *tc = getenv("INFO_TOCADOR");   /* teste no PC sem som: INFO_TOCADOR="mpg123 -o null" */
        if (tc && *tc) execl("/bin/sh", "sh", "-c", tc, (char *)NULL);   /* lê o stdin herdado */
        execlp("mpg123", "mpg123", "-q", "-", (char *)NULL);
        _exit(127);
    }
    close(pp[1]); fcntl(pp[0], F_SETFD, FD_CLOEXEC);
    s->pid = f; s->fd = pp[0]; s->pausado = 0;
    return 0;
}
static __attribute__((unused)) void info_para(InfoSom *s) {
    if (s->pid > 0) { kill(-s->pid, SIGCONT); kill(-s->pid, SIGTERM); kill(s->pid, SIGTERM); }
    if (s->fd > 0) close(s->fd);
    s->pid = 0; s->fd = 0; s->pausado = 0;
}
static __attribute__((unused)) void info_pausa(InfoSom *s, int pausa) {
    if (s->pid <= 0) return;
    kill(-s->pid, pausa ? SIGSTOP : SIGCONT); s->pausado = pausa;
}

/* ---- texto ---- */
/* próximo campo TSV (no próprio buffer) */
static __attribute__((unused)) char *info_campo(char **p) {
    char *s = *p; if (!s) return (char *)"";
    char *t = strchr(s, '\t'); if (t) { *t = 0; *p = t + 1; } else *p = NULL;
    return s;
}
/* quebra s na largura larg (fonte tam, negrito) e desenha a partir da linha de base y, com altura lh; até maxl linhas
   (a última ganha "…" se faltar texto). desenha=0 só conta. Devolve as linhas usadas. */
static __attribute__((unused)) int info_quebra(cairo_t *c, const char *s, double x, double y, double tam, int negrito, double larg, double lh, int maxl, int desenha) {
    cairo_select_font_face(c, "DejaVu Sans", 0, negrito ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(c, tam * EST_FONTE);
    int nl = 0; const char *p = s; char lin[1024];
    while (*p && nl < maxl) {
        while (*p == ' ') p++;
        if (!*p) break;
        size_t ult = 0, k = 0; const char *q = p;
        while (*q) {
            size_t pal = strcspn(q, " "); if (k + pal + 1 >= sizeof lin) break;
            memcpy(lin + k, q, pal); lin[k + pal] = 0;
            cairo_text_extents_t te; cairo_text_extents(c, lin, &te);
            if (te.x_advance > larg && ult) break;
            if (te.x_advance > larg) {   /* palavra maior que a linha: corta no caractere */
                size_t j = k + pal; while (j > k + 1) { j--; while (j > k && ((unsigned char)lin[j] & 0xC0) == 0x80) j--; lin[j] = 0; cairo_text_extents(c, lin, &te); if (te.x_advance <= larg) break; }
                ult = j; q += j - k; k = j; break;
            }
            k += pal; ult = k; q += pal;
            if (*q == ' ') { lin[k++] = ' '; q++; }
        }
        lin[ult] = 0; while (ult && lin[ult - 1] == ' ') lin[--ult] = 0;
        int ultima = nl == maxl - 1 && *q;
        if (ultima) {   /* reticências na última linha */
            char t[1100]; snprintf(t, sizeof t, "%s…", lin); cairo_text_extents_t te; cairo_text_extents(c, t, &te);
            while (te.x_advance > larg && ult > 0) { ult--; while (ult && ((unsigned char)lin[ult] & 0xC0) == 0x80) ult--; lin[ult] = 0; snprintf(t, sizeof t, "%s…", lin); cairo_text_extents(c, t, &te); }
            if (desenha) { cairo_move_to(c, x, y + nl * lh); cairo_show_text(c, t); cairo_new_path(c);
                if (est_tlog_ok) { cairo_text_extents_t t2; cairo_text_extents(c, t, &t2); est_tlog(c, t, x, y + nl * lh, t2.x_advance, tam * EST_FONTE, 1, 0, est_piso(tam * EST_FONTE)); } }
        } else if (desenha) { cairo_move_to(c, x, y + nl * lh); cairo_show_text(c, lin); cairo_new_path(c);
            if (est_tlog_ok) { cairo_text_extents_t t2; cairo_text_extents(c, lin, &t2); est_tlog(c, lin, x, y + nl * lh, t2.x_advance, tam * EST_FONTE, 0, 0, est_piso(tam * EST_FONTE)); } }
        nl++; p = q;
    }
    return nl;
}
/* "há 5 min", "há 2 h", "ontem", "12/12" */
static __attribute__((unused)) void info_quando(time_t t, char *o, size_t n) {
    time_t h = time(NULL); long d = (long)(h - t);
    if (t <= 0) { o[0] = 0; return; }
    if (d < 60) snprintf(o, n, "%s", EST_TR("agora"));
    else if (d < 3600) snprintf(o, n, EST_TR("há %ld min"), d / 60);
    else if (d < 86400) snprintf(o, n, EST_TR("há %ld h"), d / 3600);
    else { struct tm a; localtime_r(&t, &a); snprintf(o, n, "%02d/%02d", a.tm_mday, a.tm_mon + 1); }
}
#endif
