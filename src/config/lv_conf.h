/*
 * Configuration LVGL 9 de CardOS. Les options absentes prennent la valeur
 * par defaut de lv_conf_internal.h.
 */
#ifndef LV_CONF_H
#define LV_CONF_H

#ifndef CARDOS_SIM
#define CARDOS_SIM 0
#endif

/* Ecran ST7789V : RGB565 */
#define LV_COLOR_DEPTH 16

/* Allocation et chaines : on utilise la libc */
#define LV_USE_STDLIB_MALLOC  LV_STDLIB_CLIB
#define LV_USE_STDLIB_STRING  LV_STDLIB_CLIB
#define LV_USE_STDLIB_SPRINTF LV_STDLIB_CLIB

#define LV_USE_OS LV_OS_NONE
#define LV_DEF_REFR_PERIOD 16

#define LV_USE_LOG 1
#define LV_LOG_LEVEL LV_LOG_LEVEL_WARN
#define LV_LOG_PRINTF 1

/* Polices integrees (symboles LV_SYMBOL_* inclus) */
#define LV_FONT_MONTSERRAT_14 1
#define LV_FONT_MONTSERRAT_20 1
#define LV_FONT_DEFAULT &lv_font_montserrat_14
/* Police a chasse fixe de secours (terminal, vidage hexa) */
#define LV_FONT_UNSCII_8 1

/* Police TTF chargee depuis un fichier (accents) */
#define LV_USE_FS_STDIO 1
#define LV_FS_STDIO_LETTER 'A'
#define LV_FS_STDIO_PATH ""
#define LV_USE_TINY_TTF 1
#define LV_TINY_TTF_FILE_SUPPORT 1

/* QR code (appli Telecommande) */
#define LV_USE_QRCODE 1

/* Pilotes */
#if CARDOS_SIM
  #define LV_USE_SDL 1
  #define LV_SDL_INCLUDE_PATH <SDL2/SDL.h>
  #define LV_SDL_RENDER_MODE LV_DISPLAY_RENDER_MODE_DIRECT
#else
  #define LV_USE_LINUX_FBDEV 1
  #define LV_LINUX_FBDEV_RENDER_MODE LV_DISPLAY_RENDER_MODE_PARTIAL
#endif

#endif /* LV_CONF_H */
