################################################################################
#
# m5stack-dtoverlays
#
# Pilotes hors arbre + overlay du CardputerZero.
#
# A FIGER : remplacer "main" par un commit precis une fois l'image validee,
# puis ajouter le .hash correspondant.
#
################################################################################

M5STACK_DTOVERLAYS_VERSION = main
M5STACK_DTOVERLAYS_SITE = https://github.com/m5stack/m5stack-linux-dtoverlays.git
M5STACK_DTOVERLAYS_SITE_METHOD = git
M5STACK_DTOVERLAYS_LICENSE = GPL-2.0
M5STACK_DTOVERLAYS_DEPENDENCIES = host-dtc linux

# Dossier CardputerZero dans le depot (contient les .dts et les sources des modules)
M5STACK_DTOVERLAYS_CZ_DIR = modules/CardputerZero

# A VERIFIER apres clonage : sous-dossiers qui contiennent un Kbuild/Makefile
# de module. On les detecte automatiquement par defaut.
M5STACK_DTOVERLAYS_MODULE_SUBDIRS = \
	$(patsubst $(@D)/%/,%,$(dir $(wildcard $(@D)/$(M5STACK_DTOVERLAYS_CZ_DIR)/*/Makefile $(@D)/$(M5STACK_DTOVERLAYS_CZ_DIR)/*/Kbuild)))

# Overlay principal (cf. PR #17 : cardputerzero-v5-overlay.dts)
M5STACK_DTOVERLAYS_OVERLAY_SRC = $(M5STACK_DTOVERLAYS_CZ_DIR)/cardputerzero-v5-overlay.dts
M5STACK_DTOVERLAYS_OVERLAY_NAME = cardputerzero

define M5STACK_DTOVERLAYS_BUILD_OVERLAY
	$(HOSTCC) -E -nostdinc -undef -D__DTS__ -x assembler-with-cpp \
		-I $(LINUX_DIR)/include \
		-I $(LINUX_DIR)/arch/arm64/boot/dts \
		-o $(@D)/$(M5STACK_DTOVERLAYS_OVERLAY_NAME).pp.dts \
		$(@D)/$(M5STACK_DTOVERLAYS_OVERLAY_SRC)
	$(HOST_DIR)/bin/dtc -@ -I dts -O dtb -W no-unit_address_vs_reg \
		-o $(@D)/$(M5STACK_DTOVERLAYS_OVERLAY_NAME).dtbo \
		$(@D)/$(M5STACK_DTOVERLAYS_OVERLAY_NAME).pp.dts
endef
M5STACK_DTOVERLAYS_POST_BUILD_HOOKS += M5STACK_DTOVERLAYS_BUILD_OVERLAY

# L'overlay va sur la partition de boot, a cote de ceux du firmware
define M5STACK_DTOVERLAYS_INSTALL_IMAGES_CMDS
	mkdir -p $(BINARIES_DIR)/rpi-firmware/overlays
	$(INSTALL) -m 0644 $(@D)/$(M5STACK_DTOVERLAYS_OVERLAY_NAME).dtbo \
		$(BINARIES_DIR)/rpi-firmware/overlays/
endef
M5STACK_DTOVERLAYS_INSTALL_IMAGES = YES

# Firmware utilise par panel-mipi-dbi (sequence d'init du ST7789V), s'il est fourni
define M5STACK_DTOVERLAYS_INSTALL_TARGET_CMDS
	mkdir -p $(TARGET_DIR)/lib/firmware
	find $(@D)/$(M5STACK_DTOVERLAYS_CZ_DIR) -name '*.bin' \
		-exec $(INSTALL) -m 0644 {} $(TARGET_DIR)/lib/firmware/ \;
endef

$(eval $(kernel-module))
$(eval $(generic-package))
