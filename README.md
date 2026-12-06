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

Dans les champs de saisie, `; , . /` donnent leur caractère ; ailleurs, elles servent
de flèches si le pilote n'envoie pas déjà les codes de flèches avec Fn.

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

## À vérifier au premier build ⚠️

Ces points dépendent du contenu exact de `m5stack-linux-dtoverlays`, que je n'ai pas
pu lire en détail :

1. **Nom de l'overlay** : `package/m5stack-dtoverlays/m5stack-dtoverlays.mk` compile
   `modules/CardputerZero/cardputerzero-v5-overlay.dts` en `cardputerzero.dtbo`,
   chargé par `dtoverlay=cardputerzero` dans `config.txt`. Ajuster si le chemin diffère.
2. **Modules** : `M5STACK_DTOVERLAYS_MODULE_SUBDIRS` détecte les sous-dossiers qui ont
   un Makefile. Si le build échoue, mettre la liste explicite.
3. **Version** : remplacer `main` par un commit figé + fichier `.hash`.
4. **Flèches** : `cardos_keymap.c` accepte `KEY_UP`… et aussi `; , . /` comme flèches.
   Lancer **Test clavier** pour voir ce que le pilote envoie vraiment avec Fn/Sym.
5. **DTB** : le firmware choisit `bcm2710-rpi-cm0.dtb` ou `bcm2710-rpi-zero-2-w.dtb` ;
   les deux sont sur la partition de boot. Si `bcm2710-rpi-cm0.dts` n'existe pas dans
   la branche noyau, le retirer de `BR2_LINUX_KERNEL_INTREE_DTS_NAME` et de `genimage.cfg`.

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
