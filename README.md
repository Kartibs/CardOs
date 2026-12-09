# CardOS

OS sur mesure pour le **M5Stack CardputerZero (Lite)** : Raspberry Pi CM0
(BCM2710A1, 4× Cortex-A53, 512 Mo), écran ST7789V 320×170, clavier TCA8418.

- **Socle** : image Buildroot minimale (BusyBox init, glibc, noyau Raspberry Pi 6.18),
  rootfs en lecture seule, partition `/data` en écriture.
- **Lanceur** : `cardos-launcher`, en C avec LVGL 9, plein écran sur `/dev/fb0`.
- **Applis** : des dossiers indépendants avec un manifeste `app.json`. On en ajoute
  sans toucher au système.

```
cardos/
├── br2-external/          arbre externe Buildroot (BR2_EXTERNAL)
│   ├── configs/cardputerzero_defconfig
│   ├── board/cardputerzero/   config.txt, cmdline.txt, genimage, scripts, overlay rootfs
│   └── package/
│       ├── m5stack-dtoverlays/  pilotes + overlay M5Stack (écran, clavier, audio, jauge)
│       └── cardos/              lanceur + libcardos + applis système
└── src/
    ├── lib/        libcardos (cardos.h = sans LVGL, cardos_ui.h = LVGL)
    ├── launcher/   écran d'accueil
    ├── apps/       wifi, files, terminal, sysinfo, keytest (C), power (script shell)
    ├── config/     lv_conf.h
    └── tests/      tests unitaires (manifestes, registre, lancement, /sys, clavier)
```

## Format d'appli CardOS (API 1)

```
<racine>/<id>/app.json
<racine>/<id>/<exec>        binaire ARM64 ou script exécutable
<racine>/<id>/...           ressources libres
```

```json
{
  "id": "sysinfo",
  "name": "Infos système",
  "version": "0.1",
  "exec": "sysinfo",
  "icon": "settings",
  "category": "systeme",
  "api": 1
}
```

| Clé | Obligatoire | Règle |
|---|---|---|
| `id` | oui | `[a-z0-9_-]`, unique |
| `name` | oui | UTF-8, affiché dans le lanceur |
| `exec` | oui | chemin relatif au dossier, sans `..` |
| `icon` | non | `settings`, `keyboard`, `wifi`, `audio`, `file`, `folder`, `power`… (sinon : initiale du nom) |
| `api` | non | défaut 1 ; une appli qui demande plus que l'API du système est ignorée |
| autres | non | ignorées (on peut enrichir le format sans casser les anciennes versions) |

**Racines scannées** (dans l'ordre) : `/usr/share/cardos/apps` (système, lecture seule)
puis `/data/apps` (installées). Le premier `id` trouvé gagne : une appli
installée ne peut pas remplacer une appli système.

**Contrat d'exécution** : le lanceur libère l'écran et le clavier, lance
l'appli dans son dossier avec :

- `CARDOS_APP_ID`, `CARDOS_APP_DIR`
- `CARDOS_DATA_DIR` = `/data/appdata/<id>` (créé automatiquement, persistant)

Puis il attend la fin et reprend la main. Une appli graphique utilise
`cardos_platform_init()` / `cardos_platform_run()` ; **Échap = quitter** par convention.
Un plantage (signal) ou un code ≠ 0 s'affiche en bas de l'écran.

**Installer une appli à la main** : copier son dossier dans `/data/apps/` (par `scp`),
puis revenir au lanceur : il rescanne à chaque retour d'appli.

## Applis fournies

| Appli | Touches |
|---|---|
| **Wi-Fi** | flèches pour choisir, Entrée pour se connecter (mot de passe au clavier), R pour rescanner, Échap pour quitter. Le réseau est enregistré dans `/data/etc/wpa_supplicant.conf` seulement si la connexion réussit. |
| **Fichiers** | flèches, Entrée ou → pour ouvrir, Retour ou ← pour remonter, D pour supprimer (confirmer par O). Les fichiers texte s'affichent (64 Ko max), les binaires en hexa. Démarre dans `/data`. |
| **Terminal** | shell BusyBox dans un pseudo-terminal (émulation VT100 monochrome). Ctrl, Tab, Échap et les flèches passent au shell. `exit` ou Ctrl+D pour quitter. `HOME=/data/home`. |
| **Infos système** | Échap pour quitter. |
| **Test clavier** | affiche les codes evdev, Échap deux fois pour quitter. |
| **Éteindre** | script shell : `poweroff`. |
| **Télécommande** | affiche un QR code : le téléphone (même réseau) ouvre une page avec l'écran du Cardputer en direct et un clavier. N ou Entrée = nouveau code, S = arrêter, Échap = quitter (le serveur reste actif, icône œil dans la barre d'état). |

Flèches : Fn+F / Fn+Z / Fn+X / Fn+C. Symboles : touche Sym.

## Mettre à jour les applis sans reflasher

À chaque push, la CI produit en ~3 min l'artefact **cardos-apps**
(`cardos-apps.tar.gz` : toutes les applis + le lanceur, compilés pour le
Cardputer). Deux façons de l'installer :

- **par SSH** : `scp cardos-apps.tar.gz root@<ip>:/data/` puis
  `cardos-update /data/cardos-apps.tar.gz` (le lanceur redémarre tout seul) ;
- **par la carte SD** : copier `cardos-apps.tar.gz` à la racine de la
  partition `BOOT` ; il est installé au démarrage suivant (compte rendu dans
  `BOOT/cardos-update.log`).

La mise à jour va dans `/data/system` et remplace les applis de l'image du
même nom. Retour en arrière : `cardos-update --reset`, ou un fichier vide
`cardos-reset-update` sur `BOOT`. Si le lanceur mis à jour plante 3 fois de
suite, celui de l'image reprend la main.

L'image complète n'est reconstruite que si le système change
(`br2-external/`, workflow), sur un tag `v*`, à la demande (« Run workflow »)
ou avec `[image]` dans le message de commit.

## Télécommande depuis le téléphone

1. Une seule fois : activer le partage de connexion du téléphone (bande
   **2,4 GHz** ou « compatibilité étendue », arrêt automatique désactivé,
   WPA2 ou WPA2/WPA3), puis s'y connecter avec l'appli Wi-Fi. Ensuite le
   Cardputer s'y reconnecte tout seul dès que le partage est actif.
2. Ouvrir **Télécommande**, scanner le QR code avec l'appareil photo, toucher
   le lien : la page s'ouvre dans Chrome.

Fonctionnement : `cardos-remoted` (dans le dossier de l'appli) sert la page
sur le port 80 et envoie l'écran (`/dev/fb_lcd`, seulement la zone modifiée)
par WebSocket ; les touches arrivent par un clavier virtuel uinput
(`cardos-remote`) que libcardos lit en plus du clavier intégré. Le code du QR
ne sert qu'une fois ; il ouvre une session (cookie) valable jusqu'à l'arrêt du
serveur. Journal : `/var/log/cardos-remote.log`.

## Outils du shell

CardOS n'a pas de gestionnaire de paquets (`apt`) : le système est en lecture
seule et les logiciels sont choisis dans la configuration de l'image
(`br2-external/configs/cardputerzero_defconfig`). Inclus : bash (shell de
root), nano, less, htop, tmux, file, tree, ncdu, procps, util-linux,
git, curl, iperf3, i2c-tools, usbutils, python3 (ssl, sqlite, readline), et
un serveur SFTP (scp, WinSCP…). Pas de `sudo` : on est déjà `root`.
Ce qui est modifiable : `/data` (toute la place libre de la carte SD :
la partition est agrandie au premier démarrage), dont `/data/home`, le
dossier personnel de root (`~`). Programmes perso dans `~/bin` (dans le
PATH). Paquets Python purs : `pip install <paquet>` (installés dans
`~/.local`). Le reste du système est en lecture seule (robuste aux coupures
de batterie) ; modification ponctuelle : `mount -o remount,rw /`.

## Accès SSH

- Utilisateur `root`, mot de passe `cardos` (Ethernet ou Wi-Fi, port 22).
- Le système est en lecture seule : le mot de passe ne se change pas avec
  `passwd`. Préférer une clé : déposer sa clé publique dans un fichier
  `authorized_keys` à la racine de la partition `BOOT` depuis le PC ; elle est
  importée au démarrage suivant dans `/data/ssh` (fichier renommé ensuite en
  `authorized_keys.importe`).
- Les clés d'hôte du serveur SSH changent à chaque démarrage (avertissement
  du client SSH à prévoir).

## Développer sur PC (simulateur SDL)

```sh
sudo apt install build-essential cmake libsdl2-dev fonts-dejavu-core
cd src
cmake -B build                 # télécharge LVGL 9.2.2 au premier passage
cmake --build build -j
cmake --build build --target run      # lance le lanceur dans une fenêtre 320×170 ×3
ctest --test-dir build                # tests unitaires
```

Clavier du simulateur : flèches, Entrée, Échap, lettres.

## Construire l'image

```sh
git clone https://gitlab.com/buildroot.org/buildroot.git -b 2026.02.x   # branche LTS
cd buildroot
make BR2_EXTERNAL=/chemin/vers/cardos/br2-external cardputerzero_defconfig
make -j$(nproc)                       # 1 à 2 h la première fois
# -> output/images/sdcard.img
sudo dd if=output/images/sdcard.img of=/dev/sdX bs=4M conv=fsync status=progress
```

Pour itérer seulement sur le lanceur et les applis : `make cardos-rebuild all`.

**Wi-Fi** : sur la console série (UART du header 14 broches, 115200 bauds), ou en
montant la partition 3 sur PC :

```sh
wpa_passphrase "MonSSID" "motdepasse" > /data/etc/wpa_supplicant.conf
/etc/init.d/S35wifi start
```

## Matériel : d'où viennent les réglages

Tout est repris du dépôt officiel `m5stack-linux-dtoverlays` (commit figé dans
`package/m5stack-dtoverlays/m5stack-dtoverlays.mk`) :

- **Overlays** : `cardputerzero-v5-overlay.dts` (écran, clavier, audio, extenseur d'E/S,
  RTC) et `bq27220_v5.dts` (jauge), installés sous `cardputerzero.dtbo` et
  `cardputerzero-battery.dtbo`.
- **Modules** : `CardputerZero`, `st7789v-1.0`, `tca8418-1.0`, `bq27220-1.0`,
  `es8389-1.0`, `m5ioe1-1.0`.
- **Clavier** : les flèches sont sur Fn+F (haut), Fn+Z (gauche), Fn+X (bas), Fn+C
  (droite). Les symboles passent par Sym ; le pilote émet des codes détournés que
  `cardos_keymap.c` traduit avec la même table que M5Stack.

Reste à confirmer sur la carte : l'audio (M5Stack initialise un composant en I2C à
l'adresse 0x60 dans son `rc.local`, non repris ici) et l'autonomie.

## État

| Testé ici | Non testé (pas de carte ni de LVGL dans mon environnement) |
|---|---|
| Parseur de manifestes, registre, lancement d'applis, lecture batterie/Wi-Fi, traduction clavier : 48 tests OK sous ASan/UBSan | Build Buildroot complet, démarrage sur la carte |
| Syntaxe et types du code LVGL vérifiés contre l'API 9.2 | Rendu réel, compilation contre les vraies sources LVGL |

## Suite possible

- Icônes PNG par appli (`icon.png` dans le dossier)
- Appli Réglages : Wi-Fi, luminosité, heure
- Installation d'applis depuis une archive `.cpz` (tar + manifeste)
- Terminal (shell local et SSH)
- Mise en veille : écran éteint après N secondes, réveil au clavier
- Agrandissement de `/data` au premier boot

## Build dans le cloud (GitHub Actions)

`.github/workflows/build.yml` contient deux jobs :

- **check** (~3 min) : tests unitaires, puis compilation contre le vrai LVGL en
  version simulateur et en version appareil. Il attrape les erreurs de code tôt.
- **image** (1 à 2 h la première fois) : build Buildroot complet, puis publie
  `cardos-sdcard.img.xz` comme artefact du run (Actions → le run → *Artifacts*).
  Un tag `v0.1.0` crée en plus une release avec l'image attachée.

Flasher : décompresser le `.xz`, puis Raspberry Pi Imager (*Use custom*) ou
`xz -dc cardos-sdcard.img.xz | sudo dd of=/dev/sdX bs=4M conv=fsync`.
