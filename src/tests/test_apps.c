/*
 * Tests des coeurs d'applis : Wi-Fi (wpa_cli), explorateur, terminal.
 */
#define _GNU_SOURCE
#include "cardos.h"
#include "files_core.h"
#include "term_core.h"
#include "wifi_core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int g_fail, g_pass;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; \
    fprintf(stderr, "ECHEC %s:%d : %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ------------------------------------------------------------------------ */

static void test_exec_capture(void)
{
    char out[64];
    char *echo[] = { "sh", "-c", "printf 'a\\tb'; exit 4", NULL };
    CHECK(cardos_exec_capture(echo, out, sizeof(out)) == 4 && !strcmp(out, "a\tb"));
    char *missing[] = { "commande-qui-n-existe-pas", NULL };
    CHECK(cardos_exec_capture(missing, out, sizeof(out)) == -2);
    /* Sortie plus longue que le tampon : tronquee, l'enfant n'est pas bloque */
    char *big[] = { "sh", "-c", "i=0; while [ $i -lt 2000 ]; do echo xxxxxxxxxxxxxxxxxxxx; i=$((i+1)); done", NULL };
    CHECK(cardos_exec_capture(big, out, sizeof(out)) == 0 && strlen(out) == sizeof(out) - 1);
    /* Arguments transmis tels quels (pas de shell) */
    char *arg[] = { "printf", "%s", "$(id); \"x\"", NULL };
    CHECK(cardos_exec_capture(arg, out, sizeof(out)) == 0 && !strcmp(out, "$(id); \"x\""));
}

/* ------------------------------------------------------------------------ */

static void test_wifi(void)
{
    char buf[64];
    CHECK(wifi_unescape("Caf\\xc3\\xa9 \\\"A\\\\B\\\"", buf, sizeof(buf)) == 11);
    CHECK(!strcmp(buf, "Caf\xc3\xa9 \"A\\B\""));

    char hex[80];
    wifi_hex("Ab\x01", 3, hex, sizeof(hex));
    CHECK(!strcmp(hex, "416201"));

    const char *scan =
        "bssid / frequency / signal level / flags / ssid\n"
        "aa:bb:cc:dd:ee:01\t2437\t-70\t[WPA2-PSK-CCMP][ESS]\tMaison\n"
        "aa:bb:cc:dd:ee:02\t5180\t-50\t[WPA2-PSK-CCMP][ESS]\tMaison\n"   /* doublon plus fort */
        "aa:bb:cc:dd:ee:03\t2412\t-60\t[ESS]\tLibre\n"
        "aa:bb:cc:dd:ee:04\t2412\t-40\t[WPA2-PSK-CCMP][ESS]\t\n"          /* cache */
        "aa:bb:cc:dd:ee:05\t2412\t-80\t[WPA2-EAP-CCMP][ESS]\tBoulot\n"
        "aa:bb:cc:dd:ee:06\t2412\t-75\t[WPA3-SAE-CCMP][ESS]\tR\\xc3\\xa9seau\n"
        "ligne pourrie\n";
    wifi_net_t n[WIFI_MAX_NETS];
    int c = wifi_parse_scan(scan, n, WIFI_MAX_NETS);
    CHECK(c == 4);
    CHECK(c == 4 && !strcmp(n[0].ssid, "Maison") && n[0].signal == -50 && n[0].secured);
    CHECK(c == 4 && !strcmp(n[1].ssid, "Libre") && !n[1].secured);
    CHECK(c == 4 && !strcmp(n[2].ssid, "R\xc3\xa9seau") && n[2].secured);
    CHECK(c == 4 && n[3].enterprise);
    CHECK(wifi_parse_scan("", n, WIFI_MAX_NETS) == 0);
    CHECK(wifi_parse_scan(scan, n, 2) == 2);

    wifi_status_t st;
    wifi_parse_status("bssid=aa:bb\nssid=Maison\nwpa_state=COMPLETED\nip_address=10.0.0.5\n", &st);
    CHECK(!strcmp(st.state, "COMPLETED") && !strcmp(st.ssid, "Maison") && !strcmp(st.ip, "10.0.0.5"));
    wifi_parse_status("wpa_state=SCANNING\n", &st);
    CHECK(!strcmp(st.state, "SCANNING") && st.ip[0] == '\0');

    int ids[8];
    const char *list = "network id / ssid / bssid / flags\n0\tMaison\tany\t\n3\tAutre\tany\t\n5\tMaison\tany\t[DISABLED]\n";
    CHECK(wifi_find_saved(list, "Maison", 6, ids, 8) == 2 && ids[0] == 0 && ids[1] == 5);
    CHECK(wifi_find_saved(list, "Mais", 4, ids, 8) == 0);

    CHECK(wifi_bars(-50) == 4 && wifi_bars(-70) == 2 && wifi_bars(-95) == 0);
    CHECK(!wifi_psk_valid("court"));
    CHECK(wifi_psk_valid("motdepasse \"OK\" !"));
    CHECK(!wifi_psk_valid("avec\naccent"));
}

/* ------------------------------------------------------------------------ */

static void touch(const char *path, const char *content)
{
    FILE *f = fopen(path, "w");
    if (f) { fputs(content, f); fclose(f); }
}

static void test_files(const char *tmp)
{
    char p[512], q[600];
    files_join("/", "etc", p, sizeof(p));       CHECK(!strcmp(p, "/etc"));
    files_join("/data", "a b", p, sizeof(p));   CHECK(!strcmp(p, "/data/a b"));
    files_join("/data/", "x", p, sizeof(p));    CHECK(!strcmp(p, "/data/x"));

    strcpy(p, "/data/apps/");  CHECK(files_parent(p) && !strcmp(p, "/data"));
    strcpy(p, "/data");        CHECK(files_parent(p) && !strcmp(p, "/"));
    strcpy(p, "/");            CHECK(!files_parent(p) && !strcmp(p, "/"));

    files_human_size(512, q, sizeof(q));             CHECK(!strcmp(q, "512 o"));
    files_human_size(1536, q, sizeof(q));            CHECK(!strcmp(q, "1,5 Ko"));
    files_human_size(5 * 1024 * 1024, q, sizeof(q)); CHECK(!strcmp(q, "5,0 Mo"));
    files_human_size((off_t)300 << 20, q, sizeof(q)); CHECK(!strcmp(q, "300 Mo"));

    CHECK(files_is_text("bonjour\nça va ?\n", 17));
    CHECK(!files_is_text("ELF\0\x01", 5));
    CHECK(!files_is_text("\xff\xfe" "abc", 5));
    CHECK(files_is_text("abc\xc3", 4));            /* UTF-8 coupe en fin de tampon */
    CHECK(files_is_text("", 0));

    snprintf(p, sizeof(p), "%s/fs", tmp);
    mkdir(p, 0755);
    snprintf(q, sizeof(q), "%s/zeta.txt", p);  touch(q, "z");
    snprintf(q, sizeof(q), "%s/Alpha.txt", p); touch(q, "aaa");
    snprintf(q, sizeof(q), "%s/sous", p);      mkdir(q, 0755);
    snprintf(q, sizeof(q), "%s/sous/f", p);    touch(q, "f");
    snprintf(q, sizeof(q), "%s/sous/d", p);    mkdir(q, 0755);
    snprintf(q, sizeof(q), "%s/lien", p);
    if (symlink("sous", q)) {}

    files_list_t l = { 0 };
    CHECK(files_list(p, &l) == 0 && l.count == 4);
    if (l.count == 4) {
        CHECK(l.items[0].is_dir && l.items[1].is_dir);             /* dossiers d'abord */
        CHECK(!strcmp(l.items[0].name, "lien") && l.items[0].is_link);
        CHECK(!strcmp(l.items[2].name, "Alpha.txt") && l.items[2].size == 3);
        CHECK(!strcmp(l.items[3].name, "zeta.txt"));
    }
    snprintf(q, sizeof(q), "%s/sous", p);
    CHECK(files_remove(q) == 0 && access(q, F_OK) != 0);
    snprintf(q, sizeof(q), "%s/lien", p);
    CHECK(files_remove(q) == 0);                                   /* lien seul supprime */
    CHECK(files_list(p, &l) == 0 && l.count == 2);
    CHECK(files_list("/chemin/inexistant", &l) < 0);
    files_list_free(&l);
}

/* ------------------------------------------------------------------------ */

static char g_reply[64];
static void reply(void *ctx, const char *d, size_t n)
{
    (void)ctx;
    snprintf(g_reply, sizeof(g_reply), "%.*s", (int)n, d);
}

static const char *row(term_t *t, int y)
{
    static char out[4096];
    char all[4096];
    term_render(t, all, sizeof(all));
    const char *s = all;
    for (int i = 0; i < y && s; i++) { s = strchr(s, '\n'); if (s) s++; }
    if (!s) return "";
    size_t n = strcspn(s, "\n");
    snprintf(out, sizeof(out), "%.*s", (int)n, s);
    return out;
}

static void feed(term_t *t, const char *s) { term_feed(t, s, strlen(s)); }

static void test_term(void)
{
    term_t t;
    CHECK(term_init(&t, 10, 4) == 0);
    t.reply = reply;

    feed(&t, "hello\r\nworld");
    CHECK(!strcmp(row(&t, 0), "hello") && !strcmp(row(&t, 1), "world"));
    CHECK(t.cx == 5 && t.cy == 1);

    /* retour a la ligne automatique a la 10e colonne */
    term_reset(&t);
    feed(&t, "0123456789AB");
    CHECK(!strcmp(row(&t, 0), "0123456789") && !strcmp(row(&t, 1), "AB"));

    /* ecrire exactement 10 caracteres puis \r\n ne cree pas de ligne vide */
    term_reset(&t);
    feed(&t, "0123456789\r\nX");
    CHECK(!strcmp(row(&t, 1), "X"));

    /* defilement */
    term_reset(&t);
    feed(&t, "1\r\n2\r\n3\r\n4\r\n5");
    CHECK(!strcmp(row(&t, 0), "2") && !strcmp(row(&t, 3), "5"));

    /* effacements et deplacements */
    term_reset(&t);
    feed(&t, "abcdef\x1b[3D\x1b[K");
    CHECK(!strcmp(row(&t, 0), "abc"));
    feed(&t, "\x1b[2;4Hxy");
    CHECK(!strcmp(row(&t, 1), "   xy") && t.cx == 5 && t.cy == 1);
    feed(&t, "\x1b[2J\x1b[H");
    CHECK(!strcmp(row(&t, 0), "") && t.cx == 0 && t.cy == 0);

    /* backspace et suppression / insertion de caracteres */
    term_reset(&t);
    feed(&t, "abcd\b\b\x1b[P");
    CHECK(!strcmp(row(&t, 0), "abd"));
    feed(&t, "\x1b[2@");
    CHECK(!strcmp(row(&t, 0), "ab  d"));

    /* UTF-8, couleurs ignorees, titre OSC ignore */
    term_reset(&t);
    feed(&t, "\x1b[1;32mé\x1b[0m\x1b]0;titre\x07!");
    CHECK(term_cell(&t, 0, 0) == 0xE9 && term_cell(&t, 1, 0) == '!');
    CHECK(!strcmp(row(&t, 0), "\xc3\xa9!"));

    /* position du curseur demandee par le shell */
    term_reset(&t);
    feed(&t, "ab\x1b[6n");
    CHECK(!strcmp(g_reply, "\x1b[1;3R"));

    /* tabulation, curseur cache */
    term_reset(&t);
    feed(&t, "a\tb\x1b[?25l");
    CHECK(term_cell(&t, 8, 0) == 'b' && !t.cursor_visible);

    /* sequence tronquee en deux morceaux */
    term_reset(&t);
    feed(&t, "x\x1b[");
    feed(&t, "2Cy");
    CHECK(!strcmp(row(&t, 0), "x  y"));

    /* parametres enormes : borne, pas de debordement */
    feed(&t, "\x1b[99999;99999Hz");
    CHECK(term_cell(&t, 9, 3) == 'z');

    term_free(&t);
}

int run_app_tests(const char *tmp, int *pass)
{
    test_exec_capture();
    test_wifi();
    test_files(tmp);
    test_term();
    *pass += g_pass;
    return g_fail;
}
