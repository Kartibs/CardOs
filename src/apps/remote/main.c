/*
 * Telecommande : affiche un QR code a scanner avec le telephone.
 *
 * L'appli demarre cardos-remoted (serveur web + WebSocket) s'il ne tourne
 * pas deja. Le serveur continue quand on quitte l'appli : on peut utiliser
 * les autres applis depuis le telephone. S l'arrete.
 *
 * Touches : N ou Entree = nouveau code, S = arreter, Echap = quitter.
 */
#define _GNU_SOURCE
#include "cardos_ui.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#define STATEDIR "/var/run/cardos-remote"
#define QR_SIZE  128

static lv_obj_t *g_qr, *g_info, *g_msg;
static char g_url[128];
static bool g_stopped;   /* arrete par l'utilisateur dans cette appli */

/* ------------------------------------------------------------------------ */
/* Serveur                                                                  */
/* ------------------------------------------------------------------------ */

static int server_pid(void)
{
    FILE *f = fopen(STATEDIR "/pid", "r");
    if (!f) return 0;
    int pid = 0;
    if (fscanf(f, "%d", &pid) != 1) pid = 0;
    fclose(f);
    if (pid > 1 && (kill(pid, 0) == 0 || errno == EPERM)) return pid;
    return 0;
}

static void server_start(void)
{
#if !CARDOS_SIM
    if (server_pid()) return;
    const char *dir = getenv("CARDOS_APP_DIR");
    if (!dir) dir = ".";
    char exe[300], www[300];
    snprintf(exe, sizeof(exe), "%s/cardos-remoted", dir);
    snprintf(www, sizeof(www), "%s/www", dir);

    pid_t p = fork();
    if (p == 0) {
        /* Double fork : le serveur est rattache a init et survit a l'appli */
        setsid();
        if (fork() != 0) _exit(0);
        int fd = open("/var/log/cardos-remote.log", O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
        int nul = open("/dev/null", O_RDWR);
        dup2(nul, 0);
        dup2(fd >= 0 ? fd : nul, 1);
        dup2(fd >= 0 ? fd : nul, 2);
        for (int s = 1; s < 32; s++) signal(s, SIG_DFL);
        sigset_t none;
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        execl(exe, "cardos-remoted", "-w", www, "-s", STATEDIR, (char *)NULL);
        _exit(127);
    }
    if (p > 0) waitpid(p, NULL, 0);
#endif
}

static void server_stop(void)
{
    int pid = server_pid();
    if (pid) kill(pid, SIGTERM);
}

static void server_new_code(void)
{
    int pid = server_pid();
    if (pid) kill(pid, SIGUSR1);
}

/* token et nombre de telephones connectes */
static bool read_state(char *token, size_t tlen, int *clients)
{
#if CARDOS_SIM
    snprintf(token, tlen, "0123456789abcdef");
    *clients = 0;
    return true;
#else
    FILE *f = fopen(STATEDIR "/state", "r");
    if (!f) return false;
    char line[128];
    token[0] = '\0';
    *clients = 0;
    while (fgets(line, sizeof(line), f)) {
        line[strcspn(line, "\n")] = '\0';
        if (!strncmp(line, "token=", 6)) snprintf(token, tlen, "%s", line + 6);
        else if (!strncmp(line, "clients=", 8)) *clients = atoi(line + 8);
    }
    fclose(f);
    return token[0] != '\0';
#endif
}

/* Adresse IPv4 : Wi-Fi (partage de connexion) d'abord, sinon Ethernet... */
static bool local_ip(char *out, size_t len, char *ifname, size_t iflen)
{
#if CARDOS_SIM
    snprintf(out, len, "192.168.43.12");
    snprintf(ifname, iflen, "wlan0");
    return true;
#else
    struct ifaddrs *ifa, *i;
    bool found = false;
    if (getifaddrs(&ifa)) return false;
    for (int pass = 0; pass < 2 && !found; pass++) {
        for (i = ifa; i; i = i->ifa_next) {
            if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET) continue;
            if (i->ifa_flags & IFF_LOOPBACK) continue;
            if (pass == 0 && strcmp(i->ifa_name, "wlan0")) continue;
            inet_ntop(AF_INET, &((struct sockaddr_in *)i->ifa_addr)->sin_addr, out, (socklen_t)len);
            snprintf(ifname, iflen, "%s", i->ifa_name);
            found = true;
            break;
        }
    }
    freeifaddrs(ifa);
    return found;
#endif
}

/* ------------------------------------------------------------------------ */
/* Interface                                                                */
/* ------------------------------------------------------------------------ */

static void show_message(const char *msg)
{
    lv_obj_add_flag(g_qr, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_info, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g_msg, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(g_msg, msg);
    g_url[0] = '\0';
}

static void refresh(lv_timer_t *t)
{
    (void)t;
    if (g_stopped) {
        show_message("Télécommande arrêtée.\n\nEntrée : redémarrer\nÉchap : quitter");
        return;
    }
#if !CARDOS_SIM
    if (!server_pid()) {
        show_message("Démarrage du serveur...\n\nS'il ne démarre pas :\n/var/log/cardos-remote.log");
        return;
    }
#endif
    char ip[INET_ADDRSTRLEN], ifname[IFNAMSIZ], token[64];
    int clients;
    if (!local_ip(ip, sizeof(ip), ifname, sizeof(ifname))) {
        show_message("Active le partage de connexion\nsur ton téléphone (2,4 GHz).\n\n"
                     "La 1re fois : connecte-toi\navec l'appli Wi-Fi.");
        return;
    }
    if (!read_state(token, sizeof(token), &clients)) {
        show_message("En attente du serveur...");
        return;
    }

    char url[128];
    snprintf(url, sizeof(url), "http://%s/?t=%s", ip, token);
    if (strcmp(url, g_url)) {
        snprintf(g_url, sizeof(g_url), "%s", url);
        lv_qrcode_update(g_qr, g_url, (uint32_t)strlen(g_url));
    }
    lv_obj_remove_flag(g_qr, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g_info, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_msg, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text_fmt(g_info,
                          "Scanne avec\nl'appareil photo.\n\n%s (%s)\nConnectés : %d\n\n"
                          "N : nouveau code\nS : arrêter\nÉchap : quitter",
                          ip, ifname, clients);
}

static void on_key(lv_event_t *e)
{
    if (lv_event_get_code(e) == LV_EVENT_CANCEL) { cardos_platform_quit(); return; }
    uint32_t k = lv_event_get_key(e);
    if (k == LV_KEY_ESC || k == 'q') {
        cardos_platform_quit();
    } else if (k == 's' || k == 'S') {
        server_stop();
        g_stopped = true;
        refresh(NULL);
    } else if (k == LV_KEY_ENTER || k == 'n' || k == 'N') {
        if (g_stopped) {
            g_stopped = false;
            server_start();
        } else {
            server_new_code();
        }
        refresh(NULL);
    }
}

int main(void)
{
    if (cardos_platform_init("Telecommande")) return 1;
    lv_obj_t *scr = lv_screen_active();
    cardos_ui_statusbar(scr, "Télécommande");
    lv_obj_t *c = cardos_ui_content(scr);

    /* QR code noir sur blanc, avec la marge blanche dont les lecteurs ont besoin */
    g_qr = lv_qrcode_create(c);
    lv_qrcode_set_size(g_qr, QR_SIZE);
    lv_qrcode_set_dark_color(g_qr, lv_color_black());
    lv_qrcode_set_light_color(g_qr, lv_color_white());
    lv_obj_set_style_border_color(g_qr, lv_color_white(), 0);
    lv_obj_set_style_border_width(g_qr, 5, 0);
    lv_obj_align(g_qr, LV_ALIGN_LEFT_MID, 0, 0);

    g_info = lv_label_create(c);
    lv_obj_set_width(g_info, CARDOS_SCREEN_W - 12 - QR_SIZE - 10 - 8);
    lv_label_set_long_mode(g_info, LV_LABEL_LONG_WRAP);
    lv_obj_align(g_info, LV_ALIGN_TOP_RIGHT, 0, 0);

    g_msg = lv_label_create(c);
    lv_obj_set_width(g_msg, lv_pct(100));
    lv_label_set_long_mode(g_msg, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(g_msg, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(g_msg, LV_ALIGN_CENTER, 0, 0);

    lv_group_add_obj(cardos_platform_group(), c);
    lv_obj_add_event_cb(c, on_key, LV_EVENT_KEY, NULL);
    lv_obj_add_event_cb(c, on_key, LV_EVENT_CANCEL, NULL);

    server_start();
    refresh(NULL);
    lv_timer_create(refresh, 500, NULL);
    cardos_platform_run();
    cardos_platform_deinit();
    return 0;
}
