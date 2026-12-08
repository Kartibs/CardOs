/*
 * Plateforme LVGL : ecran + clavier + boucle.
 *
 *  - Appareil  (CARDOS_SIM=0) : framebuffer /dev/fb0 + clavier evdev lu
 *    directement (avec EVIOCGRAB pour que la console ne recoive rien).
 *  - Simulateur (CARDOS_SIM=1) : fenetre SDL 320x170 zoomee x3.
 */
#define _GNU_SOURCE
#include "cardos_ui.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#if !CARDOS_SIM
#include <linux/input.h>
#include <linux/kd.h>
#include <sys/ioctl.h>
#endif

/* cardos_keymap.c duplique ces valeurs : on verifie a la compilation. */
_Static_assert(LV_KEY_UP == 17 && LV_KEY_DOWN == 18 && LV_KEY_RIGHT == 19 &&
               LV_KEY_LEFT == 20 && LV_KEY_ESC == 27 && LV_KEY_DEL == 127 &&
               LV_KEY_BACKSPACE == 8 && LV_KEY_ENTER == 10 && LV_KEY_NEXT == 9 &&
               LV_KEY_PREV == 11 && LV_KEY_HOME == 2 && LV_KEY_END == 3,
               "valeurs lv_key_t inattendues : mettre a jour cardos_keymap.c");

static lv_display_t *g_disp;
static lv_group_t *g_group;
static volatile bool g_running;
static cardos_raw_key_cb g_raw_cb;
static bool g_text_mode;

void cardos_platform_set_text_mode(bool on) { g_text_mode = on; }

static uint32_t tick_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}

void cardos_platform_set_raw_cb(cardos_raw_key_cb cb) { g_raw_cb = cb; }
lv_group_t *cardos_platform_group(void) { return g_group; }

#if !CARDOS_SIM
/* ------------------------------------------------------------------------ */
/* Clavier evdev                                                            */
/* ------------------------------------------------------------------------ */

static int g_kbd_fd = -1;
static int g_tty_fd = -1;
static char g_kbd_path[64];
static bool g_shift;
static bool g_kbd_internal;   /* clavier integre (couche Sym M5Stack) */

/* Clavier virtuel de la telecommande (uinput, cree par cardos-remoted) :
 * ouvert en plus du clavier integre, des qu'il apparait. */
#define REMOTE_KBD_NAME "cardos-remote"
static int g_rem_fd = -1;
static bool g_rem_shift;
static uint32_t g_rem_scan;

#define QLEN 32
static struct { uint32_t key; bool pressed; } g_q[QLEN];
static unsigned g_qh, g_qt;

static bool test_bit(const unsigned long *bits, int bit)
{
    return bits[bit / (8 * sizeof(long))] & (1UL << (bit % (8 * sizeof(long))));
}

static bool is_remote_name(const char *name)
{
    return !strncmp(name, REMOTE_KBD_NAME, sizeof(REMOTE_KBD_NAME) - 1);
}

static bool is_internal_name(const char *name)
{
    return strcasestr(name, "tca8418") || strcasestr(name, "cardputer");
}

static int find_keyboard(char *out, size_t len)
{
    const char *env = getenv("CARDOS_KBD");
    if (env && *env) {
        snprintf(out, len, "%s", env);
        int fd = open(out, O_RDONLY | O_CLOEXEC);
        char name[128] = "";
        if (fd >= 0) { ioctl(fd, EVIOCGNAME(sizeof(name)), name); close(fd); }
        g_kbd_internal = is_internal_name(name);
        return 0;
    }

    int best = -1, best_score = 0;
    for (int i = 0; i < 32; i++) {
        char path[32];
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        unsigned long keys[(KEY_MAX + 1) / (8 * sizeof(long)) + 1] = { 0 };
        char name[128] = "";
        ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys);
        ioctl(fd, EVIOCGNAME(sizeof(name)), name);
        close(fd);
        if (!test_bit(keys, KEY_ENTER) || !test_bit(keys, KEY_A)) continue;
        if (is_remote_name(name)) continue; /* ouvert a part (remote_poll) */
        int score = 1;
        if (is_internal_name(name))
            score = 2; /* clavier integre prioritaire */
        if (score > best_score) { best = i; best_score = score; }
    }
    if (best < 0) return -1;
    snprintf(out, len, "/dev/input/event%d", best);
    g_kbd_internal = best_score == 2;
    return 0;
}

static void kbd_open(void)
{
    if (!g_kbd_path[0] && find_keyboard(g_kbd_path, sizeof(g_kbd_path))) {
        fprintf(stderr, "cardos: aucun clavier trouve\n");
        return;
    }
    g_kbd_fd = open(g_kbd_path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (g_kbd_fd < 0) {
        fprintf(stderr, "cardos: %s: %s\n", g_kbd_path, strerror(errno));
        return;
    }
    ioctl(g_kbd_fd, EVIOCGRAB, 1);
    g_qh = g_qt = 0;
    g_shift = false;
}

static void remote_close(void)
{
    if (g_rem_fd >= 0) {
        ioctl(g_rem_fd, EVIOCGRAB, 0);
        close(g_rem_fd);
        g_rem_fd = -1;
    }
    g_rem_scan = 0;
}

/* Cherche le clavier de la telecommande (au plus une fois par seconde). */
static void remote_poll(void)
{
    if (g_rem_fd >= 0) return;
    uint32_t now = tick_ms();
    if (g_rem_scan && now - g_rem_scan < 1000) return;
    g_rem_scan = now ? now : 1;
    for (int i = 0; i < 32; i++) {
        char path[64], name[64] = "";
        snprintf(path, sizeof(path), "/sys/class/input/event%d/device/name", i);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        if (!fgets(name, sizeof(name), f)) name[0] = '\0';
        fclose(f);
        if (!is_remote_name(name)) continue;
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        g_rem_fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (g_rem_fd >= 0) ioctl(g_rem_fd, EVIOCGRAB, 1);
        g_rem_shift = false;
        return;
    }
}

static void kbd_close(void)
{
    if (g_kbd_fd >= 0) {
        ioctl(g_kbd_fd, EVIOCGRAB, 0);
        close(g_kbd_fd);
        g_kbd_fd = -1;
    }
    remote_close();
}

static void q_push(uint32_t key, bool pressed)
{
    unsigned next = (g_qh + 1) % QLEN;
    if (next == g_qt) return; /* plein : on perd l'evenement */
    g_q[g_qh].key = key;
    g_q[g_qh].pressed = pressed;
    g_qh = next;
}

/* Lit les evenements d'un clavier et les met dans la file.
 * Retourne false si le peripherique a disparu. */
static bool kbd_drain(int fd, bool *shift, bool internal)
{
    struct input_event ev;
    ssize_t n;
    while ((n = read(fd, &ev, sizeof(ev))) == (ssize_t)sizeof(ev)) {
        if (ev.type != EV_KEY) continue;
        if (ev.code == KEY_LEFTSHIFT || ev.code == KEY_RIGHTSHIFT)
            *shift = ev.value != 0;
        unsigned fl = (*shift ? CARDOS_KM_SHIFT : 0) | (g_text_mode ? CARDOS_KM_TEXT : 0) |
                      (internal ? CARDOS_KM_CARDPUTER : 0);
        uint32_t k = cardos_keymap(ev.code, fl);
        if (g_raw_cb) g_raw_cb(ev.code, ev.value, k);
        if (!k || ev.value == 2) continue; /* LVGL gere la repetition */
        q_push(k, ev.value == 1);
    }
    return !(n < 0 && errno != EAGAIN && errno != EINTR);
}

static void kbd_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    static uint32_t last_key;
    static bool last_pressed;

    if (g_kbd_fd >= 0) kbd_drain(g_kbd_fd, &g_shift, g_kbd_internal);
    remote_poll();
    if (g_rem_fd >= 0 && !kbd_drain(g_rem_fd, &g_rem_shift, false))
        remote_close(); /* serveur arrete */

    if (g_qt != g_qh) {
        last_key = g_q[g_qt].key;
        last_pressed = g_q[g_qt].pressed;
        g_qt = (g_qt + 1) % QLEN;
        data->continue_reading = g_qt != g_qh;
    }
    data->key = last_key;
    data->state = last_pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

/* Framebuffer de l'ecran integre. /dev/fb0 est souvent celui du firmware
 * (HDMI, "BCM2708 FB") : on prend /dev/fb_lcd (regle udev M5Stack), sinon le
 * premier framebuffer qui n'est pas celui du firmware. */
static void find_fb(char *out, size_t len)
{
    const char *env = getenv("CARDOS_FB");
    if (env && *env) { snprintf(out, len, "%s", env); return; }
    if (!access("/dev/fb_lcd", F_OK)) { snprintf(out, len, "/dev/fb_lcd"); return; }
    for (int i = 0; i < 8; i++) {
        char path[64], name[64] = "";
        snprintf(path, sizeof(path), "/sys/class/graphics/fb%d/name", i);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        if (!fgets(name, sizeof(name), f)) name[0] = '\0';
        fclose(f);
        if (strstr(name, "BCM2708")) continue;
        snprintf(out, len, "/dev/fb%d", i);
        return;
    }
    snprintf(out, len, "/dev/fb0");
}

/* Empeche la console noyau de dessiner par-dessus le framebuffer */
static void tty_graphics(bool on)
{
    if (on && g_tty_fd < 0) g_tty_fd = open("/dev/tty0", O_RDWR | O_CLOEXEC);
    if (g_tty_fd >= 0) ioctl(g_tty_fd, KDSETMODE, on ? KD_GRAPHICS : KD_TEXT);
}
#endif /* !CARDOS_SIM */

/* ------------------------------------------------------------------------ */

int cardos_platform_init(const char *title)
{
    lv_init();
    lv_tick_set_cb(tick_ms);
    g_group = lv_group_create();
    lv_group_set_default(g_group);

#if CARDOS_SIM
    g_disp = lv_sdl_window_create(CARDOS_SCREEN_W, CARDOS_SCREEN_H);
    if (!g_disp) return -1;
    lv_sdl_window_set_zoom(g_disp, 3);
    lv_sdl_window_set_title(g_disp, title ? title : "CardOS");
    lv_indev_t *kb = lv_sdl_keyboard_create();
    lv_indev_set_group(kb, g_group);
#else
    (void)title;
    char fb[64];
    find_fb(fb, sizeof(fb));
    fprintf(stderr, "cardos: ecran %s\n", fb);
    g_disp = lv_linux_fbdev_create();
    if (!g_disp) return -1;
    lv_linux_fbdev_set_file(g_disp, fb);
    tty_graphics(true);
    kbd_open();
    lv_indev_t *kb = lv_indev_create();
    lv_indev_set_type(kb, LV_INDEV_TYPE_KEYPAD);
    lv_indev_set_read_cb(kb, kbd_read_cb);
    lv_indev_set_group(kb, g_group);
#endif
    cardos_ui_theme();
    return 0;
}

void cardos_platform_run(void)
{
    g_running = true;
    while (g_running) {
        uint32_t wait = lv_timer_handler();
        if (wait > 20) wait = 20;
        usleep(wait * 1000);
    }
}

void cardos_platform_quit(void) { g_running = false; }

void cardos_platform_suspend(void)
{
#if !CARDOS_SIM
    kbd_close();
#endif
}

void cardos_platform_resume(void)
{
#if !CARDOS_SIM
    tty_graphics(true);
    kbd_open(); /* nouveau fd : les touches tapees dans l'appli sont oubliees */
#endif
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(g_disp);
}

void cardos_platform_deinit(void)
{
#if !CARDOS_SIM
    kbd_close();
    tty_graphics(false);
#endif
    lv_deinit();
}
