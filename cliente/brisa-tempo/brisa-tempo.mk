################################################################################
# brisa-tempo — Brisa Tempo (C3, docs/28 e docs/33): previsão do tempo lida do servidor Brisa Info (projetos/brisa-info).
# 0.1 21/12/2026 (alfa). tempo-teste: teste automático no tablet (uinput/XTest; relatório /tmp/tempo-teste.txt). App da loja.
################################################################################
BRISA_TEMPO_VERSION = 0.2
BRISA_TEMPO_SITE = $(BR2_EXTERNAL_AINOL_PATH)/package/brisa-tempo/src
BRISA_TEMPO_SITE_METHOD = local
BRISA_TEMPO_LICENSE = GPL-3.0+
BRISA_TEMPO_DEPENDENCIES = xlib_libX11 xlib_libXtst xlib_libXi cairo host-pkgconf
define BRISA_TEMPO_BUILD_CMDS
	$(TARGET_CC) $(TARGET_CFLAGS) -std=gnu99 -O2 -Wall -Wno-format-truncation -I$(BR2_EXTERNAL_AINOL_PATH)/package/comum -o $(@D)/tempo $(@D)/tempo.c \
		$$($(PKG_CONFIG_HOST_BINARY) --cflags --libs cairo cairo-xlib x11) -lm $(TARGET_LDFLAGS)
	$(TARGET_CC) $(TARGET_CFLAGS) -std=gnu99 -O2 -Wall -Wno-format-truncation -I$(BR2_EXTERNAL_AINOL_PATH)/package/comum -o $(@D)/tempo-teste $(@D)/tempo-teste.c \
		$$($(PKG_CONFIG_HOST_BINARY) --cflags --libs cairo x11 xtst xi) -lm $(TARGET_LDFLAGS)
endef
define BRISA_TEMPO_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/tempo $(TARGET_DIR)/usr/bin/tempo
	$(INSTALL) -D -m 0755 $(@D)/tempo-teste $(TARGET_DIR)/usr/bin/tempo-teste
	for f in $(BR2_EXTERNAL_AINOL_PATH)/package/brisa-tempo/idiomas/*.txt; do \
		$(INSTALL) -D -m 0644 $$f $(TARGET_DIR)/usr/share/estacao/idiomas/$$(basename $$f .txt)/tempo.txt || exit 1; \
	done
endef
$(eval $(generic-package))
