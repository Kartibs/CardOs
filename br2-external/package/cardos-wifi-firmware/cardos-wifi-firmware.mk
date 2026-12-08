################################################################################
#
# cardos-wifi-firmware : firmware Wi-Fi/BT CYW43439 avec fichiers CM0
#
################################################################################

# LibreELEC/brcmfmac_sdio-firmware-rpi, master du 05/12/2026
CARDOS_WIFI_FIRMWARE_VERSION = 445240053c78b4704e818c94a787eb2a08707d95
CARDOS_WIFI_FIRMWARE_SITE = $(call github,LibreELEC,brcmfmac_sdio-firmware-rpi,$(CARDOS_WIFI_FIRMWARE_VERSION))
CARDOS_WIFI_FIRMWARE_LICENSE = PROPRIETARY
CARDOS_WIFI_FIRMWARE_LICENSE_FILES = LICENSE

define CARDOS_WIFI_FIRMWARE_INSTALL_TARGET_CMDS
	$(INSTALL) -d $(TARGET_DIR)/lib/firmware/brcm $(TARGET_DIR)/lib/firmware/cypress
	cp --remove-destination --no-dereference $(@D)/firmware/brcm/* $(TARGET_DIR)/lib/firmware/brcm/
	cp --remove-destination --no-dereference $(@D)/firmware/cypress/* $(TARGET_DIR)/lib/firmware/cypress/
	chmod 644 $(TARGET_DIR)/lib/firmware/brcm/* $(TARGET_DIR)/lib/firmware/cypress/* 2>/dev/null || true
endef

$(eval $(generic-package))
