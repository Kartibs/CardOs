/*
 * Etat systeme lu dans /sys (batterie, reseau).
 */
#define _GNU_SOURCE
#include "cardos.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char g_root[CARDOS_PATH_MAX] = "";

void cardos_sys_set_root(const char *root)
{
    snprintf(g_root, sizeof(g_root), "%s", root ? root : "");
}

static int read_line(const char *path, char *buf, size_t len)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    if (!fgets(buf, (int)len, f)) { fclose(f); return -1; }
    fclose(f);
    buf[strcspn(buf, "\r\n")] = '\0';
    return 0;
}

int cardos_sys_battery(bool *charging)
{
    char dir[CARDOS_PATH_MAX + 32];
    snprintf(dir, sizeof(dir), "%s/sys/class/power_supply", g_root);
    if (charging) *charging = false;

    DIR *d = opendir(dir);
    if (!d) return -1;
    int pct = -1;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char path[1024], buf[32];
        snprintf(path, sizeof(path), "%s/%s/type", dir, e->d_name);
        if (read_line(path, buf, sizeof(buf)) || strcmp(buf, "Battery")) continue;

        snprintf(path, sizeof(path), "%s/%s/capacity", dir, e->d_name);
        if (read_line(path, buf, sizeof(buf))) continue;
        pct = atoi(buf);
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;

        snprintf(path, sizeof(path), "%s/%s/status", dir, e->d_name);
        if (charging && !read_line(path, buf, sizeof(buf)))
            *charging = !strcmp(buf, "Charging") || !strcmp(buf, "Full");
        break;
    }
    closedir(d);
    return pct;
}

bool cardos_sys_net_up(const char *ifname)
{
    char path[CARDOS_PATH_MAX + 64], buf[16];
    snprintf(path, sizeof(path), "%s/sys/class/net/%s/operstate", g_root,
             ifname ? ifname : "wlan0");
    return !read_line(path, buf, sizeof(buf)) && !strcmp(buf, "up");
}
