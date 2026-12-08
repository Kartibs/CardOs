/*
 * Manifestes (app.json), registre et lancement des applis CardOS.
 *
 * Format d'un dossier d'appli :
 *   <racine>/<id>/app.json
 *   <racine>/<id>/<exec>          (binaire ou script executable)
 *   <racine>/<id>/...             (ressources libres)
 *
 * app.json est un objet JSON plat :
 *   { "id": "sysinfo", "name": "Infos systeme", "version": "1.0",
 *     "exec": "sysinfo", "icon": "settings", "category": "systeme", "api": 1 }
 * Obligatoires : id, name, exec. Les cles inconnues sont ignorees
 * (compatibilite ascendante), y compris les objets/tableaux imbriques.
 */
#define _GNU_SOURCE
#include "cardos.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define MANIFEST_MAX (16 * 1024)

/* ------------------------------------------------------------------------ */
/* Mini parseur JSON (objet plat, valeurs chaine/nombre/bool ignorees sinon) */
/* ------------------------------------------------------------------------ */

typedef struct {
    const char *p;
    char *err;
    size_t errlen;
} jp_t;

static int jp_fail(jp_t *j, const char *fmt, ...)
{
    if (j->err && j->errlen) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(j->err, j->errlen, fmt, ap);
        va_end(ap);
    }
    return -1;
}

static void jp_ws(jp_t *j)
{
    while (*j->p == ' ' || *j->p == '\t' || *j->p == '\n' || *j->p == '\r')
        j->p++;
}

static void utf8_put(char *out, size_t cap, size_t *n, uint32_t cp)
{
    char b[4];
    int len;
    if (cp < 0x80)       { b[0] = (char)cp; len = 1; }
    else if (cp < 0x800) { b[0] = (char)(0xC0 | (cp >> 6)); b[1] = (char)(0x80 | (cp & 0x3F)); len = 2; }
    else                 { b[0] = (char)(0xE0 | (cp >> 12)); b[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
                           b[2] = (char)(0x80 | (cp & 0x3F)); len = 3; }
    for (int i = 0; i < len; i++)
        if (*n + 1 < cap) out[(*n)++] = b[i];
}

/* Lit une chaine JSON. out peut etre NULL (on saute la valeur). */
static int jp_string(jp_t *j, char *out, size_t cap)
{
    size_t n = 0;
    if (*j->p != '"') return jp_fail(j, "chaine attendue");
    j->p++;
    while (*j->p && *j->p != '"') {
        char c = *j->p++;
        if ((unsigned char)c < 0x20) return jp_fail(j, "caractere de controle dans une chaine");
        if (c == '\\') {
            char e = *j->p++;
            switch (e) {
            case '"': case '\\': case '/': c = e; break;
            case 'n': c = '\n'; break;
            case 't': c = '\t'; break;
            case 'r': c = '\r'; break;
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            case 'u': {
                uint32_t cp = 0;
                for (int i = 0; i < 4; i++) {
                    char h = *j->p++;
                    if (!isxdigit((unsigned char)h)) return jp_fail(j, "\\u invalide");
                    cp = cp * 16 + (uint32_t)(isdigit((unsigned char)h) ? h - '0' : (tolower(h) - 'a' + 10));
                }
                if (out) utf8_put(out, cap, &n, cp);
                continue;
            }
            default: return jp_fail(j, "echappement invalide");
            }
        }
        if (out && n + 1 < cap) out[n++] = c;
    }
    if (*j->p != '"') return jp_fail(j, "chaine non terminee");
    j->p++;
    if (out) out[n] = '\0';
    return 0;
}

static int jp_skip_value(jp_t *j, int depth);

static int jp_skip_container(jp_t *j, char open, char close, int depth)
{
    if (depth > 16) return jp_fail(j, "imbrication trop profonde");
    j->p++; /* open */
    jp_ws(j);
    if (*j->p == close) { j->p++; return 0; }
    for (;;) {
        jp_ws(j);
        if (open == '{') {
            if (jp_string(j, NULL, 0)) return -1;
            jp_ws(j);
            if (*j->p++ != ':') return jp_fail(j, "':' attendu");
            jp_ws(j);
        }
        if (jp_skip_value(j, depth + 1)) return -1;
        jp_ws(j);
        if (*j->p == ',') { j->p++; continue; }
        if (*j->p == close) { j->p++; return 0; }
        return jp_fail(j, "',' ou '%c' attendu", close);
    }
}

static int jp_skip_value(jp_t *j, int depth)
{
    switch (*j->p) {
    case '"': return jp_string(j, NULL, 0);
    case '{': return jp_skip_container(j, '{', '}', depth);
    case '[': return jp_skip_container(j, '[', ']', depth);
    default:
        if (!strncmp(j->p, "true", 4))  { j->p += 4; return 0; }
        if (!strncmp(j->p, "false", 5)) { j->p += 5; return 0; }
        if (!strncmp(j->p, "null", 4))  { j->p += 4; return 0; }
        if (*j->p == '-' || isdigit((unsigned char)*j->p)) {
            strtod(j->p, (char **)&j->p);
            return 0;
        }
        return jp_fail(j, "valeur invalide");
    }
}

static bool valid_id(const char *s)
{
    if (!*s) return false;
    for (; *s; s++)
        if (!(islower((unsigned char)*s) || isdigit((unsigned char)*s) || *s == '_' || *s == '-'))
            return false;
    return true;
}

/* exec doit rester dans le dossier de l'appli */
static bool valid_exec(const char *s)
{
    return *s && s[0] != '/' && !strstr(s, "..");
}

int cardos_manifest_parse(const char *json, cardos_app_t *out, char *err, size_t errlen)
{
    jp_t j = { json, err, errlen };
    memset(out, 0, sizeof(*out));
    out->api = 1;
    snprintf(out->icon, sizeof(out->icon), "app");

    jp_ws(&j);
    if (*j.p != '{') return jp_fail(&j, "objet JSON attendu");
    j.p++;
    jp_ws(&j);
    if (*j.p != '}') {
        for (;;) {
            char key[32];
            jp_ws(&j);
            if (jp_string(&j, key, sizeof(key))) return -1;
            jp_ws(&j);
            if (*j.p++ != ':') return jp_fail(&j, "':' attendu apres \"%s\"", key);
            jp_ws(&j);

            char *dst = NULL;
            size_t cap = 0;
            if (!strcmp(key, "id"))            { dst = out->id;       cap = sizeof(out->id); }
            else if (!strcmp(key, "name"))     { dst = out->name;     cap = sizeof(out->name); }
            else if (!strcmp(key, "version"))  { dst = out->version;  cap = sizeof(out->version); }
            else if (!strcmp(key, "exec"))     { dst = out->exec;     cap = sizeof(out->exec); }
            else if (!strcmp(key, "icon"))     { dst = out->icon;     cap = sizeof(out->icon); }
            else if (!strcmp(key, "category")) { dst = out->category; cap = sizeof(out->category); }

            if (dst) {
                if (jp_string(&j, dst, cap)) return jp_fail(&j, "\"%s\" doit etre une chaine", key);
            } else if (!strcmp(key, "api")) {
                char *end;
                long v = strtol(j.p, &end, 10);
                if (end == j.p) return jp_fail(&j, "\"api\" doit etre un entier");
                out->api = (int)v;
                j.p = end;
            } else if (jp_skip_value(&j, 0)) {
                return -1;
            }
            jp_ws(&j);
            if (*j.p == ',') { j.p++; continue; }
            if (*j.p == '}') break;
            return jp_fail(&j, "',' ou '}' attendu");
        }
    }
    j.p++;
    jp_ws(&j);
    if (*j.p) return jp_fail(&j, "contenu apres l'objet");

    if (!valid_id(out->id))     return jp_fail(&j, "\"id\" absent ou invalide ([a-z0-9_-])");
    if (!out->name[0])          return jp_fail(&j, "\"name\" absent");
    if (!valid_exec(out->exec)) return jp_fail(&j, "\"exec\" absent ou hors du dossier");
    if (out->api > CARDOS_API_VERSION)
        return jp_fail(&j, "api %d non supportee (max %d)", out->api, CARDOS_API_VERSION);
    return 0;
}

int cardos_manifest_load(const char *dir, cardos_app_t *out, char *err, size_t errlen)
{
    char path[CARDOS_PATH_MAX + 16];
    snprintf(path, sizeof(path), "%s/app.json", dir);
    FILE *f = fopen(path, "r");
    if (!f) {
        if (err) snprintf(err, errlen, "%s: %s", path, strerror(errno));
        return -1;
    }
    char *buf = malloc(MANIFEST_MAX + 1);
    if (!buf) { fclose(f); return -1; }
    size_t n = fread(buf, 1, MANIFEST_MAX, f);
    int toobig = !feof(f);
    fclose(f);
    if (toobig) {
        free(buf);
        if (err) snprintf(err, errlen, "%s: fichier trop gros", path);
        return -1;
    }
    buf[n] = '\0';
    int r = cardos_manifest_parse(buf, out, err, errlen);
    free(buf);
    if (r) return r;

    snprintf(out->dir, sizeof(out->dir), "%s", dir);
    char exe[CARDOS_PATH_MAX + CARDOS_STR_MAX + 2];
    snprintf(exe, sizeof(exe), "%s/%s", dir, out->exec);
    if (access(exe, X_OK)) {
        if (err) snprintf(err, errlen, "%s: non executable", exe);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------------ */
/* Registre                                                                 */
/* ------------------------------------------------------------------------ */

const cardos_app_t *cardos_registry_find(const cardos_registry_t *reg, const char *id)
{
    for (size_t i = 0; i < reg->count; i++)
        if (!strcmp(reg->apps[i].id, id)) return &reg->apps[i];
    return NULL;
}

static int cmp_name(const void *a, const void *b)
{
    return strcasecmp(((const cardos_app_t *)a)->name, ((const cardos_app_t *)b)->name);
}

static void scan_dir(cardos_registry_t *reg, const char *root, bool system)
{
    DIR *d = opendir(root);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char dir[CARDOS_PATH_MAX];
        if (snprintf(dir, sizeof(dir), "%s/%s", root, e->d_name) >= (int)sizeof(dir)) continue;
        struct stat st;
        if (stat(dir, &st) || !S_ISDIR(st.st_mode)) continue;

        cardos_app_t app;
        char err[160];
        if (cardos_manifest_load(dir, &app, err, sizeof(err))) {
            fprintf(stderr, "cardos: appli ignoree (%s): %s\n", dir, err);
            continue;
        }
        /* Le premier trouve gagne : la mise a jour (/data/system/apps)
         * remplace l'appli du rootfs, mais une appli de /data/apps ne peut
         * pas remplacer une appli systeme du meme id. */
        if (cardos_registry_find(reg, app.id)) {
            fprintf(stderr, "cardos: id en double '%s' ignore (%s)\n", app.id, dir);
            continue;
        }
        if (reg->count == reg->cap) {
            size_t ncap = reg->cap ? reg->cap * 2 : 16;
            cardos_app_t *n = realloc(reg->apps, ncap * sizeof(*n));
            if (!n) break;
            reg->apps = n;
            reg->cap = ncap;
        }
        app.system = system;
        reg->apps[reg->count++] = app;
    }
    closedir(d);
}

int cardos_registry_scan(cardos_registry_t *reg, const char *path)
{
    reg->count = 0;
    if (!path) path = getenv("CARDOS_APP_PATH");
    if (!path || !*path) path = CARDOS_DEFAULT_APP_PATH;

    char *copy = strdup(path);
    if (!copy) return 0;
    /* Tous les dossiers sont "systeme" sauf le dernier (applis de
     * l'utilisateur) ; un dossier seul est systeme. */
    size_t ndirs = 1;
    for (const char *p = path; *p; p++) ndirs += *p == ':';
    size_t i = 0;
    for (char *save = NULL, *tok = strtok_r(copy, ":", &save); tok;
         tok = strtok_r(NULL, ":", &save), i++)
        scan_dir(reg, tok, ndirs == 1 || i + 1 < ndirs);
    free(copy);
    if (reg->count > 1) qsort(reg->apps, reg->count, sizeof(*reg->apps), cmp_name);
    return (int)reg->count;
}

void cardos_registry_free(cardos_registry_t *reg)
{
    free(reg->apps);
    memset(reg, 0, sizeof(*reg));
}

/* ------------------------------------------------------------------------ */
/* Lancement                                                                */
/* ------------------------------------------------------------------------ */

static void mkdir_p(const char *path)
{
    char tmp[CARDOS_PATH_MAX];
    snprintf(tmp, sizeof(tmp), "%s", path);
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') { *p = '\0'; mkdir(tmp, 0755); *p = '/'; }
    }
    mkdir(tmp, 0755);
}

int cardos_app_run(const cardos_app_t *app)
{
    const char *data_root = getenv("CARDOS_DATA_ROOT");
    if (!data_root || !*data_root) data_root = CARDOS_DEFAULT_DATA_DIR;
    char data[CARDOS_PATH_MAX];
    snprintf(data, sizeof(data), "%s/%s", data_root, app->id);
    mkdir_p(data);

    char exe[CARDOS_PATH_MAX + CARDOS_STR_MAX + 2];
    snprintf(exe, sizeof(exe), "%s/%s", app->dir, app->exec);

    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        setenv("CARDOS_APP_ID", app->id, 1);
        setenv("CARDOS_APP_DIR", app->dir, 1);
        setenv("CARDOS_DATA_DIR", data, 1);
        if (chdir(app->dir)) _exit(126);
        execl(exe, exe, (char *)NULL);
        _exit(127);
    }
    int status;
    while (waitpid(pid, &status, 0) < 0)
        if (errno != EINTR) return -1;
    if (WIFEXITED(status)) {
        int code = WEXITSTATUS(status);
        return code == 127 ? -2 : code;
    }
    return -3; /* tuee par un signal (plantage) */
}

/* ------------------------------------------------------------------------ */
/* Execution d'une commande avec capture de la sortie                       */
/* ------------------------------------------------------------------------ */

int cardos_exec_capture(char *const argv[], char *out, size_t len)
{
    int fds[2];
    if (out && len) out[0] = '\0';
    if (pipe(fds)) return -1;
    fflush(NULL);
    pid_t pid = fork();
    if (pid < 0) { close(fds[0]); close(fds[1]); return -1; }
    if (pid == 0) {
        dup2(fds[1], STDOUT_FILENO);
        close(fds[0]);
        close(fds[1]);
        execvp(argv[0], argv);
        _exit(127);
    }
    close(fds[1]);
    size_t n = 0;
    char buf[512];
    ssize_t r;
    while ((r = read(fds[0], buf, sizeof(buf))) != 0) {
        if (r < 0) { if (errno == EINTR) continue; break; }
        for (ssize_t i = 0; i < r; i++)       /* on lit tout pour ne pas bloquer l'enfant */
            if (out && n + 1 < len) out[n++] = buf[i];
    }
    if (out && len) out[n] = '\0';
    close(fds[0]);
    int status;
    while (waitpid(pid, &status, 0) < 0)
        if (errno != EINTR) return -1;
    if (!WIFEXITED(status)) return -3;
    return WEXITSTATUS(status) == 127 ? -2 : WEXITSTATUS(status);
}
