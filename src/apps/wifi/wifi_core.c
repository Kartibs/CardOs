#include "wifi_core.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c = (char)tolower((unsigned char)c);
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

int wifi_unescape(const char *in, char *out, size_t cap)
{
    size_t n = 0;
    while (*in && n + 1 < cap) {
        char c = *in++;
        if (c == '\\' && *in) {
            char e = *in++;
            switch (e) {
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            case 't': c = '\t'; break;
            case 'e': c = 27; break;
            case 'x': {
                int h = hexval(in[0]), l = h >= 0 ? hexval(in[1]) : -1;
                if (h >= 0 && l >= 0) { c = (char)(h * 16 + l); in += 2; }
                else c = 'x';
                break;
            }
            default: c = e; break; /* \\ et \" */
            }
        }
        out[n++] = c;
    }
    out[n] = '\0';
    return (int)n;
}

void wifi_hex(const char *buf, int len, char *out, size_t cap)
{
    static const char d[] = "0123456789abcdef";
    size_t n = 0;
    for (int i = 0; i < len && n + 2 < cap; i++) {
        out[n++] = d[(unsigned char)buf[i] >> 4];
        out[n++] = d[(unsigned char)buf[i] & 15];
    }
    out[n] = '\0';
}

/* Decoupe une ligne en champs separes par des tabulations (modifie line). */
static int split_tabs(char *line, char **f, int max)
{
    int n = 0;
    f[n++] = line;
    for (char *p = line; *p && n < max; p++)
        if (*p == '\t') { *p = '\0'; f[n++] = p + 1; }
    return n;
}

static int cmp_signal(const void *a, const void *b)
{
    return ((const wifi_net_t *)b)->signal - ((const wifi_net_t *)a)->signal;
}

int wifi_parse_scan(const char *text, wifi_net_t *out, int max)
{
    int count = 0;
    char *copy = strdup(text ? text : "");
    if (!copy) return 0;
    char *save = NULL;
    for (char *line = strtok_r(copy, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        /* bssid \t frequence \t signal \t flags \t ssid */
        char *f[5];
        if (split_tabs(line, f, 5) < 5) continue;   /* en-tete ou ligne invalide */
        if (strlen(f[0]) != 17) continue;

        wifi_net_t n;
        memset(&n, 0, sizeof(n));
        n.ssid_len = wifi_unescape(f[4], n.ssid, sizeof(n.ssid));
        if (n.ssid_len == 0 || n.ssid[0] == '\0') continue; /* reseau cache */
        n.signal = atoi(f[2]);
        n.secured = strstr(f[3], "WPA") || strstr(f[3], "WEP") || strstr(f[3], "SAE");
        n.enterprise = strstr(f[3], "EAP") != NULL;

        int dup = -1;
        for (int i = 0; i < count; i++)
            if (out[i].ssid_len == n.ssid_len && !memcmp(out[i].ssid, n.ssid, (size_t)n.ssid_len))
                dup = i;
        if (dup >= 0) {
            if (n.signal > out[dup].signal) out[dup] = n;
        } else if (count < max) {
            out[count++] = n;
        }
    }
    free(copy);
    qsort(out, (size_t)count, sizeof(*out), cmp_signal);
    return count;
}

void wifi_parse_status(const char *text, wifi_status_t *st)
{
    memset(st, 0, sizeof(*st));
    char *copy = strdup(text ? text : "");
    if (!copy) return;
    char *save = NULL;
    for (char *line = strtok_r(copy, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        const char *v = eq + 1;
        if (!strcmp(line, "wpa_state"))       snprintf(st->state, sizeof(st->state), "%s", v);
        else if (!strcmp(line, "ssid"))       wifi_unescape(v, st->ssid, sizeof(st->ssid));
        else if (!strcmp(line, "ip_address")) snprintf(st->ip, sizeof(st->ip), "%s", v);
    }
    free(copy);
}

int wifi_bars(int dbm)
{
    if (dbm >= -55) return 4;
    if (dbm >= -65) return 3;
    if (dbm >= -75) return 2;
    if (dbm >= -85) return 1;
    return 0;
}

int wifi_find_saved(const char *list, const char *ssid, int ssid_len, int *ids, int max)
{
    int count = 0;
    char *copy = strdup(list ? list : "");
    if (!copy) return 0;
    char *save = NULL;
    for (char *line = strtok_r(copy, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        /* id \t ssid \t bssid \t flags */
        char *f[4];
        if (split_tabs(line, f, 4) < 2 || !isdigit((unsigned char)f[0][0])) continue;
        char s[33];
        int len = wifi_unescape(f[1], s, sizeof(s));
        if (len == ssid_len && !memcmp(s, ssid, (size_t)len) && count < max)
            ids[count++] = atoi(f[0]);
    }
    free(copy);
    return count;
}

bool wifi_psk_valid(const char *psk)
{
    size_t n = strlen(psk);
    if (n < 8 || n > 63) return false;
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)psk[i] < 0x20 || (unsigned char)psk[i] > 0x7e) return false;
    return true;
}
