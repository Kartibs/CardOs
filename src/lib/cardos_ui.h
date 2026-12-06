/*
 * cardos_ui.h - partie LVGL de libcardos (plateforme + briques d'interface).
 */
#ifndef CARDOS_UI_H
#define CARDOS_UI_H

#include "cardos.h"
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------------ */
/* Plateforme LVGL (ecran, clavier, boucle)                                 */
/* ------------------------------------------------------------------------ */

typedef void (*cardos_raw_key_cb)(uint16_t evcode, int value, uint32_t lv_key);

/* Initialise LVGL, l'ecran et le clavier. title = titre de la fenetre
 * du simulateur. Retourne 0 si OK. */
int  cardos_platform_init(const char *title);
/* Boucle principale ; rend la main apres cardos_platform_quit(). */
void cardos_platform_run(void);
void cardos_platform_quit(void);
void cardos_platform_deinit(void);

/* Libere/reprend ecran et clavier (utilise par le lanceur autour d'une appli). */
void cardos_platform_suspend(void);
void cardos_platform_resume(void);

/* Groupe de focus clavier par defaut. */
lv_group_t *cardos_platform_group(void);

/* Mode saisie de texte : a activer quand un champ texte a le focus. */
void cardos_platform_set_text_mode(bool on);

/* Observe les touches brutes (terminal, test clavier). Le dernier argument
 * est la touche deja traduite (cardos_keymap avec les bons drapeaux). */
void cardos_platform_set_raw_cb(cardos_raw_key_cb cb);

/* ------------------------------------------------------------------------ */
/* Briques d'interface communes                                             */
/* ------------------------------------------------------------------------ */

/* Barre d'etat (titre a gauche, heure + batterie a droite), mise a jour seule. */
lv_obj_t *cardos_ui_statusbar(lv_obj_t *parent, const char *title);
/* Zone de contenu sous la barre d'etat. */
lv_obj_t *cardos_ui_content(lv_obj_t *parent);
/* Applique le theme CardOS a l'ecran actif. */
void cardos_ui_theme(void);

#ifdef __cplusplus
}
#endif
#endif /* CARDOS_UI_H */
