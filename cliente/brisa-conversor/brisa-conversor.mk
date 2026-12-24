################################################################################
# brisa-conversor — Brisa Conversor (C11, docs/28 e docs/33): unidades sem rede e moedas pelo câmbio do Brisa Info.
# 0.1 21/12/2026 (alfa). conversor-teste: teste automático no tablet (relatório /tmp/conversor-teste.txt). App da loja.
################################################################################
BRISA_CONVERSOR_VERSION = 0.1
BRISA_CONVERSOR_SITE = $(BR2_EXTERNAL_AINOL_PATH)/package/brisa-conversor/src
BRISA_CONVERSOR_SITE_METHOD = local
BRISA_CONVERSOR_LICENSE = GPL-3.0+
BRISA_CONVERSOR_DEPENDENCIES = xlib_libX11 xlib_libXtst xlib_libXi cairo host-pkgconf
define BRISA_CONVERSOR_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) -std=gnu99 -O2 -Wall -Wno-format-truncation -I$(BR2_EXTERNAL_AINOL_PATH)/package/comum -o $(@D)/conversor $(@D)/conversor.c \
		$$($(PKG_CONFIG_HOST_BINARY) --cflags --libs cairo cairo-xlib x11) -lm $(TARGET_LDFLAGS)
	$(TARGET_CC) $(TARGET_CFLAGS) -std=gnu99 -O2 -Wall -Wno-format-truncation -I$(BR2_EXTERNAL_AINOL_PATH)/package/comum -o $(@D)/conversor-teste $(@D)/conversor-teste.c \
		$$($(PKG_CONFIG_HOST_BINARY) --cflags --libs cairo x11 xtst xi) -lm $(TARGET_LDFLAGS)
endef
define BRISA_CONVERSOR_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/conversor $(TARGET_DIR)/usr/bin/conversor
	$(INSTALL) -D -m 0755 $(@D)/conversor-teste $(TARGET_DIR)/usr/bin/conversor-teste
	for f in $(BR2_EXTERNAL_AINOL_PATH)/package/brisa-conversor/idiomas/*.txt; do \
		$(INSTALL) -D -m 0644 $$f $(TARGET_DIR)/usr/share/estacao/idiomas/$$(basename $$f .txt)/conversor.txt || exit 1; \
	done
endef
$(eval $(generic-package))
