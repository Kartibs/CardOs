/*
 * Coeur de la telecommande (sans LVGL ni reseau, teste sur PC) :
 * SHA-1/base64 pour la poignee de main WebSocket, analyse des requetes HTTP,
 * trames WebSocket, rectangle modifie entre deux images, commandes clavier.
 */
#ifndef REMOTE_CORE_H
#define REMOTE_CORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define RC_TOKEN_HEX   16   /* code a usage unique du QR code (64 bits) */
#define RC_SESSION_HEX 32   /* cookie de session (128 bits)             */

void   rc_sha1(const void *data, size_t len, uint8_t out[20]);
/* Retourne la longueur ecrite (sans le '\0'), 0 si out est trop petit. */
size_t rc_base64(const uint8_t *in, size_t len, char *out, size_t outlen);
/* Sec-WebSocket-Accept pour une cle Sec-WebSocket-Key (28 car. + '\0'). */
void   rc_ws_accept(const char *key, char out[29]);

typedef struct {
    char method[8];
    char path[64];        /* sans la partie ?...                     */
    char token[RC_TOKEN_HEX + 1];        /* parametre t=, hexa valide */
    char session[RC_SESSION_HEX + 1];    /* cookie cardos_s=          */
    char ws_key[64];
    bool upgrade_ws;
} rc_http_req_t;

/* Retourne la taille de l'en-tete (fin "\r\n\r\n" comprise) si la requete
 * est complete, 0 s'il manque des octets, -1 si elle est invalide. */
int rc_http_parse(const char *buf, size_t len, rc_http_req_t *req);

/* En-tete de trame serveur -> client (non masquee, FIN). Retourne sa taille. */
size_t rc_ws_header(uint8_t out[10], int opcode, uint64_t len);

/* Trame client -> serveur (masquee). Retourne le nombre d'octets consommes,
 * 0 si incomplete, -1 si invalide. La charge utile est demasquee sur place. */
int rc_ws_parse(uint8_t *buf, size_t len, int *opcode, bool *fin,
                uint8_t **payload, size_t *plen);

/* Plus petit rectangle qui contient les pixels differents. false si identiques. */
bool rc_diff_rect(const uint16_t *a, const uint16_t *b, int w, int h,
                  int *x, int *y, int *rw, int *rh);

/* Touches que la page peut envoyer (evite d'injecter n'importe quoi). */
bool rc_key_allowed(int code);
#define RC_MOD_SHIFT 1
#define RC_MOD_CTRL  2
/* Commande "p <code> <mods>" : appui + relachement. 0 si OK, -1 sinon. */
int  rc_parse_key_cmd(const char *s, size_t len, int *code, int *mods);

/* nbytes octets aleatoires en hexa (out : 2*nbytes+1). 0 si OK. */
int  rc_random_hex(char *out, size_t nbytes);

#endif
