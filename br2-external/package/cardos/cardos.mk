################################################################################
#
# cardos : lanceur + libcardos + applis systeme
#
# Sources locales (../src). LVGL est recupere par la release de LVGL
# telechargee par Buildroot (pas d'acces reseau pendant la compilation).
#
################################################################################

CARDOS_VERSION = 0.1
CARDOS_SITE = $(BR2_EXTERNAL_CARDOS_PATH)/../src
CARDOS_SITE_METHOD = local
CARDOS_LICENSE = MIT
CARDOS_INSTALL_STAGING = YES

CARDOS_LVGL_VERSION = 9.2.2
CARDOS_EXTRA_DOWNLOADS = \
	https://github.com/lvgl/lvgl/archive/refs/tags/v$(CARDOS_LVGL_VERSION).tar.gz

define CARDOS_EXTRACT_LVGL
	mkdir -p $(@D)/third_party/lvgl
	$(call suitable-extractor,v$(CARDOS_LVGL_VERSION).tar.gz) \
		$(CARDOS_DL_DIR)/v$(CARDOS_LVGL_VERSION).tar.gz | \
		$(TAR) --strip-components=1 -C $(@D)/third_party/lvgl $(TAR_OPTIONS) -
endef
CARDOS_POST_RSYNC_HOOKS += CARDOS_EXTRACT_LVGL

CARDOS_CONF_OPTS = \
	-DCARDOS_TARGET=device \
	-DCARDOS_BUILD_TESTS=OFF \
	-DLVGL_SOURCE_DIR=$(@D)/third_party/lvgl

$(eval $(cmake-package))
