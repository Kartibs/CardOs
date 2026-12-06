/*
 * Emulateur de terminal minimal (sous-ensemble VT100/ANSI), sans LVGL.
 *
 * Gere : texte UTF-8, \r \n \b \t, retour a la ligne et defilement,
 * CSI A B C D E F G H f d J K L M P @ X n(6) s u r m h l, ESC 7 8 c D E M,
 * OSC (ignores). Les couleurs (SGR) sont ignorees : rendu monochrome.
 */
#ifndef TERM_CORE_H
#define TERM_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TERM_MAX_PARAMS 8

typedef void (*term_reply_fn)(void *ctx, const char *data, size_t len);

typedef struct {
    int cols, rows;
    uint32_t *cells;        /* rows * cols points de code (' ' = vide) */
    int cx, cy;             /* curseur */
    int saved_cx, saved_cy;
    bool wrap_pending;      /* derniere colonne atteinte : on passe a la ligne au prochain caractere */
    bool cursor_visible;
    bool dirty;             /* l'ecran a change depuis le dernier rendu */

    /* analyseur */
    int state;
    int params[TERM_MAX_PARAMS];
    int nparams;
    bool private_mode;      /* CSI ? ... */
    uint32_t utf8_cp;
    int utf8_left;

    term_reply_fn reply;    /* pour repondre aux requetes (position du curseur) */
    void *reply_ctx;
} term_t;

int  term_init(term_t *t, int cols, int rows);
void term_free(term_t *t);
void term_reset(term_t *t);
void term_feed(term_t *t, const char *data, size_t len);

/* Contenu de l'ecran en UTF-8, lignes separees par '\n', espaces de fin
 * supprimes. Retourne la longueur ecrite. */
size_t term_render(const term_t *t, char *out, size_t cap);

/* Point de code en (col, row), pour les tests. */
uint32_t term_cell(const term_t *t, int col, int row);

#endif
