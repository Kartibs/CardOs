################################################################################
#
# cardos-boot-firmware : firmware de demarrage Raspberry Pi plus recent
#
################################################################################

# raspberrypi/firmware, branche master du 03/12/2026
CARDOS_BOOT_FIRMWARE_VERSION = d38af811ee125d19492fc0666a29477619b2bc07
CARDOS_BOOT_FIRMWARE_SITE = https://raw.githubusercontent.com/raspberrypi/firmware/$(CARDOS_BOOT_FIRMWARE_VERSION)/boot
CARDOS_BOOT_FIRMWARE_SOURCE = start.elf
CARDOS_BOOT_FIRMWARE_EXTRA_DOWNLOADS = bootcode.bin fixup.dat
CARDOS_BOOT_FIRMWARE_LICENSE = BSD-3-Clause
CARDOS_BOOT_FIRMWARE_INSTALL_TARGET = NO
CARDOS_BOOT_FIRMWARE_INSTALL_IMAGES = YES
CARDOS_BOOT_FIRMWARE_DEPENDENCIES = rpi-firmware

# Fichiers bruts, pas une archive
define CARDOS_BOOT_FIRMWARE_EXTRACT_CMDS
	$(foreach f,start.elf bootcode.bin fixup.dat,
		cp $(CARDOS_BOOT_FIRMWARE_DL_DIR)/$(f) $(@D)/$(f)
	)
endef

define CARDOS_BOOT_FIRMWARE_INSTALL_IMAGES_CMDS
	$(foreach f,start.elf bootcode.bin fixup.dat,
		$(INSTALL) -D -m 0644 $(@D)/$(f) $(BINARIES_DIR)/rpi-firmware/$(f)
	)
endef

$(eval $(generic-package))
