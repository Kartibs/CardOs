################################################################################
#
# m5stack-dtoverlays
#
# Pilotes hors arbre + overlays du CardputerZero, depuis
# https://github.com/m5stack/m5stack-linux-dtoverlays (dossier modules/).
#
#   CardputerZero/   overlay principal (cardputerzero-v5-overlay.dts),
#                    audio, gpio-forwarder, powerfail
#   st7789v-1.0/     ecran : panel-mipi-dbi-m + retroeclairage + firmware d'init
#   tca8418-1.0/     clavier (couches Sym et Fn)
#   bq27220-1.0/     jauge de batterie (remplace bq27xxx du noyau)
#   es8389-1.0/      codec audio
#   m5ioe1-1.0/      extenseur d'E/S (reset clavier, LED)
#
################################################################################

# Commit du 19/11/2026 (a3fd3e8). Mettre a jour ici + .hash pour suivre M5Stack.
M5STACK_DTOVERLAYS_VERSION = a3fd3e83c0247e16e194e7e40f7fc1f5be933dd4
M5STACK_DTOVERLAYS_SITE = https://github.com/m5stack/m5stack-linux-dtoverlays.git
M5STACK_DTOVERLAYS_SITE_METHOD = git
M5STACK_DTOVERLAYS_LICENSE = GPL-2.0
M5STACK_DTOVERLAYS_DEPENDENCIES = host-dtc linux

M5STACK_DTOVERLAYS_MODULE_SUBDIRS = \
	modules/CardputerZero \
	modules/st7789v-1.0 \
	modules/tca8418-1.0 \
	modules/bq27220-1.0 \
	modules/es8389-1.0 \
	modules/m5ioe1-1.0

# source.dts:nom-installe (le .dtbo installe s'appelle <nom>.dtbo)
M5STACK_DTOVERLAYS_OVERLAYS = \
	modules/CardputerZero/cardputerzero-v5-overlay.dts:cardputerzero \
	modules/bq27220-1.0/bq27220_v5.dts:cardputerzero-battery

define M5STACK_DTOVERLAYS_BUILD_OVERLAYS
	$(foreach o,$(M5STACK_DTOVERLAYS_OVERLAYS),
		$(HOSTCC) -E -P -nostdinc -undef -x assembler-with-cpp \
			-o $(@D)/$(lastword $(subst :, ,$(o))).pp.dts \
			$(@D)/$(firstword $(subst :, ,$(o)))
		$(HOST_DIR)/bin/dtc -@ -I dts -O dtb -q \
			-o $(@D)/$(lastword $(subst :, ,$(o))).dtbo \
			$(@D)/$(lastword $(subst :, ,$(o))).pp.dts
	)
endef
M5STACK_DTOVERLAYS_POST_BUILD_HOOKS += M5STACK_DTOVERLAYS_BUILD_OVERLAYS

# Les overlays vont sur la partition de boot, a cote de ceux du firmware
define M5STACK_DTOVERLAYS_INSTALL_IMAGES_CMDS
	mkdir -p $(BINARIES_DIR)/rpi-firmware/overlays
	$(foreach o,$(M5STACK_DTOVERLAYS_OVERLAYS),
		$(INSTALL) -m 0644 $(@D)/$(lastword $(subst :, ,$(o))).dtbo \
			$(BINARIES_DIR)/rpi-firmware/overlays/
	)
endef
M5STACK_DTOVERLAYS_INSTALL_IMAGES = YES

# Sequence d'init du ST7789V chargee par panel-mipi-dbi-m (request_firmware)
# et regles udev (lien /dev/fb_lcd, clavier).
define M5STACK_DTOVERLAYS_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0644 "$(@D)/modules/st7789v-1.0/cardputerzero,st7789v_lcd.bin" \
		"$(TARGET_DIR)/lib/firmware/cardputerzero,st7789v_lcd.bin"
	$(INSTALL) -D -m 0644 $(@D)/modules/st7789v-1.0/99-cardputer-zero-lcd.rules \
		$(TARGET_DIR)/etc/udev/rules.d/99-cardputer-zero-lcd.rules
	$(INSTALL) -D -m 0644 $(@D)/modules/tca8418-1.0/99-cardputer-zero-keyboard.rules \
		$(TARGET_DIR)/etc/udev/rules.d/99-cardputer-zero-keyboard.rules
endef

$(eval $(kernel-module))
$(eval $(generic-package))
