/*
 * Traduction codes evdev (clavier TCA8418 ou USB) -> touches LVGL.
 *
 * Deux modes :
 *  - navigation (defaut) : sur le CardputerZero les fleches sont gravees sur
 *    ; . , /  -> si le pilote n'envoie pas deja KEY_UP..., ces touches
 *    servent de fleches.
 *  - texte (CARDOS_KM_TEXT, active par un champ de saisie) : toutes les
 *    touches donnent leur caractere (disposition US, Shift gere), pour
 *    pouvoir taper un mot de passe complet.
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

/* Disposition US : code evdev -> caractere normal / avec Shift */
static const struct { uint16_t code; char normal, shifted; } k_chars[] = {
    { KEY_Q, 'q', 'Q' }, { KEY_W, 'w', 'W' }, { KEY_E, 'e', 'E' }, { KEY_R, 'r', 'R' },
    { KEY_T, 't', 'T' }, { KEY_Y, 'y', 'Y' }, { KEY_U, 'u', 'U' }, { KEY_I, 'i', 'I' },
    { KEY_O, 'o', 'O' }, { KEY_P, 'p', 'P' }, { KEY_A, 'a', 'A' }, { KEY_S, 's', 'S' },
    { KEY_D, 'd', 'D' }, { KEY_F, 'f', 'F' }, { KEY_G, 'g', 'G' }, { KEY_H, 'h', 'H' },
    { KEY_J, 'j', 'J' }, { KEY_K, 'k', 'K' }, { KEY_L, 'l', 'L' }, { KEY_Z, 'z', 'Z' },
    { KEY_X, 'x', 'X' }, { KEY_C, 'c', 'C' }, { KEY_V, 'v', 'V' }, { KEY_B, 'b', 'B' },
    { KEY_N, 'n', 'N' }, { KEY_M, 'm', 'M' },
    { KEY_1, '1', '!' }, { KEY_2, '2', '@' }, { KEY_3, '3', '#' }, { KEY_4, '4', '$' },
    { KEY_5, '5', '%' }, { KEY_6, '6', '^' }, { KEY_7, '7', '&' }, { KEY_8, '8', '*' },
    { KEY_9, '9', '(' }, { KEY_0, '0', ')' },
    { KEY_MINUS, '-', '_' }, { KEY_EQUAL, '=', '+' },
    { KEY_LEFTBRACE, '[', '{' }, { KEY_RIGHTBRACE, ']', '}' },
    { KEY_BACKSLASH, '\\', '|' }, { KEY_SEMICOLON, ';', ':' },
    { KEY_APOSTROPHE, '\'', '"' }, { KEY_GRAVE, '`', '~' },
    { KEY_COMMA, ',', '<' }, { KEY_DOT, '.', '>' }, { KEY_SLASH, '/', '?' },
    { KEY_SPACE, ' ', ' ' },
};

uint32_t cardos_keymap(uint16_t code, unsigned flags)
{
    bool shift = flags & CARDOS_KM_SHIFT;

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
    default: break;
    }

    if (!(flags & CARDOS_KM_TEXT)) {
        switch (code) {
        case KEY_SEMICOLON: return K_UP;
        case KEY_DOT:       return K_DOWN;
        case KEY_COMMA:     return K_LEFT;
        case KEY_SLASH:     return K_RIGHT;
        default: break;
        }
    }

    for (unsigned i = 0; i < sizeof(k_chars) / sizeof(k_chars[0]); i++)
        if (k_chars[i].code == code)
            return (uint32_t)(unsigned char)(shift ? k_chars[i].shifted : k_chars[i].normal);
    return 0;
}
