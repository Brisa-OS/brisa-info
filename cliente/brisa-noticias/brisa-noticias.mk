################################################################################
# brisa-noticias — Brisa Notícias (C10, docs/28 e docs/33): manchetes RSS juntadas pelo servidor Brisa Info.
# 0.1 21/12/2026 (alfa). noticias-teste: teste automático no tablet (relatório /tmp/noticias-teste.txt). App da loja.
################################################################################
BRISA_NOTICIAS_VERSION = 0.3
BRISA_NOTICIAS_SITE = $(BR2_EXTERNAL_AINOL_PATH)/package/brisa-noticias/src
BRISA_NOTICIAS_SITE_METHOD = local
BRISA_NOTICIAS_LICENSE = GPL-3.0+
BRISA_NOTICIAS_DEPENDENCIES = xlib_libX11 xlib_libXtst xlib_libXi cairo host-pkgconf
define BRISA_NOTICIAS_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) -std=gnu99 -O2 -Wall -Wno-format-truncation -I$(BR2_EXTERNAL_AINOL_PATH)/package/comum -o $(@D)/noticias $(@D)/noticias.c \
		$$($(PKG_CONFIG_HOST_BINARY) --cflags --libs cairo cairo-xlib x11) -lm $(TARGET_LDFLAGS)
	$(TARGET_CC) $(TARGET_CFLAGS) -std=gnu99 -O2 -Wall -Wno-format-truncation -I$(BR2_EXTERNAL_AINOL_PATH)/package/comum -o $(@D)/noticias-teste $(@D)/noticias-teste.c \
		$$($(PKG_CONFIG_HOST_BINARY) --cflags --libs cairo x11 xtst xi) -lm $(TARGET_LDFLAGS)
endef
define BRISA_NOTICIAS_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/noticias $(TARGET_DIR)/usr/bin/noticias
	$(INSTALL) -D -m 0755 $(@D)/noticias-teste $(TARGET_DIR)/usr/bin/noticias-teste
	for f in $(BR2_EXTERNAL_AINOL_PATH)/package/brisa-noticias/idiomas/*.txt; do \
		$(INSTALL) -D -m 0644 $$f $(TARGET_DIR)/usr/share/estacao/idiomas/$$(basename $$f .txt)/noticias.txt || exit 1; \
	done
endef
$(eval $(generic-package))
