/*
 * cardos-launcher : ecran d'accueil de CardOS.
 *
 * Grille d'applis (4 colonnes), navigation aux fleches, Entree pour lancer,
 * une lettre pour sauter a la premiere appli qui commence par elle.
 * Pendant qu'une appli tourne, le lanceur libere clavier et ecran puis
 * reprend la main a sa sortie (et rescanne les applis).
 */
#define _GNU_SOURCE
#include "cardos_ui.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define COLS   4
#define TILE_W 70
#define TILE_H 64
#define GAP    6

static cardos_registry_t g_reg;
static lv_obj_t *g_grid;
static lv_obj_t **g_tiles;
static char g_focus_id[CARDOS_ID_MAX];

static const struct { const char *name; const char *sym; } k_icons[] = {
    { "settings",  LV_SYMBOL_SETTINGS },  { "keyboard", LV_SYMBOL_KEYBOARD },
    { "wifi",      LV_SYMBOL_WIFI },      { "bluetooth", LV_SYMBOL_BLUETOOTH },
    { "audio",     LV_SYMBOL_AUDIO },     { "file",     LV_SYMBOL_FILE },
    { "folder",    LV_SYMBOL_DIRECTORY }, { "list",     LV_SYMBOL_LIST },
    { "image",     LV_SYMBOL_IMAGE },     { "video",    LV_SYMBOL_VIDEO },
    { "bell",      LV_SYMBOL_BELL },      { "home",     LV_SYMBOL_HOME },
    { "gps",       LV_SYMBOL_GPS },       { "power",    LV_SYMBOL_POWER },
    { "edit",      LV_SYMBOL_EDIT },      { "eye",      LV_SYMBOL_EYE_OPEN },
    { "battery",   LV_SYMBOL_BATTERY_FULL }, { "charge", LV_SYMBOL_CHARGE },
    { "download",  LV_SYMBOL_DOWNLOAD },  { "usb",      LV_SYMBOL_USB },
    { "terminal",  LV_SYMBOL_KEYBOARD },  { "call",     LV_SYMBOL_CALL },
};

static const char *icon_symbol(const cardos_app_t *a, char *fallback)
{
    for (size_t i = 0; i < sizeof(k_icons) / sizeof(k_icons[0]); i++)
        if (!strcmp(a->icon, k_icons[i].name)) return k_icons[i].sym;
    /* Pas d'icone connue : initiale du nom */
    fallback[0] = (char)toupper((unsigned char)a->name[0]);
    fallback[1] = '\0';
    return fallback;
}

static void toast(const char *msg)
{
    lv_obj_t *t = lv_label_create(lv_layer_top());
    lv_label_set_text(t, msg);
    lv_obj_set_style_bg_color(t, lv_color_hex(0x8B1E1E), 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(t, 4, 0);
    lv_obj_set_style_radius(t, 4, 0);
    lv_obj_align(t, LV_ALIGN_BOTTOM_MID, 0, -4);
    lv_obj_delete_delayed(t, 2500);
}

static void build_grid(void);

static void do_launch(void *arg)
{
    size_t idx = (size_t)(uintptr_t)arg;
    if (idx >= g_reg.count) return;
    cardos_app_t app = g_reg.apps[idx]; /* copie : le registre va etre rescanne */
    snprintf(g_focus_id, sizeof(g_focus_id), "%s", app.id);

    cardos_platform_suspend();
    int rc = cardos_app_run(&app);
    cardos_platform_resume();

    build_grid();
    char msg[96];
    if (rc == -3)      snprintf(msg, sizeof(msg), "%s s'est arretee brutalement", app.name);
    else if (rc < 0)   snprintf(msg, sizeof(msg), "Impossible de lancer %s", app.name);
    else if (rc > 0)   snprintf(msg, sizeof(msg), "%s : code de sortie %d", app.name, rc);
    else               return;
    toast(msg);
}

static void focus_index(long idx)
{
    long n = (long)g_reg.count;
    if (n == 0) return;
    if (idx < 0) idx = 0;
    if (idx >= n) idx = n - 1;
    lv_group_focus_obj(g_tiles[idx]);
    snprintf(g_focus_id, sizeof(g_focus_id), "%s", g_reg.apps[idx].id);
}

static void tile_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    long idx = (long)(intptr_t)lv_event_get_user_data(e);

    if (code == LV_EVENT_CLICKED) {
        /* Lancement differe : on ne detruit pas la grille dans son propre evenement */
        lv_async_call(do_launch, (void *)(uintptr_t)idx);
    } else if (code == LV_EVENT_KEY) {
        uint32_t k = lv_event_get_key(e);
        switch (k) {
        case LV_KEY_RIGHT: focus_index(idx + 1); break;
        case LV_KEY_LEFT:  focus_index(idx - 1); break;
        case LV_KEY_DOWN:  focus_index(idx + COLS < (long)g_reg.count ? idx + COLS : idx); break;
        case LV_KEY_UP:    focus_index(idx - COLS >= 0 ? idx - COLS : idx); break;
        default:
            if (isalnum((int)k)) {
                for (size_t i = 0; i < g_reg.count; i++) {
                    size_t j = ((size_t)idx + 1 + i) % g_reg.count; /* cycle */
                    if (tolower((unsigned char)g_reg.apps[j].name[0]) == tolower((int)k)) {
                        focus_index((long)j);
                        break;
                    }
                }
            }
        }
    }
}

static void build_grid(void)
{
    cardos_registry_scan(&g_reg, NULL);
    lv_obj_clean(g_grid);
    lv_group_remove_all_objs(cardos_platform_group());
    lv_free(g_tiles);
    g_tiles = lv_malloc(sizeof(lv_obj_t *) * (g_reg.count ? g_reg.count : 1));

    if (g_reg.count == 0) {
        lv_obj_t *l = lv_label_create(g_grid);
        lv_label_set_text(l, "Aucune appli installee");
        return;
    }

    long focus = 0;
    for (size_t i = 0; i < g_reg.count; i++) {
        const cardos_app_t *a = &g_reg.apps[i];
        lv_obj_t *tile = lv_button_create(g_grid);
        lv_obj_set_size(tile, TILE_W, TILE_H);
        lv_obj_set_style_pad_all(tile, 2, 0);
        lv_obj_set_style_bg_color(tile, lv_color_hex(0x1C232B), 0);
        lv_obj_set_style_border_width(tile, 2, LV_STATE_FOCUSED);
        lv_obj_set_style_border_color(tile, lv_color_hex(0x2BB673), LV_STATE_FOCUSED);
        lv_obj_set_flex_flow(tile, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(tile, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_add_flag(tile, LV_OBJ_FLAG_SCROLL_ON_FOCUS);

        char fb[2];
        lv_obj_t *ic = lv_label_create(tile);
        lv_label_set_text(ic, icon_symbol(a, fb));
        lv_obj_set_style_text_font(ic, &lv_font_montserrat_20, 0);

        lv_obj_t *name = lv_label_create(tile);
        lv_label_set_text(name, a->name);
        lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
        lv_obj_set_width(name, TILE_W - 6);
        lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);

        lv_obj_add_event_cb(tile, tile_event, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_add_event_cb(tile, tile_event, LV_EVENT_KEY, (void *)(intptr_t)i);
        lv_group_add_obj(cardos_platform_group(), tile);
        g_tiles[i] = tile;
        if (!strcmp(a->id, g_focus_id)) focus = (long)i;
    }
    focus_index(focus);
}

int main(void)
{
    if (cardos_platform_init("CardOS")) {
        fprintf(stderr, "cardos-launcher: initialisation ecran impossible\n");
        return 1;
    }
    lv_obj_t *scr = lv_screen_active();
    cardos_ui_statusbar(scr, "CardOS");
    g_grid = cardos_ui_content(scr);
    lv_obj_set_flex_flow(g_grid, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(g_grid, GAP, 0);
    lv_obj_set_style_pad_column(g_grid, GAP, 0);
    lv_obj_set_scroll_dir(g_grid, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_grid, LV_SCROLLBAR_MODE_OFF);

    build_grid();
    cardos_platform_run();

    cardos_registry_free(&g_reg);
    cardos_platform_deinit();
    return 0;
}
