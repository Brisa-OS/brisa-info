################################################################################
# brisa-radio — Brisa Rádio e podcasts (C9, docs/28 e docs/33): rádios e podcasts pelo servidor Brisa Info; toca com o mpg123.
# 0.1 21/12/2026 (alfa). radio-teste: teste automático no tablet (relatório /tmp/radio-teste.txt). App da loja.
################################################################################
BRISA_RADIO_VERSION = 0.2
BRISA_RADIO_SITE = $(BR2_EXTERNAL_AINOL_PATH)/package/brisa-radio/src
BRISA_RADIO_SITE_METHOD = local
BRISA_RADIO_LICENSE = GPL-3.0+
BRISA_RADIO_DEPENDENCIES = xlib_libX11 xlib_libXtst xlib_libXi cairo host-pkgconf
define BRISA_RADIO_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) -std=gnu99 -O2 -Wall -Wno-format-truncation -I$(BR2_EXTERNAL_AINOL_PATH)/package/comum -o $(@D)/radio $(@D)/radio.c \
		$$($(PKG_CONFIG_HOST_BINARY) --cflags --libs cairo cairo-xlib x11) -lm $(TARGET_LDFLAGS)
	$(TARGET_CC) $(TARGET_CFLAGS) -std=gnu99 -O2 -Wall -Wno-format-truncation -I$(BR2_EXTERNAL_AINOL_PATH)/package/comum -o $(@D)/radio-teste $(@D)/radio-teste.c \
		$$($(PKG_CONFIG_HOST_BINARY) --cflags --libs cairo x11 xtst xi) -lm $(TARGET_LDFLAGS)
endef
define BRISA_RADIO_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/radio $(TARGET_DIR)/usr/bin/radio
	$(INSTALL) -D -m 0755 $(@D)/radio-teste $(TARGET_DIR)/usr/bin/radio-teste
	for f in $(BR2_EXTERNAL_AINOL_PATH)/package/brisa-radio/idiomas/*.txt; do \
		$(INSTALL) -D -m 0644 $$f $(TARGET_DIR)/usr/share/estacao/idiomas/$$(basename $$f .txt)/radio.txt || exit 1; \
	done
endef
$(eval $(generic-package))
