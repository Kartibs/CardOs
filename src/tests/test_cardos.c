/*
 * Tests unitaires de la partie sans LVGL : manifestes, registre, lancement,
 * etat systeme, traduction clavier.
 */
#define _GNU_SOURCE
#include "cardos.h"

#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_fail, g_pass;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; \
    fprintf(stderr, "ECHEC %s:%d : %s\n", __FILE__, __LINE__, #c); } } while (0)

static void write_file(const char *path, const char *content, mode_t mode)
{
    FILE *f = fopen(path, "w");
    fputs(content, f);
    fclose(f);
    chmod(path, mode);
}

static void test_manifest(void)
{
    cardos_app_t a;
    char err[128];

    CHECK(cardos_manifest_parse(
        "{ \"id\": \"sysinfo\", \"name\": \"Infos syst\\u00e8me\", \"version\": \"1.0\","
        "  \"exec\": \"sysinfo\", \"icon\": \"settings\", \"api\": 1,"
        "  \"futur\": { \"a\": [1, 2, {\"b\": null}], \"c\": true } }", &a, err, sizeof(err)) == 0);
    CHECK(!strcmp(a.id, "sysinfo"));
    CHECK(!strcmp(a.name, "Infos syst\xc3\xa8me"));   /* \u00e8 -> UTF-8 */
    CHECK(!strcmp(a.icon, "settings"));
    CHECK(a.api == 1);

    /* UTF-8 brut accepte */
    CHECK(cardos_manifest_parse("{\"id\":\"p\",\"name\":\"\xc3\x89teindre\",\"exec\":\"x.sh\"}",
                                &a, err, sizeof(err)) == 0);
    CHECK(!strcmp(a.icon, "app")); /* valeur par defaut */

    /* Erreurs */
    CHECK(cardos_manifest_parse("{\"name\":\"x\",\"exec\":\"x\"}", &a, err, sizeof(err)) < 0);
    CHECK(strstr(err, "id") != NULL);
    CHECK(cardos_manifest_parse("{\"id\":\"Bad Id\",\"name\":\"x\",\"exec\":\"x\"}", &a, err, sizeof(err)) < 0);
    CHECK(cardos_manifest_parse("{\"id\":\"x\",\"name\":\"x\",\"exec\":\"../../bin/sh\"}", &a, err, sizeof(err)) < 0);
    CHECK(cardos_manifest_parse("{\"id\":\"x\",\"name\":\"x\",\"exec\":\"/bin/sh\"}", &a, err, sizeof(err)) < 0);
    CHECK(cardos_manifest_parse("{\"id\":\"x\",\"name\":\"x\",\"exec\":\"x\",\"api\":99}", &a, err, sizeof(err)) < 0);
    CHECK(cardos_manifest_parse("{\"id\":\"x\",\"name\":\"x\",\"exec\":\"x\"", &a, err, sizeof(err)) < 0);
    CHECK(cardos_manifest_parse("{\"id\":\"x\",\"name\":\"x\",\"exec\":\"x\"} trailing", &a, err, sizeof(err)) < 0);
    CHECK(cardos_manifest_parse("{\"id\":\"x\",\"name\":\"x\",\"exec\":\"x\",}", &a, err, sizeof(err)) < 0);
    CHECK(cardos_manifest_parse("[]", &a, err, sizeof(err)) < 0);
    CHECK(cardos_manifest_parse("", &a, err, sizeof(err)) < 0);

    /* Chaine trop longue : tronquee sans debordement */
    char big[512];
    snprintf(big, sizeof(big), "{\"id\":\"x\",\"name\":\"%0200d\",\"exec\":\"x\"}", 0);
    CHECK(cardos_manifest_parse(big, &a, err, sizeof(err)) == 0);
    CHECK(strlen(a.name) == CARDOS_STR_MAX - 1);
}

static void make_app(const char *root, const char *id, const char *name,
                     const char *script, mode_t mode)
{
    char dir[512], path[600], json[512];
    snprintf(dir, sizeof(dir), "%s/%s", root, id);
    mkdir(dir, 0755);
    snprintf(json, sizeof(json),
             "{\"id\":\"%s\",\"name\":\"%s\",\"exec\":\"run.sh\"}", id, name);
    snprintf(path, sizeof(path), "%s/app.json", dir);
    write_file(path, json, 0644);
    snprintf(path, sizeof(path), "%s/run.sh", dir);
    write_file(path, script, mode);
}

static void test_registry_and_run(const char *tmp)
{
    char sys[300], data[300], appdata[300], upd[300], path[700];
    snprintf(sys, sizeof(sys), "%s/sys", tmp);
    snprintf(upd, sizeof(upd), "%s/upd", tmp);
    mkdir(upd, 0755);
    make_app(upd, "zeta", "Zeta MAJ", "#!/bin/sh\nexit 0\n", 0755); /* mise a jour */
    snprintf(data, sizeof(data), "%s/data", tmp);
    snprintf(appdata, sizeof(appdata), "%s/appdata", tmp);
    mkdir(sys, 0755);
    mkdir(data, 0755);

    make_app(sys, "zeta", "Zeta", "#!/bin/sh\nexit 0\n", 0755);
    make_app(sys, "alpha", "alpha", "#!/bin/sh\n"
             "echo \"$CARDOS_APP_ID|$CARDOS_DATA_DIR|$(pwd)\" > \"$CARDOS_DATA_DIR/env.txt\"\nexit 3\n", 0755);
    make_app(data, "alpha", "Usurpateur", "#!/bin/sh\nexit 0\n", 0755); /* id en double */
    make_app(data, "noexec", "Pas executable", "#!/bin/sh\n", 0644);
    make_app(data, "crash", "Crash", "#!/bin/sh\nkill -SEGV $$\n", 0755);
    snprintf(path, sizeof(path), "%s/broken", data);
    mkdir(path, 0755);
    snprintf(path, sizeof(path), "%s/broken/app.json", data);
    write_file(path, "{ pas du json", 0644);

    char search[1300];
    snprintf(search, sizeof(search), "%s:%s:/chemin/inexistant:%s", upd, sys, data);
    cardos_registry_t reg = { 0 };
    int n = cardos_registry_scan(&reg, search);
    CHECK(n == 3); /* alpha, crash, zeta */
    CHECK(n == 3 && !strcmp(reg.apps[0].id, "alpha") && !strcmp(reg.apps[2].id, "zeta")); /* tri par nom */

    const cardos_app_t *alpha = cardos_registry_find(&reg, "alpha");
    CHECK(alpha && alpha->system && !strcmp(alpha->name, "alpha"));
    const cardos_app_t *zeta = cardos_registry_find(&reg, "zeta");
    CHECK(zeta && zeta->system && !strcmp(zeta->name, "Zeta MAJ")); /* la mise a jour gagne */
    const cardos_app_t *crash = cardos_registry_find(&reg, "crash");
    CHECK(crash && !crash->system);
    CHECK(cardos_registry_find(&reg, "noexec") == NULL);

    setenv("CARDOS_DATA_ROOT", appdata, 1);
    CHECK(alpha && cardos_app_run(alpha) == 3);
    snprintf(path, sizeof(path), "%s/alpha/env.txt", appdata);
    FILE *f = fopen(path, "r");
    char line[700] = "";
    if (f) { fgets(line, sizeof(line), f); fclose(f); }
    char expect[700];
    snprintf(expect, sizeof(expect), "alpha|%s/alpha|%s/alpha\n", appdata, sys);
    CHECK(!strcmp(line, expect));

    CHECK(crash && cardos_app_run(crash) == -3);

    cardos_app_t ghost = *alpha;
    snprintf(ghost.exec, sizeof(ghost.exec), "disparu");
    CHECK(cardos_app_run(&ghost) == -2);

    /* Rescan : pas de fuite, meme resultat */
    CHECK(cardos_registry_scan(&reg, search) == 3);
    cardos_registry_free(&reg);
    CHECK(reg.apps == NULL && reg.count == 0);
}

static void test_sys(const char *tmp)
{
    char p[600];
    cardos_sys_set_root(tmp);
    bool chg = true;
    CHECK(cardos_sys_battery(&chg) == -1 && !chg);

    const char *dirs[] = { "/sys", "/sys/class", "/sys/class/power_supply",
                           "/sys/class/power_supply/usb", "/sys/class/power_supply/bq27220-0",
                           "/sys/class/net", "/sys/class/net/wlan0" };
    for (size_t i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++) {
        snprintf(p, sizeof(p), "%s%s", tmp, dirs[i]);
        mkdir(p, 0755);
    }
    snprintf(p, sizeof(p), "%s/sys/class/power_supply/usb/type", tmp);
    write_file(p, "USB\n", 0644);
    snprintf(p, sizeof(p), "%s/sys/class/power_supply/bq27220-0/type", tmp);
    write_file(p, "Battery\n", 0644);
    snprintf(p, sizeof(p), "%s/sys/class/power_supply/bq27220-0/capacity", tmp);
    write_file(p, "87\n", 0644);
    snprintf(p, sizeof(p), "%s/sys/class/power_supply/bq27220-0/status", tmp);
    write_file(p, "Charging\n", 0644);
    CHECK(cardos_sys_battery(&chg) == 87 && chg);

    snprintf(p, sizeof(p), "%s/sys/class/power_supply/bq27220-0/capacity", tmp);
    write_file(p, "130\n", 0644);
    CHECK(cardos_sys_battery(NULL) == 100);

    CHECK(!cardos_sys_net_up("wlan0"));
    snprintf(p, sizeof(p), "%s/sys/class/net/wlan0/operstate", tmp);
    write_file(p, "up\n", 0644);
    CHECK(cardos_sys_net_up("wlan0"));
    CHECK(!cardos_sys_net_up("eth0"));
    cardos_sys_set_root(NULL);
}

static void test_keymap(void)
{
    const unsigned S = CARDOS_KM_SHIFT, T = CARDOS_KM_TEXT;
    CHECK(cardos_keymap(KEY_UP, 0) == 17);
    CHECK(cardos_keymap(KEY_ENTER, 0) == 10);
    CHECK(cardos_keymap(KEY_ESC, T) == 27);
    CHECK(cardos_keymap(KEY_A, 0) == 'a');
    CHECK(cardos_keymap(KEY_A, S) == 'A');
    CHECK(cardos_keymap(KEY_M, T | S) == 'M');
    CHECK(cardos_keymap(KEY_0, 0) == '0' && cardos_keymap(KEY_9, 0) == '9');
    CHECK(cardos_keymap(KEY_TAB, 0) == 9 && cardos_keymap(KEY_TAB, S) == 11);
    /* Clavier USB : disposition US */
    CHECK(cardos_keymap(KEY_SEMICOLON, 0) == ';');
    CHECK(cardos_keymap(KEY_SEMICOLON, T) == ';');
    CHECK(cardos_keymap(KEY_SEMICOLON, T | S) == ':');
    CHECK(cardos_keymap(KEY_SLASH, T | S) == '?');
    CHECK(cardos_keymap(KEY_1, T | S) == '!');
    CHECK(cardos_keymap(KEY_2, S) == '@');
    CHECK(cardos_keymap(KEY_APOSTROPHE, T | S) == '"');
    CHECK(cardos_keymap(KEY_BACKSLASH, T) == '\\');
    CHECK(cardos_keymap(KEY_SPACE, 0) == ' ');
    CHECK(cardos_keymap(KEY_F12, T) == 0);
    /* Clavier integre : couche Sym (codes detournes du pilote M5Stack) */
    const unsigned C = CARDOS_KM_CARDPUTER;
    CHECK(cardos_keymap(KEY_LEFTBRACE, C) == '!');
    CHECK(cardos_keymap(KEY_SEMICOLON, C) == '#');
    CHECK(cardos_keymap(KEY_KP7, C) == '-');
    CHECK(cardos_keymap(KEY_HENKAN, C) == '/');
    CHECK(cardos_keymap(KEY_KP3, C) == '\'');
    CHECK(cardos_keymap(KEY_102ND, C) == '\\');
    CHECK(cardos_keymap(KEY_KATAKANAHIRAGANA, C) == '?');
    CHECK(cardos_keymap(KEY_A, C | S) == 'A');      /* lettres inchangees */
    CHECK(cardos_keymap(KEY_UP, C) == 17);          /* Fn+F */
}

int run_app_tests(const char *tmp, int *pass);

int main(void)
{
    char tmp[] = "/tmp/cardos-test-XXXXXX";
    if (!mkdtemp(tmp)) return 1;

    test_manifest();
    test_registry_and_run(tmp);
    test_sys(tmp);
    test_keymap();
    g_fail += run_app_tests(tmp, &g_pass);

    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf %s", tmp);
    if (system(cmd)) {}
    printf("%d tests OK, %d echecs\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
