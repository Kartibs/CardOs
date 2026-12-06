/*
 * Explorateur : listage de dossier, chemins, detection de texte (sans LVGL).
 */
#ifndef FILES_CORE_H
#define FILES_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

#define FILES_NAME_MAX 256
#define FILES_PATH_MAX 1024

typedef struct {
    char name[FILES_NAME_MAX];
    bool is_dir;
    bool is_link;
    off_t size;
} files_entry_t;

typedef struct {
    files_entry_t *items;
    size_t count;
    size_t cap;
} files_list_t;

/* Liste path (dossiers d'abord, puis ordre alphabetique sans casse).
 * "." et ".." sont exclus. Retourne 0 ou -errno. */
int  files_list(const char *path, files_list_t *out);
void files_list_free(files_list_t *l);

/* Concatene dir + name dans out ("/" + "etc" -> "/etc"). */
void files_join(const char *dir, const char *name, char *out, size_t cap);
/* Remplace path par son parent ("/data/apps" -> "/data", "/" -> "/").
 * Retourne false si path etait deja "/". */
bool files_parent(char *path);

/* Taille lisible : 512 o, 1,2 Ko, 3,4 Mo, 1,1 Go */
void files_human_size(off_t size, char *out, size_t cap);

/* true si buf ressemble a du texte (pas de NUL, UTF-8 valide, peu de
 * caracteres de controle). */
bool files_is_text(const char *buf, size_t len);

/* Supprime un fichier ou un dossier (recursivement). Retourne 0 ou -errno. */
int  files_remove(const char *path);

#endif
