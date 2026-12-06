/*
 * Traduction codes evdev (clavier TCA8418 ou USB) -> touches LVGL.
 *
 * Sur le CardputerZero, les fleches sont gravees sur ; , . / (couche Fn).
 * Si le pilote noyau envoie deja KEY_UP/KEY_DOWN... tout va bien ; sinon on
 * accepte aussi ; , . / comme fleches quand Fn n'est pas geree par le noyau
 * (option CARDOS_ARROWS_ON_PUNCT, activee par defaut).
 */
#include "cardos.h"

#include <linux/input-event-codes.h>

/* Valeurs de lv_key_t (LVGL 9), dupliquees pour ne pas dependre de LVGL ;
 * cardos_platform.c verifie qu'elles correspondent. */
enum {
    K_UP = 17, K_DOWN = 18, K_RIGHT = 19, K_LEFT = 20,
    K_ESC = 27, K_DEL = 127, K_BACKSPACE = 8, K_ENTER = 10,
    K_NEXT = 9, K_PREV = 11, K_HOME = 2, K_END = 3,
};

#ifndef CARDOS_ARROWS_ON_PUNCT
#define CARDOS_ARROWS_ON_PUNCT 1
#endif

static const char letters[] = "qwertyuiop" "asdfghjkl" "zxcvbnm";
static const uint16_t letter_codes[] = {
    KEY_Q, KEY_W, KEY_E, KEY_R, KEY_T, KEY_Y, KEY_U, KEY_I, KEY_O, KEY_P,
    KEY_A, KEY_S, KEY_D, KEY_F, KEY_G, KEY_H, KEY_J, KEY_K, KEY_L,
    KEY_Z, KEY_X, KEY_C, KEY_V, KEY_B, KEY_N, KEY_M,
};

uint32_t cardos_keymap(uint16_t code, bool shift)
{
    switch (code) {
    case KEY_UP:        return K_UP;
    case KEY_DOWN:      return K_DOWN;
    case KEY_LEFT:      return K_LEFT;
    case KEY_RIGHT:     return K_RIGHT;
    case KEY_ENTER:
    case KEY_KPENTER:   return K_ENTER;
    case KEY_ESC:       return K_ESC;
    case KEY_BACKSPACE: return K_BACKSPACE;
    case KEY_DELETE:    return K_DEL;
    case KEY_TAB:       return shift ? K_PREV : K_NEXT;
    case KEY_HOME:      return K_HOME;
    case KEY_END:       return K_END;
    case KEY_SPACE:     return ' ';
#if CARDOS_ARROWS_ON_PUNCT
    case KEY_SEMICOLON: return K_UP;
    case KEY_DOT:       return K_DOWN;
    case KEY_COMMA:     return K_LEFT;
    case KEY_SLASH:     return K_RIGHT;
#endif
    default: break;
    }
    if (code >= KEY_1 && code <= KEY_9) return (uint32_t)('1' + (code - KEY_1));
    if (code == KEY_0) return '0';
    for (unsigned i = 0; i < sizeof(letter_codes) / sizeof(letter_codes[0]); i++)
        if (letter_codes[i] == code)
            return (uint32_t)(shift ? letters[i] - 'a' + 'A' : letters[i]);
    return 0;
}
