/*
 * Explorateur de fichiers.
 *
 * Liste   : fleches = choisir, Entree/Droite = ouvrir, Retour/Gauche = dossier
 *           parent, D = supprimer (confirmation O/N), Echap = quitter.
 * Fichier : texte affiche (64 Ko max) ou vidage hexa si binaire ;
 *           fleches = defiler, Echap/Gauche/Retour = revenir.
 */
#define _GNU_SOURCE
#include "cardos_ui.h"
#include "files_core.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_SHOWN   400
#define VIEW_MAX    (64 * 1024)
#define HEX_BYTES   256

static lv_obj_t *g_content, *g_header, *g_list, *g_view;
static char g_path[FILES_PATH_MAX];
static char g_focus_name[FILES_NAME_MAX];
static files_list_t g_entries;
static int g_confirm = -1;      /* index en attente de confirmation de suppression */

static void show_dir(void);

static void show_dir_async(void *a) { (void)a; show_dir(); }

static void set_header(const char *fmt, const char *arg)
{
    if (!g_header) return;
    char buf[FILES_PATH_MAX + 64];
    snprintf(buf, sizeof(buf), fmt, arg);
    lv_label_set_text(g_header, buf);
}

/* ------------------------------------------------------------------------ */
/* Visionneuse                                                              */
/* ------------------------------------------------------------------------ */

static void view_key(lv_event_t *e)
{
    uint32_t k = lv_event_get_key(e);
    if (k == LV_KEY_ESC || k == LV_KEY_LEFT || k == LV_KEY_BACKSPACE)
        lv_async_call(show_dir_async, NULL);
    else if (k == LV_KEY_DOWN)  lv_obj_scroll_by_bounded(g_view, 0, -40, LV_ANIM_ON);
    else if (k == LV_KEY_UP)    lv_obj_scroll_by_bounded(g_view, 0, 40, LV_ANIM_ON);
    else if (k == LV_KEY_RIGHT || k == ' ') lv_obj_scroll_by_bounded(g_view, 0, -120, LV_ANIM_ON);
}

static void show_file(const files_entry_t *it)
{
    char full[FILES_PATH_MAX];
    files_join(g_path, it->name, full, sizeof(full));
    snprintf(g_focus_name, sizeof(g_focus_name), "%s", it->name);

    static const char trunc_note[] = "\n\n[... tronqué à 64 Ko]";
    char *buf = malloc(VIEW_MAX + sizeof(trunc_note));
    if (!buf) return;
    ssize_t n = -1;
    int fd = open(full, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) { n = read(fd, buf, VIEW_MAX); close(fd); }

    lv_obj_clean(g_content);
    g_list = NULL;
    lv_obj_set_flex_flow(g_content, LV_FLEX_FLOW_COLUMN);

    char size[24];
    files_human_size(it->size, size, sizeof(size));
    g_header = lv_label_create(g_content);
    lv_label_set_long_mode(g_header, LV_LABEL_LONG_DOT);
    lv_obj_set_width(g_header, lv_pct(100));
    lv_label_set_text_fmt(g_header, "%s  (%s)", it->name, size);
    lv_obj_set_style_text_color(g_header, lv_color_hex(0x2BB673), 0);

    g_view = lv_obj_create(g_content);
    lv_obj_remove_style_all(g_view);
    lv_obj_set_width(g_view, lv_pct(100));
    lv_obj_set_flex_grow(g_view, 1);
    lv_obj_set_scroll_dir(g_view, LV_DIR_VER);
    lv_obj_t *l = lv_label_create(g_view);
    lv_obj_set_width(l, lv_pct(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);

    if (n < 0) {
        lv_label_set_text_fmt(l, "Lecture impossible : %s", strerror(errno));
    } else if (files_is_text(buf, (size_t)n)) {
        buf[n] = '\0';
        if (it->size > VIEW_MAX) strcat(buf, trunc_note);
        lv_label_set_text(l, n ? buf : "(fichier vide)");
    } else {
        /* Vidage hexa des premiers octets, police a chasse fixe */
        char *hex = malloc(HEX_BYTES * 5);
        size_t o = 0, lim = (size_t)n < HEX_BYTES ? (size_t)n : HEX_BYTES;
        for (size_t i = 0; hex && i < lim; i += 8) {
            o += (size_t)sprintf(hex + o, "%04zx ", i);
            for (size_t j = i; j < i + 8 && j < lim; j++)
                o += (size_t)sprintf(hex + o, "%02x", (unsigned char)buf[j]);
            hex[o++] = '\n';
        }
        if (hex) {
            hex[o] = '\0';
            lv_label_set_text_fmt(l, "Fichier binaire :\n%s", hex);
            free(hex);
        }
#if LV_FONT_UNSCII_8
        lv_obj_set_style_text_font(l, &lv_font_unscii_8, 0);
#endif
    }
    free(buf);

    lv_group_add_obj(cardos_platform_group(), g_view);
    lv_group_focus_obj(g_view);
    lv_obj_add_event_cb(g_view, view_key, LV_EVENT_KEY, NULL);
}

/* ------------------------------------------------------------------------ */
/* Liste du dossier                                                         */
/* ------------------------------------------------------------------------ */

static void open_entry(int idx)
{
    if (idx < 0 || (size_t)idx >= g_entries.count) return;
    const files_entry_t *it = &g_entries.items[idx];
    if (it->is_dir) {
        char next[FILES_PATH_MAX];
        files_join(g_path, it->name, next, sizeof(next));
        snprintf(g_path, sizeof(g_path), "%s", next);
        g_focus_name[0] = '\0';
        show_dir();
    } else {
        files_entry_t copy = *it;
        show_file(&copy);
    }
}

static void open_async(void *a) { open_entry((int)(intptr_t)a); }

static void go_up(void)
{
    char cur[FILES_PATH_MAX];
    snprintf(cur, sizeof(cur), "%s", g_path);
    if (!files_parent(g_path)) return;
    const char *base = strrchr(cur, '/');
    snprintf(g_focus_name, sizeof(g_focus_name), "%s", base ? base + 1 : cur);
    show_dir();
}

static void go_up_async(void *a) { (void)a; go_up(); }

static void delete_async(void *a)
{
    int idx = (int)(intptr_t)a;
    if (idx < 0 || (size_t)idx >= g_entries.count) return;
    char full[FILES_PATH_MAX];
    files_join(g_path, g_entries.items[idx].name, full, sizeof(full));
    int rc = files_remove(full);
    /* on se place sur l'element suivant */
    size_t next = (size_t)idx + 1 < g_entries.count ? (size_t)idx + 1 : (size_t)(idx > 0 ? idx - 1 : 0);
    snprintf(g_focus_name, sizeof(g_focus_name), "%s",
             g_entries.count > 1 ? g_entries.items[next].name : "");
    show_dir();
    if (rc) set_header("Suppression impossible : %s", strerror(-rc));
}

static void item_event(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) {
        if (g_confirm < 0) lv_async_call(open_async, (void *)(intptr_t)idx);
        return;
    }
    uint32_t k = lv_event_get_key(e);

    if (g_confirm >= 0) {                       /* question "Supprimer ?" en cours */
        int target = g_confirm;
        g_confirm = -1;
        if (k == 'o' || k == 'O' || k == 'y' || k == 'Y')
            lv_async_call(delete_async, (void *)(intptr_t)target);
        else
            set_header("%s", g_path);
        return;
    }

    switch (k) {
    case LV_KEY_DOWN:  lv_group_focus_next(cardos_platform_group()); break;
    case LV_KEY_UP:    lv_group_focus_prev(cardos_platform_group()); break;
    case LV_KEY_RIGHT: lv_async_call(open_async, (void *)(intptr_t)idx); break;
    case LV_KEY_LEFT:
    case LV_KEY_BACKSPACE: lv_async_call(go_up_async, NULL); break;
    case LV_KEY_ESC:   cardos_platform_quit(); break;
    case 'd': case 'D':
        if (idx >= 0) {
            g_confirm = idx;
            set_header("Supprimer %s ? (O/N)", g_entries.items[idx].name);
        }
        break;
    default: break;
    }
}

static void show_dir(void)
{
    g_confirm = -1;
    lv_obj_clean(g_content);
    g_view = NULL;
    lv_obj_set_flex_flow(g_content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(g_content, 2, 0);

    g_header = lv_label_create(g_content);
    lv_label_set_long_mode(g_header, LV_LABEL_LONG_DOT);
    lv_obj_set_width(g_header, lv_pct(100));
    lv_obj_set_style_text_color(g_header, lv_color_hex(0x2BB673), 0);
    set_header("%s", g_path);

    g_list = lv_list_create(g_content);
    lv_obj_set_width(g_list, lv_pct(100));
    lv_obj_set_flex_grow(g_list, 1);
    lv_obj_set_style_pad_all(g_list, 0, 0);
    lv_obj_set_style_bg_opa(g_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_list, 0, 0);

    int rc = files_list(g_path, &g_entries);
    lv_obj_t *focus = NULL;
    if (rc) {
        lv_obj_t *b = lv_list_add_button(g_list, LV_SYMBOL_WARNING, strerror(-rc));
        lv_obj_add_event_cb(b, item_event, LV_EVENT_KEY, (void *)(intptr_t)-1);
        focus = b;
    } else if (g_entries.count == 0) {
        lv_obj_t *b = lv_list_add_button(g_list, NULL, "(dossier vide)");
        lv_obj_add_event_cb(b, item_event, LV_EVENT_KEY, (void *)(intptr_t)-1);
        focus = b;
    }
    size_t shown = g_entries.count < MAX_SHOWN ? g_entries.count : MAX_SHOWN;
    for (size_t i = 0; i < shown; i++) {
        const files_entry_t *it = &g_entries.items[i];
        lv_obj_t *b = lv_list_add_button(g_list, it->is_dir ? LV_SYMBOL_DIRECTORY : LV_SYMBOL_FILE, it->name);
        if (!it->is_dir) {
            char size[24];
            files_human_size(it->size, size, sizeof(size));
            lv_obj_t *r = lv_label_create(b);
            lv_label_set_text(r, size);
            lv_obj_set_style_text_color(r, lv_color_hex(0x9AA5B1), 0);
        }
        lv_obj_add_event_cb(b, item_event, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_add_event_cb(b, item_event, LV_EVENT_KEY, (void *)(intptr_t)i);
        if (i == 0 || !strcmp(it->name, g_focus_name)) focus = b;
    }
    if (g_entries.count > shown) {
        char more[48];
        snprintf(more, sizeof(more), "... %zu autres", g_entries.count - shown);
        lv_list_add_text(g_list, more);
    }
    if (focus) lv_group_focus_obj(focus);
}

int main(void)
{
    const char *start = getenv("CARDOS_FILES_START");
    if (!start || access(start, R_OK)) start = access("/data", R_OK) ? getenv("HOME") : "/data";
    snprintf(g_path, sizeof(g_path), "%s", start ? start : "/");

    if (cardos_platform_init("Fichiers")) return 1;
    lv_obj_t *scr = lv_screen_active();
    cardos_ui_statusbar(scr, "Fichiers");
    g_content = cardos_ui_content(scr);
    show_dir();

    cardos_platform_run();
    files_list_free(&g_entries);
    cardos_platform_deinit();
    return 0;
}
