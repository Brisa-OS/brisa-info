🇧🇷 Português · [🇺🇸 English](README.en.md)

# Brisa Info

<p align="center"><img src="imagens/tela.png" width="80%" alt="Captura de tela no tablet"></p>

Tempo, notícias, câmbio, rádio e podcasts para tablets fracos (Brisa OS, Ainol Novo 7 / A13). **Todo o trabalho pesado
fica no servidor:** buscar as fontes da Internet, juntar, limpar o HTML e converter o áudio. O tablet recebe só umas
linhas de texto (TAB entre os campos, UTF-8) e MP3 simples, que o `mpg123` toca.

```
tablet (apps C + cairo)                       servidor: contêiner brisa-info (Python, só biblioteca padrão + ffmpeg)
  Tempo        --- /info/tempo --------->      Open-Meteo (sem chave), cidade pelo IP do servidor ou escolhida
  Notícias     --- /info/noticias ------>      feeds RSS/Atom (G1, Folha, BBC Brasil, Agência Brasil, UOL...)
  Conversor    --- /info/cambio -------->      AwesomeAPI (reserva: open.er-api.com), cache de 1 h
  Rádio        <-- MP3 96 kbit/s ao vivo --    Radio Browser (as mais ouvidas do Brasil) + ffmpeg (AAC/HLS/HTTPS → MP3)
  Podcasts     <-- MP3 mono 64 kbit/s -----    RSS do podcast; os 2 episódios mais novos já ficam convertidos
```

## Servidor

`servidor/` (Docker). Instalado em `/opt/brisa-info`, porta **8099**, rede `brisa-info` (172.28.0.0/24).

- Instalar/atualizar: copie `servidor/` para o servidor e rode, na 1ª vez,
  `sudo TABLET_IP=<ip do tablet> ADMIN_REDE="<ip do seu PC>/32" DNS_LAN=<dns da rede> bash instala.sh` (depois, só `sudo bash instala.sh`) (cria o token, o firewall e sobe).
- Token: `/etc/brisa-info/info.env` (`INFO_TOKEN=`, root 600, gerado na instalação). **Nunca versionar.**
- Firewall (`brisa-info-firewall.service`, cadeia `BRISA-INFO` em `DOCKER-USER`): a 8099 só aceita o tablet e a
  administração; o contêiner sai só para a Internet (nada de LAN além do DNS).
- Configuração no volume `brisa-info-dados` (`/dados`): `feeds.tsv` (fontes de notícias), `podcasts.tsv` (seguidos),
  `cidade.txt` (`auto` = pela localização do IP do servidor, ou `lat<TAB>lon<TAB>nome`), `pod/` (episódios convertidos).
  Editar: `sudo docker exec -it brisa-info vi /dados/feeds.tsv` (sem reiniciar; o cache de notícias dura 15 min).

### API (token no cabeçalho `X-Info-Token` ou `?k=`)

| Rota | Resposta |
|---|---|
| `GET /info/estado` | versão, cidade padrão, contadores |
| `GET /info/tempo?lat=&lon=&nome=` | `cidade=`, `atualizado=`, `agora=TEMP CÓD DIA UMID SENSAÇÃO VENTO`, `d DATA MÁX MÍN CÓD CHUVA% NASCER PÔR` (6), `h HORA TEMP CÓD CHUVA% DIA` (8) |
| `GET /info/cidades?q=` | `c LAT LON NOME ESTADO PAÍS` |
| `GET /info/feeds` | `f ID NOME` |
| `GET /info/noticias?f=ID\|todas&n=40` | `n ID_FONTE EPOCH TÍTULO RESUMO` |
| `GET /info/cambio` | `m CÓD NOME VALOR_EM_REAIS VAR% EPOCH` |
| `GET /info/radios[?q=]` | `r ID NOME LUGAR FORMATO` |
| `GET /info/radio/ID` | MP3 ao vivo |
| `GET /info/podcasts` / `POST` (`+ URL` ou `- ID`) | `p ID NOME AUTOR` |
| `GET /info/podcasts/busca?q=` | `b URL NOME AUTOR` |
| `GET /info/episodios?p=ID` | `e ID EPOCH DURAÇÃO TÍTULO RESUMO PRONTO` |
| `GET /info/episodio/ID?t=SEG` | MP3 a partir de t s (cabeçalho `X-Duracao`) |

## Clientes (tablet)

Apps da loja (`buildroot-ext/package/brisa-{tempo,radio,noticias,conversor}`), com `package/comum/info-cliente.h`.
Configuração no tablet: `/mnt/sd/info.conf` (`servidor=http://IP:8099`, `token=`; root 600). Cache da última resposta
boa em `/root/.estacao/info/` (sem rede, os apps mostram o que tinham).

## Fontes e termos

O servidor **não guarda nem redistribui conteúdo**: a cada pedido ele busca a fonte, repassa ao tablet só o
necessário (título, resumo curto, data e link; números do tempo e do câmbio; o áudio convertido na hora) e guarda um
cache curto. O conteúdo pertence a cada veículo ou serviço. O Brisa Info é para **uso pessoal**: quem implanta o
servidor é responsável por respeitar os termos de cada fonte (limites de uso, atribuição, uso não comercial).
Este repositório não contém textos, imagens nem logotipos das fontes.

| Uso | Fonte | Termos / licença |
|---|---|---|
| Tempo e busca de cidades | [Open-Meteo](https://open-meteo.com/) | [termos](https://open-meteo.com/en/terms) (API grátis para uso não comercial; dados CC BY 4.0, com atribuição) |
| Cidade automática (pelo IP) | [ip-api.com](https://ip-api.com/) | [termos](https://ip-api.com/docs/legal) (grátis só para uso não comercial) |
| Câmbio | [AwesomeAPI](https://docs.awesomeapi.com.br/) (reserva: [ExchangeRate-API](https://www.exchangerate-api.com/), `open.er-api.com`) | [termos da ExchangeRate-API](https://www.exchangerate-api.com/terms) (o endpoint aberto pede atribuição) |
| Rádios | [Radio Browser](https://www.radio-browser.info/) | catálogo comunitário aberto; os fluxos de áudio são das próprias emissoras |
| Busca de podcasts | [iTunes Search API](https://performance-partners.apple.com/search-api) (Apple) | [termos](https://performance-partners.apple.com/search-api) |
| Podcasts (padrão: NerdCast, Xadrez Verbal, Mamilos, Durma com essa, O Assunto) | RSS público de cada podcast | de cada produtor |
| Notícias (padrão: G1, Folha, BBC News Brasil, Agência Brasil, UOL, CNN Brasil, Estadão, Poder360, DW Brasil, ge, Tecnoblog, Canaltech, Olhar Digital) | feed RSS público de cada veículo (lista em `servidor/info-servidor.py`, editável em `/dados/feeds.tsv`) | de cada veículo; o app mostra título e resumo e indica a fonte |
