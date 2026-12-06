#define _GNU_SOURCE
#include "files_core.h"

#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static int cmp_entry(const void *a, const void *b)
{
    const files_entry_t *x = a, *y = b;
    if (x->is_dir != y->is_dir) return x->is_dir ? -1 : 1;
    int c = strcasecmp(x->name, y->name);
    return c ? c : strcmp(x->name, y->name);
}

int files_list(const char *path, files_list_t *out)
{
    out->count = 0;
    DIR *d = opendir(path);
    if (!d) return -errno;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (out->count == out->cap) {
            size_t ncap = out->cap ? out->cap * 2 : 64;
            files_entry_t *n = realloc(out->items, ncap * sizeof(*n));
            if (!n) break;
            out->items = n;
            out->cap = ncap;
        }
        files_entry_t *it = &out->items[out->count];
        memset(it, 0, sizeof(*it));
        snprintf(it->name, sizeof(it->name), "%s", e->d_name);

        char full[FILES_PATH_MAX];
        files_join(path, e->d_name, full, sizeof(full));
        struct stat st;
        if (lstat(full, &st) == 0) {
            it->is_link = S_ISLNK(st.st_mode);
            if (it->is_link) stat(full, &st);   /* on suit le lien pour le type */
            it->is_dir = S_ISDIR(st.st_mode);
            it->size = st.st_size;
        }
        out->count++;
    }
    closedir(d);
    qsort(out->items, out->count, sizeof(*out->items), cmp_entry);
    return 0;
}

void files_list_free(files_list_t *l)
{
    free(l->items);
    memset(l, 0, sizeof(*l));
}

void files_join(const char *dir, const char *name, char *out, size_t cap)
{
    size_t dl = strlen(dir);
    if (dl > 0 && dir[dl - 1] == '/')
        snprintf(out, cap, "%s%s", dir, name);
    else
        snprintf(out, cap, "%s/%s", dir, name);
}

bool files_parent(char *path)
{
    size_t n = strlen(path);
    while (n > 1 && path[n - 1] == '/') path[--n] = '\0';   /* "/a/b/" -> "/a/b" */
    if (n <= 1) { strcpy(path, "/"); return false; }
    char *slash = strrchr(path, '/');
    if (!slash) { strcpy(path, "/"); return true; }
    if (slash == path) path[1] = '\0';
    else *slash = '\0';
    return true;
}

void files_human_size(off_t size, char *out, size_t cap)
{
    static const char *units[] = { "o", "Ko", "Mo", "Go", "To" };
    if (size < 1024) { snprintf(out, cap, "%lld o", (long long)size); return; }
    double v = (double)size;
    int u = 0;
    while (v >= 1024 && u < 4) { v /= 1024; u++; }
    int whole = (int)v, dec = (int)((v - whole) * 10 + 0.5);
    if (dec == 10) { whole++; dec = 0; }
    if (whole >= 100) snprintf(out, cap, "%d %s", whole, units[u]);
    else snprintf(out, cap, "%d,%d %s", whole, dec, units[u]);
}

bool files_is_text(const char *buf, size_t len)
{
    size_t ctrl = 0;
    for (size_t i = 0; i < len;) {
        unsigned char c = (unsigned char)buf[i];
        if (c == 0) return false;
        if (c < 0x80) {
            if (c < 0x20 && c != '\n' && c != '\r' && c != '\t' && c != '\f' && c != 27) ctrl++;
            i++;
            continue;
        }
        int extra = (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
        if (extra < 0) return false;
        if (i + (size_t)extra >= len) break;      /* sequence coupee en fin de tampon : tolere */
        for (int k = 1; k <= extra; k++)
            if (((unsigned char)buf[i + k] & 0xC0) != 0x80) return false;
        i += (size_t)extra + 1;
    }
    return ctrl * 20 <= len;  /* au plus 5 % de caracteres de controle */
}

int files_remove(const char *path)
{
    struct stat st;
    if (lstat(path, &st)) return -errno;
    if (!S_ISDIR(st.st_mode)) return unlink(path) ? -errno : 0;

    DIR *d = opendir(path);
    if (!d) return -errno;
    struct dirent *e;
    int rc = 0;
    while ((e = readdir(d)) && rc == 0) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char child[FILES_PATH_MAX];
        files_join(path, e->d_name, child, sizeof(child));
        rc = files_remove(child);
    }
    closedir(d);
    if (rc) return rc;
    return rmdir(path) ? -errno : 0;
}
