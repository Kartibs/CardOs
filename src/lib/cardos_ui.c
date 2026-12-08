/*
 * Briques d'interface communes : theme, police, barre d'etat.
 */
#define _GNU_SOURCE
#include "cardos_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#define STATUS_PERIOD_MS 2000

/* Police texte : TTF (accents OK) si disponible, sinon Montserrat (ASCII). */
static const lv_font_t *g_font;

static const lv_font_t *load_font(void)
{
#if LV_USE_TINY_TTF && LV_TINY_TTF_FILE_SUPPORT
    const char *candidates[] = {
        getenv("CARDOS_FONT"),
        "/usr/share/fonts/dejavu/DejaVuSans.ttf",            /* Buildroot */
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",   /* Debian/Ubuntu (simulateur) */
    };
    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++) {
        const char *p = candidates[i];
        if (!p || access(p, R_OK)) continue;
        char lvpath[300];
        snprintf(lvpath, sizeof(lvpath), "A:%s", p);
        lv_font_t *f = lv_tiny_ttf_create_file(lvpath, 13);
        if (f) {
            f->fallback = &lv_font_montserrat_14; /* symboles LV_SYMBOL_* */
            return f;
        }
    }
#endif
    return &lv_font_montserrat_14;
}

void cardos_ui_theme(void)
{
    if (!g_font) g_font = load_font();
    lv_display_t *d = lv_display_get_default();
    lv_theme_t *th = lv_theme_default_init(d, lv_color_hex(0x2BB673),
                                           lv_color_hex(0xF5A623), true, g_font);
    lv_display_set_theme(d, th);
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x101418), 0);
    lv_obj_set_style_text_font(scr, g_font, 0);
}

/* ------------------------------------------------------------------------ */
/* Barre d'etat                                                             */
/* ------------------------------------------------------------------------ */

typedef struct {
    lv_obj_t *remote, *wifi, *clock, *batt;
    lv_timer_t *timer;
} statusbar_t;

static const char *battery_symbol(int pct, bool charging)
{
    if (charging)  return LV_SYMBOL_CHARGE;
    if (pct >= 85) return LV_SYMBOL_BATTERY_FULL;
    if (pct >= 60) return LV_SYMBOL_BATTERY_3;
    if (pct >= 35) return LV_SYMBOL_BATTERY_2;
    if (pct >= 10) return LV_SYMBOL_BATTERY_1;
    return LV_SYMBOL_BATTERY_EMPTY;
}

static void statusbar_update(lv_timer_t *t)
{
    statusbar_t *sb = lv_timer_get_user_data(t);
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    lv_label_set_text_fmt(sb->clock, "%02d:%02d", tm.tm_hour, tm.tm_min);

    bool charging;
    int pct = cardos_sys_battery(&charging);
    if (pct < 0)
        lv_label_set_text(sb->batt, "");
    else
        lv_label_set_text_fmt(sb->batt, "%s %d%%", battery_symbol(pct, charging), pct);

    lv_label_set_text(sb->wifi, cardos_sys_net_up("wlan0") ? LV_SYMBOL_WIFI : "");
    /* Telecommande active (cardos-remoted) */
    lv_label_set_text(sb->remote, access("/var/run/cardos-remote/pid", F_OK) ? "" : LV_SYMBOL_EYE_OPEN);
}

static void statusbar_deleted(lv_event_t *e)
{
    statusbar_t *sb = lv_event_get_user_data(e);
    lv_timer_delete(sb->timer);
    free(sb);
}

lv_obj_t *cardos_ui_statusbar(lv_obj_t *parent, const char *title)
{
    lv_obj_t *bar = lv_obj_create(parent);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, CARDOS_SCREEN_W, CARDOS_STATUSBAR_H);
    lv_obj_align(bar, LV_ALIGN_TOP_MID, 0, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(0x1C232B), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(bar, 6, 0);
    lv_obj_set_style_pad_column(bar, 6, 0);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_remove_flag(bar, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *t = lv_label_create(bar);
    lv_label_set_text(t, title ? title : "");
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    lv_obj_set_flex_grow(t, 1);
    lv_obj_set_style_text_color(t, lv_color_hex(0xE6E6E6), 0);

    statusbar_t *sb = calloc(1, sizeof(*sb));
    sb->remote = lv_label_create(bar);
    sb->wifi = lv_label_create(bar);
    sb->clock = lv_label_create(bar);
    sb->batt = lv_label_create(bar);
    lv_obj_set_style_text_color(sb->remote, lv_color_hex(0x2BB673), 0);
    lv_obj_set_style_text_color(sb->wifi, lv_color_hex(0x9AA5B1), 0);
    lv_obj_set_style_text_color(sb->clock, lv_color_hex(0xE6E6E6), 0);
    lv_obj_set_style_text_color(sb->batt, lv_color_hex(0x9AA5B1), 0);

    sb->timer = lv_timer_create(statusbar_update, STATUS_PERIOD_MS, sb);
    statusbar_update(sb->timer);
    lv_obj_add_event_cb(bar, statusbar_deleted, LV_EVENT_DELETE, sb);
    return bar;
}

lv_obj_t *cardos_ui_content(lv_obj_t *parent)
{
    lv_obj_t *c = lv_obj_create(parent);
    lv_obj_remove_style_all(c);
    lv_obj_set_size(c, CARDOS_SCREEN_W, CARDOS_SCREEN_H - CARDOS_STATUSBAR_H);
    lv_obj_align(c, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_pad_all(c, 6, 0);
    return c;
}
