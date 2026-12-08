/*
 * libcardos - API commune du lanceur et des applis CardOS.
 *
 * Trois couches :
 *   - cardos_app_*      : manifestes, registre et lancement des applis (sans LVGL)
 *   - cardos_sys_*      : etat systeme (batterie, Wi-Fi, ...) lu dans /sys (sans LVGL)
 *   - cardos_platform_* : ecran + clavier + boucle LVGL (appareil ou simulateur SDL)
 */
#ifndef CARDOS_H
#define CARDOS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CARDOS_VERSION     "0.1.0"
#define CARDOS_API_VERSION 1

#define CARDOS_SCREEN_W    320
#define CARDOS_SCREEN_H    170
#define CARDOS_STATUSBAR_H 20

/* ------------------------------------------------------------------------ */
/* Manifestes et registre d'applis                                          */
/* ------------------------------------------------------------------------ */

#define CARDOS_ID_MAX   32
#define CARDOS_STR_MAX  64
#define CARDOS_PATH_MAX 256

typedef struct {
    char id[CARDOS_ID_MAX];          /* [a-z0-9_-], unique                   */
    char name[CARDOS_STR_MAX];       /* nom affiche (UTF-8)                  */
    char version[CARDOS_ID_MAX];
    char exec[CARDOS_STR_MAX];       /* executable, relatif au dossier       */
    char icon[CARDOS_ID_MAX];        /* nom de symbole (cf. launcher)        */
    char category[CARDOS_ID_MAX];
    int  api;                        /* version d'API demandee               */
    char dir[CARDOS_PATH_MAX];       /* dossier de l'appli (rempli au scan)  */
    bool system;                     /* vient du rootfs (lecture seule)      */
} cardos_app_t;

typedef struct {
    cardos_app_t *apps;
    size_t count;
    size_t cap;
} cardos_registry_t;

/* Chemin de recherche par defaut ; surchargeable par $CARDOS_APP_PATH
 * (liste separee par ':'). Tous les dossiers sauf le dernier sont
 * "systeme" ; le premier qui fournit un id gagne.
 *   /data/system/apps : mise a jour installee par cardos-update
 *   /usr/share/cardos/apps : applis de l'image
 *   /data/apps : applis de l'utilisateur                                 */
#define CARDOS_DEFAULT_APP_PATH "/data/system/apps:/usr/share/cardos/apps:/data/apps"
#define CARDOS_DEFAULT_DATA_DIR "/data/appdata"

/* Parse un app.json. Retourne 0 si OK, <0 sinon (err rempli si non NULL). */
int  cardos_manifest_parse(const char *json, cardos_app_t *out,
                           char *err, size_t errlen);
int  cardos_manifest_load(const char *dir, cardos_app_t *out,
                          char *err, size_t errlen);

/* Scanne le chemin d'applis. Retourne le nombre d'applis valides. */
int  cardos_registry_scan(cardos_registry_t *reg, const char *path);
void cardos_registry_free(cardos_registry_t *reg);
const cardos_app_t *cardos_registry_find(const cardos_registry_t *reg,
                                         const char *id);

/* Lance l'appli et attend sa fin. Retourne son code de sortie, ou <0 si
 * elle n'a pas pu demarrer. Variables fournies a l'appli :
 *   CARDOS_APP_ID, CARDOS_APP_DIR, CARDOS_DATA_DIR (cree si besoin)      */
int  cardos_app_run(const cardos_app_t *app);

/* Execute argv (recherche dans PATH, sans shell : pas d'injection possible),
 * capture stdout dans out (toujours termine par '\0', tronque si besoin).
 * Retourne le code de sortie, ou <0 si la commande n'a pas pu tourner. */
int  cardos_exec_capture(char *const argv[], char *out, size_t len);

/* ------------------------------------------------------------------------ */
/* Etat systeme                                                             */
/* ------------------------------------------------------------------------ */

/* Racine de /sys et /proc, pour les tests (defaut : "") */
void cardos_sys_set_root(const char *root);

/* Batterie : pourcentage 0-100 ou -1 si inconnue. */
int  cardos_sys_battery(bool *charging);
/* Interface reseau active (wlan0 par defaut) : true si "up". */
bool cardos_sys_net_up(const char *ifname);

/* Traduction code evdev -> touche LVGL (0 = ignoree). Pas de dependance LVGL,
 * exposee pour les tests. */
#define CARDOS_KM_SHIFT     1u  /* Shift enfonce */
#define CARDOS_KM_TEXT      2u  /* champ de saisie actif (reserve, sans effet pour l'instant) */
#define CARDOS_KM_CARDPUTER 4u  /* clavier integre : couche Sym du pilote M5Stack */
uint32_t cardos_keymap(uint16_t evcode, unsigned flags);

#ifdef __cplusplus
}
#endif
#endif /* CARDOS_H */
