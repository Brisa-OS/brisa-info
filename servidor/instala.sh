#!/bin/bash
# instala.sh — instala/atualiza o Brisa Info no servidor (rodar com sudo, dentro da pasta servidor/ copiada).
# Cria o token (se não existe) em /etc/brisa-info/info.env (root 600), a config do firewall e sobe o contêiner.
set -euo pipefail
D=/opt/brisa-info
install -d -m 755 "$D"; install -m 644 Dockerfile docker-compose.yml info-servidor.py "$D/"; install -m 755 firewall-docker.sh "$D/"
install -d -m 700 /etc/brisa-info
[ -s /etc/brisa-info/info.env ] || { umask 077; echo "INFO_TOKEN=$(head -c 24 /dev/urandom | base64 | tr -d '/+=' | head -c 32)" > /etc/brisa-info/info.env; }
# firewall.conf: só na 1ª instalação (depois fica o que está em /etc/brisa-info). Na 1ª vez, passe a sua rede:
#   sudo TABLET_IP=<ip do tablet> ADMIN_REDE="<ip do seu PC>/32" DNS_LAN="<dns da rede>" bash instala.sh
if [ ! -s /etc/brisa-info/firewall.conf ]; then
  : "${TABLET_IP:?1ª instalação: defina TABLET_IP (e ADMIN_REDE, DNS_LAN)}" "${ADMIN_REDE:?defina ADMIN_REDE}"
  printf 'NAS_IP="%s"\nADMIN_REDE="%s"\nPORTA=8099\nREDE_CONTEINER=172.28.0.0/24\nDNS="1.1.1.2 %s"\n' \
    "$TABLET_IP" "$ADMIN_REDE" "${DNS_LAN:-}" > /etc/brisa-info/firewall.conf
fi
install -m 644 brisa-info-firewall.service /etc/systemd/system/
systemctl daemon-reload; systemctl enable brisa-info-firewall.service; systemctl restart brisa-info-firewall.service
TIP=$(. /etc/brisa-info/firewall.conf; echo "${NAS_IP%% *}")   # o tablet (NAS_IP = quem pode abrir a porta)
[ -n "$TIP" ] && { ufw allow from "$TIP" to any port 8099 proto tcp comment 'Brisa Info (tablet)' >/dev/null || true; }
cd "$D" && docker compose up -d --build
