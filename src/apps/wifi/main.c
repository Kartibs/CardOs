/*
 * Appli Wi-Fi : liste des reseaux, saisie du mot de passe, connexion.
 * Pilote wpa_supplicant via wpa_cli (lance au boot par S35wifi).
 *
 * Touches : fleches = choisir, Entree = se connecter, R = rescanner,
 *           Echap = retour / quitter.
 * CARDOS_WIFI_FAKE=1 : donnees simulees (pour le simulateur PC).
 */
#define _GNU_SOURCE
#include "cardos_ui.h"
#include "wifi_core.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IFACE "wlan0"
#define OUT_MAX 8192
#define CONNECT_TIMEOUT_MS 30000
#define POLL_MS 500

static lv_obj_t *g_content, *g_status, *g_list;
static wifi_net_t g_nets[WIFI_MAX_NETS];
static int g_nnets;
static wifi_net_t g_target;
static int g_target_id = -1;
static lv_timer_t *g_poll;
static uint32_t g_poll_elapsed;
static bool g_dhcp_kicked;
static bool g_fake;
static bool g_fake_connected;

static void show_list(void);

/* Vide la zone de contenu ; la liste et l'etat n'existent plus apres. */
static void clear_content(void)
{
    lv_obj_clean(g_content);
    g_list = NULL;
    g_status = NULL;
}

static void show_list_async(void *arg) { (void)arg; show_list(); }

/* ------------------------------------------------------------------------ */
/* wpa_cli                                                                  */
/* ------------------------------------------------------------------------ */

static const char *fake_output(const char *cmd)
{
    if (!strcmp(cmd, "scan_results"))
        return "bssid / frequency / signal level / flags / ssid\n"
               "aa:bb:cc:dd:ee:01\t2437\t-48\t[WPA2-PSK-CCMP][ESS]\tLivebox-4F2A\n"
               "aa:bb:cc:dd:ee:02\t2412\t-71\t[WPA2-PSK-CCMP][ESS]\tAtelier\n"
               "aa:bb:cc:dd:ee:03\t2462\t-80\t[ESS]\tFreeWifi\n"
               "aa:bb:cc:dd:ee:04\t2462\t-66\t[WPA2-EAP-CCMP][ESS]\tEntreprise\n"
               "aa:bb:cc:dd:ee:05\t2412\t-77\t[WPA2-PSK-CCMP][ESS]\tVoisin\\xc3\\xa9\n";
    if (!strcmp(cmd, "status"))
        return g_fake_connected ? "wpa_state=COMPLETED\nssid=Livebox-4F2A\nip_address=192.168.1.42\n"
                                : "wpa_state=DISCONNECTED\n";
    if (!strcmp(cmd, "add_network")) return "0\n";
    if (!strcmp(cmd, "list_networks")) return "network id / ssid / bssid / flags\n";
    if (!strcmp(cmd, "select_network")) g_fake_connected = true;
    return "OK\n";
}

/* wpa_cli -i wlan0 <a> [b] [c] [d] -> sortie dans out. Retourne 0 si OK. */
static int wpa(char *out, size_t len, const char *a, const char *b, const char *c, const char *d)
{
    if (g_fake) {
        snprintf(out, len, "%s", fake_output(a));
        return 0;
    }
    char *argv[] = { "wpa_cli", "-i", IFACE, (char *)a, (char *)b, (char *)c, (char *)d, NULL };
    int rc = cardos_exec_capture(argv, out, len);
    if (rc != 0) return -1;
    return strncmp(out, "FAIL", 4) ? 0 : -1;
}

/* ------------------------------------------------------------------------ */
/* Etat en haut de l'ecran                                                  */
/* ------------------------------------------------------------------------ */

static void refresh_status(void)
{
    char out[OUT_MAX];
    if (!g_status) return;
    if (wpa(out, sizeof(out), "status", NULL, NULL, NULL)) {
        lv_label_set_text(g_status, "Wi-Fi indisponible (wpa_supplicant ne repond pas)");
        return;
    }
    wifi_status_t st;
    wifi_parse_status(out, &st);
    if (!strcmp(st.state, "COMPLETED"))
        lv_label_set_text_fmt(g_status, LV_SYMBOL_WIFI " %s  %s", st.ssid, st.ip[0] ? st.ip : "(adresse en attente)");
    else
        lv_label_set_text(g_status, "Non connecté  ·  R : rescanner");
}

/* ------------------------------------------------------------------------ */
/* Connexion                                                                */
/* ------------------------------------------------------------------------ */

static void kick_dhcp(void)
{
    FILE *f = fopen("/var/run/udhcpc." IFACE ".pid", "r");
    if (!f) return;
    int pid = 0;
    if (fscanf(f, "%d", &pid) == 1 && pid > 1) kill(pid, SIGUSR1); /* SIGUSR1 = renouveler */
    fclose(f);
}

static void back_to_list_cb(lv_timer_t *t)
{
    (void)t;
    show_list();
}

static void finish_connect(bool ok, const char *msg)
{
    char out[OUT_MAX];
    lv_timer_delete(g_poll);
    g_poll = NULL;
    if (ok) {
        wpa(out, sizeof(out), "enable_network", "all", NULL, NULL);
        wpa(out, sizeof(out), "save_config", NULL, NULL, NULL);
    } else if (g_target_id >= 0) {
        char id[12];
        snprintf(id, sizeof(id), "%d", g_target_id);
        wpa(out, sizeof(out), "remove_network", id, NULL, NULL);  /* on ne garde pas un mauvais mot de passe */
        wpa(out, sizeof(out), "enable_network", "all", NULL, NULL);
        wpa(out, sizeof(out), "reconnect", NULL, NULL, NULL);
    }
    clear_content();
    lv_obj_t *l = lv_label_create(g_content);
    lv_obj_set_width(l, lv_pct(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_label_set_text(l, msg);
    lv_obj_center(l);
    lv_timer_t *t = lv_timer_create(back_to_list_cb, ok ? 1500 : 3000, NULL);
    lv_timer_set_repeat_count(t, 1);
}

static void poll_cb(lv_timer_t *t)
{
    (void)t;
    char out[OUT_MAX], msg[128];
    wifi_status_t st;
    g_poll_elapsed += POLL_MS;
    if (wpa(out, sizeof(out), "status", NULL, NULL, NULL) == 0) {
        wifi_parse_status(out, &st);
        bool same = !strcmp(st.ssid, g_target.ssid);
        if (!strcmp(st.state, "COMPLETED") && same) {
            if (st.ip[0]) {
                snprintf(msg, sizeof(msg), LV_SYMBOL_OK " Connecté à %s\n%s", g_target.ssid, st.ip);
                finish_connect(true, msg);
                return;
            }
            if (!g_dhcp_kicked) { kick_dhcp(); g_dhcp_kicked = true; }
        }
    }
    if (g_poll_elapsed >= CONNECT_TIMEOUT_MS) {
        snprintf(msg, sizeof(msg), LV_SYMBOL_CLOSE " Échec de connexion à %s\n%s", g_target.ssid,
                 g_target.secured ? "Vérifie le mot de passe." : "Réseau hors de portée ?");
        finish_connect(false, msg);
    }
}

static void start_connect(const char *psk)
{
    char out[OUT_MAX], id[12], hex[80], quoted[80];
    int old[8];

    /* Remplace une ancienne entree du meme SSID (ancien mot de passe) */
    if (!wpa(out, sizeof(out), "list_networks", NULL, NULL, NULL)) {
        int n = wifi_find_saved(out, g_target.ssid, g_target.ssid_len, old, 8);
        for (int i = 0; i < n; i++) {
            char oid[12];
            snprintf(oid, sizeof(oid), "%d", old[i]);
            wpa(out, sizeof(out), "remove_network", oid, NULL, NULL);
        }
    }
    if (wpa(out, sizeof(out), "add_network", NULL, NULL, NULL)) goto fail;
    g_target_id = atoi(out);
    snprintf(id, sizeof(id), "%d", g_target_id);

    wifi_hex(g_target.ssid, g_target.ssid_len, hex, sizeof(hex));
    if (wpa(out, sizeof(out), "set_network", id, "ssid", hex, NULL)) goto fail;
    if (g_target.secured) {
        snprintf(quoted, sizeof(quoted), "\"%s\"", psk);
        if (wpa(out, sizeof(out), "set_network", id, "psk", quoted, NULL)) goto fail;
        wpa(out, sizeof(out), "set_network", id, "key_mgmt", "WPA-PSK SAE", NULL);
        wpa(out, sizeof(out), "set_network", id, "ieee80211w", "1", NULL);
    } else {
        if (wpa(out, sizeof(out), "set_network", id, "key_mgmt", "NONE", NULL)) goto fail;
    }
    if (wpa(out, sizeof(out), "select_network", id, NULL, NULL)) goto fail;

    cardos_platform_set_text_mode(false);
    clear_content();
    lv_obj_t *l = lv_label_create(g_content);
    lv_label_set_text_fmt(l, "Connexion à %s…", g_target.ssid);
    lv_obj_center(l);
    g_poll_elapsed = 0;
    g_dhcp_kicked = false;
    g_poll = lv_timer_create(poll_cb, POLL_MS, NULL);
    return;

fail:
    finish_connect(false, LV_SYMBOL_CLOSE " wpa_supplicant a refusé la configuration.");
}

/* ------------------------------------------------------------------------ */
/* Saisie du mot de passe                                                   */
/* ------------------------------------------------------------------------ */

static lv_obj_t *g_ta, *g_err;

static void ta_event(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_KEY && lv_event_get_key(e) == LV_KEY_ESC) {
        cardos_platform_set_text_mode(false);
        lv_async_call(show_list_async, NULL);
    } else if (code == LV_EVENT_READY) {
        const char *psk = lv_textarea_get_text(g_ta);
        if (!wifi_psk_valid(psk)) {
            lv_label_set_text(g_err, "8 à 63 caractères attendus");
            return;
        }
        char copy[64];
        snprintf(copy, sizeof(copy), "%s", psk);
        start_connect(copy);
    } else if (code == LV_EVENT_VALUE_CHANGED) {
        lv_label_set_text(g_err, "");
    }
}

static void show_password(void)
{
    clear_content();
    lv_obj_set_flex_flow(g_content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(g_content, 6, 0);

    lv_obj_t *t = lv_label_create(g_content);
    lv_label_set_text_fmt(t, "Mot de passe de %s", g_target.ssid);

    g_ta = lv_textarea_create(g_content);
    lv_textarea_set_one_line(g_ta, true);
    lv_textarea_set_password_mode(g_ta, true);
    lv_textarea_set_max_length(g_ta, 63);
    lv_obj_set_width(g_ta, lv_pct(100));
    lv_obj_add_event_cb(g_ta, ta_event, LV_EVENT_ALL, NULL);

    g_err = lv_label_create(g_content);
    lv_label_set_text(g_err, "");
    lv_obj_set_style_text_color(g_err, lv_color_hex(0xF5A623), 0);

    lv_obj_t *h = lv_label_create(g_content);
    lv_label_set_text(h, "Entrée : connecter   Échap : retour");
    lv_obj_set_style_text_color(h, lv_color_hex(0x9AA5B1), 0);

    lv_group_add_obj(cardos_platform_group(), g_ta);
    lv_group_focus_obj(g_ta);
    cardos_platform_set_text_mode(true);
}

/* ------------------------------------------------------------------------ */
/* Liste des reseaux                                                        */
/* ------------------------------------------------------------------------ */

static void choose(int idx)
{
    if (idx < 0 || idx >= g_nnets) return;
    g_target = g_nets[idx];
    if (g_target.enterprise) {
        lv_label_set_text(g_status, "Réseau d'entreprise (802.1X) non géré");
        return;
    }
    if (g_target.secured) show_password();
    else start_connect(NULL);
}

static void rescan_cb(lv_timer_t *t);

static void choose_async(void *arg) { choose((int)(intptr_t)arg); }

static void item_event(lv_event_t *e)
{
    int idx = (int)(intptr_t)lv_event_get_user_data(e);
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) {
        lv_async_call(choose_async, (void *)(intptr_t)idx);
        return;
    }
    uint32_t k = lv_event_get_key(e);
    if (k == LV_KEY_DOWN) lv_group_focus_next(cardos_platform_group());
    else if (k == LV_KEY_UP) lv_group_focus_prev(cardos_platform_group());
    else if (k == LV_KEY_ESC) cardos_platform_quit();
    else if (k == 'r' || k == 'R') rescan_cb(NULL);
}

static void fill_list(void)
{
    char out[OUT_MAX];
    if (!g_list) return;
    lv_obj_clean(g_list);
    g_nnets = 0;
    if (!wpa(out, sizeof(out), "scan_results", NULL, NULL, NULL))
        g_nnets = wifi_parse_scan(out, g_nets, WIFI_MAX_NETS);

    if (g_nnets == 0) {
        lv_obj_t *b = lv_list_add_button(g_list, LV_SYMBOL_REFRESH, "Recherche des réseaux…");
        lv_obj_add_event_cb(b, item_event, LV_EVENT_KEY, (void *)(intptr_t)-1);
        lv_group_focus_obj(b);
        return;
    }
    for (int i = 0; i < g_nnets; i++) {
        const wifi_net_t *n = &g_nets[i];
        lv_obj_t *b = lv_list_add_button(g_list, LV_SYMBOL_WIFI, n->ssid);
        lv_obj_t *r = lv_label_create(b);
        int q = 2 * (n->signal + 100);
        q = q < 0 ? 0 : q > 100 ? 100 : q;
        lv_label_set_text_fmt(r, "%d%%%s", q, n->enterprise ? " EAP" : n->secured ? " WPA" : "");
        lv_obj_set_style_text_color(r, lv_color_hex(0x9AA5B1), 0);
        lv_obj_add_event_cb(b, item_event, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_add_event_cb(b, item_event, LV_EVENT_KEY, (void *)(intptr_t)i);
        if (i == 0) lv_group_focus_obj(b);
    }
}

static void results_cb(lv_timer_t *t)
{
    (void)t;
    if (!g_list) return;
    fill_list();
    refresh_status();
}

static void rescan_cb(lv_timer_t *t)
{
    (void)t;
    char out[OUT_MAX];
    wpa(out, sizeof(out), "scan", NULL, NULL, NULL);
    if (g_status) lv_label_set_text(g_status, "Recherche des réseaux…");
    lv_timer_t *r = lv_timer_create(results_cb, 3000, NULL);  /* le scan prend ~2-3 s */
    lv_timer_set_repeat_count(r, 1);
}

static void show_list(void)
{
    cardos_platform_set_text_mode(false);
    clear_content();
    lv_obj_set_flex_flow(g_content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(g_content, 4, 0);

    g_status = lv_label_create(g_content);
    lv_label_set_long_mode(g_status, LV_LABEL_LONG_DOT);
    lv_obj_set_width(g_status, lv_pct(100));
    lv_obj_set_style_text_color(g_status, lv_color_hex(0x2BB673), 0);

    g_list = lv_list_create(g_content);
    lv_obj_set_width(g_list, lv_pct(100));
    lv_obj_set_flex_grow(g_list, 1);
    lv_obj_set_style_pad_all(g_list, 0, 0);
    lv_obj_set_style_bg_opa(g_list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_list, 0, 0);

    refresh_status();
    fill_list();  /* resultats en cache tout de suite */
}

int main(void)
{
    g_fake = getenv("CARDOS_WIFI_FAKE") != NULL;
    if (cardos_platform_init("Wi-Fi")) return 1;
    lv_obj_t *scr = lv_screen_active();
    cardos_ui_statusbar(scr, "Wi-Fi");
    g_content = cardos_ui_content(scr);

    show_list();
    rescan_cb(NULL);

    cardos_platform_run();
    cardos_platform_deinit();
    return 0;
}
