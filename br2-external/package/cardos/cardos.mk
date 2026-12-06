################################################################################
#
# cardos : lanceur + libcardos + applis systeme
#
# Sources locales (../src). LVGL vient du paquet cardos-lvgl (telecharge
# par Buildroot), compile ici avec notre lv_conf.h.
#
################################################################################

CARDOS_VERSION = 0.1
CARDOS_SITE = $(BR2_EXTERNAL_CARDOS_PATH)/../src
CARDOS_SITE_METHOD = local
CARDOS_LICENSE = MIT
CARDOS_INSTALL_STAGING = YES

CARDOS_DEPENDENCIES = cardos-lvgl

CARDOS_CONF_OPTS = \
	-DCARDOS_TARGET=device \
	-DCARDOS_BUILD_TESTS=OFF \
	-DLVGL_SOURCE_DIR=$(CARDOS_LVGL_DIR)

$(eval $(cmake-package))
