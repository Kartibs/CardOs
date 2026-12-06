/*
 * Wi-Fi : analyse des sorties de wpa_cli (sans LVGL, testable).
 */
#ifndef WIFI_CORE_H
#define WIFI_CORE_H

#include <stdbool.h>
#include <stddef.h>

#define WIFI_MAX_NETS 32

typedef struct {
    char ssid[33];      /* octets bruts, termines par '\0' pour l'affichage */
    int  ssid_len;      /* longueur reelle (un SSID peut contenir '\0') */
    int  signal;        /* dBm */
    bool secured;       /* WPA/WPA2/WPA3/WEP */
    bool enterprise;    /* 802.1X : non gere par l'appli */
} wifi_net_t;

typedef struct {
    char state[32];     /* COMPLETED, SCANNING, 4WAY_HANDSHAKE, DISCONNECTED... */
    char ssid[33];
    char ip[16];
} wifi_status_t;

/* Decode une chaine echappee par wpa_cli (\\ \" \e \n \r \t \xNN).
 * Retourne la longueur decodee. */
int  wifi_unescape(const char *in, char *out, size_t cap);

/* Encode en hexadecimal (pour set_network ssid, qui accepte l'hexa sans guillemets). */
void wifi_hex(const char *buf, int len, char *out, size_t cap);

/* Analyse "scan_results" : dedoublonne par SSID (garde le plus fort), ignore
 * les SSID caches, trie par signal decroissant. Retourne le nombre de reseaux. */
int  wifi_parse_scan(const char *text, wifi_net_t *out, int max);

/* Analyse "status". */
void wifi_parse_status(const char *text, wifi_status_t *st);

/* Barres de signal 0..4 */
int  wifi_bars(int dbm);

/* Ids des reseaux enregistres ("list_networks") dont le SSID vaut ssid.
 * Retourne le nombre d'ids ecrits. */
int  wifi_find_saved(const char *list, const char *ssid, int ssid_len, int *ids, int max);

/* Un mot de passe WPA-PSK valide : 8 a 63 caracteres ASCII imprimables. */
bool wifi_psk_valid(const char *psk);

#endif
