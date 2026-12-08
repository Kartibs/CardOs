/*
 * cardos-remoted : serveur de la telecommande.
 *
 *  - HTTP sur le port 80 : GET /?t=<code> ouvre une session (code a usage
 *    unique, cookie cardos_s), GET / renvoie la page si la session existe.
 *  - WebSocket /ws : envoie l'ecran (framebuffer RGB565, seulement le
 *    rectangle modifie, une image apres chaque accuse "a" du navigateur) et
 *    recoit les touches ("p <code> <mods>") injectees par uinput.
 *  - Etat pour l'appli : <statedir>/state (token=, clients=), <statedir>/pid.
 *    SIGUSR1 = nouveau code, SIGTERM = arret.
 *
 * Variables de test : CARDOS_REMOTE_FB (fichier), CARDOS_REMOTE_FB_GEOM
 * ("LxHxBPP" pour un fichier ordinaire), CARDOS_REMOTE_NO_UINPUT=1.
 */
#define _GNU_SOURCE
#include "remote_core.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/uinput.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MAX_CLIENTS  8
#define MAX_SESSIONS 8
#define FRAME_MS     50      /* 20 images/s au plus */
#define HTTP_TIMEOUT 10000

static volatile sig_atomic_t g_stop, g_new_token;
static char g_statedir[256] = "/var/run/cardos-remote";
static char g_token[RC_TOKEN_HEX + 1];
static char g_sessions[MAX_SESSIONS][RC_SESSION_HEX + 1];
static unsigned g_next_session;
static char *g_page;
static size_t g_page_len;
static int g_uinput = -1;

/* Framebuffer */
static int g_fb = -1;
static int g_w, g_h, g_bpp, g_stride;
static struct fb_var_screeninfo g_var;
static uint16_t *g_cur;     /* image courante en RGB565 compact */

typedef struct {
    int fd;
    bool ws;
    bool ready;              /* le navigateur a affiche l'image precedente */
    bool has_prev;
    uint16_t *prev;
    uint8_t in[8192];
    size_t inlen;
    long long since;         /* ms, pour l'expiration des requetes HTTP */
} client_t;
static client_t g_cl[MAX_CLIENTS];

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void on_signal(int s)
{
    if (s == SIGUSR1) g_new_token = 1;
    else g_stop = 1;
}

/* ------------------------------------------------------------------------ */
/* Etat partage avec l'appli                                                */
/* ------------------------------------------------------------------------ */

static void write_state(void)
{
    int n = 0;
    for (int i = 0; i < MAX_CLIENTS; i++) n += g_cl[i].fd >= 0 && g_cl[i].ws;
    char tmp[300], dst[300];
    snprintf(tmp, sizeof(tmp), "%s/state.tmp", g_statedir);
    snprintf(dst, sizeof(dst), "%s/state", g_statedir);
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "token=%s\nclients=%d\n", g_token, n);
    fclose(f);
    rename(tmp, dst);
}

static void new_token(void)
{
    if (rc_random_hex(g_token, RC_TOKEN_HEX / 2)) g_token[0] = '\0';
    write_state();
}

static bool session_valid(const char *sid)
{
    if (!sid[0]) return false;
    for (int i = 0; i < MAX_SESSIONS; i++)
        if (g_sessions[i][0] && !strcmp(g_sessions[i], sid)) return true;
    return false;
}

static const char *session_new(void)
{
    char *s = g_sessions[g_next_session++ % MAX_SESSIONS];
    if (rc_random_hex(s, RC_SESSION_HEX / 2)) s[0] = '\0';
    return s;
}

/* ------------------------------------------------------------------------ */
/* Framebuffer                                                              */
/* ------------------------------------------------------------------------ */

static int fb_open(void)
{
    const char *path = getenv("CARDOS_REMOTE_FB");
    if (!path || !*path) path = access("/dev/fb_lcd", F_OK) ? "/dev/fb0" : "/dev/fb_lcd";
    g_fb = open(path, O_RDONLY | O_CLOEXEC);
    if (g_fb < 0) { fprintf(stderr, "remoted: %s: %s\n", path, strerror(errno)); return -1; }

    const char *geom = getenv("CARDOS_REMOTE_FB_GEOM");
    struct fb_fix_screeninfo fix;
    if (geom && sscanf(geom, "%dx%dx%d", &g_w, &g_h, &g_bpp) == 3) {
        g_stride = g_w * g_bpp / 8;
        memset(&g_var, 0, sizeof(g_var));
        g_var.red.offset = 16; g_var.green.offset = 8; g_var.blue.offset = 0;
        g_var.red.length = g_var.green.length = g_var.blue.length = 8;
    } else if (!ioctl(g_fb, FBIOGET_VSCREENINFO, &g_var) && !ioctl(g_fb, FBIOGET_FSCREENINFO, &fix)) {
        g_w = (int)g_var.xres; g_h = (int)g_var.yres;
        g_bpp = (int)g_var.bits_per_pixel; g_stride = (int)fix.line_length;
    } else {
        fprintf(stderr, "remoted: geometrie du framebuffer illisible\n");
        return -1;
    }
    if ((g_bpp != 16 && g_bpp != 32) || g_w <= 0 || g_h <= 0 || g_w > 2048 || g_h > 2048) {
        fprintf(stderr, "remoted: framebuffer %dx%d %d bits non gere\n", g_w, g_h, g_bpp);
        return -1;
    }
    fprintf(stderr, "remoted: ecran %s %dx%d %d bits\n", path, g_w, g_h, g_bpp);
    g_cur = calloc((size_t)g_w * g_h, 2);
    return g_cur ? 0 : -1;
}

static int fb_read(void)
{
    static uint8_t *row;
    if (!row) row = malloc((size_t)g_stride);
    off_t base = 0;
    struct fb_var_screeninfo v;
    if (!getenv("CARDOS_REMOTE_FB_GEOM") && !ioctl(g_fb, FBIOGET_VSCREENINFO, &v))
        base = (off_t)v.yoffset * g_stride;
    for (int y = 0; y < g_h; y++) {
        if (pread(g_fb, row, (size_t)g_stride, base + (off_t)y * g_stride) != g_stride) return -1;
        uint16_t *d = g_cur + (size_t)y * g_w;
        if (g_bpp == 16) {
            memcpy(d, row, (size_t)g_w * 2);
        } else {
            const uint32_t *s = (const uint32_t *)row;
            for (int x = 0; x < g_w; x++) {
                uint32_t p = s[x];
                unsigned r = (p >> g_var.red.offset) & 0xff;
                unsigned g = (p >> g_var.green.offset) & 0xff;
                unsigned b = (p >> g_var.blue.offset) & 0xff;
                d[x] = (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
            }
        }
    }
    return 0;
}

/* ------------------------------------------------------------------------ */
/* Clavier virtuel (uinput)                                                 */
/* ------------------------------------------------------------------------ */

static int uinput_open(void)
{
    if (getenv("CARDOS_REMOTE_NO_UINPUT")) return 0;
    int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) { fprintf(stderr, "remoted: /dev/uinput: %s\n", strerror(errno)); return -1; }
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_EVBIT, EV_SYN);
    for (int c = 1; c < 256; c++)
        if (rc_key_allowed(c)) ioctl(fd, UI_SET_KEYBIT, c);
    struct uinput_setup us;
    memset(&us, 0, sizeof(us));
    us.id.bustype = BUS_VIRTUAL;
    us.id.vendor = 0xCA4D;
    us.id.product = 0x0001;
    snprintf(us.name, sizeof(us.name), "cardos-remote"); /* reconnu par libcardos */
    if (ioctl(fd, UI_DEV_SETUP, &us) || ioctl(fd, UI_DEV_CREATE)) {
        fprintf(stderr, "remoted: uinput: %s\n", strerror(errno));
        close(fd);
        return -1;
    }
    g_uinput = fd;
    return 0;
}

static void emit(int type, int code, int value)
{
    struct input_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = (uint16_t)type;
    ev.code = (uint16_t)code;
    ev.value = value;
    if (write(g_uinput, &ev, sizeof(ev)) < 0) {}
}

static void press(int code, int mods)
{
    if (getenv("CARDOS_REMOTE_NO_UINPUT")) { fprintf(stderr, "remoted: touche %d mods %d\n", code, mods); return; }
    if (g_uinput < 0) return;
    if (mods & RC_MOD_CTRL)  { emit(EV_KEY, KEY_LEFTCTRL, 1); emit(EV_SYN, SYN_REPORT, 0); }
    if (mods & RC_MOD_SHIFT) { emit(EV_KEY, KEY_LEFTSHIFT, 1); emit(EV_SYN, SYN_REPORT, 0); }
    emit(EV_KEY, code, 1); emit(EV_SYN, SYN_REPORT, 0);
    emit(EV_KEY, code, 0); emit(EV_SYN, SYN_REPORT, 0);
    if (mods & RC_MOD_SHIFT) { emit(EV_KEY, KEY_LEFTSHIFT, 0); emit(EV_SYN, SYN_REPORT, 0); }
    if (mods & RC_MOD_CTRL)  { emit(EV_KEY, KEY_LEFTCTRL, 0); emit(EV_SYN, SYN_REPORT, 0); }
}

/* ------------------------------------------------------------------------ */
/* Clients                                                                  */
/* ------------------------------------------------------------------------ */

static void client_close(client_t *c)
{
    bool was_ws = c->ws;
    if (c->fd >= 0) close(c->fd);
    c->fd = -1;
    c->ws = c->ready = c->has_prev = false;
    c->inlen = 0;
    free(c->prev);
    c->prev = NULL;
    if (was_ws) write_state();
}

/* Envoi complet (socket bloquante avec delai d'1 s). */
static int send_all(client_t *c, const void *data, size_t len)
{
    const uint8_t *p = data;
    while (len) {
        ssize_t n = send(c->fd, p, len, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

static void http_reply(client_t *c, const char *status, const char *type,
                       const char *extra, const char *body, size_t blen)
{
    char h[512];
    int n = snprintf(h, sizeof(h),
                     "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                     "Cache-Control: no-store\r\nConnection: close\r\n%s\r\n",
                     status, type, blen, extra ? extra : "");
    if (send_all(c, h, (size_t)n) == 0 && blen) send_all(c, body, blen);
    client_close(c);
}

static const char k_denied[] =
    "<!doctype html><html lang=\"fr\"><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
    "<title>CardOS</title></head>"
    "<body style=\"background:#101418;color:#e6e6e6;font-family:sans-serif;padding:24px\">"
    "<h2>Code expir\xc3\xa9</h2><p>Ce code a d\xc3\xa9j\xc3\xa0 servi. Scanne le QR code "
    "affich\xc3\xa9 par l'appli T\xc3\xa9l\xc3\xa9" "commande du Cardputer.</p></body></html>";

static void handle_http(client_t *c)
{
    rc_http_req_t req;
    int hl = rc_http_parse((const char *)c->in, c->inlen, &req);
    if (hl == 0) return;
    if (hl < 0 || strcmp(req.method, "GET")) {
        http_reply(c, "400 Bad Request", "text/plain", NULL, "", 0);
        return;
    }

    if (!strcmp(req.path, "/")) {
        if (req.token[0] && g_token[0] && !strcmp(req.token, g_token)) {
            /* Code valide : il est consomme, la session ouverte */
            const char *sid = session_new();
            new_token();
            char cookie[128];
            snprintf(cookie, sizeof(cookie),
                     "Set-Cookie: cardos_s=%s; Path=/; HttpOnly; SameSite=Lax\r\n", sid);
            fprintf(stderr, "remoted: nouvelle session\n");
            http_reply(c, "200 OK", "text/html; charset=utf-8", cookie, g_page, g_page_len);
        } else if (session_valid(req.session)) {
            http_reply(c, "200 OK", "text/html; charset=utf-8", NULL, g_page, g_page_len);
        } else {
            http_reply(c, "403 Forbidden", "text/html; charset=utf-8", NULL,
                       k_denied, sizeof(k_denied) - 1);
        }
        return;
    }
    if (!strcmp(req.path, "/ping")) {
        if (session_valid(req.session)) http_reply(c, "200 OK", "text/plain", NULL, "ok", 2);
        else http_reply(c, "403 Forbidden", "text/plain", NULL, "session", 7);
        return;
    }
    if (!strcmp(req.path, "/ws")) {
        if (!session_valid(req.session)) {
            http_reply(c, "403 Forbidden", "text/plain", NULL, "", 0);
            return;
        }
        if (!req.upgrade_ws || !req.ws_key[0]) {
            http_reply(c, "400 Bad Request", "text/plain", NULL, "", 0);
            return;
        }
        char acc[29], h[256];
        rc_ws_accept(req.ws_key, acc);
        int n = snprintf(h, sizeof(h),
                         "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                         "Connection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n", acc);
        if (send_all(c, h, (size_t)n)) { client_close(c); return; }
        memmove(c->in, c->in + hl, c->inlen - (size_t)hl);
        c->inlen -= (size_t)hl;
        c->ws = true;
        c->ready = true;
        c->has_prev = false;
        c->prev = calloc((size_t)g_w * g_h, 2);
        if (!c->prev) { client_close(c); return; }
        int one = 1;
        setsockopt(c->fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        fprintf(stderr, "remoted: ecran connecte\n");
        write_state();
        return;
    }
    if (!strcmp(req.path, "/favicon.ico")) {
        http_reply(c, "404 Not Found", "text/plain", NULL, "", 0);
        return;
    }
    http_reply(c, "404 Not Found", "text/plain", NULL, "introuvable", 11);
}

static void handle_ws(client_t *c)
{
    for (;;) {
        int op;
        bool fin;
        uint8_t *pl;
        size_t plen;
        int n = rc_ws_parse(c->in, c->inlen, &op, &fin, &pl, &plen);
        if (n == 0) return;
        if (n < 0 || !fin) { client_close(c); return; }
        if (op == 8) { /* fermeture : on repond puis on coupe */
            uint8_t h[10];
            size_t hl = rc_ws_header(h, 8, 0);
            send_all(c, h, hl);
            client_close(c);
            return;
        }
        if (op == 9) { /* ping -> pong */
            uint8_t h[10];
            size_t hl = rc_ws_header(h, 10, plen);
            if (send_all(c, h, hl) || send_all(c, pl, plen)) { client_close(c); return; }
        } else if (op == 1) {
            int code, mods;
            if (plen == 1 && pl[0] == 'a') c->ready = true;
            else if (plen == 1 && pl[0] == 'r') { c->has_prev = false; c->ready = true; }
            else if (!rc_parse_key_cmd((const char *)pl, plen, &code, &mods)) press(code, mods);
        }
        memmove(c->in, c->in + n, c->inlen - (size_t)n);
        c->inlen -= (size_t)n;
    }
}

static void send_frames(void)
{
    bool any = false;
    for (int i = 0; i < MAX_CLIENTS; i++) any |= g_cl[i].fd >= 0 && g_cl[i].ws && g_cl[i].ready;
    if (!any || fb_read()) return;

    for (int i = 0; i < MAX_CLIENTS; i++) {
        client_t *c = &g_cl[i];
        if (c->fd < 0 || !c->ws || !c->ready) continue;
        int x = 0, y = 0, w = g_w, h = g_h;
        if (c->has_prev && !rc_diff_rect(c->prev, g_cur, g_w, g_h, &x, &y, &w, &h)) continue;

        /* Message binaire : type(1) 0 L H x y w h (u16 LE) puis w*h pixels RGB565 LE */
        size_t body = 14 + (size_t)w * h * 2;
        uint8_t *msg = malloc(10 + body);
        if (!msg) continue;
        size_t hl = rc_ws_header(msg, 2, body);
        uint8_t *p = msg + hl;
        uint16_t hdr[6] = { (uint16_t)g_w, (uint16_t)g_h, (uint16_t)x, (uint16_t)y, (uint16_t)w, (uint16_t)h };
        p[0] = 1; p[1] = 0;
        for (int k = 0; k < 6; k++) { p[2 + 2 * k] = hdr[k] & 0xff; p[3 + 2 * k] = hdr[k] >> 8; }
        uint8_t *px = p + 14;
        for (int r = 0; r < h; r++) {
            const uint16_t *src = g_cur + (size_t)(y + r) * g_w + x;
            for (int k = 0; k < w; k++) { px[0] = src[k] & 0xff; px[1] = src[k] >> 8; px += 2; }
        }
        int err = send_all(c, msg, hl + body);
        free(msg);
        if (err) { client_close(c); continue; }
        memcpy(c->prev, g_cur, (size_t)g_w * g_h * 2);
        c->has_prev = true;
        c->ready = false;
    }
}

/* ------------------------------------------------------------------------ */

static int load_page(const char *dir)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/index.html", dir);
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "remoted: %s: %s\n", path, strerror(errno)); return -1; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    g_page = malloc((size_t)n + 1);
    if (!g_page || fread(g_page, 1, (size_t)n, f) != (size_t)n) { fclose(f); return -1; }
    fclose(f);
    g_page_len = (size_t)n;
    return 0;
}

int main(int argc, char **argv)
{
    int port = 80;
    const char *www = ".";
    int opt;
    while ((opt = getopt(argc, argv, "p:w:s:")) != -1) {
        if (opt == 'p') port = atoi(optarg);
        else if (opt == 'w') www = optarg;
        else if (opt == 's') snprintf(g_statedir, sizeof(g_statedir), "%s", optarg);
        else { fprintf(stderr, "usage: %s [-p port] [-w www] [-s etat]\n", argv[0]); return 2; }
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGUSR1, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    for (int i = 0; i < MAX_CLIENTS; i++) g_cl[i].fd = -1;
    if (load_page(www) || fb_open()) return 1;
    if (uinput_open()) fprintf(stderr, "remoted: clavier distant indisponible\n");

    int ls = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    int one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(ls, (struct sockaddr *)&a, sizeof(a)) || listen(ls, 8)) {
        fprintf(stderr, "remoted: port %d: %s\n", port, strerror(errno));
        return 1;
    }

    mkdir(g_statedir, 0755);
    char pidpath[300];
    snprintf(pidpath, sizeof(pidpath), "%s/pid", g_statedir);
    FILE *pf = fopen(pidpath, "w");
    if (pf) { fprintf(pf, "%d\n", (int)getpid()); fclose(pf); }
    new_token();
    fprintf(stderr, "remoted: en ecoute sur le port %d\n", port);

    long long last_frame = 0;
    while (!g_stop) {
        if (g_new_token) { g_new_token = 0; new_token(); }

        struct pollfd pfd[MAX_CLIENTS + 1];
        int map[MAX_CLIENTS + 1], n = 0;
        pfd[n].fd = ls; pfd[n].events = POLLIN; map[n++] = -1;
        for (int i = 0; i < MAX_CLIENTS; i++)
            if (g_cl[i].fd >= 0) { pfd[n].fd = g_cl[i].fd; pfd[n].events = POLLIN; map[n++] = i; }

        long long t = now_ms();
        int wait = (int)(last_frame + FRAME_MS - t);
        if (wait < 0) wait = 0;
        if (poll(pfd, (nfds_t)n, wait) < 0 && errno != EINTR) break;

        for (int k = 0; k < n; k++) {
            if (!pfd[k].revents) continue;
            if (map[k] < 0) {
                int fd = accept4(ls, NULL, NULL, SOCK_CLOEXEC);
                if (fd < 0) continue;
                int slot = -1;
                for (int i = 0; i < MAX_CLIENTS; i++) if (g_cl[i].fd < 0) { slot = i; break; }
                if (slot < 0) { close(fd); continue; }
                struct timeval tv = { 1, 0 };
                setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
                g_cl[slot].fd = fd;
                g_cl[slot].inlen = 0;
                g_cl[slot].since = now_ms();
                continue;
            }
            client_t *c = &g_cl[map[k]];
            if (c->fd < 0) continue;
            ssize_t r = recv(c->fd, c->in + c->inlen, sizeof(c->in) - c->inlen, MSG_DONTWAIT);
            if (r <= 0) {
                if (r < 0 && (errno == EAGAIN || errno == EINTR)) continue;
                client_close(c);
                continue;
            }
            c->inlen += (size_t)r;
            if (c->ws) handle_ws(c);
            else handle_http(c);
            if (c->fd >= 0 && c->inlen == sizeof(c->in)) client_close(c);
        }

        t = now_ms();
        for (int i = 0; i < MAX_CLIENTS; i++)
            if (g_cl[i].fd >= 0 && !g_cl[i].ws && t - g_cl[i].since > HTTP_TIMEOUT)
                client_close(&g_cl[i]);
        if (t - last_frame >= FRAME_MS) {
            last_frame = t;
            send_frames();
        }
    }

    for (int i = 0; i < MAX_CLIENTS; i++) if (g_cl[i].fd >= 0) client_close(&g_cl[i]);
    if (g_uinput >= 0) { ioctl(g_uinput, UI_DEV_DESTROY); close(g_uinput); }
    char sp[300];
    snprintf(sp, sizeof(sp), "%s/state", g_statedir);
    unlink(sp);
    unlink(pidpath);
    fprintf(stderr, "remoted: arret\n");
    return 0;
}
