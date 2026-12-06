/*
 * Test clavier : affiche les derniers codes evdev recus et leur traduction.
 * Sert a cartographier les couches Fn/Sym du TCA8418.
 * Echap deux fois de suite pour quitter (Echap seul reste testable).
 */
#define _GNU_SOURCE
#include "cardos_ui.h"

#include <stdio.h>
#include <string.h>

#define LINES 7

static lv_obj_t *g_label;
static char g_lines[LINES][48];
static int g_esc_count;

static void push_line(const char *s)
{
    memmove(g_lines[1], g_lines[0], sizeof(g_lines[0]) * (LINES - 1));
    snprintf(g_lines[0], sizeof(g_lines[0]), "%s", s);
    char buf[LINES * 50] = "";
    for (int i = 0; i < LINES; i++) {
        if (!g_lines[i][0]) continue;
        strcat(buf, g_lines[i]);
        strcat(buf, "\n");
    }
    lv_label_set_text(g_label, buf);
}

static const char *lv_key_name(uint32_t k, char *tmp)
{
    switch (k) {
    case 0:                return "-";
    case LV_KEY_UP:        return "HAUT";
    case LV_KEY_DOWN:      return "BAS";
    case LV_KEY_LEFT:      return "GAUCHE";
    case LV_KEY_RIGHT:     return "DROITE";
    case LV_KEY_ENTER:     return "ENTREE";
    case LV_KEY_ESC:       return "ECHAP";
    case LV_KEY_BACKSPACE: return "RETOUR";
    case LV_KEY_DEL:       return "SUPPR";
    case LV_KEY_NEXT:      return "SUIVANT";
    case LV_KEY_PREV:      return "PRECEDENT";
    case ' ':              return "ESPACE";
    default:
        tmp[0] = (char)k; tmp[1] = '\0';
        return tmp;
    }
}

/* Appareil : codes bruts evdev */
static void on_raw(uint16_t code, int value, uint32_t k)
{
    if (value == 2) return;
    char tmp[2], line[48];
    snprintf(line, sizeof(line), "evdev %3u %s -> %s", code,
             value ? "appui " : "relache", lv_key_name(k, tmp));
    push_line(line);
}

/* Simulateur (et appareil) : touches vues par LVGL */
static void on_key(lv_event_t *e)
{
    uint32_t k = lv_event_get_key(e);
    if (k == LV_KEY_ESC) {
        if (++g_esc_count >= 2) { cardos_platform_quit(); return; }
    } else {
        g_esc_count = 0;
    }
#if CARDOS_SIM
    char tmp[2], line[48];
    snprintf(line, sizeof(line), "LVGL -> %s", lv_key_name(k, tmp));
    push_line(line);
#endif
}

int main(void)
{
    if (cardos_platform_init("Test clavier")) return 1;
    lv_obj_t *scr = lv_screen_active();
    cardos_ui_statusbar(scr, "Test clavier  (Echap x2 = quitter)");
    lv_obj_t *c = cardos_ui_content(scr);

    g_label = lv_label_create(c);
    lv_obj_set_style_text_font(g_label, &lv_font_montserrat_14, 0);
    lv_label_set_text(g_label, "Appuie sur une touche...");

    lv_group_add_obj(cardos_platform_group(), c);
    lv_obj_add_event_cb(c, on_key, LV_EVENT_KEY, NULL);
    /* Pas de LV_EVENT_CANCEL ici : LVGL envoie deja Echap comme LV_EVENT_KEY */
    cardos_platform_set_raw_cb(on_raw);

    cardos_platform_run();
    cardos_platform_deinit();
    return 0;
}
