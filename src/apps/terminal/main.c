/*
 * Terminal : shell local (/bin/sh) dans un pseudo-terminal.
 *
 * Sur l'appareil, le clavier est lu en codes bruts pour avoir Ctrl, Tab,
 * Echap et les fleches tels quels (Ctrl+C, Ctrl+D, completion...).
 * Quitter : "exit" ou Ctrl+D.
 */
#define _GNU_SOURCE
#include "cardos_ui.h"
#include "term_core.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <pty.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

#define FONT_SIZE 10
#define PAD 2

static term_t g_term;
static int g_master = -1;
static pid_t g_child = -1;
static lv_obj_t *g_label, *g_cursor;
static int g_cw, g_ch;          /* taille d'une cellule en pixels */
static char *g_render;
static size_t g_render_cap;

static void pty_write(const char *s, size_t n)
{
    while (n > 0 && g_master >= 0) {
        ssize_t w = write(g_master, s, n);
        if (w < 0) { if (errno == EINTR || errno == EAGAIN) continue; return; }
        s += w;
        n -= (size_t)w;
    }
}

static void reply_cb(void *ctx, const char *data, size_t len)
{
    (void)ctx;
    pty_write(data, len);
}

/* ------------------------------------------------------------------------ */
/* Clavier                                                                  */
/* ------------------------------------------------------------------------ */

#if !CARDOS_SIM
static bool g_shift, g_ctrl;

static void raw_key(uint16_t code, int value, uint32_t lv_key)
{
    (void)lv_key;
    if (code == KEY_LEFTSHIFT || code == KEY_RIGHTSHIFT) { g_shift = value != 0; return; }
    if (code == KEY_LEFTCTRL || code == KEY_RIGHTCTRL)   { g_ctrl = value != 0; return; }
    if (value == 0) return;                          /* appui (1) et repetition (2) */

    const char *seq = NULL;
    switch (code) {
    case KEY_ENTER: case KEY_KPENTER: seq = "\r"; break;
    case KEY_BACKSPACE: seq = "\x7f"; break;
    case KEY_TAB:   seq = "\t"; break;
    case KEY_ESC:   seq = "\x1b"; break;
    case KEY_UP:    seq = "\x1b[A"; break;
    case KEY_DOWN:  seq = "\x1b[B"; break;
    case KEY_RIGHT: seq = "\x1b[C"; break;
    case KEY_LEFT:  seq = "\x1b[D"; break;
    case KEY_HOME:  seq = "\x1b[H"; break;
    case KEY_END:   seq = "\x1b[F"; break;
    case KEY_DELETE: seq = "\x1b[3~"; break;
    default: break;
    }
    if (seq) { pty_write(seq, strlen(seq)); return; }

    uint32_t ch = cardos_keymap(code, CARDOS_KM_TEXT | (g_shift ? CARDOS_KM_SHIFT : 0));
    if (ch < 0x20 || ch >= 0x7f) return;
    char c = (char)ch;
    if (g_ctrl) {
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 1);
        else if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 1);
        else if (c == '[') c = 27;
        else if (c == '\\') c = 28;
        else if (c == ' ') c = 0;
    }
    pty_write(&c, 1);
}
#endif

/* Simulateur : touches deja traduites par LVGL (pas de Ctrl ni de Tab). */
static void lv_key_event(lv_event_t *e)
{
#if CARDOS_SIM
    uint32_t k = lv_event_get_key(e);
    const char *seq = NULL;
    switch (k) {
    case LV_KEY_ENTER:     seq = "\r"; break;
    case LV_KEY_BACKSPACE: seq = "\x7f"; break;
    case LV_KEY_ESC:       seq = "\x1b"; break;
    case LV_KEY_UP:        seq = "\x1b[A"; break;
    case LV_KEY_DOWN:      seq = "\x1b[B"; break;
    case LV_KEY_RIGHT:     seq = "\x1b[C"; break;
    case LV_KEY_LEFT:      seq = "\x1b[D"; break;
    case LV_KEY_DEL:       seq = "\x1b[3~"; break;
    default: break;
    }
    if (seq) { pty_write(seq, strlen(seq)); return; }
    if (k >= 0x20 && k < 0x7f) { char c = (char)k; pty_write(&c, 1); }
#else
    (void)e;  /* sur l'appareil tout passe par raw_key() */
#endif
}

/* ------------------------------------------------------------------------ */
/* Affichage                                                                */
/* ------------------------------------------------------------------------ */

static void redraw(void)
{
    term_render(&g_term, g_render, g_render_cap);
    lv_label_set_text(g_label, g_render);
    lv_obj_set_pos(g_cursor, PAD + g_term.cx * g_cw, PAD + g_term.cy * g_ch);
    if (g_term.cursor_visible) lv_obj_remove_flag(g_cursor, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(g_cursor, LV_OBJ_FLAG_HIDDEN);
    g_term.dirty = false;
}

static void blink_cb(lv_timer_t *t)
{
    (void)t;
    if (!g_term.cursor_visible) return;
    lv_opa_t o = lv_obj_get_style_bg_opa(g_cursor, 0);
    lv_obj_set_style_bg_opa(g_cursor, o ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
}

static void poll_cb(lv_timer_t *t)
{
    (void)t;
    char buf[4096];
    for (int i = 0; i < 8; i++) {                    /* au plus 32 Ko par tour */
        ssize_t n = read(g_master, buf, sizeof(buf));
        if (n > 0) { term_feed(&g_term, buf, (size_t)n); continue; }
        if (n < 0 && errno == EAGAIN) break;
        if (n < 0 && errno == EINTR) continue;
        break;                                       /* EIO : le shell est parti */
    }
    if (g_term.dirty) redraw();

    int status;
    if (waitpid(g_child, &status, WNOHANG) == g_child) {
        g_child = -1;
        cardos_platform_quit();
    }
}

static const lv_font_t *load_mono_font(void)
{
#if LV_USE_TINY_TTF && LV_TINY_TTF_FILE_SUPPORT
    const char *candidates[] = {
        getenv("CARDOS_MONO_FONT"),
        "/usr/share/fonts/dejavu/DejaVuSansMono.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
    };
    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++) {
        const char *p = candidates[i];
        if (!p || access(p, R_OK)) continue;
        char lvpath[300];
        snprintf(lvpath, sizeof(lvpath), "A:%s", p);
        lv_font_t *f = lv_tiny_ttf_create_file(lvpath, FONT_SIZE);
        if (f) return f;
    }
#endif
#if LV_FONT_UNSCII_8
    return &lv_font_unscii_8;
#else
    return LV_FONT_DEFAULT;
#endif
}

/* ------------------------------------------------------------------------ */

int main(void)
{
    if (cardos_platform_init("Terminal")) return 1;
    lv_obj_t *scr = lv_screen_active();
    cardos_ui_statusbar(scr, "Terminal");

    lv_obj_t *area = lv_obj_create(scr);
    lv_obj_remove_style_all(area);
    lv_obj_set_size(area, CARDOS_SCREEN_W, CARDOS_SCREEN_H - CARDOS_STATUSBAR_H);
    lv_obj_align(area, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(area, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(area, LV_OPA_COVER, 0);
    lv_obj_remove_flag(area, LV_OBJ_FLAG_SCROLLABLE);

    const lv_font_t *font = load_mono_font();
    g_cw = (int)lv_font_get_glyph_width(font, 'M', 0);
    g_ch = (int)lv_font_get_line_height(font);
    if (g_cw < 1) g_cw = 6;
    if (g_ch < 1) g_ch = 10;
    int cols = (CARDOS_SCREEN_W - 2 * PAD) / g_cw;
    int rows = (CARDOS_SCREEN_H - CARDOS_STATUSBAR_H - 2 * PAD) / g_ch;

    if (term_init(&g_term, cols, rows)) return 1;
    g_term.reply = reply_cb;
    g_render_cap = (size_t)cols * (size_t)rows * 4 + (size_t)rows + 1;
    g_render = malloc(g_render_cap);

    g_label = lv_label_create(area);
    lv_obj_set_pos(g_label, PAD, PAD);
    lv_obj_set_size(g_label, cols * g_cw + g_cw, rows * g_ch);
    lv_label_set_long_mode(g_label, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_font(g_label, font, 0);
    lv_obj_set_style_text_color(g_label, lv_color_hex(0xD8DEE4), 0);
    lv_obj_set_style_text_line_space(g_label, 0, 0);
    lv_obj_set_style_text_letter_space(g_label, 0, 0);

    g_cursor = lv_obj_create(area);
    lv_obj_remove_style_all(g_cursor);
    lv_obj_set_size(g_cursor, g_cw, g_ch);
    lv_obj_set_style_bg_color(g_cursor, lv_color_hex(0x2BB673), 0);
    lv_obj_set_style_bg_opa(g_cursor, LV_OPA_COVER, 0);

    /* Shell dans un pseudo-terminal */
    struct winsize ws = { .ws_row = (unsigned short)rows, .ws_col = (unsigned short)cols };
    g_child = forkpty(&g_master, NULL, NULL, &ws);
    if (g_child < 0) {
        lv_label_set_text_fmt(g_label, "forkpty : %s", strerror(errno));
    } else if (g_child == 0) {
        const char *home = getenv("CARDOS_TERM_HOME");
        if (!home) home = access("/data/home", W_OK) ? getenv("HOME") : "/data/home";
        if (home) { setenv("HOME", home, 1); if (chdir(home)) {} }
        setenv("TERM", "vt100", 1);
        unsetenv("CARDOS_APP_DIR");
        execl("/bin/sh", "sh", "-l", (char *)NULL);
        _exit(127);
    } else {
        fcntl(g_master, F_SETFL, fcntl(g_master, F_GETFL) | O_NONBLOCK);
        lv_timer_create(poll_cb, 15, NULL);
    }
    lv_timer_create(blink_cb, 500, NULL);
    redraw();

    /* Objet qui recoit le focus (simulateur) ; sur l'appareil : codes bruts */
    lv_group_add_obj(cardos_platform_group(), area);
    lv_group_focus_obj(area);
    lv_obj_add_event_cb(area, lv_key_event, LV_EVENT_KEY, NULL);
    cardos_platform_set_text_mode(true);
#if !CARDOS_SIM
    cardos_platform_set_raw_cb(raw_key);
#endif

    cardos_platform_run();

    if (g_child > 0) { kill(g_child, SIGHUP); waitpid(g_child, NULL, 0); }
    if (g_master >= 0) close(g_master);
    term_free(&g_term);
    free(g_render);
    cardos_platform_deinit();
    return 0;
}
