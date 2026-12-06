/*
 * Infos systeme : version, noyau, uptime, memoire, stockage, batterie, IP.
 * Echap pour quitter.
 */
#define _GNU_SOURCE
#include "cardos_ui.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/statvfs.h>
#include <sys/sysinfo.h>
#include <sys/utsname.h>

static lv_obj_t *g_label;

static void append(char *buf, size_t len, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void append(char *buf, size_t len, const char *fmt, ...)
{
    size_t n = strlen(buf);
    if (n >= len) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf + n, len - n, fmt, ap);
    va_end(ap);
}

static void refresh(lv_timer_t *t)
{
    (void)t;
    char buf[768] = "";
    struct utsname u;
    struct sysinfo si;

    append(buf, sizeof(buf), "CardOS %s\n", CARDOS_VERSION);
    if (!uname(&u)) append(buf, sizeof(buf), "Noyau : %s %s\n", u.release, u.machine);
    if (!sysinfo(&si)) {
        long up = si.uptime;
        append(buf, sizeof(buf), "Allume depuis : %ldh%02ld\n", up / 3600, (up / 60) % 60);
        unsigned long tot = si.totalram * si.mem_unit / (1024 * 1024);
        unsigned long fre = (si.freeram + si.bufferram) * si.mem_unit / (1024 * 1024);
        append(buf, sizeof(buf), "RAM : %lu / %lu Mo libres\n", fre, tot);
    }
    struct statvfs vs;
    if (!statvfs("/data", &vs))
        append(buf, sizeof(buf), "/data : %llu Mo libres\n",
               (unsigned long long)vs.f_bavail * vs.f_frsize / (1024 * 1024));

    bool chg;
    int pct = cardos_sys_battery(&chg);
    if (pct >= 0) append(buf, sizeof(buf), "Batterie : %d%%%s\n", pct, chg ? " (charge)" : "");

    struct ifaddrs *ifa, *i;
    if (!getifaddrs(&ifa)) {
        for (i = ifa; i; i = i->ifa_next) {
            if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET) continue;
            if (i->ifa_flags & IFF_LOOPBACK) continue;
            char ip[INET_ADDRSTRLEN];
            inet_ntop(AF_INET, &((struct sockaddr_in *)i->ifa_addr)->sin_addr, ip, sizeof(ip));
            append(buf, sizeof(buf), "%s : %s\n", i->ifa_name, ip);
        }
        freeifaddrs(ifa);
    }
    lv_label_set_text(g_label, buf);
}

static void on_key(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_CANCEL) { cardos_platform_quit(); return; }
    uint32_t k = lv_event_get_key(e);
    if (k == LV_KEY_ESC || k == 'q') cardos_platform_quit();
    else if (k == LV_KEY_UP)   lv_obj_scroll_by(lv_obj_get_parent(g_label), 0, 20, LV_ANIM_ON);
    else if (k == LV_KEY_DOWN) lv_obj_scroll_by(lv_obj_get_parent(g_label), 0, -20, LV_ANIM_ON);
}

int main(void)
{
    if (cardos_platform_init("Infos systeme")) return 1;
    lv_obj_t *scr = lv_screen_active();
    cardos_ui_statusbar(scr, "Infos système");
    lv_obj_t *c = cardos_ui_content(scr);

    g_label = lv_label_create(c);
    lv_obj_set_width(g_label, lv_pct(100));
    lv_label_set_long_mode(g_label, LV_LABEL_LONG_WRAP);

    /* Objet invisible qui recoit les touches */
    lv_group_add_obj(cardos_platform_group(), c);
    lv_obj_add_event_cb(c, on_key, LV_EVENT_KEY, NULL);
    lv_obj_add_event_cb(c, on_key, LV_EVENT_CANCEL, NULL);

    refresh(NULL);
    lv_timer_create(refresh, 2000, NULL);
    cardos_platform_run();
    cardos_platform_deinit();
    return 0;
}
