################################################################################
#
# cardos-lvgl : sources LVGL utilisees par le paquet cardos
#
# Les paquets "local" (cardos) ne telechargent rien : LVGL est donc un paquet
# a part, que cardos compile avec sa propre configuration.
#
################################################################################

CARDOS_LVGL_VERSION = 9.2.2
CARDOS_LVGL_SOURCE = v$(CARDOS_LVGL_VERSION).tar.gz
CARDOS_LVGL_SITE = https://github.com/lvgl/lvgl/archive/refs/tags
CARDOS_LVGL_LICENSE = MIT
CARDOS_LVGL_LICENSE_FILES = LICENCE.txt
CARDOS_LVGL_INSTALL_TARGET = NO

$(eval $(generic-package))
