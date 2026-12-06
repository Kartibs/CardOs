#include "term_core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { S_GROUND, S_ESC, S_CSI, S_OSC, S_OSC_ESC, S_CHARSET };

#define CELL(t, x, y) ((t)->cells[(size_t)(y) * (size_t)(t)->cols + (size_t)(x)])

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

int term_init(term_t *t, int cols, int rows)
{
    memset(t, 0, sizeof(*t));
    if (cols < 1 || rows < 1) return -1;
    t->cols = cols;
    t->rows = rows;
    t->cells = malloc(sizeof(uint32_t) * (size_t)cols * (size_t)rows);
    if (!t->cells) return -1;
    term_reset(t);
    return 0;
}

void term_free(term_t *t)
{
    free(t->cells);
    t->cells = NULL;
}

static void clear_cells(term_t *t, int x0, int y0, int x1, int y1)
{
    /* efface de (x0,y0) inclus a (x1,y1) exclu, en ordre de lecture */
    size_t a = (size_t)y0 * (size_t)t->cols + (size_t)x0;
    size_t b = (size_t)y1 * (size_t)t->cols + (size_t)x1;
    size_t max = (size_t)t->cols * (size_t)t->rows;
    if (b > max) b = max;
    for (size_t i = a; i < b; i++) t->cells[i] = ' ';
    t->dirty = true;
}

void term_reset(term_t *t)
{
    clear_cells(t, 0, 0, 0, t->rows);
    t->cx = t->cy = t->saved_cx = t->saved_cy = 0;
    t->wrap_pending = false;
    t->cursor_visible = true;
    t->state = S_GROUND;
    t->utf8_left = 0;
    t->dirty = true;
}

static void scroll_up(term_t *t, int top, int n)
{
    if (n <= 0) return;
    int h = t->rows - top;
    if (n > h) n = h;
    memmove(&CELL(t, 0, top), &CELL(t, 0, top + n),
            sizeof(uint32_t) * (size_t)t->cols * (size_t)(h - n));
    clear_cells(t, 0, t->rows - n, 0, t->rows);
}

static void scroll_down(term_t *t, int top, int n)
{
    if (n <= 0) return;
    int h = t->rows - top;
    if (n > h) n = h;
    memmove(&CELL(t, 0, top + n), &CELL(t, 0, top),
            sizeof(uint32_t) * (size_t)t->cols * (size_t)(h - n));
    clear_cells(t, 0, top, 0, top + n);
}

static void newline(term_t *t)
{
    if (t->cy == t->rows - 1) scroll_up(t, 0, 1);
    else t->cy++;
}

static void put_char(term_t *t, uint32_t cp)
{
    if (t->wrap_pending) {
        t->wrap_pending = false;
        t->cx = 0;
        newline(t);
    }
    CELL(t, t->cx, t->cy) = cp;
    t->dirty = true;
    if (t->cx == t->cols - 1) t->wrap_pending = true;
    else t->cx++;
}

static int param(const term_t *t, int i, int def)
{
    return (i < t->nparams && t->params[i] > 0) ? t->params[i] : def;
}

static void move_to(term_t *t, int x, int y)
{
    t->cx = clampi(x, 0, t->cols - 1);
    t->cy = clampi(y, 0, t->rows - 1);
    t->wrap_pending = false;
    t->dirty = true;
}

static void csi_dispatch(term_t *t, char f)
{
    int n = param(t, 0, 1);
    switch (f) {
    case 'A': move_to(t, t->cx, t->cy - n); break;
    case 'B': move_to(t, t->cx, t->cy + n); break;
    case 'C': move_to(t, t->cx + n, t->cy); break;
    case 'D': move_to(t, t->cx - n, t->cy); break;
    case 'E': move_to(t, 0, t->cy + n); break;
    case 'F': move_to(t, 0, t->cy - n); break;
    case 'G': move_to(t, n - 1, t->cy); break;
    case 'd': move_to(t, t->cx, n - 1); break;
    case 'H':
    case 'f': move_to(t, param(t, 1, 1) - 1, param(t, 0, 1) - 1); break;
    case 'J': {
        int m = t->nparams ? t->params[0] : 0;
        if (m == 0)      clear_cells(t, t->cx, t->cy, 0, t->rows);
        else if (m == 1) clear_cells(t, 0, 0, t->cx + 1, t->cy);
        else             clear_cells(t, 0, 0, 0, t->rows);
        break;
    }
    case 'K': {
        int m = t->nparams ? t->params[0] : 0;
        if (m == 0)      clear_cells(t, t->cx, t->cy, t->cols, t->cy);
        else if (m == 1) clear_cells(t, 0, t->cy, t->cx + 1, t->cy);
        else             clear_cells(t, 0, t->cy, t->cols, t->cy);
        break;
    }
    case 'X': clear_cells(t, t->cx, t->cy, clampi(t->cx + n, 0, t->cols), t->cy); break;
    case 'P': {                                     /* supprime n caracteres */
        n = clampi(n, 0, t->cols - t->cx);
        uint32_t *row = &CELL(t, 0, t->cy);
        memmove(row + t->cx, row + t->cx + n, sizeof(uint32_t) * (size_t)(t->cols - t->cx - n));
        clear_cells(t, t->cols - n, t->cy, t->cols, t->cy);
        break;
    }
    case '@': {                                     /* insere n blancs */
        n = clampi(n, 0, t->cols - t->cx);
        uint32_t *row = &CELL(t, 0, t->cy);
        memmove(row + t->cx + n, row + t->cx, sizeof(uint32_t) * (size_t)(t->cols - t->cx - n));
        clear_cells(t, t->cx, t->cy, t->cx + n, t->cy);
        break;
    }
    case 'L': scroll_down(t, t->cy, n); break;      /* insere n lignes */
    case 'M': scroll_up(t, t->cy, n); break;        /* supprime n lignes */
    case 'S': scroll_up(t, 0, n); break;
    case 'T': scroll_down(t, 0, n); break;
    case 'n':
        if (t->nparams && t->params[0] == 6 && t->reply) {
            char buf[32];
            int len = snprintf(buf, sizeof(buf), "\x1b[%d;%dR", t->cy + 1, t->cx + 1);
            t->reply(t->reply_ctx, buf, (size_t)len);
        }
        break;
    case 's': t->saved_cx = t->cx; t->saved_cy = t->cy; break;
    case 'u': move_to(t, t->saved_cx, t->saved_cy); break;
    case 'r': move_to(t, 0, 0); break;              /* zone de defilement : non geree */
    case 'h':
    case 'l':
        if (t->private_mode)
            for (int i = 0; i < t->nparams; i++)
                if (t->params[i] == 25) { t->cursor_visible = f == 'h'; t->dirty = true; }
        break;
    default: break;                                 /* m (couleurs) et autres : ignores */
    }
}

static void feed_byte(term_t *t, unsigned char c)
{
    switch (t->state) {
    case S_ESC:
        t->state = S_GROUND;
        switch (c) {
        case '[':
            t->state = S_CSI;
            t->nparams = 0;
            t->private_mode = false;
            memset(t->params, 0, sizeof(t->params));
            break;
        case ']': t->state = S_OSC; break;
        case '(': case ')': t->state = S_CHARSET; break;
        case '7': t->saved_cx = t->cx; t->saved_cy = t->cy; break;
        case '8': move_to(t, t->saved_cx, t->saved_cy); break;
        case 'c': term_reset(t); break;
        case 'D': newline(t); break;
        case 'E': t->cx = 0; newline(t); break;
        case 'M':
            if (t->cy == 0) scroll_down(t, 0, 1);
            else t->cy--;
            break;
        default: break;
        }
        return;

    case S_CHARSET:
        t->state = S_GROUND;
        return;

    case S_OSC:                                     /* titre de fenetre, etc. : ignore */
        if (c == 7) t->state = S_GROUND;
        else if (c == 27) t->state = S_OSC_ESC;
        return;
    case S_OSC_ESC:
        t->state = (c == '\\') ? S_GROUND : S_OSC;
        return;

    case S_CSI:
        if (c >= '0' && c <= '9') {
            if (t->nparams == 0) t->nparams = 1;
            int *p = &t->params[t->nparams - 1];
            if (*p < 10000) *p = *p * 10 + (c - '0');
        } else if (c == ';') {
            if (t->nparams == 0) t->nparams = 1;
            if (t->nparams < TERM_MAX_PARAMS) t->params[t->nparams++] = 0;
        } else if (c == '?' || c == '>' || c == '=') {
            t->private_mode = true;
        } else if (c >= 0x40 && c <= 0x7e) {
            t->state = S_GROUND;
            csi_dispatch(t, (char)c);
        } else if (c == 0x18 || c == 0x1a) {
            t->state = S_GROUND;                    /* CAN/SUB : abandon */
        }
        return;

    default:
        break;
    }

    /* S_GROUND */
    if (t->utf8_left) {
        if ((c & 0xC0) == 0x80) {
            t->utf8_cp = (t->utf8_cp << 6) | (c & 0x3F);
            if (--t->utf8_left == 0) put_char(t, t->utf8_cp);
            return;
        }
        t->utf8_left = 0;
        put_char(t, 0xFFFD);                        /* sequence invalide */
    }
    if (c >= 0x80) {
        if ((c & 0xE0) == 0xC0)      { t->utf8_cp = c & 0x1F; t->utf8_left = 1; }
        else if ((c & 0xF0) == 0xE0) { t->utf8_cp = c & 0x0F; t->utf8_left = 2; }
        else if ((c & 0xF8) == 0xF0) { t->utf8_cp = c & 0x07; t->utf8_left = 3; }
        else put_char(t, 0xFFFD);
        return;
    }
    switch (c) {
    case 27: t->state = S_ESC; break;
    case '\r': t->cx = 0; t->wrap_pending = false; t->dirty = true; break;
    case '\n': case '\v': case '\f': newline(t); t->wrap_pending = false; t->dirty = true; break;
    case '\b': if (t->cx > 0) t->cx--; t->wrap_pending = false; t->dirty = true; break;
    case '\t': move_to(t, ((t->cx / 8) + 1) * 8, t->cy); break;
    case 7: break;                                  /* cloche */
    default:
        if (c >= 0x20 && c != 0x7f) put_char(t, c);
        break;
    }
}

void term_feed(term_t *t, const char *data, size_t len)
{
    for (size_t i = 0; i < len; i++) feed_byte(t, (unsigned char)data[i]);
}

static size_t utf8_encode(uint32_t cp, char *out)
{
    if (cp < 0x80)    { out[0] = (char)cp; return 1; }
    if (cp < 0x800)   { out[0] = (char)(0xC0 | (cp >> 6)); out[1] = (char)(0x80 | (cp & 0x3F)); return 2; }
    if (cp < 0x10000) { out[0] = (char)(0xE0 | (cp >> 12)); out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
                        out[2] = (char)(0x80 | (cp & 0x3F)); return 3; }
    out[0] = (char)(0xF0 | (cp >> 18)); out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F)); out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

size_t term_render(const term_t *t, char *out, size_t cap)
{
    size_t n = 0;
    if (cap == 0) return 0;
    for (int y = 0; y < t->rows; y++) {
        int last = t->cols - 1;
        while (last >= 0 && CELL(t, last, y) == ' ') last--;
        for (int x = 0; x <= last; x++) {
            char b[4];
            size_t l = utf8_encode(CELL(t, x, y), b);
            if (n + l + 2 > cap) goto done;
            memcpy(out + n, b, l);
            n += l;
        }
        if (y < t->rows - 1) {
            if (n + 2 > cap) goto done;
            out[n++] = '\n';
        }
    }
done:
    out[n] = '\0';
    return n;
}

uint32_t term_cell(const term_t *t, int col, int row)
{
    if (col < 0 || row < 0 || col >= t->cols || row >= t->rows) return 0;
    return CELL(t, col, row);
}
