#define _GNU_SOURCE
#include "remote_core.h"

#include <ctype.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include <linux/input-event-codes.h>

/* ------------------------------------------------------------------------ */
/* SHA-1 (RFC 3174) et base64                                               */
/* ------------------------------------------------------------------------ */

static uint32_t rol(uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }

static void sha1_block(uint32_t h[5], const uint8_t *p)
{
    uint32_t w[80];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 |
               (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20)      { f = (b & c) | (~b & d);           k = 0x5A827999; }
        else if (i < 40) { f = b ^ c ^ d;                    k = 0x6ED9EBA1; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d);  k = 0x8F1BBCDC; }
        else             { f = b ^ c ^ d;                    k = 0xCA62C1D6; }
        uint32_t t = rol(a, 5) + f + e + k + w[i];
        e = d; d = c; c = rol(b, 30); b = a; a = t;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
}

void rc_sha1(const void *data, size_t len, uint8_t out[20])
{
    uint32_t h[5] = { 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 };
    const uint8_t *p = data;
    size_t left = len;
    while (left >= 64) { sha1_block(h, p); p += 64; left -= 64; }
    uint8_t blk[128] = { 0 };
    memcpy(blk, p, left);
    blk[left] = 0x80;
    size_t total = left + 9 <= 64 ? 64 : 128;
    uint64_t bits = (uint64_t)len * 8;
    for (int i = 0; i < 8; i++) blk[total - 1 - i] = (uint8_t)(bits >> (8 * i));
    sha1_block(h, blk);
    if (total == 128) sha1_block(h, blk + 64);
    for (int i = 0; i < 5; i++) {
        out[4 * i] = h[i] >> 24; out[4 * i + 1] = h[i] >> 16;
        out[4 * i + 2] = h[i] >> 8; out[4 * i + 3] = h[i];
    }
}

size_t rc_base64(const uint8_t *in, size_t len, char *out, size_t outlen)
{
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t need = (len + 2) / 3 * 4;
    if (outlen < need + 1) return 0;
    size_t o = 0;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = (uint32_t)in[i] << 16;
        if (i + 1 < len) v |= (uint32_t)in[i + 1] << 8;
        if (i + 2 < len) v |= in[i + 2];
        out[o++] = t[(v >> 18) & 63];
        out[o++] = t[(v >> 12) & 63];
        out[o++] = i + 1 < len ? t[(v >> 6) & 63] : '=';
        out[o++] = i + 2 < len ? t[v & 63] : '=';
    }
    out[o] = '\0';
    return o;
}

void rc_ws_accept(const char *key, char out[29])
{
    char buf[128];
    snprintf(buf, sizeof(buf), "%s258EAFA5-E914-47DA-95CA-C5AB0DC85B11", key);
    uint8_t d[20];
    rc_sha1(buf, strlen(buf), d);
    rc_base64(d, 20, out, 29);
}

/* ------------------------------------------------------------------------ */
/* HTTP                                                                     */
/* ------------------------------------------------------------------------ */

static bool all_hex(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (!isxdigit((unsigned char)s[i])) return false;
    return true;
}

/* Copie la valeur hexa de longueur exacte want ; sinon laisse dst vide. */
static void take_hex(char *dst, const char *v, size_t vlen, size_t want)
{
    dst[0] = '\0';
    if (vlen != want || !all_hex(v, vlen)) return;
    memcpy(dst, v, vlen);
    dst[vlen] = '\0';
}

static void trim(const char **s, size_t *n)
{
    while (*n && (**s == ' ' || **s == '\t')) { (*s)++; (*n)--; }
    while (*n && ((*s)[*n - 1] == ' ' || (*s)[*n - 1] == '\t')) (*n)--;
}

int rc_http_parse(const char *buf, size_t len, rc_http_req_t *req)
{
    memset(req, 0, sizeof(*req));
    const char *end = memmem(buf, len, "\r\n\r\n", 4);
    if (!end) return len > 8192 ? -1 : 0;
    size_t hlen = (size_t)(end - buf) + 4;

    /* Ligne de requete : METHODE CIBLE HTTP/x */
    const char *eol = memmem(buf, hlen, "\r\n", 2);
    const char *sp1 = memchr(buf, ' ', (size_t)(eol - buf));
    if (!sp1) return -1;
    const char *sp2 = memchr(sp1 + 1, ' ', (size_t)(eol - sp1 - 1));
    if (!sp2 || strncmp(sp2 + 1, "HTTP/", 5)) return -1;
    size_t ml = (size_t)(sp1 - buf);
    if (!ml || ml >= sizeof(req->method)) return -1;
    memcpy(req->method, buf, ml);

    const char *target = sp1 + 1;
    size_t tl = (size_t)(sp2 - target);
    const char *q = memchr(target, '?', tl);
    size_t pl = q ? (size_t)(q - target) : tl;
    if (!pl || target[0] != '/' || pl >= sizeof(req->path)) return -1;
    memcpy(req->path, target, pl);

    if (q) { /* parametres : seul t= nous interesse */
        const char *p = q + 1, *qe = target + tl;
        while (p < qe) {
            const char *amp = memchr(p, '&', (size_t)(qe - p));
            const char *pe = amp ? amp : qe;
            if (pe - p > 2 && !strncmp(p, "t=", 2))
                take_hex(req->token, p + 2, (size_t)(pe - p - 2), RC_TOKEN_HEX);
            p = pe + 1;
        }
    }

    /* En-tetes */
    const char *line = eol + 2;
    while (line < end) {
        const char *le = memmem(line, (size_t)(end + 2 - line), "\r\n", 2);
        if (!le) break;
        const char *colon = memchr(line, ':', (size_t)(le - line));
        if (colon) {
            size_t nl = (size_t)(colon - line);
            const char *v = colon + 1;
            size_t vl = (size_t)(le - v);
            trim(&v, &vl);
            if (nl == 7 && !strncasecmp(line, "Upgrade", 7))
                req->upgrade_ws = vl == 9 && !strncasecmp(v, "websocket", 9);
            else if (nl == 17 && !strncasecmp(line, "Sec-WebSocket-Key", 17)) {
                if (vl < sizeof(req->ws_key)) { memcpy(req->ws_key, v, vl); req->ws_key[vl] = '\0'; }
            } else if (nl == 6 && !strncasecmp(line, "Cookie", 6)) {
                /* "a=1; cardos_s=...; b=2" */
                const char *p = v, *ve = v + vl;
                while (p < ve) {
                    const char *sc = memchr(p, ';', (size_t)(ve - p));
                    const char *ce = sc ? sc : ve;
                    const char *c = p;
                    size_t cl = (size_t)(ce - c);
                    trim(&c, &cl);
                    if (cl > 9 && !strncmp(c, "cardos_s=", 9))
                        take_hex(req->session, c + 9, cl - 9, RC_SESSION_HEX);
                    p = ce + 1;
                }
            }
        }
        line = le + 2;
    }
    return (int)hlen;
}

/* ------------------------------------------------------------------------ */
/* WebSocket                                                                */
/* ------------------------------------------------------------------------ */

size_t rc_ws_header(uint8_t out[10], int opcode, uint64_t len)
{
    out[0] = 0x80 | (opcode & 0x0f);
    if (len < 126) { out[1] = (uint8_t)len; return 2; }
    if (len < 65536) { out[1] = 126; out[2] = len >> 8; out[3] = (uint8_t)len; return 4; }
    out[1] = 127;
    for (int i = 0; i < 8; i++) out[2 + i] = (uint8_t)(len >> (56 - 8 * i));
    return 10;
}

int rc_ws_parse(uint8_t *buf, size_t len, int *opcode, bool *fin,
                uint8_t **payload, size_t *plen)
{
    if (len < 2) return 0;
    *fin = buf[0] & 0x80;
    *opcode = buf[0] & 0x0f;
    if (!(buf[1] & 0x80)) return -1;          /* le client doit masquer */
    uint64_t pl = buf[1] & 0x7f;
    size_t pos = 2;
    if (pl == 126) {
        if (len < 4) return 0;
        pl = (uint64_t)buf[2] << 8 | buf[3];
        pos = 4;
    } else if (pl == 127) {
        if (len < 10) return 0;
        pl = 0;
        for (int i = 0; i < 8; i++) pl = pl << 8 | buf[2 + i];
        pos = 10;
    }
    if (pl > 4096) return -1;                 /* nos messages sont minuscules */
    if (len < pos + 4 + pl) return 0;
    uint8_t *mask = buf + pos;
    uint8_t *p = buf + pos + 4;
    for (uint64_t i = 0; i < pl; i++) p[i] ^= mask[i & 3];
    *payload = p;
    *plen = (size_t)pl;
    return (int)(pos + 4 + pl);
}

/* ------------------------------------------------------------------------ */
/* Image                                                                    */
/* ------------------------------------------------------------------------ */

bool rc_diff_rect(const uint16_t *a, const uint16_t *b, int w, int h,
                  int *x, int *y, int *rw, int *rh)
{
    int top = -1, bot = -1, left = w, right = -1;
    for (int r = 0; r < h; r++) {
        const uint16_t *pa = a + (size_t)r * w, *pb = b + (size_t)r * w;
        if (!memcmp(pa, pb, (size_t)w * 2)) continue;
        if (top < 0) top = r;
        bot = r;
        int l = 0;
        while (pa[l] == pb[l]) l++;
        int rr = w - 1;
        while (pa[rr] == pb[rr]) rr--;
        if (l < left) left = l;
        if (rr > right) right = rr;
    }
    if (top < 0) return false;
    *x = left; *y = top; *rw = right - left + 1; *rh = bot - top + 1;
    return true;
}

/* ------------------------------------------------------------------------ */
/* Clavier                                                                  */
/* ------------------------------------------------------------------------ */

bool rc_key_allowed(int code)
{
    /* Echap .. touches de base (US) + F1-F12 + pave de navigation */
    if (code >= KEY_ESC && code <= KEY_KPDOT) return true;
    if (code == KEY_F11 || code == KEY_F12) return true;
    if (code >= KEY_HOME && code <= KEY_DELETE) return true;
    return false;
}

int rc_parse_key_cmd(const char *s, size_t len, int *code, int *mods)
{
    char buf[32];
    if (len < 3 || len >= sizeof(buf) || s[0] != 'p' || s[1] != ' ') return -1;
    memcpy(buf, s, len);
    buf[len] = '\0';
    int c, m, n = 0;
    if (sscanf(buf + 2, "%d %d%n", &c, &m, &n) != 2 || buf[2 + n] != '\0') return -1;
    if (!rc_key_allowed(c) || m < 0 || m > (RC_MOD_SHIFT | RC_MOD_CTRL)) return -1;
    *code = c;
    *mods = m;
    return 0;
}

int rc_random_hex(char *out, size_t nbytes)
{
    uint8_t b[64];
    if (nbytes > sizeof(b)) return -1;
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, b, nbytes);
    close(fd);
    if (n != (ssize_t)nbytes) return -1;
    for (size_t i = 0; i < nbytes; i++) sprintf(out + 2 * i, "%02x", b[i]);
    return 0;
}
